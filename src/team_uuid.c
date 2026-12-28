/*
 * team_uuid.c -- SHA-1, uuid5 and the derived ids of the 96/97 database (include/team_uuid.h,
 * docs/TEAM_IDS.md). Both targets: the team database (src/team_db.c) is the SDL build's, and the
 * Amiga's mods check a team's number against its id with these (ModApi_TeamByUuidNumber).
 */
#include "team_uuid.h"
#include "team_db.h"          /* (the checksum, below) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- SHA-1 (FIPS 180-1), for uuid5 and the checksum. Not a security boundary: an id
 * scheme and a fingerprint; what guards a match is the comparison, not the hash. ---- */


static uint32_t rol(uint32_t v, int32_t n) { return (v << n) | (v >> (32 - n)); }

static void sha1_block(TeamSha1 *s)
{
    uint32_t w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f, k, t;
    int32_t i;

    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)s->block[i * 4] << 24 | (uint32_t)s->block[i * 4 + 1] << 16 |
               (uint32_t)s->block[i * 4 + 2] << 8 | s->block[i * 4 + 3];
    for (; i < 80; i++)
        w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (i = 0; i < 80; i++) {
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else             { f = b ^ c ^ d;                   k = 0xCA62C1D6u; }
        t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

void TeamSha1_Start(TeamSha1 *s)
{
    s->h[0] = 0x67452301u; s->h[1] = 0xEFCDAB89u; s->h[2] = 0x98BADCFEu;
    s->h[3] = 0x10325476u; s->h[4] = 0xC3D2E1F0u;
    s->used = 0;
    s->bits = 0;
}

void TeamSha1_Add(TeamSha1 *s, const uint8_t *data, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; i++) {
        s->block[s->used++] = data[i];
        if (s->used == 64) {
            sha1_block(s);
            s->used = 0;
        }
    }
    s->bits += (uint64_t)count * 8;
}

void TeamSha1_End(TeamSha1 *s, uint8_t out[20])
{
    uint64_t bits = s->bits;
    uint8_t pad = 0x80, zero = 0, length[8];
    int32_t i;

    TeamSha1_Add(s, &pad, 1);
    while (s->used != 56)
        TeamSha1_Add(s, &zero, 1);
    {   /* (as two words: a 64-bit shift by a variable is a libgcc call the Amiga has not got) */
        const uint32_t hi = (uint32_t)(bits >> 32), lo = (uint32_t)bits;
        for (i = 0; i < 4; i++) {
            length[i] = (uint8_t)(hi >> (24 - i * 8));
            length[4 + i] = (uint8_t)(lo >> (24 - i * 8));
        }
    }
    TeamSha1_Add(s, length, 8);
    for (i = 0; i < 20; i++)
        out[i] = (uint8_t)(s->h[i / 4] >> (24 - (i % 4) * 8));
}

void TeamUuid_Hex(const uint8_t *bytes, int32_t count, char *out)
{
    static const char digits[] = "0123456789abcdef";
    int32_t i;
    for (i = 0; i < count; i++) {
        out[i * 2] = digits[bytes[i] >> 4];
        out[i * 2 + 1] = digits[bytes[i] & 15];
    }
    out[count * 2] = '\0';
}

/* ---- ids ---- */

/* uuid5(NAMESPACE_URL, "https://us.swos.eu/team-data") = af19cc5a-6529-537b-935b-
 * 407bd73b75fb. Never change it: every id of the original database follows from it. */
static const uint8_t k_namespace[16] = {
    0xaf, 0x19, 0xcc, 0x5a, 0x65, 0x29, 0x53, 0x7b, 0x93, 0x5b, 0x40, 0x7b, 0xd7, 0x3b, 0x75, 0xfb,
};

static void uuid5(const char *name, char out[TEAM_UUID_TEXT])
{
    TeamSha1 s;
    uint8_t digest[20];
    char text[33];

    TeamSha1_Start(&s);
    TeamSha1_Add(&s, k_namespace, sizeof k_namespace);
    TeamSha1_Add(&s, (const uint8_t *)name, (uint32_t)strlen(name));
    TeamSha1_End(&s, digest);
    digest[6] = (uint8_t)((digest[6] & 0x0F) | 0x50);       /* version 5 */
    digest[8] = (uint8_t)((digest[8] & 0x3F) | 0x80);       /* the RFC 4122 variant */
    TeamUuid_Hex(digest, 16, text);
    snprintf(out, TEAM_UUID_TEXT, "%.8s-%.4s-%.4s-%.4s-%.12s", text, text + 8, text + 12, text + 16, text + 20);
}

void TeamDb_DerivedTeamUuid(int32_t country, int32_t ordinal, char out[TEAM_UUID_TEXT])
{
    char name[48];
    snprintf(name, sizeof name, "96-97/team/%d/%d", (int)country, (int)ordinal);
    uuid5(name, out);
}

#ifdef SWOS_SDL_BUILD
static char *put_number(char *p, int32_t n)     /* (0..255: snprintf's, 32768 times, took too long) */
{
    if (n >= 100) *p++ = (char)('0' + n / 100);
    if (n >= 10)  *p++ = (char)('0' + n / 10 % 10);
    *p++ = (char)('0' + n % 10);
    return p;
}

/* The other way round: which 96/97 team an id is, by trying them all -- nothing is read from the
 * disk. 0: none (a later team's, with an id of its own). */
int32_t TeamDb_DerivedTeamFind(const char *uuid, int32_t *country, int32_t *ordinal)
{
    static char found[TEAM_UUID_TEXT];          /* (the last one: a lobby asks for the same again) */
    static int32_t foundCountry, foundOrdinal;
    static const char prefix[] = "96-97/team/";
    char name[32], id[TEAM_UUID_TEXT], *end;
    TeamSha1 start;

    if (strlen(uuid) != TEAM_UUID_TEXT - 1 || uuid[14] != '5')
        return 0;
    if (strcmp(uuid, found) != 0) {
        const uint32_t want = (uint32_t)strtoul(uuid, &end, 16);
        int32_t hit = 0;
        if (end != uuid + 8)
            return 0;
        memcpy(name, prefix, sizeof prefix);
        TeamSha1_Start(&start);
        TeamSha1_Add(&start, k_namespace, sizeof k_namespace);
        for (int32_t c = 0; c < 256 && !hit; c++) {
            char *slash = put_number(name + sizeof prefix - 1, c);
            *slash++ = '/';
            for (int32_t o = 0; o < 128 && !hit; o++) {
                TeamSha1 s = start;
                uint8_t digest[20];
                TeamSha1_Add(&s, (const uint8_t *)name, (uint32_t)(put_number(slash, o) - name));
                TeamSha1_End(&s, digest);
                if ((((uint32_t)digest[0] << 24) | ((uint32_t)digest[1] << 16) | ((uint32_t)digest[2] << 8) |
                     digest[3]) != want)
                    continue;
                TeamDb_DerivedTeamUuid(c, o, id);
                if (strcmp(id, uuid) == 0) {
                    foundCountry = c;
                    foundOrdinal = o;
                    hit = 1;
                }
            }
        }
        if (!hit)
            return 0;
        snprintf(found, sizeof found, "%s", uuid);
    }
    *country = foundCountry;
    *ordinal = foundOrdinal;
    return 1;
}
#endif

void TeamDb_DerivedPlayerUuid(int32_t country, int32_t ordinal, int32_t index, char out[TEAM_UUID_TEXT])
{
    char name[64];
    snprintf(name, sizeof name, "96-97/team/%d/%d/player/%d", (int)country, (int)ordinal, (int)index);
    uuid5(name, out);
}

/* (SHA-1, uuid5 and the derived 96/97 ids: src/team_uuid.c, both targets) */

void TeamDb_Checksum(const TeamFileEx *team, char out[TEAM_CHECKSUM_TEXT])
{
    TeamDb_ChecksumPlayers(team->players, TEAM_PLAYERS, out);
}

/* The same of any players, in order (a world club's players 17..: the team check's
 * TEAMCHECK_PROTOCOL_EXTRAS, scripts/assign_team_uuids.py's checksum of its "extra_players"). */
void TeamDb_ChecksumPlayers(const PlayerFile *players, int32_t count, char out[TEAM_CHECKSUM_TEXT])
{
    TeamSha1 s;
    uint8_t digest[20];
    int32_t i;

    TeamSha1_Start(&s);
    for (i = 0; i < count; i++) {
        const PlayerFile *p = &players[i];
        const uint8_t plays[9] = {
            (uint8_t)((p->positionAndFace & PF_POSITION_MASK) >> 5),
            (uint8_t)(p->passing & 15),
            (uint8_t)((p->velocityHeading >> 4) & 15), (uint8_t)(p->velocityHeading & 15),
            (uint8_t)((p->tacklingControl >> 4) & 15), (uint8_t)(p->tacklingControl & 15),
            (uint8_t)((p->speedFinishing >> 4) & 15),  (uint8_t)(p->speedFinishing & 15),
            (uint8_t)p->price,
        };
        TeamSha1_Add(&s, plays, sizeof plays);
    }
    TeamSha1_End(&s, digest);
    TeamUuid_Hex(digest, (TEAM_CHECKSUM_TEXT - 1) / 2, out);
}
