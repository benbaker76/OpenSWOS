#!/bin/bash
# Build the universal SDL2.framework bundled by make macos-app.
set -euo pipefail
cd "$(dirname "$0")/.."
rev=5d249570393f7a37e037abf22cd6012a4cc56a71 # release-2.32.10
root="$PWD/build/sdl2-macos/${MACOS_MIN:-11.0}"
patch="$PWD/packaging/macos/SDL2-ultimate-2c.patch"
repo="$PWD/build/sdl2-macos/upstream.git"
mkdir -p "$root"
if [ ! -d "$repo" ]; then git init --bare -q "$repo"; fi
if ! git -C "$repo" cat-file -e "$rev^{commit}" 2>/dev/null; then
    git -C "$repo" fetch --depth=1 https://github.com/libsdl-org/SDL.git "$rev"
fi
src=$(mktemp -d "$root/src.XXXXXXXX")
trap 'rm -rf "$src"' EXIT
git -C "$repo" archive "$rev" | tar -x -C "$src"
if [ "${1:-}" = --test-stock ]; then
    scripts/macos_joypad_test.sh "$src"
    exit 0
fi
patch -d "$src" -p1 -F 0 < "$patch"
scripts/macos_joypad_test.sh "$src"
if [ "${1:-}" = --test ]; then exit 0; fi
cd "$src"
cmake -S . -B out -DCMAKE_BUILD_TYPE=Release -DSDL_STATIC=OFF -DSDL_TEST=OFF \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOS_MIN:-11.0}"
cmake --build out --target SDL2 --parallel "${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

# Keep the same framework layout and install name as the official SDL2 DMG.
fw="$src/SDL2.framework"
version="$fw/Versions/A"
mkdir -p "$version/Resources" "$version/Headers"
ln -s A "$fw/Versions/Current"
for item in SDL2 Headers Resources; do ln -s "Versions/Current/$item" "$fw/$item"; done
cp out/libSDL2-2.0.0.dylib "$version/SDL2"
install_name_tool -id @rpath/SDL2.framework/Versions/A/SDL2 "$fw/SDL2"
for arch in arm64 x86_64; do lipo "$fw/SDL2" -verify_arch "$arch"; done
cp include/*.h "$fw/Headers/"
sed -e 's/${EXECUTABLE_NAME}/SDL2/g' -e 's/$(PRODUCT_BUNDLE_IDENTIFIER)/org.libsdl.SDL2/g' \
    Xcode/SDL/Info-Framework.plist > "$fw/Resources/Info.plist"
cp LICENSE.txt "$fw/Resources/SDL2-LICENSE.txt"
echo "SDL2 $rev with packaging/macos/SDL2-ultimate-2c.patch" > "$fw/Resources/PATCHED.txt"
codesign --force --sign - "$fw"
rm -rf "$root/SDL2.framework"
mv "$fw" "$root/"
