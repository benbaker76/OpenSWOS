# Online play on the 68k Amiga

Status (2026-12-28, on main; released as `SWOS-Amiga-Multiplayer.zip`): **a PC and an emulated Amiga meet by address, share a lobby
and play match after match, all through their own menus**, and both games' states are the same at the end
of each. Only in a `NETPLAY=1` build; the ordinary Amiga build has none of it. Aim: a 68060 minimum.
**Played on a real Amiga** (2026-12-28): an A1200 with a Vampire V2 (a 68080) and Roadshow against a PC, by
Playaveli. It found the two faults under "The crowd" and "Leaving a match". A real 68060 and a PiStorm are
still unproven.

## What is proved in FS-UAE
| question | result |
|---|---|
| the PC's simulation? | one CPU-v-CPU friendly, 3,000 frames, every SIM hash equal (68020 build on a 68040; a `-m68020-60` build on a 68060, 1,300) |
| with the OS running? | `SWOS_OS_ALIVE`: 600 frames equal, 600 datagrams sent, 599 answered before it ended, none wrong; `timer.device` and task switches go on |
| two players? | `PROBE_HUMANS`: a script for both sticks, fire and bench through `match_step.c`, OS alive: 3,000 frames equal (57 bench calls). Another script on the PC alone: all 3,000 differ |
| the keyboard? | a key typed through `input.device`: 300 of 300 reads right |
| the rollback? | PC against Amiga through GGPO-X, 60 ms + 20 jitter + 5% loss, the PC slowed by 45 ms a frame: 600 of 600 frames equal to a plain run's on BOTH. The Amiga loaded a state 56 times (up to 7 frames back) and played 155 frames again |
| the picture after one? | the shown screen every 50 frames against a plain Amiga run's: 10 of 11 pixel for pixel; the other was a guessed frame, its camera 10 lines off |
| the real stick? | `PROBE_STICK`: FS-UAE's port 1 stick, all four directions and fire, pressed from its keyboard during the match: the PC applied the same input on every frame, 600 of 600 frames equal |
| the sounds? | a plain Amiga run's 6 effects; with 196 frames played again the same 6, none twice, one late. In the speed test, 10 repeats kept silent of 16 |
| the link and lobby? | `scripts/amiga/net_test.sh`: the Amiga as joiner and as host, two matches in a row each way, also over an emulated wifi line: every checksum equal |
| fast enough? | not known: see "Cost" |

Not shown there: a second button in a hand, bookings, penalties, other teams, a real network driver
(the socket library was FS-UAE's own, `--bsdsocket_library=1`; not Roadshow or AmiTCP_NG).

## The two rules that had to be alike
- `_cameraCoordinatesValid`: the Amiga clears it while the camera moves, so a break waits for the
  camera. SDL has no scroll that could, and an online Amiga's draws only the shown frames: both take
  it from the frame, whether the camera stands where it stood two frames ago, the frame its buffer
  was last drawn on (`CAMERA_VALID_BY_RULE`, `game_loop.c`).
  In the AMIGA style only; in the others it is always 1 (DOS never waits).
- `contest_own_ratings`: on offline on SDL, off online and on the Amiga.

- The kick gate: `GateKickSampleAndCrowd` asks the audio interrupt whether the last sound has ended,
  and what it decides (`_lastKickSampleTick`) is match state. An online Amiga gates what is heard
  instead (`audio.c`), as SDL does. Probably the 34 frames (1253-1286) one 68060 run differed for and
  healed; not proved, it happened once.
- What the sticks did before the kick-off: `MatchStep_ResetControls`, on both. A stick held through
  the start made frame 0 differ.

Left out of the checksum, the display's alone: `display_only` in `src/sim_state.c`.

## The sync check
`SimState_Checksum`: the hash's values, a longword at a time, animation pointers remembered; 3.2 ms
against 14.5 (FS-UAE 68040), taken on one frame in 8 (`SIM_CHECKSUM_EVERY`; the others send 0): 0.4 ms
a frame. A desync shows up to 8 frames later than before. Both peers send it (`peerChecksum` in
`src/netplay_match.c`, `NETPLAY_COMPAT` 27), folded to the 16 bits GGPO-X carries, and both take it at the
same moment: after `GameLoop_Frame`, before the clock moves.

## A match with AmigaDOS running (`src/amiga_os_alive.c`)
The game normally takes the vectors and turns every other interrupt off. `OsAlive_Enter` gives
exec back its vectors and interrupts, and puts the VBlank's work under it as a VERTB server and the
sprite queue as the BLIT vector; the blitter is owned, the CIA masks are put back.
**Clear INTENA first**: the game has RBF on, exec has no handler for it, and it jumps to 0.
Under WHDLoad there is no OS, so no online play there.
`g_stepInput` makes `Player1StatusProc`/`Player2StatusProc` read the frame's input as `match_step.c`
sets it, not the ports. `OsAlive_ReadInput` packs this player's own: the stick of port 1 whichever side
he plays, both buttons, and the key, from an `input.device` handler ahead of Intuition's, which keeps
keys and the mouse from the Workbench behind.

## The link, the lobby and the match (`NETPLAY=1`)
MULTIPLAYER on the main menu runs `AmigaNet_Multiplayer` (`src/amiga_net_lobby.c`): it opens the network
(or says what is missing: WHDLoad, no FPU, no TCP/IP), gives the machine back to AmigaDOS for good
(`OsAlive_Enter`; only quitting the game takes it back) and opens the PC's own direct-IP menu
(`p2p/p2pMenu`), then `amiga/amigaLobby` in place of SWOS 2020's lobby. The menus are JSON baked into the
binary (`NETPLAY_MENUS` in `Makefile.amiga`). The link, the lobby's rules and the kick-off state are the
PC's source, shared: `p2p_link.c`, `netplay_lobby.c`, `netplay_setup.c`, `state_wire.c`.
`src/amiga_net_match.c` is the Amiga's `netplay_match.c`.

- **The Amiga plays AMIGA gameplay, 96/97 and 336 wide, nothing else.** A PC playing another style is
  refused as it joins, with the reason; as host the Amiga's style is what the PC borrows.
- **Pointers cross as numbers** (`src/sim_state.c`), so the numbers must be the PC's. The PC's sprite
  table has four more in the middle: the Amiga leaves their numbers out (`sprite_identity`). Its pitch
  tiles are 128 or 256 bytes and lie after the map in `_pitchDatBuffer` (`TILE_BASE`, `TILE_BITS`).
  `[state]` in the log names a pointer that did not resolve.
- **Never `WaitForVSync` in the driver**: it hung the match. The pacing waits with `SDL_Delay` (the
  Amiga's own, `include/net_clock.h`).
- **The menus answer the link while they wait** (`g_vsyncPoll`, every 2 ms by the beam): once a frame
  made the ping 75 ms on loopback, and the ping sets the input delay. Now 1-25. Every turn of the wait
  loop was too much: the emulator fell behind.
- **A `dos_redraw` menu draws only what changed** (`draw_by_need`, `src/menu_system.c`): the whole menu
  is 160 ms of blits, which made these two run at 6 frames a second.

Walked through by hand in FS-UAE, keys and stick typed into the emulator: MULTIPLAYER, JOIN, the address,
a team, its line-up, CONFIRM, the match, ESC, the lobby again.

Missing next to the PC: chat from the Amiga's side, kits (UNIFORM), custom teams of
its own, worlds, replays, match reports.

## The server

MULTIPLAYER opens `amiga/amigaOnline.json` (`src/amiga_net_online.c`): the player's name (kept in
`save/ONLINE.NAM`), CONNECT, the open games to join, HOST A GAME, and a player who asks in let in or not.
BY IP ADDRESS is the older screen. The client is the PC's `src/mm_client.c` on the PC's ENet;
`src/enet_amiga.c` stands for ENet's `unix.c`. The server is `online.openswos.net`, looked up by the
TCP/IP stack (`gethostbyname`: the picture stands still for as long as that takes).

- Paired by the server, both sides punch from the port it saw, or play through it (`--relay`), as on the PC.
- Each side asks the server about both teams: the Amiga's claim (`CustomTeam_Claim`, amiga_net_lobby.c) is
  the 96/97 id and the checksum of the players as they came, in the database's order.
- **What the list says of a game** (`P2PLink_GameTag`): the host's machine, style, world and mods go with
  CREATE and come back to a client that asked at LOGIN (`LIST2`, third_party/matchmaker/OPENSWOS.md); older
  clients get the list they always got. The PC shows AMIGA in the MODE column; the Amiga leaves out a
  game whose host its link would refuse (another style, world or mods). A host or a server from before
  this says nothing, and its game is shown.
- **The speed check** (`speed_check`): a state's save and sum timed as MULTIPLAYER opens, the worst rollback
  worked out from them (12 saves and a sum). Longer than a frame, the first CONNECT or BY IP ADDRESS is
  answered THIS AMIGA IS TOO SLOW ONLINE; the second goes. FS-UAE's fast 68040 10 ms, a 68020 123 ms.
- Proved in FS-UAE against a local server only (2026-12-28): hosting and joining a PC, direct and through
  the relay, each match's final state equal on both; no server, a name in use, a player turned away.
- To test: `EXTRA_CFLAGS="-DAMIGA_NET_TEST='\"mm-host\"'"` (or `mm-join`; `mm-hand` leaves the pressing to
  you) with `AMIGA_NET_TEST_SERVER` (default 127.0.0.1:19655), a local `swos-matchmaker 19655`, and the PC
  with `SWOS_MM_HOST/PORT`, `SWOS_MM_AUTO=join|host` and `SWOS_LOBBY_READY=keep`.

## The crowd
The host sends which cells of the stands hold a fan the animation flips (`include/pitch.h`): that decides the
frame's random numbers, so both games must play the host's. Pitch artwork differs in it: SWOS 2020's pitches
have 74 to 213 of the 252 cells unlike the Amiga's, the PC game's own none -- which is why the tests, on the
PC game's artwork, never saw what follows.
**The Amiga draws its own artwork whatever the host sent** (`Pitch_ApplyCrowdLayout`): a fan in both games is
ours, seated or waving as the host's; where only one has a fan, `g_crowdCell` (`animated_patterns.h`) keeps
what the match plays beside the slot that is drawn. Until 2026-12-28 the host's cell went into the drawn slot,
and a cell the host had no fan in became the nearest tile that is not a fan, in a row of nothing but fans the
centre circle's grass: 36 to 96 squares of the top stand on pitches 1-5.
Those bytes are match state, saved with every rollback state (`amiga_net_match.c`) but NOT in the registry: the
handshake compares the registry's layout, and a PC has no such region.
Test a change here with the PC on SWOS 2020's artwork (`[graphics] style = 2020`), as host and as joiner.

## Chip RAM

AmigaDOS loads the game's chip RAM as ONE block, and online play cannot use WHDLoad (it would switch the
TCP/IP stack off). A real A1200 with Workbench and Roadshow running had 1,561,872 bytes free in one piece
(Playaveli, 2026-12-27); the build needed 1,585,680. Now (SWOS United's 2e4845b1, adapted):

| build | before | now |
|---|---|---|
| online (`NETPLAY=1`) | 1,585,680 | 1,139,216 |
| AGA | 1,585,680 | 1,548,816 |
| OCS/ECS | 866,024 | 829,160 |

- The online build's pitch buffer is 80 KB, the original pitches only (`AGA_PITCHES_2020` is not defined,
  include/display.h): no OPTIONS -> PITCHES there. The AGA build keeps SWOS 2020's pitches.
- The sound effects' bank is 156 KB in every build (it was 192; SFX.IN1 + SFX.IN2 are 152,568 bytes).

## Leaving a match
`live_end` clears `_playGame`, as ESC does offline. A match that ended before its final whistle left it set, and
while it is set everything is drawn a scroll margin (32 pixels) to the right: the lobby came back with its last
column outside the picture.

## The rollback
- **GGPO-X itself**, not a second peer in C: `make -f Makefile.amiga NETPLAY=1` (`bin/SWOS2_NET`) compiles the library the
  PC uses against small stand-ins for the C++ library (`include/amiga_cxx/README.md`, `include/amiga_posix/README.md`) and
  `bsdsocket.library` (`src/amiga_bsd.c`). The wire is the PC's byte order (`GGPO_PORTABLE_WIRE`).
- **A replayed frame is not drawn** (`include/sim_only.h`): every decision the drawing makes is still
  made (`onScreen`, the fans and their `Rand`), no blit runs, the buffers are not swapped, the VBlank
  is not waited for. Waiting there hung the match: after a load the game tick is behind the
  interrupt's last one, so it never swaps. The camera is match state and its place in the scrolling
  buffer is not, so a load moves the place with it.
- **It needs an FPU** (GGPO-X has floats): `Bsd_Open` says so (1). FS-UAE: `--uae_fpu_model=68040`.
- `OsAlive_Call` is naked and must stay `noipa`: GCC cloned it and the clone read the wrong stack.
- With the OS alive gdb cannot stop the match. `-DPROBE_TRAIL` sends a datagram at each step to
  127.0.0.1:19780: the last one says where it hung.

- **A sound is started once** (`src/sfx_again.c`, the PC's own filter, shared): a frame played again
  starts only what it did not start before.

FS-UAE 68040 "max" speed, a frame: shown 7 ms in play (blits included), **played again 0.2**, state save
0.6, load 0.6, network 1.0, sync check 0.4. The worst rollback (8 back) is 10 ms. The bench's menus are
30-80 ms a frame, with a rollback or without: the same drawing as offline.

## The speed test, for a real 68060 or a PiStorm
`PROBE_BENCH` (`src/probe_bench.inc`): no network, one Amiga. The scripted match for a minute, a state
saved every frame, an 8-frame rollback every tenth, and `SPEED.TXT` with the times. It needs an FPU and
the game's drawer.
```
make -f Makefile.amiga NETPLAY=1 AMIGA_CPU=-m68020-60 EXTRA_CFLAGS="-DSWOS_DET_PROBE -DPROBE_HUMANS -DPROBE_BENCH -DPROBE_LIGHT -DPROBE_DELAY=2 -DPROBE_FRAMES=3000"
```

## Cost (cycle-exact A1200, 68020, 8 MB fast; ms)
camera and timers 0.5, the match 2.2, scroll 1.1, sprites 8.1; saving the SIM state 8.6 (with long
copies; 16.4 with our `memcpy`), loading it 8.7, its hash 115. FS-UAE's 68060 has no 68060 timing:
a real one, or a PiStorm, must be measured. An 8-frame rollback is ~100 ms here before any drawing
that cannot be skipped.

## A 68060 build
The `-m68020` build has ~700 64-bit multiplies and divides, which a 68060 does not have (it traps, and
68060.library does them slowly). `make ... AMIGA_CPU=-m68020-60` avoids them; `src/amiga_int64.c` has the
routines GCC then calls. The match is the same (600 of 600). A 68060's FPU is off until 68060.library is
loaded: without it `Bsd_Open` answers 1.

## Next
1. Reports, or the speed test, from a real 68060 and a PiStorm: no emulator here can say whether they are
   fast enough. (A Vampire V2 plays.)
2. The highlights miss what a replayed frame corrected.
3. AmiTCP_NG (Roadshow works, on a real A1200).
4. The matchmaking server on a real Amiga over the internet, and its speed warning's limit set by the
   times real 68060s report (`[online] speed` in the log).

## Running it
`scripts/amiga/net_test.sh` plays the two through the menus (`AMIGA=host`, `FRAMES=`, `MATCHES=`,
`PC_ENV="SWOS_NETEM_PROFILE=wifi"`). By hand: a `NETPLAY=1` build, a TCP/IP stack running, MULTIPLAYER; on
the PC `SWOS --menu=p2p/p2pMenu`. What follows is the older rig, one part at a time.
```
make -f Makefile.amiga EXTRA_CFLAGS="-DSWOS_DET_PROBE -DSWOS_OS_ALIVE -DPROBE_FRAMES=600"
make X86_64=1 SWOS_DET_PROBE=1        # the PC's side: PROBE.BIN
```
`-DPROBE_HUMANS` on both (`CC="gcc -DPROBE_HUMANS"` on the PC) plays the two scripted players.

It plays the match, writes `PROBE.BIN` (a hash a frame) and `ALIVE.BIN` (the counters) and quits. The
datagrams go to 127.0.0.1:19777, answered by `scripts/amiga/alive_server.py <seconds> <the PC's PROBE.BIN>`.
Run FS-UAE with `SDL_VIDEODRIVER=dummy` for no window.

PC against Amiga (`src/probe_peer.inc`; player 1 the PC, player 2 the Amiga):
```
make X86_64=1 SWOS_DET_PROBE=1 CC="gcc -DPROBE_HUMANS -DPROBE_PEER=1 -DPROBE_DELAY=2 -DPROBE_FRAMES=600"
make -f Makefile.amiga NETPLAY=1 EXTRA_CFLAGS="-DSWOS_DET_PROBE -DPROBE_HUMANS -DPROBE_PEER=2 -DPROBE_DELAY=2 -DPROBE_FRAMES=600"
scripts/amiga/lag_proxy.py 75 60 20 5          # seconds, delay, jitter (ms), loss (%): between the two
```
`PROBE_SLOW=45` on the PC makes the Amiga the one that rolls back. Both write `PEER.BIN` (the counters of
`s_peer`) and `PROBE.BIN`, to compare with a run of the same without `PROBE_PEER`. `-DPROBE_PIC=50` on
the Amiga keeps the shown screen every 50 frames.
`-DPROBE_STICK` on the Amiga sends its real stick; compare the two machines' files then, not a plain
run's. `PROBE_SCRIPT=38` (a define on the Amiga, the environment on the PC) plays a match with more
sounds and the bench. `PROBE_LIGHT` leaves the full hash out. `SOUND.BIN`: every effect heard; `INPUT.BIN`:
every input applied.
