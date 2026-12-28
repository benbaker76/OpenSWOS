/* download.h -- an HTTPS download with AmiSSL (download.c). */
#ifndef SWOS_DOWNLOAD_H
#define SWOS_DOWNLOAD_H

/* Called as bytes arrive: done so far, and the total (-1 when the server did not say). */
typedef void (*Download_Progress)(void *user, long done, long total);

/* Fetch an https:// URL to `dest`. 0 when it is all there; else -1 and `err` says why. Opens and
 * closes AmiSSL itself, so call it from the thread that is to wait for it. `cancel` (may be NULL)
 * is looked at between reads: non-zero stops the transfer. */
int Download_Get(const char *url, const char *dest, Download_Progress progress, void *user,
                 volatile int *cancel, char *err, unsigned long errCap);

/* 1 when a download can work now: the TCP/IP stack opens, an interface (not the loopback) is up, and
 * AmiSSL opens. Else 0, with the reason in `why` for the player. Quick: call it at the start and
 * again before a download (the network may come up later). */
int Download_Available(char *why, unsigned long cap);

#endif
