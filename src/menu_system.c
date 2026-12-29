/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifdef SWOS_SDL_BUILD
#include <stdio.h>   /* SWOS_MENU_NAV_LOG */
#include <stdlib.h>
#endif
#include "menu_system.h"
#include "display.h"
#include "game_utils.h"
#include "fade.h"
#include "text_render.h"
#include "build_info.h"  /* the build stamp drawn on the main menu */
#include "menus.h"       /* SWOSMainMenuInit -- identifies the main menu, see below */
#include "sprites.h"
#include "blitter.h"

/* ---- Callback function pointer type ---- */
typedef void (*VoidFunc)(void);
/* VoidFuncD1D2 removed: FUNC1/FUNC2 callbacks now use CallMenuFuncWithXY */


/* ---- External globals (all live in SWOS2.s) ---- */
extern uint8_t _currentMenu[];
extern MenuEntry _menuEntries[];
extern uintptr_t _currentMenuPtr;
extern volatile uint16_t _menuStatus;
extern uint16_t _menuFade;
extern volatile uint16_t _exitMenu;
extern volatile uint16_t _seasonUpdateInProgress;

#include "swos_types.h"
#include "swos_platform.h"   /* HLOG (real on SDL, no-op on Amiga) — don't rely on
                               the transitive display.h chain, which is stale on the
                               Amiga side and breaks the HLOG calls below */
#include "auto_skip_debug.h"
#include "input.h"  /* pauseSkipRequested -- SPACE / second controller button */
#include <string.h>  /* memcpy in UnpackMenu — Amiga string.h is partial,
                      * include early so the prototype is in scope before
                      * the first call site. */

/* ---- Blitter register write macros ----
 * GCC m68k 15.1.0 decomposes `volatile uint16_t = N` struct-member
 * stores into byte-pair `move.b` instructions in some contexts. For
 * hardware-trigger registers (writing `bltsize` starts the blitter),
 * the decomposed write triggers the blit mid-update with a half-formed
 * size — fill/copy operations either do nothing or write garbage.
 * Same macros as in blitter.c / sprites.c / scroll_blit.c.  */
#if (defined(__m68k__) || defined(__amigaos__)) && !defined(__amigaos4__)
#define BLT_W(reg, val)                                                     \
    do {                                                                    \
        uint16_t _v = (uint16_t)(val);                                      \
        volatile uint16_t *_p = &(reg);                                     \
        __asm__ volatile ("move.w %0,(%1)" : : "d"(_v), "a"(_p) : "memory");\
    } while (0)
#define BLT_L(reg, val)                                                     \
    do {                                                                    \
        uint32_t _v = (uint32_t)(val);                                      \
        volatile uint32_t *_p = &(reg);                                     \
        __asm__ volatile ("move.l %0,(%1)" : : "d"(_v), "a"(_p) : "memory");\
    } while (0)
#else
#define BLT_W(reg, val) ((void)((reg) = (uint16_t)(val)))
#define BLT_L(reg, val) ((void)((reg) = (uint32_t)(val)))
#endif

/* Season-update menu hold: on Amiga, the slow CPU + blitter naturally
 * stretched each cup/league result menu render to ~0.5-1 s. On x86 the
 * controlMask=0xFFFF auto-fire dispatches in the first MenuProc iteration,
 * so the season-transition chain visually skips in milliseconds. Hold each
 * menu for SEASON_UPDATE_MENU_HOLD_FRAMES iterations (50 Hz pacing) so the
 * user can read each result like on the original.
 *
 * Counter resets in ActivateMenu (per-menu boundary); MenuProc gates the
 * auto-fire dispatch behind it when seasonUpdateInProgress is set. Only
 * applies to controlMask==0xFFFF entries — every other dispatch path
 * (normal fire-only, navigation, etc.) is unaffected. */
#define SEASON_UPDATE_MENU_HOLD_FRAMES 50
static uint16_t s_seasonUpdateHoldCounter;

/* SDL-only: latched once SPACE / second controller button is pressed
 * during a season update, so the user can press once and let go — the
 * skip persists across every remaining menu in the chain. Auto-clears
 * when seasonUpdateInProgress drops back to 0. */
static uint16_t s_seasonSkipLatched;
extern uint16_t _menuCursorFrame;
extern uint16_t _menuTextBlinkCounter;
extern uint16_t _controlMask;
extern volatile uint16_t _fire;
extern volatile uint16_t _shortFire;
extern uint8_t _left;
extern uint8_t _right;
extern uint8_t _up;
extern uint8_t _down;
extern int16_t _menuControlsDirection;
extern int16_t _menuControlsDirection2;
extern uint16_t _kColorTableShine[];
extern uint16_t _nextEntryDirectionOffsets[];
extern uint32_t _magicValue;
extern uint16_t _panicReasonCode;
extern uint32_t _irqCookieObfuscated;
extern char *_errorMessagePtr;
extern uint16_t _forceDrawTransparentMenuItems;

/* MenuCheckControls globals */
extern volatile uint16_t _currentKey;
extern uint16_t _lastFrameTicks;
extern int16_t _fireCounter;
extern uint16_t _player1ClearFlag;
extern uint16_t _player2ClearFlag;
extern uint16_t _twoPlayers;
extern uint16_t _fireResetFlag;
extern uint8_t _pl1Fire;
extern uint8_t _pl1ShortFire;
extern int16_t _pl1FireCounter;
extern uint16_t _pl1SkipFireCounter;
extern int16_t _pl1Direction;
extern uint8_t _pl1Left;
extern uint8_t _pl1Right;
extern uint8_t _pl1Up;
extern uint8_t _pl1Down;
extern uint8_t _pl2Fire;
extern uint8_t _pl2ShortFire;
extern int16_t _pl2FireCounter;
extern uint16_t _pl2SkipFireCounter;
extern int16_t _pl2Direction;
extern uint8_t _pl2Left;
extern uint8_t _pl2Right;
extern uint8_t _pl2Up;
extern uint8_t _pl2Down;
extern int16_t _lastControls;
extern uint16_t _controlsHeldTimer;
extern uint16_t _longFireTime;
extern uint16_t _longFireFlag;
extern uint32_t _allowShorterMenuItemsWithFrames;

/* Flags word (MENU_FLAGS_MARKER) of the menu UnpackMenu last unpacked. */
static uint16_t s_menuFlags;

/* UnpackMenu globals */
extern uint16_t _menuX;
extern uint16_t _menuY;
extern uint8_t _templateMenuEntry[];
extern uint32_t _menuFreeSpace;
extern uint32_t _menuDataOffset;
extern uint16_t _deadVar03;
extern uint8_t *_spriteGraphicsPtr;

/* Platform quit flag: set by Platform_RequestQuit on SDL_QUIT / ESC /
 * X button click. ShowMenu loops check it to break out of nested menus. */
extern uint16_t _quitToDos;

#ifdef SWOS_DEBUG_AUTOSKIP
/* Map a packed-menu pointer to a human name for the autoskip log. */
extern uint8_t _diyCupMenu[], _diyLeagueTournamentMenu[], _chairmanMemosMenu[];
extern uint8_t _careerMenu[], _contestMenu[], _careerOverMenu[], _continueMenu[];
extern uint8_t _continueAbortMenu[], _chooseTeamsMenu[], _selectFilesMenu[];
extern uint8_t _designDiyCupMenu[], _designDiyLeagueMenu[], _clubBusinessMenu[];
extern uint8_t _topGoalScorersMenu[], _competitionTopGoalScorersMenu[];
extern uint8_t _squadMenu[], _competitionStatsMenu[], _viewCompetitionsMenu[];
extern uint8_t _managementRecordMenu[];
extern uint8_t _offersMenu[];
extern uint8_t _swosMainMenu[];
extern uint8_t _gotJobOfferMenu[];
static const char *swos_autoskip_menu_name(const void *p)
{
    if (p == _diyCupMenu) return "diyCupMenu";
    if (p == _diyLeagueTournamentMenu) return "diyLeagueTournamentMenu";
    if (p == _chairmanMemosMenu) return "chairmanMemosMenu";
    if (p == _careerMenu) return "careerMenu";
    if (p == _contestMenu) return "contestMenu";
    if (p == _careerOverMenu) return "careerOverMenu";
    if (p == _continueMenu) return "continueMenu";
    if (p == _continueAbortMenu) return "continueAbortMenu";
    if (p == _chooseTeamsMenu) return "chooseTeamsMenu";
    if (p == _selectFilesMenu) return "selectFilesMenu";
    if (p == _designDiyCupMenu) return "designDiyCupMenu";
    if (p == _designDiyLeagueMenu) return "designDiyLeagueMenu";
    if (p == _clubBusinessMenu) return "clubBusinessMenu";
    if (p == _topGoalScorersMenu) return "topGoalScorersMenu";
    if (p == _competitionTopGoalScorersMenu) return "competitionTopGoalScorersMenu";
    if (p == _squadMenu) return "squadMenu";
    if (p == _competitionStatsMenu) return "competitionStatsMenu";
    if (p == _viewCompetitionsMenu) return "viewCompetitionsMenu";
    if (p == _managementRecordMenu) return "managementRecordMenu";
    if (p == _offersMenu) return "offersMenu";
    if (p == _swosMainMenu) return "swosMainMenu";
    if (p == _gotJobOfferMenu) return "gotJobOfferMenu";
    return "unknown";
}
#else
static inline const char *swos_autoskip_menu_name(const void *p) { (void)p; return ""; }
#endif

/* GetKey globals */
extern volatile uint16_t _keyCount;
extern volatile uint8_t _keyBuffer[];
extern uint8_t _keycodeLut[];

/* BlitterCopyOverlayToScreen globals */
extern volatile uintptr_t _frontbufferBasePtr;
extern uint8_t _frontbufferBase[];
extern uint8_t _frontbufferBaseAlt[];
extern uint8_t _frontbufferMaskBuffer[];

/* DrawMenuItemOuterFrame data */
extern uint8_t _outerFrameColorsTable[];

/* DrawMenuItem data */
extern void *_charTables[];
extern uint8_t _numbersBuffer[];
extern uint32_t _smallCharsTable[];

/* diyLeagueScratchBuffer boundary marker */
extern volatile uint8_t _diyLeagueScratchBuffer[];

/* loc_1215BC label (anti-tamper jump target in RestorePreviousMenu stub) */
extern void loc_1215BC(void);

/* ---- External asm functions (C-to-asm bridges still needed) ---- */
/* DrawSprite16Pixels declared in sprites.h */

/* External C functions (already ported) */
extern void WaitForVSync(void);
extern void FadeIn(void);
extern void BlitterCopyPanelToScreen2(void);
extern void Player1StatusProc(void);
extern void Player2StatusProc(void);
extern void PanicHaltLoop(void);

/* ---- String constant for stack overflow ---- */
extern uint8_t _aStackOverflow[];


/* ================================================================
 * CalcMenuEntryAddress
 * ================================================================ */
__attribute__((used, externally_visible))
MenuEntry *CalcMenuEntryAddress(uint16_t ordinal)
{
    return (MenuEntry *)(_currentMenu + MENU_HEADER_SIZE + (uint32_t)ordinal * MENUENTRY_STRIDE);
}

/* ================================================================
 * SetExitMenuFlag
 * ================================================================ */
__attribute__((used, externally_visible))
void SetExitMenuFlag(void)
{
    SWOS_AUTOSKIP_LOG("SetExitMenuFlag: caller=%p exitMenu now 1",
                      __builtin_return_address(0));
    _exitMenu = 1;
}

/* ================================================================
 * SetCurrentEntry
 * ================================================================ */
__attribute__((used, externally_visible))
void SetCurrentEntry(uint16_t index)
{
    MenuEntry *entry = CalcMenuEntryAddress(index);
    Menu *menu = (Menu *)_currentMenu;
    menu->selectedEntry = entry;
    SWOS_AUTOSKIP_LOG("SetCurrentEntry(%u) caller=%p ctrlMask=0x%04x onSelect=%p",
                      (unsigned)index, __builtin_return_address(0),
                      (unsigned)entry->controlMask,
                      (void *)(uintptr_t)entry->onSelect);
}

/* ================================================================
 * Int2Ascii — convert uint16 to decimal ASCII string
 * ================================================================ */
__attribute__((used, externally_visible))
void Int2Ascii(uint16_t value, uint8_t *out)
{
    uint16_t d0 = value;
    uint16_t q;

    if (d0 >= 1000) {
        q = d0 / 1000;
        *out++ = (uint8_t)(q + '0');
        d0 = d0 % 1000;
    }
    if (value >= 100) {
        q = d0 / 100;
        *out++ = (uint8_t)(q + '0');
        d0 = d0 % 100;
    }
    if (value >= 10) {
        q = d0 / 10;
        *out++ = (uint8_t)(q + '0');
        d0 = d0 % 10;
    }
    *out++ = (uint8_t)(d0 + '0');
    *out = 0;
}

/* ================================================================
 * GetKey — read from keyboard buffer, lookup via keycodeLut
 *
 * PC-relative data (keyCount, keyBuffer, keycodeLut) accessed as
 * globals since they are now exported via xdef.
 * ================================================================ */
#ifdef SWOS_AMIGA_NETPLAY
void (*g_menuFrameHook)(void);      /* called on every read of the keyboard: online, the link's poll */
#endif

__attribute__((used, externally_visible))
uint16_t GetKey(void)
{
    uint16_t d0;

    d0 = 0;
#ifdef SWOS_AMIGA_NETPLAY
    {   /* AmigaDOS has the keyboard: the keys come from its handler (amiga_os_alive.c) */
        extern void OsAlive_FeedKeys(void);
        OsAlive_FeedKeys();
        if (g_menuFrameHook) g_menuFrameHook();
    }
#endif

    _currentKey = _keyCount;
    if (_keyCount == 0)
        return 0;

read_next_key:
    /* Disable keyboard interrupt */
    _custom->intena = 8;

    d0 = (uint16_t)_keyBuffer[0];

    /* Shift buffer down (9 bytes) */
    _keyBuffer[0] = _keyBuffer[1];
    _keyBuffer[1] = _keyBuffer[2];
    _keyBuffer[2] = _keyBuffer[3];
    _keyBuffer[3] = _keyBuffer[4];
    _keyBuffer[4] = _keyBuffer[5];
    _keyBuffer[5] = _keyBuffer[6];
    _keyBuffer[6] = _keyBuffer[7];
    _keyBuffer[7] = _keyBuffer[8];
    _keyBuffer[8] = _keyBuffer[9];

    _keyCount--;

    /* Re-enable keyboard interrupt */
    _custom->intena = 0x8008;

    d0 = (uint16_t)_keycodeLut[d0];
    if (d0 == 0x3F) {
        /* Invalid key — skip and try next */
        if (_keyCount != 0)
            goto read_next_key;
        d0 = 0;
    }

    _currentKey = d0;
    return d0;
}

/* ================================================================
 * BlitterCopyOverlayToScreen — hardware blitter copy
 * ================================================================ */
#ifdef SWOS_SDL_BUILD
/* SDL build: the Amiga blitter is a no-op (writes go to a stub
 * Custom chip struct), so the original asm-style routine below would
 * silently do nothing. Replace with a plain memcpy of the full
 * interleaved frontbuffer. The source-select logic mirrors the asm:
 * if `frontbufferBasePtr` is currently the primary buffer, the source
 * is the alt buffer; otherwise source = primary. Either way we copy
 * onto whatever `frontbufferBasePtr` currently points at. */
#include <string.h>
__attribute__((used, externally_visible))
void BlitterCopyOverlayToScreen(void)
{
    /* Called at the end of DrawMenu (and at the end of LoadFileEx).
     * By that point WaitForVSync has already swapped buffers, so
     * `frontbufferBasePtr` points at the POST-swap buffer (the one the
     * SDL renderer will now read from), while the OTHER buffer still
     * holds the freshly-drawn menu. We propagate the drawing forward
     * so the newly-active buffer shows the same content on the next
     * render tick. Full-frame copy matches the Amiga
     * BLTSIZE_OVERLAY_TO_SCREEN variant used inside LoadFile; the
     * BLTSIZE_OVERLAY_PANEL (30-row) variant Amiga-DrawMenu uses
     * works there because the bitplane pointers still point at the
     * just-drawn buffer post-swap -- on our SDL renderer that
     * isn't true, so we need the full sync. */
    uint8_t *src = (_frontbufferBasePtr != (uintptr_t)_frontbufferBaseAlt)
                       ? _frontbufferBaseAlt
                       : _frontbufferBase;
    uint8_t *dst = (uint8_t *)_frontbufferBasePtr;
    if (src && dst && src != dst)
        memcpy(dst, src, FRONTBUFFER_SIZE_TOTAL_BYTES);
}
#else
__attribute__((used, externally_visible))
void BlitterCopyOverlayToScreen(void)
{
    uint32_t srcAddr;

    /* Enable blitter DMA */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;

    /* Wait for blitter idle (dummy read + busy-wait) */
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY())
        ;

    /* Disable blitter DMA for setup */
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

    /* Setup blitter registers */
    BLT_W(_custom->bltalwm, BLT_FWM_ALL);
    BLT_W(_custom->bltafwm, BLT_FWM_ALL);
    BLT_W(_custom->bltcon1, 0);
    BLT_W(_custom->bltcon0, BLTCON0_USEA_USED_LF_F0);
    /* Select source: if frontbuffer is Alt, use Base; else use Alt */
    srcAddr = (uintptr_t)_frontbufferBase;
    if (_frontbufferBasePtr != (uintptr_t)_frontbufferBaseAlt)
        srcAddr = (uintptr_t)_frontbufferBaseAlt;

#ifdef AGA
    /* AGA: per-plane blit with interleaved stride */
    BLT_W(_custom->bltamod, (uint16_t)(ROW_STRIDE_BYTES - PLANE_STRIDE));
    BLT_W(_custom->bltdmod, (uint16_t)(ROW_STRIDE_BYTES - PLANE_STRIDE));
    {
        uint8_t *srcPlane = (uint8_t *)srcAddr;
        uint8_t *dstPlane = (uint8_t *)_frontbufferBasePtr;
        int16_t plane;
        for (plane = NUM_PLANES_MINUS1; plane >= 0; plane--)
        {
            _custom->dmacon = (uint16_t)DMACON_BLT_ON;
            while (BLIT_BUSY()) {}
            _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

            BLT_L(_custom->bltapt, (uint32_t)srcPlane);
            BLT_L(_custom->bltdpt, (uint32_t)dstPlane);
            BLT_W(_custom->bltsize, (uint16_t)BLTSIZE_OVERLAY_TO_SCREEN);
            srcPlane += PLANE_STRIDE;
            dstPlane += PLANE_STRIDE;
        }
    }
    /* Wait for last blit */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;
    while (BLIT_BUSY()) {}
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;
#else
    BLT_W(_custom->bltamod, 0);
    BLT_W(_custom->bltdmod, 0);
    /* Set destination to current frontbuffer */
    BLT_L(_custom->bltdpt, _frontbufferBasePtr);
    BLT_L(_custom->bltapt, srcAddr);
    /* Start blit */
    BLT_W(_custom->bltsize, BLTSIZE_OVERLAY_PANEL);
    /* Enable blitter DMA */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;

    /* Wait for blit to finish (dummy read + busy-wait) */
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY())
        ;

    /* Disable blitter DMA */
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

    /* Reset blit size */
    BLT_W(_custom->bltsize, 0x16);
#endif
}
#endif /* SWOS_SDL_BUILD */

/* ================================================================
 * DrawMenuItemBackground — fills rectangle via FillRectangle
 *
 * Input: d0=color, d1=x, d2=y, d3=width, d4=height
 * Reorders to: x, y, w, h, color, buffer
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemBackground(uint16_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    FillRectangle(x, y, w, h, color);
#ifdef SWOS_SDL_BUILD
    /* An entry's box (not a frame's 1-pixel line, which the PC game draws flat too): a mod may
     * shade it (ModDef menuFill -- the PC game's menu shading). Frame pixels: the offset added. */
    if (w > 1 && h > 1) {
        extern void ModHooks_MenuFill(int32_t colour, int32_t x, int32_t y, int32_t w, int32_t h);
        ModHooks_MenuFill((int32_t)color, (int32_t)x + _menu_draw_x_offset, (int32_t)y, (int32_t)w, (int32_t)h);
    }
#endif
}

/* ================================================================
 * DrawMenuItemBackgroundMasked — masked rectangle
 * ================================================================ */
/* _menu_draw_x_offset is added to the frame buffer's BASE by the drawing primitives:
 * pixels on SDL (one byte a pixel), BYTES of a bitplane row on the Amiga (8 pixels a
 * byte). These two rectangles take an x in pixels: on AGA, where the offset is 2 bytes,
 * adding it as 2 pixels put them 14px left of the text they clear -- over the end of
 * the button beside it (ABORT / EXIT next to "SELECT 2 MORE TEAMS"). */
#ifdef SWOS_SDL_BUILD
#define MENU_DRAW_X_OFFSET_PX   (_menu_draw_x_offset)
#else
#define MENU_DRAW_X_OFFSET_PX   (_menu_draw_x_offset * 8)
#endif

__attribute__((used, externally_visible))
void DrawMenuItemBackgroundMasked(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    /* Widescreen: align the masked (transparent) background with the centered
     * frame/text/items, which draw at x + _menu_draw_x_offset via the base-shifted
     * primitives. Both the mask read and the front write shift by the offset. Without
     * this the masked bg lands un-centered (corrupt menu item in masked-bg states).
     * Same fix as BlitMaskedRectAltToFront. 0 on Amiga / non-widescreen. */
    RectRowMaskedApplyScreenOffset((uint16_t)(x + MENU_DRAW_X_OFFSET_PX), y, w, h,
                                    _frontbufferMaskBuffer, (uint8_t *)_frontbufferBasePtr);
}

/* ================================================================
 * DrawMenuItemInnerFrame — 1-pixel inner frame (4 border strips)
 *
 * d0=color, d1=x, d2=y, d3=width, d4=height
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemInnerFrame(uint16_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    /* Top border (full width, height=1) */
    DrawMenuItemBackground(color, x, y, w, 1);
    /* Left border (width=1, full height) */
    DrawMenuItemBackground(color, x, y, 1, h);
    /* Bottom border (full width, height=1) */
    DrawMenuItemBackground(color, x, y + h - 1, w, 1);
    /* Right border (width=1, full height) */
    DrawMenuItemBackground(color, x + w - 1, y, 1, h);
}

/* ================================================================
 * DrawMenuItemOuterFrame — 4-pixel colored frame using color table
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemOuterFrame(uint16_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    uint8_t topLeftColor, bottomRightColor;

    topLeftColor = _outerFrameColorsTable[color * 2];
    bottomRightColor = _outerFrameColorsTable[color * 2 + 1];

    /* Top border (full width, height=1) */
    DrawMenuItemBackground((uint16_t)(int8_t)topLeftColor, x, y, w, 1);
    /* Left border (width=1, full height) */
    DrawMenuItemBackground((uint16_t)(int8_t)topLeftColor, x, y, 1, h);
    /* Bottom border (full width, height=1) */
    DrawMenuItemBackground((uint16_t)(int8_t)bottomRightColor, x, y + h - 1, w, 1);
    /* Right border (width=1, full height) */
    DrawMenuItemBackground((uint16_t)(int8_t)bottomRightColor, x + w - 1, y, 1, h);
}

/* ================================================================
 * DrawMenuBackWithCheck — conditional background erase
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuBackWithCheck(MenuEntry *entry)
{
    if (entry->isInvisible == 0)
        return;
    if (entry->alreadyDrawn == 0)
        return;

    entry->alreadyDrawn = entry->alreadyDrawn << 8;

    if (entry->dwWidth == 0)
        return;
    if (entry->dwHeight == 0)
        return;

    if (_forceDrawTransparentMenuItems) {
        DrawMenuItemBackground(15, entry->x, entry->y, entry->dwWidth, entry->dwHeight);
    } else {
        DrawMenuItemBackgroundMasked(entry->x, entry->y, entry->dwWidth, entry->dwHeight);
    }
}

/* ================================================================
 * DrawBackAllItems — draw background for invisible items
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawBackAllItems(uint16_t maxItems, MenuEntry *firstEntry)
{
    int16_t i;
    MenuEntry *entry = firstEntry;

    for (i = (int16_t)maxItems - 1; i >= 0; i--) {
        if (entry->isInvisible != 0) {
            DrawMenuBackWithCheck(entry);
        }
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }
}

/* ================================================================
 * CallDrawMenuItem — double-buffered draw with vsync
 * ================================================================ */
__attribute__((used, externally_visible))
void CallDrawMenuItem(MenuEntry *entry)
{
#ifdef SWOS_SDL_BUILD
    /* The Amiga "double-flush" pattern (draw, vsync, draw, vsync) is
     * how the original code keeps both buffers in sync after a partial
     * redraw — each draw goes to one buffer; the swap inside vsync
     * makes the OTHER buffer the new drawing target, so a second draw
     * lands in it too.
     *
     * On SDL each `WaitForVSync` is a visible frame present. Doing
     * the double-flush emits TWO present cycles per partial redraw,
     * and a transition like PlayMatchChangeTactics chains 5+ of
     * these — every present shows slightly different intermediate
     * state and the user sees flicker.
     *
     * Same end-state, fewer visible frames: draw once, vsync (which
     * presents the new state), then memcpy the displayed buffer to
     * the now-drawing-target buffer so both are in sync. No second
     * present required. */
    DrawMenuBackWithCheck(entry);
    DrawMenuItem(entry);
    /* The redraw covers the entry's image (a JSON menu's, drawn each frame after the entries),
     * and this present comes before that frame's pass: a main-menu icon blinked off for a
     * frame as the cursor left its button. Put the images back first. (Not the mods' menuDrawn:
     * the test drivers among them count its calls as frames.) */
    { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#else
    DrawMenuBackWithCheck(entry);
    DrawMenuItem(entry);
    WaitForVSync();
    DrawMenuBackWithCheck(entry);
    DrawMenuItem(entry);
    WaitForVSync();
#endif
}

#ifdef SWOS_SDL_BUILD
/* ================================================================
 * SWOS_MENU_OVERLAP=1: report what a screen draws on top of itself (docs/MENUS.md
 * "Overlaps"). Data the original never had -- a world's 55 European countries, a
 * pack's long competition names -- can outgrow a layout made for 96/97; the menu
 * draws it anyway. Two findings, each logged once as an [overlap] line:
 *   text   a string wider than the entry it is drawn in;
 *   boxes  two visible entries with filled backgrounds that intersect.
 * A text entry over a filled backdrop entry is the normal layering, not a finding.
 * ================================================================ */
#include "menu_symbols.h"
#include "cal_label.h"
#include <stdarg.h>

static int32_t menu_overlap_on(void)
{
    static int8_t s_on = -1;
    if (s_on < 0) {
        const char *v = getenv("SWOS_MENU_OVERLAP");
        s_on = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    return s_on;
}

/* The menu's name for the log: its onInit (else onDraw) callback's symbol. */
static const char *menu_overlap_name(void)
{
    const Menu *m = (const Menu *)_currentMenu;
    void *fn = m ? (void *)(m->onInit ? m->onInit : m->onDraw) : 0;
    int32_t i;
    if (!fn)
        return "?";
    for (i = 0; i < _menuSymbolsCount; i++)
        if (_menuSymbols[i].kind == SYM_FUNC && _menuSymbols[i].ptr == fn)
            return _menuSymbols[i].name;
    return "?";
}

/* Once per finding: a small set of hashes of what was reported. */
static int32_t menu_overlap_new(uint32_t h)
{
    static uint32_t s_seen[1024];
    static int32_t s_n;
    int32_t i;
    for (i = 0; i < s_n; i++)
        if (s_seen[i] == h)
            return 0;
    if (s_n < (int32_t)(sizeof s_seen / sizeof s_seen[0]))
        s_seen[s_n++] = h;
    return 1;
}

static uint32_t menu_overlap_hash(uint32_t h, const uint8_t *s)
{
    while (s && *s)
        h = (h ^ *s++) * 16777619u;
    return h;
}

/* What a full redraw put on screen: each text's visible span and its entry. */
typedef struct { int16_t x0, y0, x1, y1; uint16_t ordinal; char text[48]; } MenuOverlapText;
static MenuOverlapText s_ovText[256];
static int32_t s_ovTexts, s_ovCollect;

static int32_t text_width_n(const uint8_t *text, int32_t n, uint8_t *charTable)
{
    uint8_t buf[128];
    if (n <= 0)
        return 0;
    if (n > (int32_t)sizeof buf - 1)
        n = (int32_t)sizeof buf - 1;
    memcpy(buf, text, (size_t)n);
    buf[n] = 0;
    return GetTextWidth(buf, charTable);
}

/* Record where a text lands: the drawing code's own arithmetic (DrawMenuText*),
 * trimmed of leading and trailing spaces, which draw nothing. */
static void menu_overlap_text(const MenuEntry *e, uint8_t *text, uint8_t *charTable,
                              uint16_t textY, uint16_t flags)
{
    MenuOverlapText *t;
    int32_t len = (int32_t)strlen((const char *)text), a = 0, b = len, w, x0;
    if (!s_ovCollect || s_ovTexts >= (int32_t)(sizeof s_ovText / sizeof s_ovText[0]))
        return;
    while (a < len && text[a] == ' ')
        a++;
    while (b > a && text[b - 1] == ' ')
        b--;
    if (a == b)
        return;
    w = GetTextWidth(text, charTable);
    if (flags & (1 << 15))
        x0 = (int16_t)e->x + (e->background != NO_BACKGROUND ? 2 : 0);
    else if (flags & (1 << 14))
        x0 = (int16_t)e->x + e->dwWidth - 1 - (e->background != NO_BACKGROUND ? 2 : 0) - w + 1;
    else
        x0 = (int16_t)e->x + (e->dwWidth >> 1) - ((w + 1) >> 1);
    t = &s_ovText[s_ovTexts++];
    t->x0 = (int16_t)(x0 + text_width_n(text, a, charTable));
    t->x1 = (int16_t)(x0 + text_width_n(text, b, charTable) - 1);   /* inclusive */
    t->y0 = (int16_t)textY;
    t->y1 = (int16_t)(textY + *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT) - 1);
    t->ordinal = e->ordinal;
    snprintf(t->text, sizeof t->text, "%.*s", (int)(b - a), (const char *)text + a);
}

static int32_t menu_overlap_solid(const MenuEntry *e)
{
    return !e->isInvisible && e->dwWidth > 0 && e->dwHeight > 0 &&
           e->background == ENTRY_FRAME_AND_BACK_COLOR && (e->bgColor & 0xF) != 0;
}

/* Rectangles as inclusive x0,y0,x1,y1. */
static int32_t ov_cross(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1,
                        int32_t bx0, int32_t by0, int32_t bx1, int32_t by1)
{
    return ax0 <= bx1 && bx0 <= ax1 && ay0 <= by1 && by0 <= ay1;
}
static int32_t ov_inside(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1,
                         int32_t bx0, int32_t by0, int32_t bx1, int32_t by1)
{
    return ax0 >= bx0 && ax1 <= bx1 && ay0 >= by0 && ay1 <= by1;
}

static void menu_overlap_report(uint32_t key, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void menu_overlap_report(uint32_t key, const char *fmt, ...)
{
    const char *name = menu_overlap_name();
    va_list ap;
    if (!menu_overlap_new(menu_overlap_hash(key, (const uint8_t *)name)))
        return;
    fprintf(stderr, "[overlap] %s: ", name);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* SWOS_MENU_OVERLAP_WIDTHS=<file>: once, each line of the file measured in the small and
 * the big font -- "[widths] <small> <big> <text>" -- so names that never reach a screen
 * in a test run (a world's every division) can be checked against a column's room; and
 * each line's fixture-list label, "[calfit] <text> => <label>" (cal_label.c). */
static void menu_overlap_widths(void)
{
    static int32_t s_done;
    const char *path = getenv("SWOS_MENU_OVERLAP_WIDTHS");
    char line[256];
    FILE *f;
    if (s_done || !path || !*path || !_charTables[0] || !_charTables[1])
        return;
    s_done = 1;
    if (!(f = fopen(path, "r"))) {
        fprintf(stderr, "[widths] cannot open %s\n", path);
        return;
    }
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) {
            uint8_t fit[32];
            fprintf(stderr, "[widths] %d %d %s\n", (int)GetTextWidth((uint8_t *)line, (uint8_t *)_charTables[0]),
                    (int)GetTextWidth((uint8_t *)line, (uint8_t *)_charTables[1]), line);
            fprintf(stderr, "[calfit] %s => %s\n", line,
                    (const char *)CalLabel_Fit((const uint8_t *)line, fit, (int32_t)sizeof fit));
        }
    }
    fclose(f);
}

/* SWOS_TEXT_FIT=1: every built-in menu unpacked into a scratch copy (the one on screen is left
 * alone) and each label measured in its own font against its own box -- a string table's every
 * value, not only the one showing -- in the language this run loaded (--language=xx). Each that
 * does not fit is a "[textfit]" line in SWOS.log; then the game quits. Labels set by code at run
 * time (names, numbers) are not seen: those are the overlap check's (SWOS_MENU_OVERLAP). */
static int32_t is_ui_string(const void *p)
{
    extern const struct { const char *name; void *addr; } _stringSymbols[];
    extern const int _stringSymbolsCount;
    for (int32_t i = 0; i < _stringSymbolsCount; i++)
        if (_stringSymbols[i].addr == p)
            return 1;
    return 0;
}

static int32_t fit_check(const char *menu, const MenuEntry *e, int32_t ordinal, const uint8_t *text,
                         uint8_t *charTable)
{
    extern const char *tr_ptr(const void *);
    const char *t = tr_ptr(text);
    const uint8_t *s = t ? (const uint8_t *)t : text;
    int32_t len = (int32_t)strlen((const char *)s), a = 0, b = len, w, room;
    while (a < len && s[a] == ' ')
        a++;
    while (b > a && s[b - 1] == ' ')
        b--;
    if (a == b)
        return 0;
    w = text_width_n(s + a, b - a, charTable);
    room = (int32_t)e->dwWidth - (e->background != NO_BACKGROUND ? 4 : 0);   /* (2 px each side) */
    if (room <= 0 || w <= room)
        return 0;
    fprintf(stderr, "[textfit] %s entry %d: \"%.*s\" is %d px, its box has %d\n", menu, (int)ordinal,
            (int)(b - a), (const char *)s + a, (int)w, (int)room);
    return 1;
}

void MenuTextFit_Sweep(void)
{
    extern int MenuJson_StaticCount(void);
    extern const char *MenuJson_StaticName(int i);
    extern uint8_t *MenuJson_StaticMenu(int i);
    static uint8_t scratch[8 * 1024 + 80 * 1024] __attribute__((aligned(8)));
    static int32_t done;
    const ptrdiff_t entOff = (uint8_t *)_menuEntries - (uint8_t *)_currentMenu;
    int32_t menus = 0, labels = 0, over = 0;
    if (done || !getenv("SWOS_TEXT_FIT") || !_charTables[0] || !_charTables[1])
        return;
    done = 1;
    menu_overlap_widths();              /* (SWOS_MENU_OVERLAP_WIDTHS=<file>: candidates measured too) */
    for (int32_t m = 0; m < MenuJson_StaticCount(); m++) {
        uint8_t *packed = MenuJson_StaticMenu(m);
        if (!packed)
            continue;
        UnpackMenu(packed, scratch);
        menus++;
        const Menu *menu = (const Menu *)scratch;
        for (int32_t i = 0; i < (int32_t)menu->numEntries; i++) {
            const MenuEntry *e = (const MenuEntry *)(scratch + entOff + i * MENUENTRY_STRIDE);
            uint8_t *charTable = (uint8_t *)_charTables[((e->stringFlags & STR_FLAGS_MASK) >> 2) / 4];
            if (e->dwWidth <= 0 || !charTable || !e->fg)
                continue;
            if (e->content == ENTRY_STRING) {
                labels++;
                over += fit_check(MenuJson_StaticName(m), e, i, (const uint8_t *)e->fg, charTable);
            } else if (e->content == ENTRY_STRING_TABLE) {
                struct __attribute__((packed)) { void *indexPtr; uint16_t base; } *hdr = (void *)e->fg;
                void **values = (void **)((uint8_t *)hdr + sizeof *hdr);
                /* (a table does not say how long it is: its values while each is a UI string) */
                for (int32_t k = 0; k < 16 && values[k] && is_ui_string(values[k]); k++) {
                    labels++;
                    over += fit_check(MenuJson_StaticName(m), e, i, (const uint8_t *)values[k], charTable);
                }
            }
        }
    }
    fprintf(stderr, "[textfit] %d menus, %d labels: %d too wide for their box\n", (int)menus, (int)labels,
            (int)over);
    fflush(stderr);
    exit(over ? 1 : 0);
}

/* After a full redraw: boxes that cross without one holding the other; texts that
 * cross each other; a text that crosses the edge of another entry's box. */
static void menu_overlap_check(void)
{
    const Menu *m = (const Menu *)_currentMenu;
    int32_t i, j, n = m ? m->numEntries : 0;
    MenuEntry *a, *b;
#define BOX(e) (int16_t)(e)->x, (int16_t)(e)->y, (int16_t)(e)->x + (e)->dwWidth - 1, (int16_t)(e)->y + (e)->dwHeight - 1
    for (i = 0; i < n; i++) {
        a = (MenuEntry *)((uint8_t *)_menuEntries + i * MENUENTRY_STRIDE);
        if (!menu_overlap_solid(a))
            continue;
        for (j = i + 1; j < n; j++) {
            b = (MenuEntry *)((uint8_t *)_menuEntries + j * MENUENTRY_STRIDE);
            if (!menu_overlap_solid(b) || !ov_cross(BOX(a), BOX(b)) ||
                ov_inside(BOX(a), BOX(b)) || ov_inside(BOX(b), BOX(a)))
                continue;
            menu_overlap_report(0x5a5a0000u ^ (uint32_t)a->ordinal << 8 ^ b->ordinal,
                                "boxes #%u (x %d y %d %dx%d) and #%u (x %d y %d %dx%d) cross",
                                (unsigned)a->ordinal, (int)(int16_t)a->x, (int)(int16_t)a->y,
                                (int)a->dwWidth, (int)a->dwHeight, (unsigned)b->ordinal,
                                (int)(int16_t)b->x, (int)(int16_t)b->y, (int)b->dwWidth, (int)b->dwHeight);
        }
    }
    for (i = 0; i < s_ovTexts; i++) {
        const MenuOverlapText *t = &s_ovText[i], *u;
        for (j = i + 1; j < s_ovTexts; j++) {
            u = &s_ovText[j];
            if (u->ordinal == t->ordinal || !ov_cross(t->x0, t->y0, t->x1, t->y1, u->x0, u->y0, u->x1, u->y1))
                continue;
            menu_overlap_report(menu_overlap_hash(menu_overlap_hash(0x7e7e0000u, (const uint8_t *)t->text),
                                                  (const uint8_t *)u->text),
                                "text \"%s\" (#%u, x %d-%d y %d) and \"%s\" (#%u, x %d-%d y %d) cross",
                                t->text, (unsigned)t->ordinal, t->x0, t->x1, t->y0,
                                u->text, (unsigned)u->ordinal, u->x0, u->x1, u->y0);
        }
        for (j = 0; j < n; j++) {
            b = (MenuEntry *)((uint8_t *)_menuEntries + j * MENUENTRY_STRIDE);
            if (b->ordinal == t->ordinal || !menu_overlap_solid(b) ||
                !ov_cross(t->x0, t->y0, t->x1, t->y1, BOX(b)) || ov_inside(t->x0, t->y0, t->x1, t->y1, BOX(b)))
                continue;
            menu_overlap_report(menu_overlap_hash(0x3c3c0000u ^ b->ordinal, (const uint8_t *)t->text),
                                "text \"%s\" (#%u, x %d-%d y %d) crosses the edge of box #%u (x %d y %d %dx%d)",
                                t->text, (unsigned)t->ordinal, t->x0, t->x1, t->y0, (unsigned)b->ordinal,
                                (int)(int16_t)b->x, (int)(int16_t)b->y, (int)b->dwWidth, (int)b->dwHeight);
        }
    }
#undef BOX
}
#endif

/* ================================================================
 * DrawMenuItem — main menu item renderer
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItem(MenuEntry *entry)
{
    uint16_t bg, content;
    uint16_t sprIdx;
    uint8_t *textPtr;
    uint8_t *charTable;
    uint16_t flags, flagsMask, textY, textX, textColor;
    uint16_t charHeight, entryHeight;

    if (entry->isInvisible)
        return;

    /* Mark as drawn */
    entry->alreadyDrawn = 1;

    /* Call beforeDraw callback — a5 = entry in original asm */
    if (entry->beforeDraw != 0) {
        CallMenuOnSelect((void *)entry->beforeDraw, entry);
        if (entry->isInvisible)
            return;
    }

    /* deadVar03 check — if set, skip to afterDraw */
    if (_deadVar03 != 0)
        goto post_draw_callback;

    /* ---- Background rendering ---- */
    bg = entry->background;

    if (bg != NO_BACKGROUND) {
        if (bg == ENTRY_FRAME_AND_BACK_COLOR) {
            uint16_t x = entry->x;
            uint16_t y = entry->y;
            uint16_t w = entry->dwWidth;
            uint16_t h = entry->dwHeight;
            uint16_t bgColor = entry->bgColor & 0xF;

            if (bgColor == 0) {
                if (_forceDrawTransparentMenuItems) {
                    DrawMenuItemBackground(YELLOW_GREEN_BLACK_15, x, y, w, h);
                } else {
                    DrawMenuItemBackgroundMasked(x, y, w, h);
                }
            } else {
                if (h <= 8) {
                    DrawMenuItemBackground(bgColor, x, y, w, h);
                } else {
                    DrawMenuItemBackground(bgColor, x, y, w, h);
#ifdef SWOS_SDL_BUILD
                    {   /* (a JSON menu's "flat" entry: the colour alone, menu_extras.c) */
                        extern int32_t MenuExtras_Flat(const MenuEntry *ent);
                        if (!MenuExtras_Flat(entry))
                            DrawMenuItemOuterFrame(bgColor, x, y, w, h);
                    }
#else
                    DrawMenuItemOuterFrame(bgColor, x, y, w, h);
#endif
                }

                /* Inner frame if high nibble is non-zero */
                {
                    uint16_t frameColor = (entry->bgColor & 0xF0) >> 4;
                    if (frameColor != 0) {
                        DrawMenuItemInnerFrame(frameColor, x + 1, y + 1, w - 2, h - 2);
                    }
                }
            }
        } else if (bg == ENTRY_SPRITE1) {
            uint16_t sprIdx = entry->bgColor;
            DrawSprite16Pixels(sprIdx, entry->x, entry->y);
        } else if (bg == ENTRY_FUNC1) {
            /* Original asm passes x in d1, y in d2 as register params.
             * The unpacker stored the function pointer as a 32-bit value
             * in the bg slot; reading the field directly is portable. */
            CallMenuFuncWithXY((void *)entry->bg, entry->x, entry->y);
        } else {
            _panicReasonCode = 0x1209;
            PanicHaltLoop();
            return;
        }
    }

    /* ---- Foreground/content rendering ---- */
    content = entry->content;

    if (content == NO_FOREGROUND)
        goto post_draw_callback;

    if (content == ENTRY_STRING) {
        /* 0xFFFFFFFF is the sentinel set by MENU_CMD_TEXT_NO_PTR (opcode
         * 22). Original flow: the game runtime stores the real pointer
         * (e.g. the selected team's name for the START button) before
         * drawing; until something overwrites the sentinel we must not
         * dereference it. */
        if (entry->fg == 0 || entry->fg == 0xFFFFFFFF)
            goto post_draw_callback;
        textPtr = (uint8_t *)entry->fg;
        goto fg_text_common;
    }

    if (content == ENTRY_SPRITE2) {
        sprIdx = entry->fgWord;
        goto fg_sprite_draw;
    }

    if (content == ENTRY_STRING_TABLE) {
        /* Layout: { void *indexPtr; uint16_t base; void *entries[N]; }
         * (packed). On 32-bit indexPtr at 0, base at 4, entries at 6.
         * On 64-bit indexPtr at 0 (8 bytes), base at 8, entries at 10.
         * Use sizeof() of the header so the offsets stay correct on
         * both targets. The auto-generated tables in
         * swos_amiga_ptr_imports.c declare matching packed struct
         * types — see e.g. diyPitchTypeOrSeasonStrTable. */
        struct __attribute__((packed)) MenuStringTableHeader {
            void    *indexPtr;
            uint16_t base;
        };
        struct MenuStringTableHeader *hdr =
            (struct MenuStringTableHeader *)entry->fg;
        uint16_t idx = *(uint16_t *)hdr->indexPtr;
        uint16_t base = hdr->base;
        void **entries = (void **)((uint8_t *)hdr + sizeof(*hdr));

        idx -= base;
        textPtr = (uint8_t *)entries[idx];
        goto fg_text_common;
    }

    if (content == ENTRY_MULTI_LINE_TEXT) {
        uint8_t *multiData;
        int16_t numLines, lineSpacing;
        uint16_t mlY;

        if (entry->fg == 0)
            goto post_draw_callback;

        flags = entry->stringFlags;
        flagsMask = (flags & STR_FLAGS_MASK) >> 2;
        charTable = (uint8_t *)_charTables[flagsMask / 4];
        charHeight = *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT);

        multiData = (uint8_t *)entry->fg;
        numLines = (int16_t)(int8_t)*multiData++;
        if (numLines == 0)
            goto post_draw_callback;

        /* Calculate vertical spacing */
        {
            int32_t freeSpace = (int32_t)entry->dwHeight - (int32_t)charHeight * numLines;
            lineSpacing = (int16_t)(freeSpace / (int16_t)(numLines + 1));
        }

        textX = (entry->dwWidth >> 1) + entry->x;
        mlY = entry->y + (uint16_t)lineSpacing;
        lineSpacing += *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT);

        numLines -= 1; /* dbf-style: asm does addq #1 (for div), then subq #2, so counter = numLines-1 */

        {
            int16_t i;
            for (i = numLines; i >= 0; i--) {
                textColor = flags & STR_COLOR_MASK;
                if (textColor == 0)
                    textColor = 2;
                DrawMenuTextCentered(textX, mlY, textColor, multiData, charTable);
                mlY += (uint16_t)lineSpacing;
                /* Skip to next null-terminated string */
                while (*multiData != 0)
                    multiData++;
                multiData++;
            }
        }
        goto post_draw_callback;
    }

    if (content == ENTRY_NUMBER) {
        Int2Ascii(entry->fgWord, _numbersBuffer);
        textPtr = _numbersBuffer;
        goto fg_text_common;
    }

    if (content == ENTRY_FUNC2) {
        /* Original asm passes x in d1, y in d2 as register params */
        CallMenuFuncWithXY((void *)entry->fg, entry->x, entry->y);
        goto post_draw_callback;
    }

    if (content == ENTRY_SPRITE_COPY) {
        uint8_t *copyData = (uint8_t *)entry->fg;
        uint16_t srcIdx = *(uint16_t *)copyData;
        uint16_t dstIdx = *(uint16_t *)(copyData + 2);

        CopySprite(srcIdx, dstIdx, 0, 0);
        ConvertSpriteColors(dstIdx, (uint16_t *)(copyData + 4));

        sprIdx = dstIdx;
        goto fg_sprite_draw;
    }

    /* Unknown content type */
    _panicReasonCode = 0x1209;
    PanicHaltLoop();
    return;

fg_sprite_draw:
    {
        SpriteGraphics **sprGfxTable = (SpriteGraphics **)_spriteGraphicsPtr;
        SpriteGraphics *sprEntry;
        uint16_t cx, cy;

#ifdef SWOS_SDL_BUILD
        /* The sprite graphics table (`spriteGraphics`) is populated
         * from menus.raw etc. during the Amiga bootstrap; we haven't
         * wired up that pipeline, so the table is a zero-filled stub.
         * Skip the sprite draw rather than dereferencing a null
         * entry pointer. */
        if (!sprGfxTable) goto post_draw_callback;
        sprEntry = sprGfxTable[sprIdx];
        if (!sprEntry) goto post_draw_callback;
#else
        sprEntry = sprGfxTable[sprIdx];
#endif
        cx = (entry->dwWidth >> 1) + entry->x - ((uint16_t)sprEntry->pixWidth >> 1);
        cy = (entry->dwHeight >> 1) + entry->y - ((uint16_t)sprEntry->nlines >> 1);

        DrawSprite16Pixels(sprIdx, cx, cy);
        goto post_draw_callback;
    }

fg_text_common:
    /* Localize for the active language: if textPtr is a compiled UI string
     * symbol (a menu label, a string_table option value, an in-game label such
     * as GROUP A / ROUND 1 set into fg by code, …) swap it for its translation-
     * pool string. No length limit; non-symbol pointers (already-translated pool
     * strings, dynamic buffers) are left unchanged. */
    {
        extern const char *tr_ptr(const void *);
        const char *t = tr_ptr(textPtr);
        if (t) textPtr = (uint8_t *)t;
    }

    /* Common text rendering path */
    flags = entry->stringFlags;
    flagsMask = (flags & STR_FLAGS_MASK) >> 2;
    charTable = (uint8_t *)_charTables[flagsMask / 4];
#ifdef SWOS_SDL_BUILD
    if (!charTable) goto post_draw_callback;
#endif
    charHeight = *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT);
    entryHeight = entry->dwHeight;

    /* Vertical centering */
    {
        int16_t diff = (int16_t)entryHeight - (int16_t)charHeight;
        if (diff == 1) {
            textY = entry->y + 1;
        } else if (diff == 3) {
            textY = entry->y + 2;
        } else {
            textY = entry->y + (uint16_t)((int16_t)diff >> 1);
        }
    }

    textColor = flags & STR_COLOR_MASK;
#ifdef SWOS_SDL_BUILD
    if (menu_overlap_on())
        menu_overlap_text(entry, textPtr, charTable, textY, flags);
#endif

    /* Check alignment bits — asm: btst #15 → left, btst #14 → right */
    if (flags & (1 << 15)) {
        /* Bit 15 set: left-aligned */
        textX = entry->x;
        if (entry->background != NO_BACKGROUND)
            textX += 2;
        if (textColor == 0)
            textColor = 2;
        DrawMenuText(textX, textY, textColor, textPtr, charTable);
    } else if (flags & (1 << 14)) {
        /* Bit 14 set: right-aligned */
        textX = entry->x + entry->dwWidth - 1;
        if (entry->background != NO_BACKGROUND)
            textX -= 2;
        if (textColor == 0)
            textColor = 2;
        DrawMenuTextRightAligned(textX, textY, textColor, textPtr, charTable);
    } else {
        /* Default: centered */
        textX = (entry->dwWidth >> 1) + entry->x;
        if (textColor == 0)
            textColor = 2;
        DrawMenuTextCentered(textX, textY, textColor, textPtr, charTable);
    }

post_draw_callback:
    if (entry->afterDrawCb != 0) {
        CallMenuOnSelect((void *)entry->afterDrawCb, entry);
    }
}

/* ================================================================
 * initMenuEntry — initialize template entry to defaults
 * ================================================================ */
static void initMenuEntry(MenuEntry *tmpl)
{
    tmpl->background = 0;
    tmpl->bg = 0;
    tmpl->content = 0;
    tmpl->fg = 0;
    tmpl->isInvisible = 0;
    tmpl->isDisabled = 0;
    tmpl->leftEntry = -1;
    tmpl->rightEntry = -1;
    tmpl->upEntry = -1;
    tmpl->downEntry = -1;
    tmpl->directionLeft = -1;
    tmpl->directionRight = -1;
    tmpl->directionUp = -1;
    tmpl->directionDown = -1;
    tmpl->skipLeftEntry = -1;
    tmpl->skipRightEntry = -1;
    tmpl->skipUpEntry = -1;
    tmpl->skipDownEntry = -1;
    tmpl->onSelect = 0;
    tmpl->controlMask = 0;
    tmpl->beforeDraw = 0;
    tmpl->afterDrawCb = 0;
}

/* Read a native pointer-width value from the packed stream and advance
 * the cursor. On 32-bit reads 4 bytes (matching the Amiga layout); on
 * 64-bit reads 8 (matching the C `void *` slot in MenuCmd_OnSelect,
 * MenuCmd_TextPtr, etc.). Returning uintptr_t lets the caller assign
 * directly to MenuEntry.bg/fg (uintptr_t) or cast to a function-pointer
 * field. */
static inline uintptr_t unpackReadPtr(uint8_t **pp)
{
    uintptr_t v;
    __builtin_memcpy(&v, *pp, sizeof(v));
    *pp += sizeof(v);
    return v;
}

/* ================================================================
 * UnpackMenu — unpack packed menu data into MenuEntry array
 *
 * packed: source packed menu data
 * dest: destination buffer (currentMenu)
 * ================================================================ */
__attribute__((used, externally_visible, optimize("no-tree-loop-distribute-patterns")))
void UnpackMenu(uint8_t *packed, uint8_t *dest)
{
    uint8_t *a0 = packed;  /* source pointer */
    uint8_t *a1 = dest;    /* destination / current entry write pointer */
    MenuEntry *tmpl = (MenuEntry *)_templateMenuEntry;
    MenuEntry *savedA1 = (MenuEntry *)0;  /* for compact-mode restore (a5) */
    uint8_t *menuBase = dest;  /* a6 = menu base */
    uint16_t compactMode = 0;  /* d2 */
    uint16_t entryCount = 0;   /* d7 */
    uint16_t opcode;
    MenuEntry *curEntry;

    _menuX = 0;
    _menuY = 0;
    initMenuEntry(tmpl);

    /* Copy menu header.
     *
     * Source layout (MenuHeader): 3 void* + 1 uint32_t defaultEntry.
     * Dest layout   (Menu)      : 3 fn-ptr + 1 MenuEntry* selectedEntry
     *                              + uint16_t numEntries + uint32_t endOfMenuPtr.
     *
     * On 32-bit the pointer slots are 4 bytes; on 64-bit they grow to 8.
     * The 4th source field is a uint32_t ordinal that ActivateMenu later
     * resolves to a real MenuEntry* via CalcMenuEntryAddress, so we copy
     * just the 4 ordinal bytes into the low half of selectedEntry. Use
     * field-typed access so the pointer width round-trips for both
     * targets without a per-bitness branch. */
    {
        struct __attribute__((packed)) PackedHdr {
            void    *onInitPtr;
            void    *onReturnPtr;
            void    *onDrawPtr;
            uint32_t defaultEntry;
        } *srcHdr = (struct PackedHdr *)a0;
        Menu *dstMenu = (Menu *)a1;
        dstMenu->onInit        = (MenuVoidFn)srcHdr->onInitPtr;
        dstMenu->afterDraw     = (MenuVoidFn)srcHdr->onReturnPtr;
        dstMenu->onDraw        = (MenuVoidFn)srcHdr->onDrawPtr;
        dstMenu->selectedEntry = (MenuEntry *)(uintptr_t)srcHdr->defaultEntry;
        a0 += sizeof(*srcHdr);
    }

    a1 += MENU_HEADER_SIZE;

    /* OpenSWOS extension (docs/MENUS.md §0a): an optional flags word directly
     * after the header. It is only recognised here, where the stream is always in
     * wide-coords mode and 0xFC18 would be an entry at x = -1000, so no original
     * menu can be misread as carrying it. */
    s_menuFlags = 0;
    if (*(uint16_t *)a0 == MENU_FLAGS_MARKER) {
        s_menuFlags = *(uint16_t *)(a0 + 2);
        a0 += 4;
    }

parse_loop:
    /* Check for end marker (64537 = 0xFC19) */
    if (*(uint16_t *)a0 == 64537)
        goto finish_menu;

    /* Check for set_xy command (64538 = 0xFC1A) */
    if (*(uint16_t *)a0 == 64538) {
        a0 += 2;
        _menuX = *(uint16_t *)a0; a0 += 2;
        _menuY = *(uint16_t *)a0; a0 += 2;
        goto parse_loop;
    }

    /* Check for save-to-template command (64539 = 0xFC1B) */
    if (*(uint16_t *)a0 == 64539) {
        savedA1 = (MenuEntry *)a1;
        a1 = (uint8_t *)tmpl;
        a0 += 2;
        goto apply_template_and_parse_type;
    }

    /* Check for reset-template command (64540 = 0xFC1C) */
    if (*(uint16_t *)a0 == 64540) {
        initMenuEntry(tmpl);
        a0 += 2;
        goto parse_loop;
    }

apply_template_and_parse_type:
    /* Copy template fields to current entry */
    curEntry = (MenuEntry *)a1;
    curEntry->background = tmpl->background;
    curEntry->bg = tmpl->bg;
    curEntry->content = tmpl->content;
    curEntry->stringFlags = tmpl->stringFlags;
    curEntry->fg = tmpl->fg;
    curEntry->isInvisible = tmpl->isInvisible;
    curEntry->isDisabled = tmpl->isDisabled;
    curEntry->leftEntry = tmpl->leftEntry;
    curEntry->rightEntry = tmpl->rightEntry;
    curEntry->upEntry = tmpl->upEntry;
    curEntry->downEntry = tmpl->downEntry;
    *(uint32_t *)((uint8_t *)curEntry + 12) = *(uint32_t *)((uint8_t *)tmpl + 12);
    *(uint32_t *)((uint8_t *)curEntry + 16) = *(uint32_t *)((uint8_t *)tmpl + 16);
    curEntry->onSelect = tmpl->onSelect;
    curEntry->controlMask = tmpl->controlMask;
    curEntry->beforeDraw = tmpl->beforeDraw;
    curEntry->afterDrawCb = tmpl->afterDrawCb;

    /* Clear alreadyDrawn */
    curEntry->alreadyDrawn = 0;

    /* Read position based on compact mode */
    {
        uint16_t word0 = *(uint16_t *)a0;
        if (word0 == 0xFFFF) {
            /* Switch to compact mode */
            compactMode = 1;
            a0 += 2;
        } else if (word0 == 0xFFFE) {
            /* Switch to normal mode */
            compactMode = 0;
            a0 += 2;
        }
    }

    if (compactMode) {
        /* Compact: 4 bytes (x, y, w, h as uint8) */
        uint16_t val;
        val = (uint16_t)*a0++; val += 24; val += _menuX;
        curEntry->x = val;
        val = (uint16_t)*a0++; val += 36; val += _menuY;
        curEntry->y = val;
        val = (uint16_t)*a0++;
        curEntry->dwWidth = val;
        val = (uint16_t)*a0++;
        curEntry->dwHeight = val;
    } else {
        /* Normal: 8 bytes (x, y, w, h as uint16) */
        curEntry->x = *(uint16_t *)a0 + 24 + _menuX; a0 += 2;
        curEntry->y = *(uint16_t *)a0 + 36 + _menuY; a0 += 2;
        curEntry->dwWidth = *(uint16_t *)a0; a0 += 2;
        curEntry->dwHeight = *(uint16_t *)a0; a0 += 2;
    }

    /* Parse type opcodes in a loop */
convert_menu_switch:
    opcode = *(uint16_t *)a0; a0 += 2;

    switch (opcode) {
    case 0: /* MENU_CMD_END — next entry */
        if (a1 == (uint8_t *)tmpl) {
            /* Was writing to template — restore */
            a1 = (uint8_t *)savedA1;
            goto parse_loop;
        }
        curEntry->ordinal = entryCount;
        a1 += MENUENTRY_STRIDE;
        entryCount++;
        goto parse_loop;

    case 1: /* invisible */
        curEntry->isInvisible = 1;
        goto convert_menu_switch;

    case 2: /* set_positions (nav links) */
        curEntry->leftEntry = (int8_t)*a0++;
        curEntry->rightEntry = (int8_t)*a0++;
        curEntry->upEntry = (int8_t)*a0++;
        curEntry->downEntry = (int8_t)*a0++;
        goto convert_menu_switch;

    case 3: /* func1 (background function) */
        curEntry->background = ENTRY_FUNC1;
        curEntry->bg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 4: /* entry_frame (background color + frame) */
        curEntry->background = ENTRY_FRAME_AND_BACK_COLOR;
        /* BE-correctness: bg is a uintptr_t union'd with bgColor (uint16
         * alias of the FIRST 2 BYTES in memory order). Writing the full
         * `bg = (uintptr_t)16bit_value` zero-extends to 32 bits, which
         * on BE puts the meaningful 16 bits in the LAST 2 bytes — and
         * bgColor (first 2 bytes) then reads 0. Write to bgColor
         * directly so only the high-byte slot in memory gets the value.
         * Reader (menu_system.c:608) uses `entry->bgColor`. */
        curEntry->bgColor = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 5: /* sprite1 (background sprite) — reader uses entry->bgColor */
        curEntry->background = ENTRY_SPRITE1;
        curEntry->bgColor = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 6: /* invalid_type */
        curEntry->background = 4;
        curEntry->bgColor = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 7: /* func2 (foreground function) */
        curEntry->content = ENTRY_FUNC2;
        curEntry->stringFlags = 0;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 8: /* string_entry */
        curEntry->content = ENTRY_STRING;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = unpackReadPtr(&a0);
        /* Check if fg is a valid pointer (>= 256) or NULL */
        if (curEntry->fg != 0 && curEntry->fg < 256) {
            curEntry->fg = 0xFFFFFFFF;
        }
        goto convert_menu_switch;

    case 9: /* sprite2 (foreground sprite) — reader uses entry->fgWord */
        curEntry->content = ENTRY_SPRITE2;
        curEntry->stringFlags = 0;
        /* Same union/BE issue as case 4-6 — write to the uint16 alias. */
        curEntry->fgSpriteIdx = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 10: /* string_table */
        curEntry->content = ENTRY_STRING_TABLE;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 11: /* multiLine_text */
        curEntry->content = ENTRY_MULTI_LINE_TEXT;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 12: /* number — reader uses entry->fgNumber */
        curEntry->content = ENTRY_NUMBER;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fgNumber = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 13: /* on_select_fire_only */
        curEntry->controlMask = 0x20;
        curEntry->onSelect = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 14: /* on_select */
        curEntry->controlMask = *(uint16_t *)a0; a0 += 2;
        curEntry->onSelect = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 15: /* before_draw_func */
        curEntry->beforeDraw = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 16: /* after_draw_func */
        curEntry->afterDrawCb = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 17: /* left_skip */
        *((uint8_t *)curEntry + 16 + 0) = *a0++;
        *((uint8_t *)curEntry + 12 + 0) = *a0++;
        goto convert_menu_switch;

    case 18: /* right_skip */
        *((uint8_t *)curEntry + 16 + 1) = *a0++;
        *((uint8_t *)curEntry + 12 + 1) = *a0++;
        goto convert_menu_switch;

    case 19: /* up_skip */
        *((uint8_t *)curEntry + 16 + 2) = *a0++;
        *((uint8_t *)curEntry + 12 + 2) = *a0++;
        goto convert_menu_switch;

    case 20: /* down_skip */
        *((uint8_t *)curEntry + 16 + 3) = *a0++;
        *((uint8_t *)curEntry + 12 + 3) = *a0++;
        goto convert_menu_switch;

    case 21: /* sprite_copy */
        curEntry->content = ENTRY_SPRITE_COPY;
        curEntry->stringFlags = 0;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 22: /* string_entry2 (deferred text — marker for dynamic string) */
        curEntry->content = ENTRY_STRING;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = 0xFFFFFFFF;
        /* Same validation as case 8 */
        if (curEntry->fg != 0 && curEntry->fg < 256) {
            curEntry->fg = 0xFFFFFFFF;
        }
        goto convert_menu_switch;

    default:
        /* Should not happen — fall through */
        goto convert_menu_switch;
    }

finish_menu:
    /* Store numEntries */
    {
        Menu *menu = (Menu *)menuBase;
        MenuEntry *entryIter;
        int16_t i;

        menu->numEntries = entryCount;

        /* Post-process: resolve deferred string entries (fg == 0xFFFFFFFF) */
        entryIter = (MenuEntry *)(menuBase + MENU_HEADER_SIZE);
        for (i = (int16_t)entryCount - 1; i >= 0; i--) {
            if (entryIter->content == ENTRY_STRING && entryIter->fg == 0xFFFFFFFF) {
                /* Allocate buffer space for dynamic menu text */
                entryIter->fg = (uintptr_t)a1;
                /* Initialize buffer head to 0 (empty string). The original
                 * Amiga asm wrote a literal "STDMENUTEXT\0" debug marker
                 * here (four `move.l #'STDM',(a0)+` instructions). Faithful
                 * port reproduced that, but in scenarios where downstream
                 * init code doesn't populate the buffer (e.g. fresh career
                 * with no completed-season data in the management record
                 * menu), the placeholder text shows through to the user as
                 * "STDMENUTEXT" — not a bug-class we want surfaced as UI.
                 * Empty-init removes the placeholder while keeping the
                 * buffer reserved for downstream writers. */
                a1[0] = 0;
                a1 += 0x46;
            }
            entryIter = (MenuEntry *)((uint8_t *)entryIter + MENUENTRY_STRIDE);
        }

        menu->endOfMenuPtr = (uintptr_t)a1;
        _menuFreeSpace = (uintptr_t)_diyLeagueScratchBuffer - (uintptr_t)a1;
        _menuDataOffset = (uintptr_t)a1 - (uintptr_t)_currentMenu;

        /* Anti-tamper check */
        {
            uint32_t cookie = _irqCookieObfuscated ^ 0xCFD1F8C5;
            if (cookie != 0x1722) {
                //loc_1215BC();
                return;
            }
        }
    }
}

/* ================================================================
 * DrawMenuPanelBackground
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuPanelBackground(void)
{
    if (_forceDrawTransparentMenuItems != 0)
        DrawMenuItemBackground(7, 24, 36, 304, 200);
}

/* ================================================================
 * DrawSelectedMenuItemFrame
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
void DrawSelectedMenuItemFrame(void)
{
    Menu *menu = (Menu *)_currentMenu;
    MenuEntry *sel = menu->selectedEntry;
    uint16_t w, h, color;

    if (sel == (MenuEntry *)0)
        return;

    w = sel->dwWidth;
    h = sel->dwHeight;
    if (h == 0 && w == 0)
        return;

    color = _kColorTableShine[(_menuCursorFrame & 14) >> 1];
    DrawMenuItemInnerFrame(color, sel->x, sel->y, w, h);
}

/* ================================================================
 * DrawMenu
 * ================================================================ */
#ifdef SWOS_AMIGA_NETPLAY
static void need_drawn(const Menu *menu);
#endif
__attribute__((used, externally_visible, noinline))
/* The main menu is up: the one in _swosMainMenu's buffer -- what a mod's replacement of it is
 * shown from too -- whatever its onInit (a mod's replacement names its own). */
int32_t Menu_IsMainMenu(void)
{
    extern const void *MenuData_MainMenu(void);
    const Menu *menu = (const Menu *)_currentMenu;
    return _currentMenuPtr == (uintptr_t)MenuData_MainMenu() || menu->onInit == (MenuVoidFn)SWOSMainMenuInit;
}

void DrawMenu(void)
{
    Menu *menu = (Menu *)_currentMenu;
    MenuEntry *entry;
    int16_t i, count;
    MenuVoidFn onDrawPtr;

    _menuStatus = 0;
    _menuTextBlinkCounter = 0;
    /* Widescreen: center all menu drawing. Set once here; every partial redraw
     * (CallDrawMenuItem, DrawMultipleItems, selector, custom callbacks, ...)
     * inherits it. The in-match game loop resets it to 0 for the world. */
#if defined(AGA) && !defined(SWOS_SDL_BUILD)
    /* AGA FMODE widen (PLANE_STRIDE 44->52) left the whole menu FOREGROUND 16px
     * (= AGA_MENU_FG_SHIFT_BYTES*8) left of the stock/OCS item position -- verified
     * pixel-for-pixel against a real OCS capture (the entry boxes AND the logo
     * sprite are uniformly offset). _menu_draw_x_offset is a BYTE offset added to
     * the frontbuffer base by FillRectangle (entry boxes), the glyph blit (text),
     * AND the sprite blit (the logo is MENU_CMD_SPRITE_FG sprite 224) -- but NOT by
     * BlitterCopyPanelToScreen2, so the background stays full-screen. Nudging it 2
     * bytes right realigns the foreground with OCS without touching the backdrop
     * (no left black strip). */
    enum { AGA_MENU_FG_SHIFT_BYTES = 2 };
    _menu_draw_x_offset = WIDE_MARGIN + AGA_MENU_FG_SHIFT_BYTES;
#else
    _menu_draw_x_offset = WIDE_MARGIN;
#endif

    BlitterCopyPanelToScreen2();
    DrawMenuPanelBackground();

    /* Clear all alreadyDrawn flags */
    count = (int16_t)menu->numEntries;
    entry = (MenuEntry *)_menuEntries;
    for (i = 0; i < count; i++) {
        entry->alreadyDrawn = 0;
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }

    /* Call onDraw callback if present */
    onDrawPtr = menu->onDraw;
    if (onDrawPtr != 0) {
        CallMenuCallback((void *)onDrawPtr);
    }
#ifdef SWOS_SDL_BUILD
    { extern void MenuExtras_BeforeDraw(void); MenuExtras_BeforeDraw(); }   /* (a JSON menu's description line) */
#endif

    /* Draw all entries (centered via the persistent _menu_draw_x_offset). */
#ifdef SWOS_SDL_BUILD
    MenuTextFit_Sweep();                /* (SWOS_TEXT_FIT=1 only: measures, then quits) */
    s_ovTexts = 0;
    s_ovCollect = menu_overlap_on();
    if (s_ovCollect)
        menu_overlap_widths();
#endif
#ifdef SWOS_SDL_BUILD
    { extern void ModHooks_MenuDrawBegin(void); ModHooks_MenuDrawBegin(); }  /* (the whole menu again) */
#endif
    entry = (MenuEntry *)_menuEntries;
    count = (int16_t)menu->numEntries;
    for (i = 0; i < count; i++) {
        DrawMenuItem(entry);
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }
    /* DOS DrawMenu draws the selection frame before it flips; with the whole menu
     * redrawn every frame, nothing else would. */
    if (s_menuFlags & MENU_FLAG_DOS_REDRAW)
        DrawSelectedMenuItemFrame();
#ifdef SWOS_SDL_BUILD
    if (menu_overlap_on()) {
        menu_overlap_check();
        s_ovCollect = 0;
    }
#endif

    /* Which build is this? Every tester report used to open with that question,
     * unanswerable after the fact -- and one macOS report cost a session because
     * the binary predated the fix it was testing. The main menu's bottom strip is
     * the one place reliably empty on both targets, so a screenshot of it answers
     * the question by itself (build_info.h; also in the window title, SWOS.log and
     * --version). Drawn after the entries so nothing paints over it, and inside
     * DrawMenu so it inherits the widescreen centering offset.
     *
     * The menu is identified by its onInit rather than by comparing against
     * _swosMainMenu: menu_data.h cannot be included here, because it declares
     * STR_COLOR_MASK / STR_FLAGS_MASK / YELLOW_GREEN_BLACK_15 as enum constants
     * while menu_system.h defines the same three names as macros, so the two
     * headers cannot meet in one translation unit. */
    if (Menu_IsMainMenu())
        DrawMenuText(4, 256, 7, (uint8_t *)Build_ScreenText(),
                     (uint8_t *)_charTables[0]);   /* [0] = the small font */

#ifdef SWOS_SDL_BUILD
    { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }       /* (a JSON menu's images) */
#endif
    { extern void ModHooks_MenuDrawn(void); ModHooks_MenuDrawn(); }   /* (a mod's menu overlay) */
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#ifdef SWOS_AMIGA_NETPLAY
    need_drawn(menu);
#endif
}

/* ================================================================
 * UpdateBlinkingMenuText
 * ================================================================ */
__attribute__((used, externally_visible))
void UpdateBlinkingMenuText(void)
{
    Menu *menu = (Menu *)_currentMenu;
    int16_t d6, d5, d7, i;
    MenuEntry *entry;
    uint16_t counter;

    _menuTextBlinkCounter = (_menuTextBlinkCounter + 1) & 0x1F;
    counter = _menuTextBlinkCounter;

    for (d6 = 1; d6 >= 0; d6--) {
        d5 = 0;
        d7 = (int16_t)menu->numEntries;
        entry = (MenuEntry *)_menuEntries;

        for (i = 0; i < d7; i++) {
            if (entry->content != NO_FOREGROUND) {
                uint16_t flags = entry->stringFlags;
                if (flags & (1 << 13)) {
                    if (counter == 0) {
                        DrawMenuBackWithCheck(entry);
                        DrawMenuItem(entry);
                        d5++;
                    } else if (counter == 24) {
                        uint16_t savedContent = entry->content;
                        entry->content = 0;
                        DrawMenuBackWithCheck(entry);
                        DrawMenuItem(entry);
                        d5++;
                        entry->content = savedContent;
                    }
                }
            }
            entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
        }

        if (d5 == 0)
            return;
#ifdef SWOS_SDL_BUILD
        { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }     /* (as CallDrawMenuItem) */
#endif
        WaitForVSync();
    }
}

/* ================================================================
 * MenuCheckControls
 * ================================================================ */
__attribute__((used, externally_visible))
void MenuCheckControls(void)
{
    uint16_t d2;

    GetKey();

    d2 = _lastFrameTicks;

    if (_fireCounter > 0)
        _fireCounter = 0;

    if (_player1ClearFlag) {
        _pl1Fire = 0;
        _shortFire = 0;
        _fire = 0;
        _left = 0;
        _right = 0;
        _up = 0;
        _down = 0;
        _menuControlsDirection = -1;
        _menuControlsDirection2 = -1;
    } else {
        Player1StatusProc();

        if (_pl1FireCounter != 0) {
            _fireCounter = _pl1FireCounter;
            if (_pl1FireCounter > 0)
                _pl1FireCounter = 0;
        }

        if (_pl1Fire == 0) {
            if ((_allowShorterMenuItemsWithFrames & 0xFFFF) != 0) {
                _pl1SkipFireCounter++;
                _pl1Fire = ((uint8_t)_pl1SkipFireCounter) & 1;
            }
            if ((_allowShorterMenuItemsWithFrames >> 16) != 0) {
                _pl1Fire = 1;
            }
        }

        _shortFire = (uint16_t)_pl1ShortFire;
        _fire = (uint16_t)_pl1Fire;
        _left = _pl1Left;
        _right = _pl1Right;
        _up = _pl1Up;
        _down = _pl1Down;
        _menuControlsDirection = _pl1Direction;
        _menuControlsDirection2 = _pl1Direction;
    }

    _pl2Fire = 0;

    if (!_player2ClearFlag && _twoPlayers) {
        Player2StatusProc();

        if (_pl2FireCounter != 0) {
            _fireCounter = _pl2FireCounter;
            if (_pl2FireCounter > 0)
                _pl2FireCounter = 0;
        }

        if (_pl2Fire == 0 && _pl2SkipFireCounter != 0) {
            _pl2Fire = 1;
        }

        _shortFire |= (uint16_t)_pl2ShortFire;
        _fire |= (uint16_t)_pl2Fire;
        _left |= _pl2Left;
        _right |= _pl2Right;
        _up |= _pl2Up;
        _down |= _pl2Down;

        if (_pl1Direction < 0) {
            _menuControlsDirection = _pl2Direction;
            _menuControlsDirection2 = _pl2Direction;
        }
    }

    if (_fireResetFlag) {
        if (_fire == 0)
            _fireResetFlag = 0;
        else {
            _fire = 0;
            _shortFire = 0;
        }
    }

    if (_shortFire != 0) {
        _longFireTime = 0;
        _longFireFlag = 0;
    } else if (_fire != 0) {
        _longFireTime += d2;
        if (_longFireTime >= 0x18) {
            _longFireTime = 0x10;
            _longFireFlag++;
            _shortFire = 1;
        }
    }

    {
        int16_t curDir = _menuControlsDirection;
        uint16_t threshold = (_fire != 0) ? 0x18 : 0x0C;
        uint16_t resetVal = (_fire != 0) ? 0x10 : 8;

        if (curDir == _lastControls) {
            _controlsHeldTimer += d2;
            if (_controlsHeldTimer >= threshold) {
                _controlsHeldTimer = resetVal;
                _menuControlsDirection = curDir;
            } else {
                _menuControlsDirection = -1;
            }
        } else {
            _controlsHeldTimer = 0;
            _lastControls = curDir;
        }
    }

    if (_fire == 0 && _menuControlsDirection < 0) {
        uint16_t key = _currentKey;
        if (key == 0x10) {
            _menuControlsDirection = 0;
        } else if (key == 0x12) {
            _menuControlsDirection = 2;
        } else if (key == 0x11) {
            _menuControlsDirection = 4;
        } else if (key == 0x13) {
            _menuControlsDirection = 6;
        } else if (key == 0x0D) {
            _shortFire = 1;
            _fire = 1;
        }
    }
}

/* ================================================================
 * MenuInputInjectPoint — STABLE breakpoint anchor for the test harness.
 *
 * Called from MenuProc immediately after MenuCheckControls() (which sets the
 * frame's input globals) and before the d7/onSelect dispatch. The harness breaks
 * on this SYMBOL to inject menu input — robust to line-number shifts, unlike the
 * old hardcoded `menu_system.c:<line>` breakpoint which silently broke whenever
 * code above it moved. The empty asm-with-memory-clobber keeps the call from
 * being optimized away; cost is one no-op call per menu frame.
 * See scripts/swos_plugin.py (MENU_INJECT_SYMBOL).
 * ================================================================ */
/* The season-end SPACE latch, for the career autopilot (src/career_autopilot.c). */
void MenuSystem_LatchSeasonSkip(void)
{
    s_seasonSkipLatched = 1;
}

__attribute__((used, externally_visible, noinline))
void MenuInputInjectPoint(void)
{
    __asm__ volatile("" ::: "memory");
}

/* Menu_PressSelected: the selected entry pressed in this frame, as a short fire on it -- set after the
 * frame's controls are read (MenuProc), which would otherwise take it back. For a key that stands for
 * a button (the lobby's TAB: its chat field), the entry's own handler run as fire runs it, once the
 * whole menu is drawn. */
static int32_t s_pressSelected;
void Menu_PressSelected(void) { s_pressSelected = 1; }

#ifdef SWOS_AMIGA_NETPLAY
/* A dos_redraw menu on the Amiga (the online ones). The whole menu every frame is 160 ms of blits: a
 * press was missed, the other player's packets waited. So onDraw runs every frame and only the entries
 * it changed are drawn, with what they lie on. */
enum { NEED_ENTRIES = 64 };
static uint32_t  s_needSum[NEED_ENTRIES];
static uintptr_t s_needMenu;            /* the menu those sums are of; 0: draw it all */

static uint32_t entry_sum(const MenuEntry *e)
{
    const uint8_t *p = (const uint8_t *)e;
    uint32_t h = 2166136261u;
    for (uint32_t i = 2; i < sizeof *e; i++)    /* (not alreadyDrawn) */
        h = (h ^ p[i]) * 16777619u;
    if (e->content == ENTRY_STRING && e->fg)
        for (p = (const uint8_t *)e->fg; *p; p++)
            h = (h ^ *p) * 16777619u;
    return h;
}

static void need_drawn(const Menu *menu)        /* the whole menu has just been drawn */
{
    s_needMenu = menu->numEntries <= NEED_ENTRIES ? _currentMenuPtr : 0;
    for (int32_t i = 0; s_needMenu && i < menu->numEntries; i++)
        s_needSum[i] = entry_sum(&_menuEntries[i]);
}

static int32_t entries_meet(const MenuEntry *a, const MenuEntry *b)
{
    return a->x < b->x + b->dwWidth && b->x < a->x + a->dwWidth &&
           a->y < b->y + b->dwHeight && b->y < a->y + a->dwHeight;
}

/* The backdrop is seen where it is: a text without a box, or an entry just made invisible, whose box is
 * still on the screen (a button that went stayed there, pressed by nobody). */
static int32_t is_bare(const MenuEntry *e) { return e->background == NO_BACKGROUND || e->isInvisible; }

static int32_t draw_by_need(void)               /* 0: the whole menu is wanted */
{
    const Menu *menu = (const Menu *)_currentMenu;
    uint8_t draw[NEED_ENTRIES] = { 0 };
    int32_t any = 0, n, i, j;

    if (_menuStatus != 0 || s_needMenu == 0 || s_needMenu != _currentMenuPtr)
        return 0;
    if (menu->onDraw)
        CallMenuCallback((void *)menu->onDraw);
    if (_menuStatus != 0 || s_needMenu != _currentMenuPtr)      /* (it showed another menu) */
        return 0;
    n = menu->numEntries;
    for (i = 0; i < n; i++) {
        const uint32_t h = entry_sum(&_menuEntries[i]);
        if (h == s_needSum[i])
            continue;
        s_needSum[i] = h;
        draw[i] = 1;
        any = 1;
    }
    if (!any)
        return 1;
    for (i = n - 1; i >= 0; i--)                /* what a bare text lies on, or a box now gone */
        for (j = 0; j < i && draw[i] && is_bare(&_menuEntries[i]); j++)
            if (_menuEntries[j].background != NO_BACKGROUND && entries_meet(&_menuEntries[i], &_menuEntries[j]))
                draw[j] = 1;
    for (i = 0; i < n; i++)                     /* what lies on a box drawn again */
        for (j = i + 1; j < n && draw[i] && _menuEntries[i].background != NO_BACKGROUND; j++)
            if (entries_meet(&_menuEntries[i], &_menuEntries[j]))
                draw[j] = 1;
    for (int32_t buffer = 0; buffer < 2; buffer++) {
        for (i = 0; i < n; i++) {
            MenuEntry *e = &_menuEntries[i];
            if (!draw[i])
                continue;
            if (is_bare(e) && e->dwWidth && e->dwHeight)
                DrawMenuItemBackgroundMasked(e->x, e->y, e->dwWidth, e->dwHeight);
            DrawMenuItem(e);
        }
        WaitForVSync();
    }
    return 1;
}
#endif

/* ================================================================
 * MenuProc
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
void MenuProc(void)
{
    Menu *menu;
    MenuEntry *selectedEntry;
    MenuEntryFn onSelectPtr;
    uint16_t d7;
    int16_t dir;

#ifdef SWOS_SDL_BUILD
    /* If Platform_RequestQuit flagged a quit from the SDL event pump,
     * longjmp back to FrontEndMainLoop now — short-circuits the entire
     * nested menu state machine so we don't flicker between submenus
     * as they each return and re-activate on the way out. */
    extern void Platform_CheckQuitRequest(void);
    Platform_CheckQuitRequest();
    {   /* the money sign when the game type changed: a career's own, else the default */
        extern uint16_t _gameType;
        extern void Currency_Apply(void);
        static int32_t s_gameTypeSeen = -1;
        if ((int32_t)_gameType != s_gameTypeSeen) {
            s_gameTypeSeen = (int32_t)_gameType;
            Currency_Apply();
        }
    }
#endif

    /* Drop the season-end skip latch the moment the chain ends, so the
     * next chain (e.g. start of the next season-end review) gets the
     * full per-screen dwell unless the user presses SPACE / button 2
     * again. */
    if (_seasonUpdateInProgress == 0)
        s_seasonSkipLatched = 0;

    { extern void SaveJson_MenuFrame(void); SaveJson_MenuFrame(); }  /* (a career hub's clocks: [career] exact_continuation) */

    ReadTimerDelta();

    if (_magicValue != 0x12345678) {
        _panicReasonCode = 0x9999;
        _errorMessagePtr = (char *)_aStackOverflow;
        PanicHaltLoop();
        return;
    }

    if ((_irqCookieObfuscated ^ 0xCFD1F8B3) != 0x1754)
        return;

#ifdef SWOS_AMIGA_NETPLAY
    if ((s_menuFlags & MENU_FLAG_DOS_REDRAW) && draw_by_need()) {
        DrawSelectedMenuItemFrame();
        WaitForVSync();
        _menuCursorFrame++;
    } else
#endif
    if (s_menuFlags & MENU_FLAG_DOS_REDRAW) {
        /* DOS MenuProc, which SWOS 2020's menus are written against: redraw the
         * whole menu every frame -- onDraw, every entry, the selection frame --
         * so a handler can change entries from onDraw without redrawing them
         * itself. DrawMenu presents the frame. */
        _menuCursorFrame++;
        DrawMenu();
    } else {
        if (_menuStatus == 0) {
            DrawSelectedMenuItemFrame();
#ifdef SWOS_SDL_BUILD
            { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }       /* (its images, every frame) */
#endif
            { extern void ModHooks_MenuDrawn(void); ModHooks_MenuDrawn(); }   /* (a mod's menu overlay) */
            WaitForVSync();
        }

        _menuCursorFrame++;

        if (_menuStatus != 0)
            DrawMenu();
    }

    if (_menuFade != 0) {
        FadeIn();
        _menuFade = 0;
    }

    UpdateBlinkingMenuText();
    MenuCheckControls();
    if (s_pressSelected) {              /* (Menu_PressSelected) */
        s_pressSelected = 0;
        _shortFire = 1;
    }
    MenuInputInjectPoint();   /* stable harness input-injection anchor — break here by SYMBOL */
#ifdef SWOS_SDL_BUILD
    { extern void MenuMouse_Frame(void); MenuMouse_Frame(); }            /* the mouse (menu_mouse.c) */
    { extern void CareerAutopilot_Tick(void); CareerAutopilot_Tick(); }  /* --career-golden */
    { extern void ModMatch_TestFriendlyTick(void); ModMatch_TestFriendlyTick(); }  /* SWOS_TEST_FRIENDLY */
    { extern void SettingsMenus_MenuFrame(void); SettingsMenus_MenuFrame(); }  /* F6 quick save (settings_menus.c) */
#endif
    {   /* a shirt number's box, while lit: the controls are its (shirt_edit.c: EDIT CUSTOM TEAMS,
         * a career's squad screen) */
        extern int32_t ShirtEdit_Frame(void);
        if (ShirtEdit_Frame())
            return;
    }

    menu = (Menu *)_currentMenu;
    selectedEntry = menu->selectedEntry;
    _controlMask = 0;

    onSelectPtr = selectedEntry->onSelect;
    if (onSelectPtr == 0)
        goto no_event_or_done;

    d7 = 0;
    if (_shortFire) d7 |= (1 << 5);
    if (_fire)      d7 |= (1 << 0);
    if (_left)      d7 |= (1 << 1);
    if (_right)     d7 |= (1 << 2);
    if (_up)        d7 |= (1 << 3);
    if (_down)      d7 |= (1 << 4);

    dir = _menuControlsDirection;
    if (dir >= 0) {
        uint16_t diagIdx = (uint16_t)dir >> 1;
        switch (diagIdx) {
        case 0: d7 |= (1 << 8); break;
        case 1: d7 |= (1 << 7); break;
        case 2: d7 |= (1 << 9); break;
        case 3: d7 |= (1 << 6); break;
        }
    }

    {
        int ord = swos_autoskip_entry_ordinal((void *)selectedEntry, _menuEntries);
        SWOS_AUTOSKIP_LOG("MenuProc: dispatch entry=%d ctrlMask=0x%04x d7=0x%04x onSelect=%p "
                          "(short-circuit=%s)",
                          ord,
                          (unsigned)selectedEntry->controlMask,
                          (unsigned)d7,
                          (void *)(uintptr_t)onSelectPtr,
                          selectedEntry->controlMask == 0xFFFF ? "yes" : "no");
    }

    if (d7 != 0)
        HLOG("dispatch-try mask=0x%04x d7=0x%04x onSelect=%p\n",
             (unsigned)selectedEntry->controlMask, (unsigned)d7, (void *)(uintptr_t)onSelectPtr);

    if (selectedEntry->controlMask != 0xFFFF) {
        d7 &= selectedEntry->controlMask;
        if (d7 == 0) {
            SWOS_AUTOSKIP_LOG("MenuProc: skipping onSelect (d7 & mask == 0)");
            goto no_event_or_done;
        }
    } else if (_seasonUpdateInProgress != 0) {
        /* Hold the menu visible for ~1 s so the user can read each
         * cup/league result during a season transition. Without this the
         * controlMask=0xFFFF entry fires on iteration 1 and the chain
         * flashes by in milliseconds — see Amiga visual reference.
         *
         * SPACE / second controller button latches s_seasonSkipLatched,
         * draining the hold counter for THIS menu AND every remaining menu
         * in the chain. The latch clears the next time seasonUpdateInProgress
         * drops to 0 (see top of MenuProc), so a single press skips the whole
         * sequence without the user having to hold the button. */
#ifdef SWOS_SDL_BUILD
        if (_pauseSkipRequested)
            s_seasonSkipLatched = 1;
#else
        /* Amiga: SPACE is post-LUT 0x20 in currentKey (NOT the raw 0x40 in
         * keyIn). MenuCheckControls already called GetKey() this frame, so
         * currentKey reflects the latest key. */
        if (_currentKey == 0x20)
            s_seasonSkipLatched = 1;
#endif
        if (s_seasonSkipLatched) {
            s_seasonUpdateHoldCounter = SEASON_UPDATE_MENU_HOLD_FRAMES;
        } else if (s_seasonUpdateHoldCounter < SEASON_UPDATE_MENU_HOLD_FRAMES) {
            s_seasonUpdateHoldCounter++;
            SWOS_AUTOSKIP_LOG("MenuProc: holding (counter=%u/%u)",
                              (unsigned)s_seasonUpdateHoldCounter,
                              (unsigned)SEASON_UPDATE_MENU_HOLD_FRAMES);
            goto no_event_or_done;
        }
    }

    _controlMask = d7;
    SWOS_AUTOSKIP_LOG("MenuProc: -> CallMenuOnSelect (exitMenu before=%u)", (unsigned)_exitMenu);
    /* Original asm MenuProc kept a5 = selectedEntry when calling onSelect.
       Many callbacks (SelectTeamsCommon, SelectLeaguesCommon etc.) read a5
       to get the entry's ordinal and string pointer. */
    CallMenuOnSelect((void *)onSelectPtr, (void *)selectedEntry);
    SWOS_AUTOSKIP_LOG("MenuProc: <- CallMenuOnSelect (exitMenu after=%u)", (unsigned)_exitMenu);

no_event_or_done:
#ifdef SWOS_SDL_BUILD
    /* Menu navigation log: every direction the menu sees, what it walked through and
     * where the cursor ended up -- for a cursor that will not move on one machine
     * and moves on every other (the log-in screen, 2026-09-24). ON by default in a
     * TESTER build, so a tester only has to run the game and send SWOS.log -- no
     * environment variables to set; a line is written only when a direction is
     * pressed. SWOS_MENU_NAV_LOG=0/1 overrides either way. Ordinals are the menu
     * JSON's item numbers. */
    static int8_t s_navLog = -1;
    if (s_navLog < 0) {
        const char *v = getenv("SWOS_MENU_NAV_LOG");
#ifdef SWOS_TEST_RULES      /* a tester build (include/test_rules.h) */
        s_navLog = v ? (v[0] != '0') : 1;
#else
        s_navLog = v ? (v[0] != '0') : 0;
#endif
    }
    if (s_navLog && (_menuControlsDirection >= 0 || _pl1Direction >= 0 || (_twoPlayers && _pl2Direction >= 0) ||
                     (_currentKey >= 0x10 && _currentKey <= 0x13)))
        fprintf(stderr, "[menu-nav] on #%u: dir=%d fire=%u (pl1 dir=%d fire=%u, pl2 dir=%d fire=%u, "
                        "two=%u, key=0x%02x)%s\n", (unsigned)selectedEntry->ordinal,
                (int)_menuControlsDirection, (unsigned)_fire, (int)_pl1Direction,
                (unsigned)_pl1Fire, (int)_pl2Direction, (unsigned)_pl2Fire, (unsigned)_twoPlayers,
                (unsigned)_currentKey, _fire ? " -- fire held, not moving" : "");
#endif
    if (_fire != 0)
        return;

    dir = _menuControlsDirection;
    if (dir < 0)
        return;
    if ((dir == 0 || dir == 4) && MenuSystem_ScrollAtEdge(dir == 4))
        return;                             /* (the list moved under the cursor) */

    {
        uint16_t dirIdx = (uint16_t)dir & 6;
        uint16_t fieldOff = _nextEntryDirectionOffsets[dirIdx >> 1];
        uint8_t *navBase = (uint8_t *)selectedEntry;
        int8_t navOrd;

        navOrd = *((int8_t *)(navBase + 8 + fieldOff));
#ifdef SWOS_SDL_BUILD
        if (s_navLog)
            fprintf(stderr, "[menu-nav]   #%u dir %u -> %d%s\n", (unsigned)selectedEntry->ordinal,
                    (unsigned)dirIdx, (int)navOrd, navOrd == -1 ? " (no link: stays)" : "");
#endif
        if (navOrd == -1)
            return;

        for (;;) {
            MenuEntry *cand = CalcMenuEntryAddress((uint16_t)(uint8_t)navOrd);

#ifdef SWOS_SDL_BUILD
            if (s_navLog)
                fprintf(stderr, "[menu-nav]   #%d%s%s\n", (int)navOrd,
                        cand->isInvisible ? " invisible" : "", cand->isDisabled ? " disabled" : "");
#endif
            if (cand->isDisabled == 0 && cand->isInvisible == 0) {
                menu->selectedEntry = cand;
#ifdef SWOS_SDL_BUILD
                if (s_navLog)
                    fprintf(stderr, "[menu-nav]   moved to #%u\n", (unsigned)cand->ordinal);
#endif
                if (selectedEntry->background == NO_BACKGROUND)
                    DrawMenu();
                else
                    CallDrawMenuItem(selectedEntry);
                return;
            }

            {
                int8_t dirField = *((int8_t *)((uint8_t *)cand + 12 + fieldOff));
                if (dirField == -1) {
                    navOrd = *((int8_t *)((uint8_t *)cand + 8 + fieldOff));
#ifdef SWOS_SDL_BUILD
                    if (s_navLog && navOrd == -1)
                        fprintf(stderr, "[menu-nav]   dead end: stays on #%u\n",
                                (unsigned)selectedEntry->ordinal);
#endif
                    if (navOrd == -1)
                        return;
                    continue;
                }
                navOrd = *((int8_t *)((uint8_t *)cand + 16 + fieldOff));
                fieldOff = (uint16_t)(uint8_t)dirField;
            }
        }
    }
}

/* A list's edge, scrolled through by the cursor (the user's wish, 2026-12-04; the Xbox's triggers did
 * it first, menu_mouse.c): on the row beside a list's scroll arrow -- its last row going down, its
 * first going up -- the direction presses the arrow instead, while that still moves the list; once
 * it no longer does, the cursor goes on as ever (to EXIT, say). So a stick or the cursor keys scroll
 * a list, not only the arrows themselves. */
static uint32_t menu_shown_hash(void)
{
    const Menu *menu = (const Menu *)_currentMenu;
    uint32_t h = 2166136261u;
#define MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        MIX(e->isInvisible);
        MIX(e->isDisabled);
        MIX(e->content);
        if ((e->content == ENTRY_STRING || e->content == ENTRY_MULTI_LINE_TEXT) && e->fg) {
            for (const char *t = (const char *)(uintptr_t)e->fg; *t; t++)
                MIX((uint8_t)*t);
        } else {
            MIX(e->fg);
        }
    }
#undef MIX
    return h;
}

/* The screen's visible scroll arrow, up (sprite 183) or down (184): NULL for none. */
static MenuEntry *scroll_arrow(int down)
{
    for (uint16_t i = 0; i < ((const Menu *)_currentMenu)->numEntries; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        if (!e->isInvisible && !e->isDisabled && e->onSelect && e->content == ENTRY_SPRITE2 &&
            e->fgSpriteIdx == (down ? 184 : 183))
            return e;
    }
    return NULL;
}

int MenuSystem_ScrollAtEdge(int down)
{
    const Menu *menu = (const Menu *)_currentMenu;
    const MenuEntry *cur = menu->selectedEntry;
#ifdef SWOS_SDL_BUILD
    {   /* (the replays' arrows are above and below their lists: replays_menu.c) */
        extern int32_t ReplaysMenu_ScrollAtEdge(int32_t down);
        if (ReplaysMenu_ScrollAtEdge(down)) {
            DrawMenu();
            return 1;
        }
    }
#endif
    MenuEntry *a = scroll_arrow(down);
    if (!a || !cur || !(cur == a || ((int)cur->x < (int)a->x && (int)cur->y < (int)a->y + (int)a->dwHeight &&
                                     (int)a->y < (int)cur->y + (int)cur->dwHeight)))
        return 0;
    const uint32_t before = menu_shown_hash();
    const uint16_t mask = _controlMask;
    _controlMask = (1u << 5) | 1u;          /* (a fire on it, as a press) */
    CallMenuOnSelect((void *)(uintptr_t)a->onSelect, (void *)a);
    _controlMask = mask;
    if (menu_shown_hash() == before)
        return 0;
    DrawMenu();
    return 1;
}

/* ================================================================
 * ActivateMenu
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
void ActivateMenu(uint8_t *packedMenu)
{
    Menu *menu;
    uintptr_t selEntryVal;
    MenuVoidFn onInitPtr;

    _currentMenuPtr = (uintptr_t)packedMenu;
    s_seasonUpdateHoldCounter = 0;

    UnpackMenu(packedMenu, _currentMenu);

    menu = (Menu *)_currentMenu;
    /* The unpacker may write either an ordinal (0..65535) or a real
     * pointer into this slot; resolve ordinals via CalcMenuEntryAddress
     * before any consumer reads it as a MenuEntry *. */
    selEntryVal = (uintptr_t)menu->selectedEntry;

    if (selEntryVal <= 0xFFFF) {
        menu->selectedEntry = CalcMenuEntryAddress((uint16_t)selEntryVal);
    }

    onInitPtr = menu->onInit;
    HLOG("ActivateMenu onInit=%p\n", (void *)onInitPtr);
    if (onInitPtr != 0) {
        CallMenuCallback((void *)onInitPtr);
    }
    if (_exitMenu != 0)
        return;

    DrawMenu();
}

/* ================================================================
 * ShowMenu
 * ================================================================ */
__attribute__((used, externally_visible))
void ShowMenu(uint8_t *packedMenu)
{
    /* If a quit was already requested, skip rendering this menu entirely
     * and propagate exitMenu = 1 to any outer ShowMenu still on the
     * stack. Without this, a click on the SDL window's X (or any path
     * that sets _quitToDos) only exits the innermost menu — the outer
     * loop then re-enters its own MenuProc and the user sees every
     * pending menu in the nested chain flash by one at a time before
     * the program actually exits. The same cascade is also visible on
     * the season-transition path where multiple cup result menus
     * stack up. */
    if (_quitToDos) {
        SWOS_AUTOSKIP_LOG("ShowMenu: SKIPPED packedMenu=%p (%s) — _quitToDos set",
                          packedMenu, swos_autoskip_menu_name(packedMenu));
        _exitMenu = 1;
        return;
    }

    Menu *menu = (Menu *)_currentMenu;
    /* volatile as safety: CallMenuCallback saves/restores all regs around asm
       callbacks, but keep volatile in case any callback path is missed. */
    /* Save+restore as MenuEntry * (the new struct field type). */
    MenuEntry * volatile oldSelectedEntry = menu->selectedEntry;
    volatile uintptr_t oldPackedMenu = _currentMenuPtr;

    _menuStatus = 0;
    _exitMenu = 0;

    SWOS_AUTOSKIP_LOG("ShowMenu: ENTER packedMenu=%p (%s)", packedMenu,
                      swos_autoskip_menu_name(packedMenu));
    ActivateMenu(packedMenu);
    SWOS_AUTOSKIP_LOG("ShowMenu: post-Activate exitMenu=%u", (unsigned)_exitMenu);

    if (_exitMenu == 0) {
#ifdef SWOS_DEBUG_AUTOSKIP
        unsigned proc_iters = 0;
#endif
        do {
#ifdef SWOS_SDL_BUILD
            {   /* the window went to a display of another shape: this menu at its width */
                extern int Video_ApplyDisplayChange(void);
                if (Video_ApplyDisplayChange())
                    DrawMenu();
            }
#endif
            MenuProc();
#ifdef SWOS_DEBUG_AUTOSKIP
            proc_iters++;
            if (proc_iters <= 3 || proc_iters == 50 || proc_iters == 200 || proc_iters % 1000 == 0) {
                Menu *m = (Menu *)_currentMenu;
                int ord = swos_autoskip_entry_ordinal((void *)m->selectedEntry, _menuEntries);
                SWOS_AUTOSKIP_LOG("  proc iter=%u exitMenu=%u sel=%d fire=%u shortFire=%u",
                                  proc_iters, (unsigned)_exitMenu, ord,
                                  (unsigned)_fire, (unsigned)_shortFire);
            }
#endif
        } while (_exitMenu == 0);
    }
    SWOS_AUTOSKIP_LOG("ShowMenu: loop exited exitMenu=%u", (unsigned)_exitMenu);

    _menuStatus = 1;
    /* Don't clear exitMenu if quit propagation is in flight — leave it
     * set so the outer ShowMenu's `while (exitMenu == 0)` exits too. */
    if (!_quitToDos)
        _exitMenu = 0;

    RestorePreviousMenu(oldSelectedEntry, (uint8_t *)oldPackedMenu);
}

/* ================================================================
 * RestorePreviousMenu
 * ================================================================ */
__attribute__((used, externally_visible))
void RestorePreviousMenu(MenuEntry *oldSelectedEntry, uint8_t *oldPackedMenu)
{
    Menu *menu;
    MenuVoidFn afterDrawPtr;

    _currentMenuPtr = (uintptr_t)oldPackedMenu;

    /* Arcade mode calls ShowMenu (e.g. the stadium menu) without ever entering
     * the front-end menu stack, so there is no previously-active menu to restore
     * to — _currentMenuPtr was 0 on entry. There's nothing to unpack; just return.
     * Normal play always has an active menu here, so oldPackedMenu is never NULL
     * on that path. */
    if (oldPackedMenu == 0)
        return;

    UnpackMenu(oldPackedMenu, _currentMenu);

    menu = (Menu *)_currentMenu;
    menu->selectedEntry = oldSelectedEntry;

    afterDrawPtr = menu->afterDraw;
    if (afterDrawPtr != 0) {
        CallMenuCallback((void *)afterDrawPtr);
    }
}

/* ================================================================
 * BlitMaskedRectAltToFront  (SWOS2.s line 40901)
 *
 * Copies a rectangle from the alt frontbuffer to the main frontbuffer
 * using masked row operations. Just shuffles registers and calls
 * RectRowMaskedApplyScreenOffset.
 *
 * Asm register convention:
 *   in:  d1=x, d2=y, d3=w, d4=h
 *   uses: frontbufferBaseAltPtr (src), frontbufferBasePtr (dst)
 * ================================================================ */
__attribute__((used, externally_visible))
void BlitMaskedRectAltToFront(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    extern volatile uintptr_t _frontbufferBaseAltPtr;
    /* Widescreen: the items were drawn centered (x + _menu_draw_x_offset via the
     * base-shifted primitives), so sync the SAME region between the two buffers.
     * Without this the rect copies the un-offset region and leaves stale/garbage
     * exactly where the centered items are (corrupt menu element). 0 if not widescreen. */
    RectRowMaskedApplyScreenOffset((uint16_t)(x + MENU_DRAW_X_OFFSET_PX), y, w, h,
                                    (uint8_t *)_frontbufferBaseAltPtr, (uint8_t *)_frontbufferBasePtr);
}

/* ================================================================
 * DrawMenuItemsFromList  (SWOS2.s line 41359)
 *
 * Two-pass draw of menu items from a list of ordinals:
 * Pass 1: draw backgrounds for visible entries
 * Pass 2: draw full items
 *
 * Asm register convention:
 *   in:  a0 = pointer to int16_t list terminated by negative value
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemsFromList(const int16_t *list)
{
    const int16_t *iter;
    int16_t ordinal;
    MenuEntry *entry;

    /* Pass 1: draw backgrounds */
    iter = list;
    for (;;) {
        ordinal = *iter++;
        if (ordinal < 0)
            break;
        entry = CalcMenuEntryAddress((uint16_t)ordinal);
        if (entry->isInvisible != 0) {
            DrawMenuBackWithCheck(entry);
        }
    }

    /* Pass 2: draw items */
    iter = list;
    for (;;) {
        ordinal = *iter++;
        if (ordinal < 0)
            break;
        entry = CalcMenuEntryAddress((uint16_t)ordinal);
        DrawMenuItem(entry);
    }
}

/* ================================================================
 * DrawMultipleItems  (SWOS2.s line 41421)
 *
 * Draws multiple consecutive menu entries: first all backgrounds
 * via DrawBackAllItems, then each item via DrawMenuItem.
 *
 * Asm register convention:
 *   in:  d0 = number of items, a5 = first MenuEntry pointer
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry)
{
    int16_t i;
    MenuEntry *entry;

    DrawBackAllItems(maxItems, firstEntry);

    entry = firstEntry;
    for (i = (int16_t)maxItems - 1; i >= 0; i--) {
        DrawMenuItem(entry);
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }
}

/* ================================================================
 * DrawMenuItemsWaitForVSync  (SWOS2.s line 41347)
 *
 * Double-buffered list draw: draw items, vsync, draw again, vsync.
 *
 * Asm register convention:
 *   in:  a0 = pointer to int16_t list terminated by negative value
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemsWaitForVSync(const int16_t *list)
{
#ifdef SWOS_SDL_BUILD
    /* See CallDrawMenuItem comment — collapse the Amiga double-flush
     * to single vsync + memcpy sync on SDL so we present once instead
     * of twice per partial redraw. */
    DrawMenuItemsFromList(list);
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#else
    DrawMenuItemsFromList(list);
    WaitForVSync();
    DrawMenuItemsFromList(list);
    WaitForVSync();
#endif
}

/* ================================================================
 * CallDrawMultipleItems  (SWOS2.s line 41408)
 *
 * Double-buffered multi-item draw: draw, vsync, draw, vsync.
 *
 * Asm register convention:
 *   in:  d0 = number of items, a5 = first MenuEntry pointer
 * ================================================================ */
__attribute__((used, externally_visible))
void CallDrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry)
{
#ifdef SWOS_SDL_BUILD
    /* See CallDrawMenuItem comment — collapse double-flush. */
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#else
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
#endif
}

/* ================================================================
 * CallDrawMultipleItemsRect  (SWOS2.s line 41389)
 *
 * Draws multiple items, waits for vsync, then blits a masked
 * rectangle from alt buffer to front buffer using the entry's
 * bounding box, then waits for vsync again.
 *
 * Note: d0 (maxItems) is implicitly passed from the caller.
 *
 * Asm register convention:
 *   in:  d0 = number of items (implicit), a5 = first MenuEntry ptr
 * ================================================================ */
__attribute__((used, externally_visible))
void CallDrawMultipleItemsRect(uint16_t maxItems, MenuEntry *firstEntry)
{
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
    BlitMaskedRectAltToFront(firstEntry->x, firstEntry->y, firstEntry->dwWidth, firstEntry->dwHeight);
    WaitForVSync();
}
