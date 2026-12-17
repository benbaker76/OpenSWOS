# FORKING.md — forking OpenSWOS, and taking its changes if you want them

A fork of OpenSWOS is its own
project: it owes OpenSWOS nothing but the licence (GPL-3.0-or-later, the copyright notices
kept), and it decides for itself whether, when and how much of OpenSWOS it takes. This file is
for a fork that DOES want OpenSWOS's later changes: how to take them with the fewest conflicts,
and what OpenSWOS does to keep that cheap. A fork that diverges for good needs none of it. (SWOS United began as a fork and left OpenSWOS's
fork network on 2026-12-14: it is a separate project now, and code moves between the two only
when either side chooses to port it.)

## Taking OpenSWOS's changes: by merge, when you choose

- **Merge** (`git merge upstream/main`) to take everything since the last merge; **cherry-pick**
  to take one fix. The fewer shared files a fork changes, the cheaper both stay.
- OpenSWOS never merges a fork. A fix of a fork's that OpenSWOS wants is cherry-picked into
  OpenSWOS; the fork's next merge then sees the same change on both sides.
- Online, a fork with its own servers or rules is a community of its own (its own
  `PROJECT_NETPLAY_TAG`, below): nothing about the match then has to stay in step.

In the fork, once:

```bash
git remote add upstream git@github.com:benbaker76/OpenSWOS.git
git config rerere.enabled true      # a conflict resolved once is resolved the next time too
```

Then, each time you want OpenSWOS's changes (often, while you want them: small merges rarely
conflict):

```bash
git fetch upstream
git merge upstream/main             # never rebase, never squash: the shared history is the point
# build both targets, run what the merge touched, then
git push
```

## What a fork changes: `include/project_identity.h`

Everything that names the project, and every identifier another build or a server compares,
comes from that one header, so a fork changes it and nothing else for them. OpenSWOS does not
edit its values, so the file never conflicts:

| Macro | OpenSWOS | What it is |
|---|---|---|
| `PROJECT_NAME`, `PROJECT_NAME_UPPER` | OpenSWOS | window title, build line, messages, the setup's window |
| `PROJECT_URL` | github.com/benbaker76/OpenSWOS | the setup's About window |
| `PROJECT_SETUP_NAME`, `PROJECT_SETUP_PROGRAM` | OpenSWOS Setup, openswos-setup | what messages tell the player to run; its temp folder |
| `PROJECT_APP_ID` | net.openswos.game | the Android application id and iOS bundle id |
| `PROJECT_SETUP_APP_ID` | com.baker76.openswos.setup | the setup's Mac bundle id (macOS keeps a player's folder permissions under it); left out or not a string: `PROJECT_APP_ID`.setup. The Mac setup app and the DMG are named from `PROJECT_NAME` (`tools/swosdata/CMakeLists.txt`, `scripts/build_macos.sh`) |
| `PROJECT_NETPLAY_TAG` | OPENSWOS | the matchmaking VERSION: tag (`<tag>/<NETPLAY_COMPAT>`, the web build's `<tag>-WEB/`); the server compares it too |
| `PROJECT_GGPO_GAME` | openswos | GGPO-X's session name |
| `PROJECT_TEAM_FORMAT` | openswos-team | a custom team file's `format` |
| `PROJECT_MM_HOST` | online.openswos.net | the public matchmaking server, recorder and team check |
| `PROJECT_USER_DIR`, `PROJECT_USER_DOT_DIR` | SWOS, .swos | the player's folder: saves, SWOS.ini, the assets (game and setup agree) |
| `PROJECT_HIDE_SWOS2020_EXTRAS` | 1 | hides SWOS 2020's online-menu entries for features OpenSWOS will not have (NEWS, the chat and commentary rows, JOIN DISCORD, ...); 0 keeps them for a fork that builds them |
| `PROJECT_STATIC_MODS` | "" (none) | canonical mods that are part of the fork's game: always on, never listed in OPTIONS -> MODS or the setup's Mods screen (docs/MODS.md §14). Slugs, comma- or space-separated |
| `PROJECT_DEFAULT_MODS` | "" (none) | canonical mods a fork turns ON by default whatever their manifest says -- still listed, a player may turn them off (e.g. dosmenus, for a look built on the PC menus) |
| `PROJECT_OFF_MODS` | "" (none) | canonical mods a fork turns OFF by default whatever their manifest says -- still listed, a player may turn them on (e.g. challenge packs it does not want); the game and OpenSWOS Setup both read it |

**Online.** Two builds meet only when `PROJECT_NETPLAY_TAG`, `PROJECT_GGPO_GAME` and
`NETPLAY_COMPAT` (include/netplay_compat.h) agree. A fork that keeps OpenSWOS's tags plays
OpenSWOS players -- and then every change to how a match plays has to be in both, at the same
`NETPLAY_COMPAT`; a fork with its own tag is a community of its own. The matchmaking server
(third_party/matchmaker) reads the same header, so a fork's server answers to the fork's tag.

**The matchmaking server is OpenSWOS's alone.** online.openswos.net (`PROJECT_MM_HOST`), its
relay, recorder and team check serve OpenSWOS's own builds only: a fork may not use it, with
OpenSWOS's tags or its own. One server can't keep up with every fork's rules, teams and
versions, and its bandwidth and storage are the project's. A fork that plays online runs its
own server: the matchmaker is in this repository (`third_party/matchmaker`, built against the
fork's `project_identity.h`), and docs/NETPLAY_SETUP.md is the runbook. Then set
`PROJECT_MM_HOST` to it.

**A fork's own code** goes in files OpenSWOS does not have, so a merge never touches them:
sources in `src/` (the Makefile compiles every `src/*.c`), and what they need built besides --
a vendored library, flags, link libraries -- in **`fork.mk`** beside the Makefile, which
`-include`s it (OpenSWOS has none); for the phone builds, the same in **`fork.cmake`**, which
`packaging/mobile/CMakeLists.txt` includes when it is there (it appends to `FORK_SOURCES` and
`FORK_INCLUDES`). A fork's own submodules its build needs are listed in **`fork.submodules`**
(a path a line), which `scripts/build_playback.sh` fetches -- a server's `git pull` fetches none.
Accounts on a fork's online service: set
`PROJECT_ACCOUNTS` in the identity header and supply `include/online_account.h` from a file of
the fork's own (OpenSWOS's `src/online_account.c` then compiles to nothing).

**Not in the header** (a fork replaces the files themselves): the icons (`SWOS.svg` and what
`scripts/generate_icons.py` makes from it), the credits text (`include/credits_text.h`), the
installer's ids (`packaging/windows/swos.iss`: give a fork its own `AppId`), the release
scripts' archive names, `CONTRIBUTING.md` (where a fork's discussion happens), and the docs. Each of those is a file OpenSWOS rarely touches; a
fork's copy can still conflict when it does, and is resolved by keeping the fork's.

## Keeping the merge quiet

- **Docs.** Leave `.claude/CLAUDE.md` as upstream's; put the fork's own notes in a file of its
  own (e.g. `.claude/FORK.md`) that CLAUDE.md does not need to mention -- a fork that
  edits CLAUDE.md conflicts on every upstream change to it.
- **Generated files** -- `src/world_data.c`, `src/menu_data.c`, `src/menu_symbols.c`,
  `include/swos2020_menus.h`, `third_party/matchmaker/Server/include/TeamRegistry.inc`,
  `tests/career_golden.txt`, `tests/netplay_compat.txt`: never merge them by hand. Take either
  side, rerun the script that writes them (world_import.py, emit_menus.py +
  gen_menu_symbols.py, import_swos2020_menus.py, assign_team_uuids.py --registry --worlds, the
  golden `--update`, check_netplay_compat.sh `--update`) and commit what it writes.
- **Submodules.** The fork uses OpenSWOS's (swosgfx, GGPO-X's `openswos` branch, AmigaScope).
  A fork that needs its own GGPO-X changes gives it a branch of its own, synced from
  `openswos` the same merge-only way. Private submodules of the fork's own (an account API, say)
  are added in the fork only.
