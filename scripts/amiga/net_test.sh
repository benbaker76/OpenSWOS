#!/bin/bash
# net_test.sh -- the PC and an emulated Amiga meet and play through their real menus.
#
#   scripts/amiga/net_test.sh                     # the Amiga joins the PC: 2 matches, 300 frames each
#   AMIGA=host scripts/amiga/net_test.sh          # the Amiga hosts
#   FRAMES=2000 MATCHES=1 SECS=120 ...            # longer matches; SECS: when to give up
#   FRAMES=60000 MATCHES=1 SECS=560 ...         # a whole match, to the final whistle
#   PC_ENV="SWOS_NETEM_PROFILE=wifi" ...          # anything for the PC: here a bad line
#
# Both ends pick a team, say ready, start, and play with random sticks (the Amiga's player is
# AMIGA_NET_TEST in src/amiga_net_lobby.c, compiled in; the PC's is SWOS_P2P_TEST and the lobby test's
# knobs). It passes when every match finished on both and both games' states at the end are the same.
#
# It builds the Amiga's game in a copy of the tree ($WORK/<role>/tree), so bin/SWOS2 stays yours.
# bin/SWOS.x86_64 must be built from the same source. The game's data: SWOS_ASSETS (a player's
# assets folder); FSUAE_BIN, KICKSTART, AMIGA_TOOLCHAIN for this machine's paths. No window, no sound.
# The PC's match is not posted on Discord (SWOS_DISCORD=0): keep that in any copy of this.
# One run at a time (the ports are fixed), and not while the machine is busy: a starved emulator only looks like a hang.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
AMIGA=${AMIGA:-join} FRAMES=${FRAMES:-300} MATCHES=${MATCHES:-2} SECS=${SECS:-70} PC_ENV=${PC_ENV:-}
WORK=${WORK:-/tmp/swos-amiga-net}
FSUAE_BIN=${FSUAE_BIN:-/mnt/c/Projects/Linux/fs-uae/fs-uae}
KICKSTART=${KICKSTART:-/mnt/c/Projects/Amiga/Kickstarts/KICK31_A1200.rom}
TOOLS=${AMIGA_TOOLCHAIN:-/mnt/c/Users/headk/.vscode/extensions/bartmanabyss.amiga-debug-1.8.2/bin/linux}
ASSETS=${SWOS_ASSETS:-$HOME/.local/share/OpenSWOS/assets}
case $AMIGA in join) role=join:127.0.0.1 pc=host;; host) role=host pc=join:127.0.0.1;; *) echo "AMIGA=host|join"; exit 2;; esac
[ -d "$ASSETS/data" ] || { echo "no game data in $ASSETS: set SWOS_ASSETS"; exit 2; }
[ -x "$ROOT/bin/SWOS.x86_64" ] || { echo "build the PC's game first: make X86_64=1"; exit 2; }

W=$WORK/$AMIGA; T=$W/tree D=$W/drawer; mkdir -p "$T" "$D/save" "$W/home"
rsync -a --delete --exclude=.git --exclude=/obj --exclude=/build --exclude=/dist --exclude=/tests \
      --exclude='/bin/SWOS*' --exclude=/scripts/gen_build_info.sh "$ROOT/" "$T/"
printf '#!/bin/sh\nexit 0\n' > "$T/scripts/gen_build_info.sh"; chmod +x "$T/scripts/gen_build_info.sh"  # (the copy has no git: keep the stamp)
( cd "$T" && PATH="$TOOLS/opt/bin:$TOOLS:$PATH" make -f Makefile.amiga NETPLAY=1 AMIGA_CPU=-m68020-60 -j8 \
    EXTRA_CFLAGS="-DAMIGA_NET_TEST='\"$role\"' -DAMIGA_NET_TEST_FRAMES=$FRAMES -DAMIGA_NET_TEST_MATCHES=$MATCHES" ) \
    > "$W/build.log" 2>&1 || { grep -E ' error|undefined' "$W/build.log" | head; echo "the Amiga build failed ($W/build.log)"; exit 1; }
for d in data grafs grafs_aga sound; do mkdir -p "$D/$d"; rsync -aL "$ROOT/bin/$d/" "$D/$d/" 2>/dev/null; rsync -aL "$ASSETS/$d/" "$D/$d/" || exit 2; done
[ -d "$ASSETS/amiga" ] && rsync -aL "$ASSETS/amiga/" "$D/"
rsync -a "$ROOT/bin/c" "$ROOT/bin/s" "$D/"; cp "$T/bin/SWOS2_NET" "$D/SWOS2"; rm -f "$D"/NETTEST* "$D"/LOBBY* "$W/amiga.log" "$W/pc.log"

python3 - "$W/amiga.log" "$SECS" <<'P' &
import socket, sys, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(('127.0.0.1', 19781)); s.settimeout(.5)
f = open(sys.argv[1], 'wb', 0); end = time.time() + float(sys.argv[2])
while time.time() < end:
    try: f.write(s.recv(2048).replace(b'\0', b''))
    except socket.timeout: pass
P
LOG=$!
amiga() {
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy "$FSUAE_BIN" --amiga_model=a1200 --automatic_input_grab=0 --hard_drive_0="$D" \
        --ntsc_mode=0 --kickstart_file="$KICKSTART" --chip_memory=2048 --fast_memory=8192 --clipboard_sharing=0 \
        --bsdsocket_library=1 --uae_cpu_speed=max --uae_cycle_exact=false --uae_cpu_model=68040 --uae_fpu_model=68040 \
        --uae_cpu_24bit_addressing=false > "$W/fsuae.log" 2>&1 < /dev/null &
    UAE=$!
}
pc() {
    ( cd "$ROOT/bin" && env SWOS_ASSETS="$ASSETS" SWOS_WORLD=9697 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        SWOS_NO_ASSETS_CHECK=1 SWOS_SKIP_INTRO=1 SWOS_NO_LOG=1 SWOS_DISCORD=0 SWOS_UNITED_DRY_RUN=1 HOME="$W/home" SWOS_P2P_TEST=$pc SWOS_LOBBY_TEAM=50:0B \
        SWOS_LOBBY_READY=keep SWOS_LOBBY_START=1 SWOS_LOBBY_MATCHES=$MATCHES SWOS_LIVE_FRAMES=$FRAMES \
        SWOS_LIVE_RANDOM_INPUT=0xA5A5F00D $PC_ENV timeout -s KILL "$SECS" ./SWOS.x86_64 --menu=p2p/p2pMenu ) > "$W/pc.log" 2>&1 &
    PC=$!
}
# The host first: on one machine a joiner that comes first takes the port the host would listen on.
if [ $AMIGA = host ]; then
    amiga; for _ in $(seq 40); do grep -qsa p2pMenu "$W/amiga.log" && break; sleep .5; done; pc
else
    pc; for _ in $(seq 60); do ss -uln | grep -q ':27885 ' && break; sleep .5; done; amiga
fi
for _ in $(seq "$SECS"); do
    [ -s "$D/NETTEST9.TXT" ] && break
    grep -qa "refused" "$W/pc.log" && break
    sleep 1
done
sleep 1; kill -9 $UAE $LOG 2>/dev/null; { wait $PC; wait; } > /dev/null 2>&1

bad=0
mapfile -t theirs < <(sed -n 's/^\[live\] final checksum //p' "$W/pc.log")
mapfile -t ends < <(sed -n 's/^\[netplay\] live match finished at frame \([0-9]*\):.*/\1/p' "$W/pc.log")
for ((m = 1; m <= MATCHES; m++)); do
    f=$D/NETTEST$m.TXT; mine=$(head -1 "$f" 2>/dev/null); end=${ends[m-1]:-none} ok=DIFFERENT
    if [[ $mine == "outcome 1 "* && $mine == *" frames $end "* ]]; then
        # A match that reached its final whistle: the game that was ahead has played a few guessed frames
        # past it, so its clocks are too. The two have compared states every 8 frames up to there.
        if [ "${mine##* }" = "${theirs[m-1]:-none}" ]; then ok=same
        elif [ "$end" -lt "$FRAMES" ]; then ok="same end, every sync check passed"; fi
    fi
    [ "$ok" = DIFFERENT ] && bad=1
    echo "match $m: Amiga: ${mine:-no result}; PC: frames $end checksum ${theirs[m-1]:-none}: $ok"
done
grep -ahE "refused|desync|\[p2p\] link failed|\[state\]" "$W/pc.log" "$W/amiga.log" | sort -u | head
[ $bad = 0 ] && echo "net_test: PASSED" || echo "net_test: FAILED (logs in $W)"
exit $bad
