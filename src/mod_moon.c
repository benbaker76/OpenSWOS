/*
 * mod_moon.c -- the moon mod: Sensible World of Moon Soccer, the 1994 demo (docs/MOON.md). SDL.
 *
 * Sensible World of Moon Soccer was the demo on Amiga Action's cover disk, issue 65 (Christmas
 * 1994): three of the game's countries made planets -- England MOON, Italy MERCURY, Scotland
 * VENUS --, Europe the MILKY WAY, the world the UNIVERSE, the rest of it scrambled. Its data is a
 * team database mod (docs/MODS.md §10.4) made by OpenSWOS Setup from the player's own copy of the
 * demo's disk (scripts/make_moon_mod.py is the reference): the planets' clubs, the names, the
 * demo's crater pitch and menu music. This file is what the data cannot say, through the mods'
 * hooks, while that mod is on -- it is found by its slug, "moon", so without the setup's folder
 * none of it runs:
 *
 *   - the moon's physics: the gameplay style MOON (dos_gameplay.c GAMEPLAY_MOON), borrowed as
 *     the online lobby borrows a host's -- SWOS.ini keeps the player's own;
 *   - the Amiga's match drawing, whose pitch is the demo's crater pitch (its SWCPITCH.MAP, a whole
 *     Amiga map, whatever the pitch's number) on the moon's grass (the demo's colours 0, 7, 9),
 *     no advertising boards and no crowd drawn on it;
 *   - the demo's menu music, its MENMUSIC.MOD (src/mod_player.c);
 *   - its team lists: only the three planets and the MILKY WAY open, the rest grey.
 *
 * A team database applies at start-up (src/teamdb.c), so the moon is chosen on the MODS screen
 * and the game started again. Offline only (the mod's "online": false).
 */
#include "mod_api.h"

#ifdef SWOS_SDL_BUILD

#include <stdio.h>

#include "dos_mode.h"
#include "game_types.h"         /* CN_ENGLAND ... CN_OCEANIA */

static const char kPitch[] = "moon/SWCPITCH.MAP";     /* (the mod's folder, read through the mods) */
static const char kMusic[] = "moon/MENMUSIC.MOD";
static int32_t s_amigaPitch;                         /* the crater pitch is drawn */

static void moon_init(void)
{
    extern int swos_data_exists(const char *rel);
    extern void GameplayStyle_Borrow(int style);
    extern int _gDosGraphics;

    GameplayStyle_Borrow(GAMEPLAY_MOON);
    fprintf(stderr, "[moon] the moon's physics (gameplay MOON) while the moon mod is on\n");

    {   /* VENUS's leagues (Scotland's record): it has no names of its own -- it takes the ones every
         * such country shares (PREMIER DIVISION, DIVISION 1), so a translation cannot give them. The
         * demo's VENUS LEAGUE and VENUS LEAGUE 2 (Redhair's, SWOS United 532008ac), for the run. */
        extern CompetitionLeague _scottishLeague;
        static char kFirst[] = "VENUS LEAGUE", kSecond[] = "VENUS LEAGUE 2";
        char **n = _scottishLeague.name;
        n[0] = n[1] = kFirst;
        n[2] = n[3] = kSecond;
    }

    /* The crater pitch is an Amiga map: the Amiga's drawing for the matches, when the player has
     * its graphics (an assets folder made from SWOS 2020 alone has none) and the demo's map. */
    if (swos_data_exists(kPitch) && swos_data_exists("grafs_aga/SWCPICH1.MAP")) {
        if (_gDosGraphics)
            fprintf(stderr, "[moon] the Amiga's match graphics: the crater pitch is an Amiga map\n");
        _gDosGraphics = 0;
        s_amigaPitch = 1;
    } else {
        fprintf(stderr, "[moon] no crater pitch (%s%s): the game's own pitches\n",
                swos_data_exists(kPitch) ? "" : "no moon/SWCPITCH.MAP",
                swos_data_exists("grafs_aga/SWCPICH1.MAP") ? "" : " no Amiga pitches");
    }
}

static const char *moon_pitch_map(void)
{
    return s_amigaPitch ? kPitch : NULL;
}

/* The moon's grass: colours 0, 7 and 9 as the demo's program sets them for its pitch. */
static void moon_pitch_palette(uint16_t *palette)
{
    if (!s_amigaPitch)
        return;
    palette[0] = 0x0798;
    palette[7] = 0x097A;
    palette[9] = 0x099A;
}

/* The demo's menu music, a ProTracker module (src/mod_player.c), in place of the game's. */
static const char *moon_menu_music(void)
{
    extern int swos_data_exists(const char *rel);
    return swos_data_exists(kMusic) ? kMusic : NULL;
}

/* The team lists: only the planets and the MILKY WAY open, as in the demo -- every other country
 * and continent is there, its name scrambled, and grey; the demo had no national teams to choose. */
static int32_t moon_team_list_opens(int32_t entry)
{
    if (entry < 0)
        return 0;                               /* NATIONAL TEAMS */
    if (entry >= CN_EUROPE && entry <= CN_OCEANIA)
        return entry == CN_EUROPE;              /* the MILKY WAY */
    if (entry >= CN_EUROPE)                     /* (the world, the custom teams: not countries) */
        return 1;
    return entry == CN_ENGLAND || entry == CN_ITALY || entry == CN_SCOTLAND;   /* MOON, MERCURY, VENUS */
}

/* The craters: no stands, no crowd, no advertising boards on the moon. */
static int32_t moon_pitch_bare(void)
{
    return s_amigaPitch;
}

const ModDef ModDef_moon = {
    .slug = "moon",
    .init = moon_init,
    .pitchMapFile = moon_pitch_map,
    .pitchPalette = moon_pitch_palette,
    .menuMusic = moon_menu_music,
    .teamListOpens = moon_team_list_opens,
    .pitchBare = moon_pitch_bare,
};

#endif /* SWOS_SDL_BUILD */
