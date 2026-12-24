/*
 * swosdata.h -- build OpenSWOS's game data from the player's own copy of the game.
 *
 * OpenSWOS ships no original game data. The player points this at what they
 * own -- the Amiga floppies, the PC version (GOG), the Jaguar cartridge, SWOS 2020 -- and
 * it writes the trees the game reads into an assets folder, laid out as the
 * game's bin/ folder is: data/, grafs/, grafs_aga/, grafs_dos/, grafs_jag/,
 * grafs_2020/, sound/, sound_dos/, data_json/teams/.
 *
 * Each step needs some of the sources and is skipped, with a note, without
 * them; SwosData_Plan says beforehand what will and will not be made.
 */
#ifndef SWOSDATA_H
#define SWOSDATA_H

#include <stdint.h>
#include "sd_sources.h"

typedef struct {
    SdSources   src;
    char        outDir[1024];   /* the assets folder */
    char        modsDir[1024];  /* the player's mods folder: a world is installed there as a mod
                                 * (SwosData_InstallWorldMod); "" for the assets folder, as before */
    char        resDir[1024];   /* the game's own files, laid out as bin/ is:
                                 * data/credits_icons.bmp, setup/glyphs.txt, ... */
    /* Called for every line worth showing, and for progress. Either may be NULL. */
    void      (*log)(void *user, const char *line);
    void      (*progress)(void *user, int32_t done, int32_t total);
    void       *user;
    /* Out (SwosData_Run): the mod of each world it installed (world2627, world8485 ...), set the
     * moment it is in, whatever comes after -- its earlier copy in the assets folder is gone then,
     * so the caller turns these on even when the run fails later. */
    char        worldMods[1 + SD_WORLDS_MORE][16];
} SdJob;

typedef enum {
    SD_STEP_AMIGA_FILES,    /* data/, grafs/, sound/ from the Amiga disks */
    SD_STEP_DOS_FILES,      /* grafs_dos/, sound_dos/, video_dos/ from the PC game */
    SD_STEP_AGA_PC,         /* grafs_aga/: backdrops, pitches, credits from the PC game */
    SD_STEP_AGA_AMIGA,      /* grafs_aga/: the loading and disk screens, from the Amiga */
    SD_STEP_TEAMS,          /* data_json/teams/ (and data/ without the Amiga disks) */
    SD_STEP_JAGUAR,         /* grafs_jag/: the Jaguar's sprites, gaps from the PC game */
    SD_STEP_SWOS2020,       /* grafs_2020/ and grafs_aga/P2020_n.MAP: SWOS 2020's pitches */
    SD_STEP_WORLD,          /* data_json/worlds/<tag>/: a world's package (World 2026-27) */
    SD_STEP_MOON,           /* mods/moon: the Moon demo's disk with the teams (docs/MOON.md) */
    SD_STEP_COUNT
} SdStep;

typedef struct {
    const char *name;       /* what it makes, for people */
    int32_t     ready;      /* its sources are there */
    const char *needs;      /* what it needs, for people */
} SdStepInfo;

/* What each step will do with the sources in `job`. */
void    SwosData_Plan(const SdJob *job, SdStepInfo info[SD_STEP_COUNT]);

/* The assets folder the game reads (src/swos_io.c swos_assets_dir): $SWOS_ASSETS,
 * else "assets" in the per-user game folder -- Documents/SWOS on Windows,
 * ~/Library/Application Support/SWOS on macOS, ~/.swos elsewhere. */
void    SwosData_DefaultAssetsDir(char *out, uint32_t cap);

/* What an earlier run left in `assetsDir`: for each step, how many of the
 * files it writes are there, of how many, and the data version ASSETS.ini says it
 * was made at (0: no ASSETS.ini, or not listed -- an older setup's, include/assets_ini.h).
 * A step is installed when all its files are, and up to date when its version is
 * SwosData_PartVersion's. */
typedef struct {
    int32_t present, total;
    int32_t version;
} SdInstalled;
void    SwosData_Installed(const char *assetsDir, SdInstalled out[SD_STEP_COUNT]);

/* Every file SwosData_Installed counts, with the step that makes it, and whether it is
 * there: what scripts/check_data_versions.py fingerprints per part. */
void    SwosData_ListFiles(const char *assetsDir,
                           void (*file)(void *user, SdStep step, const char *rel, int32_t present),
                           void *user);

/* The data version this setup makes each step at, and its ASSETS.ini key. */
int32_t     SwosData_PartVersion(SdStep step);
const char *SwosData_PartKey(SdStep step);

/* Fill in `s` from the folders and files ASSETS.ini in `assetsDir` says the last
 * install was made from -- those still there and still recognised. A source already
 * set is left as it is. Returns how many it filled in. */
int32_t SwosData_LoadSources(const char *assetsDir, SdSources *s);

/* Run every step whose sources are there, then write ASSETS.ini: the steps that ran
 * at this setup's data versions (the others keep what it said), and the sources used
 * (the others keep theirs). 0 when everything that ran succeeded; otherwise `err`
 * (256 bytes) names the first failure. */
int32_t SwosData_Run(SdJob *job, char *err);

/* The Amiga version: copy what the Amiga binary reads (data/, grafs/,
 * grafs_aga/, sound/) from an assets folder SwosData_Run filled into a SWOS
 * drawer unpacked from SWOS-Amiga.zip, which ships the program but no game
 * data. The drawer is recognised by its SWOS2 program. Needs the Amiga disks'
 * files in the assets folder (grafs/, sound/). 0 on success. */
int32_t SwosData_FillAmigaDrawer(const char *assetsDir, const char *drawerDir, int32_t withWorld,
                                 void (*log)(void *user, const char *line), void *user,
                                 char *err);

/* A mod made ready for the Amiga, in place (amiga_mod.c; docs/DATA_BSON.md: the Amiga parses no
 * JSON): its challenge packs and classics indexes written as the binary the Amiga reads. With
 * `removeJson`, the JSON they came from is deleted (a drawer's copy); the mod's data_json/ menus
 * are the caller's to remove (the Amiga program has them baked in). 0 on success. */
int32_t SwosData_AmigaMod(const char *modDir, int32_t removeJson, void (*log)(void *user, const char *line),
                          void *user, char *err);

/* A ready drawer in `destDir`: SWOS.info and SWOS/ copied from `programDir` (where
 * SWOS-Amiga.zip was unpacked; the setup carries one in amiga/), then filled as
 * SwosData_FillAmigaDrawer does. 0 on success. */
int32_t SwosData_MakeAmigaDrawer(const char *assetsDir, const char *programDir, const char *destDir,
                                 int32_t withWorld, void (*log)(void *user, const char *line), void *user,
                                 char *err);

/* The WHDLoad package, OpenSWOSAGA-WHDL.lha at `outPath`: OpenSWOS's own Slave
 * (OpenSWOS.slave, from the SWOS drawer `drawerDir` -- unpacked SWOS-Amiga.zip, built
 * with its SWOS2) and the icons in resDir/setup/whdload, the program in the package's
 * data/ (the Slave's folder) with the Amiga game data from the assets folder, as
 * SwosData_FillAmigaDrawer puts it in a drawer. No Kickstart image, no AmigaOS files:
 * the Slave starts SWOS2 directly. `modsDir` (NULL: none): a folder whose mods/ and data/MODS
 * go into the package's data/ as they go into a drawer (the mods that are on, docs/MODS.md).
 * 0 on success. */
int32_t SwosData_MakeWhdload(const char *assetsDir, const char *drawerDir, const char *resDir,
                             const char *outPath, int32_t withWorld, const char *modsDir,
                             void (*log)(void *user, const char *line), void *user, char *err);

/* The world the Amiga plays when asked (withWorld above: World 2026-27, installed from its
 * package), and where its Amiga files are in an assets folder. */
#define SD_AMIGA_WORLD     "2627"
#define SD_WORLD_AMIGA_DIR "data_json/worlds/" SD_AMIGA_WORLD "/amiga"
/* Whether the assets folder has that world's Amiga files (the drawer's choice is offered). */
int32_t SwosData_HaveAmigaWorld(const char *assetsDir);

/* A world as a mod (docs/MODS.md §17): its package into `modsDir`/world<tag>/ --
 *   mod.json                          the package's, else made: World 2026-27's uuid, "data"
 *   data_json/worlds/<tag>/           WORLD.ini, teams/, competitions/ (the PC game's)
 *   amiga/data/                       the Amiga's team files and WORLD (a drawer's mods/ gets
 *                                     amiga/'s contents: the Amiga's files only)
 * and the world's old copy in `assetsDir` (an earlier setup's) taken away, so the mod's being on
 * or off is what decides. `slugOut` gets the mod's folder name. */
int32_t SwosData_InstallWorldMod(const char *worldDir, const char *tag, const char *name,
                                 const char *version, const char *modsDir, const char *assetsDir,
                                 char *slugOut, uint32_t slugCap,
                                 void (*log)(void *user, const char *line), void *user, char *err);

/* A world's built files (`worldDir`: a world package unpacked -- WORLD.ini, teams/,
 * competitions/, data/; scripts/make_world_package.sh) into the assets folder's
 * data_json/worlds/<tag>/: WORLD.ini, teams/ and competitions/ where the PC game reads them,
 * amiga/data/ (the team files and WORLD) for the Amiga's drawer and WHDLoad package when the
 * player asks for the world there; given a SWOS drawer, into it at once. 0 on success. */
int32_t SwosData_InstallWorld(const char *worldDir, const char *tag, const char *assetsDir,
                              const char *drawerDir, void (*log)(void *user, const char *line),
                              void *user, char *err);

/* The moon mod (docs/MOON.md): from the Moon demo's disk (`adfPath`, volume SWOS1) and the 96/97
 * team files in `assetsDir`/data, the game's translations in `resDir`, into `modDir` (the player's
 * mods/moon). 0 when made; else `err` (256 bytes). lib/moon_mod.c. */
int32_t SwosData_MakeMoonMod(const char *adfPath, const char *assetsDir, const char *resDir,
                             const char *modDir, void (*log)(void *user, const char *line), void *user,
                             char *err);
int32_t SwosData_IsMoonDemo(const char *adfPath);     /* an .adf is the Moon demo's disk */

#endif
