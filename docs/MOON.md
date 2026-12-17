# MOON.md — Sensible World of Moon Soccer, the `moon` mod

**Status: built 2026-12-13 (SDL only).** The owner asked for SWOS United's MOON world as an
OpenSWOS mod; this is it, made from the player's own copy of the demo.

## What it is

*Sensible World of Moon Soccer* was a demo of SWOS on **Amiga Action's cover disk, issue 65**
(Christmas 1994). Three of the game's countries were planets — England **MOON**, Italy
**MERCURY**, Scotland **VENUS** — Europe the **MILKY WAY**, the world the **UNIVERSE**. Every other
country stood in the lists with its name scrambled (each letter seven on, past Z from B) and would
not open; the clubs' and players' names were scrambled the same way. Its matches were played on a
crater pitch, to its own menu music.

The demo's disk is volume `SWOS1` (Amiga OFS). In the TOSEC sets it is *Amiga Action #65
(1994-12)(IDG Media)(GB)(Disk 2 of 4)[Christmas 1994][unpacked disk 1 of 2]*; the magazine's own
disk 2 holds the same packed as `MOONSOC.dms`, which the setup does not read. What OpenSWOS takes
from it:

| file on the disk | what it is | in the mod |
|---|---|---|
| `data/TEAM.008`, `.020`, `.033` | the planets' clubs (England's, Italy's, Scotland's file numbers), names scrambled | `data_json/teams/ENGLAND.json` ... |
| `grafs/SWCPITCH.MAP` | the crater pitch: a whole Amiga map, 4bpp | `moon/SWCPITCH.MAP` (RNC, as on the disk) |
| `sound/MENMUSIC.MOD` | the menu music, a ProTracker module | `moon/MENMUSIC.MOD` (RNC) |
| `SWOS2` | the demo's program: its nationality codes (its own order) | used to renumber the planets' players |

Not used: the demo's own sprites and menu pictures (`grafs/CJCTEAM1-3.RAW`, `CJCTEAMG.RAW`,
`CJCBENCH.RAW`, `CJCBITS.RAW`, `MENUBG.RAW`, ...). Compared with 96/97's (2026-12-17) they are the
same players a year earlier -- not moon art -- and lack the goal celebration's frames, so 96/97's stay.

## The data: a team database mod made by the setup

Nothing of the demo or of 96/97 is in the repository. **OpenSWOS Setup** makes the mod in the
player's `mods/moon/` (step `SD_STEP_MOON`, after the teams; `tools/swosdata/lib/moon_mod.c`) from
the demo's disk — found by the scan by its volume name, or named (`swosdata --moon-demo X.adf|X.zip`)
— and the 96/97 team files already in the assets folder. ASSETS.ini: part `moon`, source
`moon_demo`. `scripts/make_moon_mod.py --adf --assets --out` makes the same and is the reference;
`scripts/check_moon_mod.py A B` compares the two (JSON by value: they lay it out differently).

It is a team database mod (docs/MODS.md §10.4: `"slot": "teamdb"`, `"changes": "data"`,
`"online": false`, uuid `d1c05e93-b99a-4750-b95a-266b0920103a` for ever — the demo's teams' ids
derive from it, `team/<country>/<ordinal>`):

- **the planets**: the demo's three files, each player's nationality renumbered from the demo's
  list (read from its `SWOS2`) to 96/97's by its code; the demo's own club, England's 24th
  (`GRRH XQCNHG` in the file), named MOON UNITED as the demo names it;
- **the rest of the universe**: the player's 96/97 files (clubs, national teams, the cups' TMDs, the
  pool), every name scrambled; a national team of England, Italy or Scotland named for its planet;
  a planet's club in a cup list is the demo's club of its place. **The owner's choice
  (2026-12-13): the files the demo did not have come from 96/97**, not from the V0.9 release
  SWOS United builds them from — every player has 96/97;
- **the names** (`data_json/translations/<lang>.json`): the planets, the leagues and cups
  (MOON PREMIER, PLUTO LEAGUE, GALAXY CUP ... — the demo's program's strings), every other
  country scrambled;
- **`teamdb.json`**: season 1994, every nationality code scrambled (ENG is LUN).

A team database applies at start-up (src/teamdb.c), so MOON is turned on on the MODS screen and
the game started again. Offline only.

## The game's side: `src/mod_moon.c`

A built-in mod found by its slug, so none of it runs without the setup's folder. Through hooks any
mod may use (docs/MODS.md §38):

- **the moon's physics**: the gameplay style MOON (`GAMEPLAY_MOON`, dos_gameplay.c), borrowed as
  the online lobby borrows a host's (`GameplayStyle_Borrow`): SWOS.ini keeps the player's;
- **the crater pitch** (`pitchMapFile`), on the Amiga's drawing — the map is an Amiga one, so the
  mod turns the PC drawing off when the player has the Amiga's pitches; the moon's grass
  (`pitchPalette`: colours 0, 7, 9 the demo's 0798, 097A, 099A); no advertising boards and no crowd
  drawn on it (`pitchBare`; they still run — match state, recordings);
- **the menu music** (`menuMusic`): `MENMUSIC.MOD` through `src/mod_player.c` (SWOS United's
  ProTracker player; the RNC file is unpacked by src/rnc.c);
- **the team lists** (`teamListOpens`): only MOON, MERCURY, VENUS and the MILKY WAY open, the rest
  grey and inert; NATIONAL TEAMS closed, and so no national job offers in a career.

## Checks

- `scripts/check_moon_mod.py`: the setup's mod against the script's (85 files, the same).
- A MOON career by the autopilot: `--career-golden="new:MILKY WAY/MOON/MOON PREMIER/TUVXHDF"` with
  the mod on (`[mods] enabled = moon`), two seasons through.
- A friendly (`SWOS_TEST_FRIENDLY=0800,0801 SWOS_TEST_PREMATCH_ROTATE=0`, the presented frames):
  the crater pitch, no boards. (Its first team is a human's: after a goal — they come early on the
  moon — the match waits for that side's kick-off.)
- With the mod off nothing changes: the golden careers, the rigs.

## Not done

- The menus' blues: SWOS United recolours its purple menus for MOON; OpenSWOS's menus are not
  purple, so nothing here does.

## Done since the first version (2026-12-17)

- The planets have no adjective, as in the demo's program (" MOON\0\0"): a club competition's
  title reads MOON PREMIER, not MOON MOON PREMIER (`prependCountryNameIfClub` adds no space for an
  empty one). The setup's part `moon` is version 2 for it.
- The `flags` mod's `flags.json` has `mods.moon`: the planets' clubs take MOON's, MERCURY's and
  VENUS's flags (`flags/Moon.bmp` ..., drawn by `scripts/draw_extra_flags.py`), and the planets'
  national teams find them by name.
- VENUS's leagues are VENUS LEAGUE and VENUS LEAGUE 2 (set on Scotland's record by `mod_moon.c`,
  as SWOS United does).
