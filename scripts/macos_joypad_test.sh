#!/usr/bin/env bash
# Exercise SDL's macOS duplicate-device check without physical controllers.
# scripts/macos_joypad_test.sh /path/to/SDL2-source   (stock or patched)
# Exit 0 on success, 2 for a routing mismatch, 1 for a setup failure.
set -euo pipefail
src="${1:?pass an SDL2 source directory}/src/joystick"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Compile the actual decision function with simulated GameController and HID
# responses. SDL hides this symbol inside the framework. Virtual pads bypass it.
sed -n '/^SDL_bool IOS_SupportedHIDDevice(/,/^}/p' "$src/iphoneos/SDL_mfijoystick.m" > "$tmp/route.inc"
clang -fobjc-arc -framework Foundation -I"$src" -I"$tmp" \
    "$(dirname "$0")/../tests/macos_joypad.m" -o "$tmp/test"
"$tmp/test"
