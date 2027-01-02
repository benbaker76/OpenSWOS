#!/usr/bin/env bash
# Native SDL build. Pass the same make options as for the game.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Run the WORLD handler without game data, settings writes or interactive input.
# Stand in for ChangeWorld with the actual return from ShowMenu, which unpacks
# the main menu again. Keep the normal game objects and executable untouched.
sed '/^void MainMenuWorld(void)$/,/^}/s/ChangeWorld(&_menuEntries\[17\]);/RestorePreviousMenu(\&_menuEntries[17], _swosMainMenu);/' \
    src/menus.c > "$tmp/menus.c"
grep -Fq 'RestorePreviousMenu(&_menuEntries[17], _swosMainMenu);' "$tmp/menus.c"
cat >> "$tmp/menus.c" <<'C'

int TestWorldReturn(void)
{
    extern uint8_t _currentMenu[];
    _gameType = 0;
    UnpackMenu(_swosMainMenu, _currentMenu);
    CommonMenuExit();
    int loadY = _menuEntries[13].y;
    MainMenuWorld();
    if (!_menuEntries[11].isInvisible || !_menuEntries[12].isInvisible || _menuEntries[13].y != loadY) {
        fprintf(stderr, "WORLD: continue hidden=%d, save hidden=%d, load y=%d (expected %d)\n",
                _menuEntries[11].isInvisible, _menuEntries[12].isInvisible, _menuEntries[13].y, loadY);
        return 1;
    }
    return 0;
}
C
sed 's/return OnlineMenus_SelfTest();/extern int TestWorldReturn(void); return TestWorldReturn();/' \
    src/main.c > "$tmp/main.c"
grep -Fq 'return TestWorldReturn();' "$tmp/main.c"
make "$@" -f Makefile -f - TEST_DIR="$tmp" world-return <<'MAKE'
other := $(filter-out $(OBJDIR)/main.o $(OBJDIR)/menus.o,$(OBJECTS))
world-return: $(other)
	$(CC) $(CFLAGS) -Isrc -c "$(TEST_DIR)/menus.c" -o "$(TEST_DIR)/menus.o"
	$(CC) $(CFLAGS) -Isrc -c "$(TEST_DIR)/main.c" -o "$(TEST_DIR)/main.o"
	$(LINK) $(other) "$(TEST_DIR)/main.o" "$(TEST_DIR)/menus.o" -o "$(TEST_DIR)/test" $(LDFLAGS) $(LDLIBS)
	HOME="$(TEST_DIR)" DYLD_FRAMEWORK_PATH="$(SDL2_MACOS_FW)" "$(TEST_DIR)/test" --menu-selftest
MAKE
