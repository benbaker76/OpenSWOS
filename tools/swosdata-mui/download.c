/*
 * download.c -- fetch a file over HTTPS with AmiSSL (OpenSSL 4), for OpenSWOS Setup's World
 * packages. One function, run in a thread of its own: it opens its own AmiSSL, so nothing is shared
 * with the window's task.
 *
 *   GET over TLS 1.2+, the server's certificate and name checked against AmiSSL:Certs,
 *   HTTP/1.0 (no chunked bodies), up to 5 redirects, a progress callback every 32 KB,
 *   written to <dest>.part and renamed when complete (a cut transfer never leaves a short file).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/amissl.h>
#include <proto/amisslmaster.h>
#include <proto/socket.h>
#include <libraries/bsdsocket.h>
#include <amissl/amissl.h>
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/bio.h>

#include "download.h"

struct Library *AmiSSLMasterBase, *SocketBase;
struct AmiSSLMasterIFace *IAmiSSLMaster;
struct AmiSSLIFace *IAmiSSL;
struct SocketIFace *ISocket;

#define MAX_REDIRECTS 5
#define HDR_MAX       16384

static void seterr(char *err, unsigned long cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void seterr(char *err, unsigned long cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

/* ---- AmiSSL, opened by the thread that downloads ------------------------------------------------ */

static void ssl_close(void)
{
    if (IAmiSSL) {
        CloseAmiSSL();
        IAmiSSL = NULL;
    }
    if (IAmiSSLMaster) {
        DropInterface((struct Interface *)IAmiSSLMaster);
        IAmiSSLMaster = NULL;
    }
    if (AmiSSLMasterBase) {
        CloseLibrary(AmiSSLMasterBase);
        AmiSSLMasterBase = NULL;
    }
    if (ISocket) {
        DropInterface((struct Interface *)ISocket);
        ISocket = NULL;
    }
    if (SocketBase) {
        CloseLibrary(SocketBase);
        SocketBase = NULL;
    }
}

static int ssl_open(char *err, unsigned long cap)
{
    if (!(SocketBase = OpenLibrary("bsdsocket.library", 4)) ||
        !(ISocket = (struct SocketIFace *)GetInterface(SocketBase, "main", 1, NULL))) {
        seterr(err, cap, "cannot open bsdsocket.library (is the network up?)");
        ssl_close();
        return -1;
    }
    if (!(AmiSSLMasterBase = OpenLibrary("amisslmaster.library", AMISSLMASTER_MIN_VERSION)) ||
        !(IAmiSSLMaster = (struct AmiSSLMasterIFace *)GetInterface(AmiSSLMasterBase, "main", 1, NULL))) {
        seterr(err, cap, "AmiSSL is not installed (amisslmaster.library)");
        ssl_close();
        return -1;
    }
    if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION,
                       AmiSSL_UsesOpenSSLStructs, FALSE,
                       AmiSSL_GetIAmiSSL, &IAmiSSL,
                       AmiSSL_ISocket, ISocket,
                       AmiSSL_ErrNoPtr, &errno,
                       TAG_DONE) != 0) {
        seterr(err, cap, "cannot open AmiSSL");
        IAmiSSL = NULL;
        ssl_close();
        return -1;
    }
    return 0;
}

static void ssl_error_text(char *err, unsigned long cap, const char *what)
{
    unsigned long e = ERR_get_error();
    char text[160] = "";
    if (e)
        ERR_error_string_n(e, text, sizeof text);
    seterr(err, cap, "%s%s%s", what, text[0] ? ": " : "", text);
}

/* ---- can a download work here? ---------------------------------------------------------------------- */

/* Whether any interface but the loopback is up (bsdsocket.library's interface API, Roadshow). */
static int network_is_up(void)
{
    struct List *l;
    struct Node *n;
    int up = 0;

    if (!(l = ObtainInterfaceList()))
        return 0;
    for (n = l->lh_Head; n->ln_Succ && !up; n = n->ln_Succ) {
        LONG state = 0;
        struct TagItem tags[2];
        if (!n->ln_Name || strncmp(n->ln_Name, "lo", 2) == 0)
            continue;
        tags[0].ti_Tag = IFQ_State;
        tags[0].ti_Data = (ULONG)&state;
        tags[1].ti_Tag = TAG_DONE;
        tags[1].ti_Data = 0;
        if (QueryInterfaceTagList(n->ln_Name, tags) == 0 && state == SM_Up)
            up = 1;
    }
    ReleaseInterfaceList(l);
    return up;
}

int Download_Available(char *why, unsigned long cap)
{
    why[0] = '\0';
    if (!(SocketBase = OpenLibrary("bsdsocket.library", 4)) ||
        !(ISocket = (struct SocketIFace *)GetInterface(SocketBase, "main", 1, NULL))) {
        seterr(why, cap, "no TCP/IP stack (bsdsocket.library does not open)");
        ssl_close();
        return 0;
    }
    if (!network_is_up()) {
        seterr(why, cap, "the computer is not online (no network interface is up)");
        ssl_close();
        return 0;
    }
    ssl_close();                    /* the socket library is only looked at here ... */
    {
        char e[160];
        if (ssl_open(e, sizeof e) != 0) {   /* ... and AmiSSL is opened for real, and let go again */
            seterr(why, cap, "%s", e);
            return 0;
        }
        ssl_close();
    }
    return 1;
}

/* ---- URL and headers ------------------------------------------------------------------------------ */

typedef struct {
    char host[200];
    int  port;
    char path[600];
} Url;

static int parse_https(const char *url, Url *u)
{
    const char *p, *slash, *colon;
    unsigned long hl;
    if (strncasecmp(url, "https://", 8) != 0)
        return -1;
    p = url + 8;
    slash = strchr(p, '/');
    colon = strchr(p, ':');
    if (colon && (!slash || colon < slash)) {
        hl = (unsigned long)(colon - p);
        u->port = atoi(colon + 1);
    } else {
        hl = slash ? (unsigned long)(slash - p) : strlen(p);
        u->port = 443;
    }
    if (hl == 0 || hl >= sizeof u->host || u->port <= 0)
        return -1;
    memcpy(u->host, p, hl);
    u->host[hl] = '\0';
    snprintf(u->path, sizeof u->path, "%s", slash ? slash : "/");
    return 0;
}

static int read_headers(BIO *b, char *hdr)
{
    int n = 0;
    while (n < HDR_MAX - 1) {
        char c;
        if (BIO_read(b, &c, 1) <= 0)
            return -1;
        hdr[n++] = c;
        if (n >= 4 && memcmp(hdr + n - 4, "\r\n\r\n", 4) == 0)
            break;
    }
    hdr[n] = '\0';
    return n;
}

/* The value of a header (case-insensitive name, with the colon), or NULL. */
static const char *header_value(const char *hdr, const char *name)
{
    unsigned long nl = strlen(name);
    const char *line = strstr(hdr, "\r\n");
    while (line) {
        line += 2;
        if (strncasecmp(line, name, nl) == 0) {
            const char *v = line + nl;
            while (*v == ' ' || *v == '\t')
                v++;
            return v;
        }
        line = strstr(line, "\r\n");
    }
    return NULL;
}

static void copy_line(char *out, unsigned long cap, const char *v)
{
    unsigned long n = 0;
    while (v[n] && v[n] != '\r' && v[n] != '\n' && n + 1 < cap) {
        out[n] = v[n];
        n++;
    }
    out[n] = '\0';
}

/* ---- the transfer ----------------------------------------------------------------------------------- */

int Download_Get(const char *url, const char *dest, Download_Progress progress, void *user,
                 volatile int *cancel, char *err, unsigned long errCap)
{
    char cur[1100], part[1100], *hdr = NULL;
    SSL_CTX *ctx = NULL;
    FILE *fp = NULL;
    int rc = -1, redirects;

    err[0] = '\0';
    snprintf(cur, sizeof cur, "%s", url);
    snprintf(part, sizeof part, "%s.part", dest);
    if (!(hdr = (char *)malloc(HDR_MAX))) {
        seterr(err, errCap, "out of memory");
        return -1;
    }
    if (ssl_open(err, errCap) != 0) {
        free(hdr);
        return -1;
    }
    /* (no OPENSSL_init_ssl: AmiSSL initialises itself in OpenAmiSSLTags) */
    if (!(ctx = SSL_CTX_new(TLS_client_method()))) {
        ssl_error_text(err, errCap, "cannot make the TLS context");
        goto out;
    }
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    SSL_CTX_set_default_verify_paths(ctx);          /* AmiSSL's own certificate store */
    {   /* an install that keeps its certificates elsewhere: SSL_CERT_DIR names the folder */
        const char *dir = getenv("SSL_CERT_DIR");
        if (dir && *dir)
            SSL_CTX_load_verify_locations(ctx, NULL, dir);
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);

    for (redirects = 0; redirects <= MAX_REDIRECTS; redirects++) {
        Url u;
        BIO *bio = NULL;
        SSL *ssl = NULL;
        char target[300], req[1000];
        int n, status;
        const char *v;
        long total = -1, done = 0;

        if (parse_https(cur, &u) != 0) {
            seterr(err, errCap, "only https:// links are supported: %s", cur);
            goto out;
        }
        if (!(bio = BIO_new_ssl_connect(ctx))) {
            ssl_error_text(err, errCap, "cannot make the connection");
            goto out;
        }
        BIO_get_ssl(bio, &ssl);
        SSL_set_tlsext_host_name(ssl, u.host);
        X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl), u.host, 0);   /* the certificate must be for this name */
        snprintf(target, sizeof target, "%s:%d", u.host, u.port);
        BIO_set_conn_hostname(bio, target);
        if (BIO_do_connect(bio) <= 0 || BIO_do_handshake(bio) <= 0) {
            long vr = SSL_get_verify_result(ssl);
            if (vr == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY || vr == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT)
                seterr(err, errCap, "AmiSSL has no certificate to check %s against (its certificate store "
                       "was not found: install AmiSSL's certificates, or set SSL_CERT_DIR to their folder)", u.host);
            else if (vr != X509_V_OK)
                seterr(err, errCap, "the certificate of %s was refused: %s", u.host,
                       X509_verify_cert_error_string(vr));
            else
                ssl_error_text(err, errCap, "cannot connect to the server");
            BIO_free_all(bio);
            goto out;
        }
        snprintf(req, sizeof req,
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: OpenSWOS-Setup\r\nAccept: */*\r\n"
                 "Connection: close\r\n\r\n", u.path, u.host);
        if (BIO_write(bio, req, (int)strlen(req)) <= 0 || BIO_flush(bio) <= 0) {
            seterr(err, errCap, "cannot send the request");
            BIO_free_all(bio);
            goto out;
        }
        if (read_headers(bio, hdr) < 0 || strncmp(hdr, "HTTP/", 5) != 0 || !strchr(hdr, ' ')) {
            seterr(err, errCap, "no answer from the server");
            BIO_free_all(bio);
            goto out;
        }
        status = atoi(strchr(hdr, ' ') + 1);

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            char loc[800];
            v = header_value(hdr, "Location:");
            if (!v) {
                seterr(err, errCap, "redirected without a place (HTTP %d)", status);
                BIO_free_all(bio);
                goto out;
            }
            copy_line(loc, sizeof loc, v);
            if (loc[0] == '/')
                snprintf(cur, sizeof cur, "https://%s:%d%s", u.host, u.port, loc);
            else
                snprintf(cur, sizeof cur, "%s", loc);
            BIO_free_all(bio);
            continue;
        }
        if (status != 200) {
            seterr(err, errCap, "the server said HTTP %d", status);
            BIO_free_all(bio);
            goto out;
        }
        v = header_value(hdr, "Content-Length:");
        if (v)
            total = atol(v);

        if (!(fp = fopen(part, "wb"))) {
            seterr(err, errCap, "cannot write %s", part);
            BIO_free_all(bio);
            goto out;
        }
        if (progress)
            progress(user, 0, total);
        {
            static char buf[32768];
            long lastTick = 0;
            while ((n = BIO_read(bio, buf, sizeof buf)) > 0) {
                if (fwrite(buf, 1, (size_t)n, fp) != (size_t)n) {
                    seterr(err, errCap, "cannot write %s (disk full?)", part);
                    BIO_free_all(bio);
                    goto out;
                }
                done += n;
                if (progress && done - lastTick >= 32768) {
                    progress(user, done, total);
                    lastTick = done;
                }
                if (cancel && *cancel) {
                    seterr(err, errCap, "cancelled");
                    BIO_free_all(bio);
                    goto out;
                }
            }
        }
        BIO_free_all(bio);
        if (total >= 0 && done != total) {
            seterr(err, errCap, "the transfer was cut: %ld of %ld bytes", done, total);
            goto out;
        }
        if (progress)
            progress(user, done, total >= 0 ? total : done);
        if (fclose(fp) != 0) {
            fp = NULL;
            seterr(err, errCap, "cannot write %s", part);
            goto out;
        }
        fp = NULL;
        remove(dest);
        if (rename(part, dest) != 0) {
            seterr(err, errCap, "cannot make %s", dest);
            goto out;
        }
        rc = 0;
        goto out;
    }
    seterr(err, errCap, "too many redirects");

out:
    if (fp) {
        fclose(fp);
        remove(part);
    } else if (rc != 0) {
        remove(part);
    }
    if (ctx)
        SSL_CTX_free(ctx);
    ssl_close();
    free(hdr);
    return rc;
}
