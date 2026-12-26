# Online play on the 68k Amiga

Status (2026-12-26, branch `amiga-netplay`): the ground is proved, there is no online play yet.
A match runs with AmigaDOS alive under it, exchanges a UDP datagram with a PC every frame, and is
the PC's match bit for bit. Nothing here is in a normal build. Aim: a 68060 minimum.

## What is proved, all in FS-UAE
| question | result |
|---|---|
| the PC's simulation? | one CPU-v-CPU friendly, 3,000 frames, every SIM hash equal (68020 build on a 68040; a `-m68020-60` build on a 68060, 1,300) |
| with the OS running? | `SWOS_OS_ALIVE`: 600 frames equal, 600 datagrams sent, 599 answered before it ended, none wrong; `timer.device` and task switches go on |
| fast enough? | not known: see "Cost" |

Not shown: human input, bookings, penalties, other teams, real hardware, a real network driver
(the socket library was FS-UAE's own, `--bsdsocket_library=1`; not Roadshow or AmiTCP_NG).

## The two rules that had to be alike
- `_cameraCoordinatesValid`: the Amiga clears it while the camera moves, so a break waits for the
  camera; on SDL it is always 1 (DOS's code sets and clears it as SDL's does). An online Amiga must
  play SDL's rule (`camera.c`, `game_loop.c` under `SWOS_DET_PROBE`).
- `contest_own_ratings`: on offline on SDL, off online and on the Amiga.

Left out of the probe's hash, the display's alone: `probe_skips` in `src/sim_state.c`. They must
leave the real checksum too, or be made alike. One 68060 run also differed for 34 frames
(1253-1286) and healed; a second did not. Not identified.

## A match with AmigaDOS running (`src/amiga_os_alive.c`)
The game normally takes the vectors and turns every other interrupt off. `OsAlive_Enter` gives
exec back its vectors and interrupts, and puts the VBlank's work under it as a VERTB server and the
sprite queue as the BLIT vector; the blitter is owned, the CIA masks are put back.
**Clear INTENA first**: the game has RBF on, exec has no handler for it, and it jumps to 0.
Under WHDLoad there is no OS, so no online play there. The keyboard is not read yet in this mode.

## Cost (cycle-exact A1200, 68020, 8 MB fast; ms)
camera and timers 0.5, the match 2.2, scroll 1.1, sprites 8.1; saving the SIM state 8.6 (with long
copies; 16.4 with our `memcpy`), loading it 8.7, its hash 115. FS-UAE's 68060 has no 68060 timing:
a real one, or a PiStorm, must be measured. An 8-frame rollback is ~100 ms here before any drawing
that cannot be skipped.

## A 68060 build
The `-m68020` build has ~700 64-bit multiplies and divides, which a 68060 does not have (it traps).
`-m68020-60` avoids them, and needs `__muldi3` and `__divdi3`, which `-nostdlib` leaves out.

## Next
1. Two human inputs a frame through `match_step.c`, and the keyboard in this mode.
2. The rollback: GGPO-X is C++ with the standard library, which this toolchain build does not link.
   Either link it or write a small C peer of the same protocol.
3. A faster state copy and hash.
4. The link and lobby, then Roadshow and AmiTCP_NG over a real driver (A2065).

## Running it
```
make -f Makefile.amiga EXTRA_CFLAGS="-DSWOS_DET_PROBE -DSWOS_OS_ALIVE -DPROBE_FRAMES=600"
make X86_64=1 SWOS_DET_PROBE=1        # the PC's side: PROBE.BIN
```
It plays the match, writes `PROBE.BIN` (a hash a frame) and `ALIVE.BIN` (the counters) and quits. The
datagrams go to 127.0.0.1:19777, answered by `scripts/amiga/alive_server.py <seconds> <the PC's PROBE.BIN>`.
Run FS-UAE with `SDL_VIDEODRIVER=dummy` for no window.
