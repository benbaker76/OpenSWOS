#!/usr/bin/env bash
# build_os4.sh -- the AmigaOS 4 (PowerPC) release: dist/OpenSWOS_AmigaOS4.lha
#
#   scripts/build_os4.sh             tester build (SWOS_TEST_RULES)
#   scripts/build_os4.sh --release   public build
#
# Compiles the game, swosdata and the MUI setup with Makefile.ppc-amigaos in walkero's published
# compiler image (Docker Hub, walkero/amigagccondocker: GCC, the OS4 SDK, clib4, SDL2, AmiSSL,
# lha), so nothing is installed here. The first run downloads it (about 3 GB). The container has
# no network and runs as you. The programs go to bin/os4/: the makefile's own default, bin/SWOS,
# is the 32-bit Linux build's name.
#
# Exit 3 = Docker is not there (build_dist.sh: SKIP); 1 = a failure.
set -uo pipefail
cd "$(dirname "$0")/.." || exit 1
ROOT="$PWD"
IMAGE="${OS4_IMAGE:-walkero/amigagccondocker:os4-gcc11-3.7.0}"
OUT=dist/OpenSWOS_AmigaOS4.lha
JOBS="${JOBS:-$(nproc)}"
DEFS="-DSWOS_TEST_RULES=1"
case "${1:-}" in
    "") ;;
    --release) DEFS="" ;;
    *) echo "usage: $0 [--release]" >&2; exit 1 ;;
esac
fail() { echo "build_os4: $*" >&2; exit 1; }

docker info >/dev/null 2>&1 || { echo "build_os4: Docker is not running here" >&2; exit 3; }
docker image inspect "$IMAGE" >/dev/null 2>&1 || docker pull "$IMAGE" || fail "could not download $IMAGE"
for m in third_party/ggpo-x/src third_party/swosgfx/lib; do
    [ -d "$m" ] || fail "$m is missing: git submodule update --init"
done

# Same path inside as outside, and the git folder with it (elsewhere, for a worktree): the build
# stamp and stage_runtime.sh both ask git.
GITDIR="$(cd "$(git rev-parse --git-common-dir)" && pwd)"
PROGS="OUT=bin/os4/SWOS SD_OUT=bin/os4/swosdata GUI_OUT=bin/os4/SWOS_Setup"
rm -rf bin/os4 obj/ppc-amigaos OpenSWOS_AmigaOS4.lha "$OUT"     # (the makefile has no flags stamp)
docker run --rm --network none -u "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$ROOT:$ROOT" -v "$GITDIR:$GITDIR" -w "$ROOT" "$IMAGE" bash -lc "
        make -f Makefile.ppc-amigaos -j$JOBS $PROGS EXTRA_CFLAGS='$DEFS' all setup setup-gui &&
        make -f Makefile.ppc-amigaos $PROGS release && lha l OpenSWOS_AmigaOS4.lha > bin/os4/contents.txt" ||
    fail "the build failed"

# What a player cannot do without.
for f in SWOS swosdata SWOS_Setup data/credits_icons.bmp data_json/ setup/ mods/ grafs_arcade/; do
    grep -q " OpenSWOS/$f" bin/os4/contents.txt || fail "the archive has no $f"
done
mkdir -p dist && mv OpenSWOS_AmigaOS4.lha "$OUT" || fail "could not move the archive to $OUT"
echo "-- OK: $OUT ($(stat -c %s "$OUT") bytes, $(tail -1 bin/os4/contents.txt | awk '{print $2}') files)"
