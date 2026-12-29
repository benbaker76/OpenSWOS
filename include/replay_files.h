/*
 * replay_files.h -- where the whole-match replays are kept, and what is in them (SDL builds;
 * src/replay_files.c, docs/SAVE_DATA.md "Match replays").
 *
 *   save/LATEST.SRP, LIVE.SRP, SPEEDRUN.*   the game's own, in the save folder as ever
 *   save/replays/2026-12/<name>.SRP         every other one, in the folder of its month
 *   save/replays/replays.idx                who played, what and how it ended, per file
 *
 * The files are what counts: the index is compared with the folders each time it is opened, so
 * what was deleted, copied in, renamed or moved outside the game is seen, and a missing or broken
 * index is made anew.
 */
#ifndef REPLAY_FILES_H
#define REPLAY_FILES_H

#include <stddef.h>
#include <stdint.h>

/* A replay's path by its bare name ("X.SRP") or by its place ("replays/2026-12/X.SRP"): 1 and
 * `out`, or 0 when `name` is not one kept there (LATEST.SRP, a career, a path) -- the caller's own
 * rule then. A bare name is looked for in the save folder, its month's and the others; not found,
 * it is the save folder's (to read) or its month's folder's, made (`write`). */
int32_t ReplayFiles_Path(const char *name, char *out, size_t cap, int32_t write);

/* Each folder with replays in it, the save folder aside: its full path. */
void ReplayFiles_EachFolder(void (*each)(const char *dir, void *ctx), void *ctx);

/* `name` ends in .SRP or .RPL and is not one of the game's own (LATEST...). */
int32_t ReplayFiles_IsKept(const char *name);

typedef enum {
    REPLAY_OFFLINE, REPLAY_ONLINE,
    REPLAY_SWOS2020,                        /* a .RPL: SWOS 2020's, the PC game's */
    REPLAY_DAMAGED
} ReplayKind;

typedef struct {
    char    player[2][40];                  /* "" when it does not say (offline) */
    char    team[2][20];
    char    comp[64], round[64];
    int32_t goals[2];
    int64_t when;                           /* UTC, seconds since 1970 */
    int32_t kind;                           /* ReplayKind */
    int32_t scenes;                         /* a .HIL's */
    char    style[12];                      /* the gameplay style, as OPTIONS says it; "" not known */
} ReplayFacts;

/* A .SRP's facts from its head, META and PLYR (src/replay_v2.c). 0 when read. */
int32_t ReplayV2_ReadFacts(const char *path, ReplayFacts *out);

/* A .HIL's: the teams, the score, the competition, the gameplay style, how many scenes; `when` is the file's. 0 when read. */
int32_t HilFile_ReadFacts(const char *path, ReplayFacts *out);

typedef struct {
    char       *path;                       /* from the save folder: "replays/2026-12/X.SRP" */
    int64_t     size, mtime;
    int32_t     known;                      /* its facts are read */
    ReplayFacts f;
} ReplayFile;

/* The index, brought up to date with the folders: the save folder's replays, from before they had
 * folders, moved to their months', the folders listed, the files that are new read. Thousands of
 * them take seconds the first time, so it is done a little at a time: Begin, then Step, about `ms`
 * each, until it returns 1; `text` is then what it is doing, with its count. End, left before
 * that: what was read is kept. */
void    ReplayFiles_Begin(void);
int32_t ReplayFiles_Step(uint32_t ms, char *text, size_t cap);
void    ReplayFiles_End(void);
/* The replays, once Step is done. The array is replay_files.c's, until the next Begin or Delete. */
int32_t ReplayFiles_List(const ReplayFile **out);
/* One deleted, the file and its line in the index. 0 when it is gone. The array changes. */
int32_t ReplayFiles_Delete(const char *path);

#endif
