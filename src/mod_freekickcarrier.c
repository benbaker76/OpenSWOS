/*
 * mod_freekickcarrier.c -- the free kick carrier mod (bin/mods/freekickcarrier): after a foul the
 * ball rolls on and stops, and the game then sets it down where the free kick is taken, by itself.
 * Here a man of the side that has the kick goes and gets it: he runs to the ball, picks it up,
 * carries it to the place, puts it down and goes back to where he was.
 *
 * THE PICTURE ONLY. The man is where the game has him and the ball where it set it; while he is
 * about it he is drawn somewhere else, in the frames of his own set (his kit, his face), and so is
 * the ball. Nothing waits for him: he is chosen only when there is time (the players walking to
 * their places give some 100 frames), he hurries when the taker comes, and when the kick is ready
 * the ball is simply there. No match state is written and no random number taken: online too.
 * Nobody near enough, or a ball that stopped where the kick is: the game's own way.
 *
 * SWOS_FREEKICKCARRIER_TEST=1 (with SWOS_MOD_MATCH_TEST=1): four fouls made by the test; PASS when
 * any ball was fetched (many stop near the place, or too far) and no man jumped back to his own place. =natural: the
 * match's own fouls, counted at the final whistle.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "mods.h"
#include "game_types.h"
#include "display.h"
#include "sprites.h"
#include "player_looks.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG "freekickcarrier"
#define SPR_BALL_STILL 1068
#define SPR_BALL_SHADOW 1069
#define PLAYERS_FIRST 227               /* six sets of players' frames, 101 each */
#define SET_FRAMES 101
#define SETS 6

extern Sprite **_team1SpritesTable, **_team2SpritesTable;
extern Sprite _ballSprite;
extern TeamGeneralInfo *_lastTeamPlayedBeforeBreak;
extern uint16_t _gameState, _gameStatePl, _breakCameraMode, _foulXCoordinate, _foulYCoordinate;
extern volatile uintptr_t _spriteGraphicsPtr;
extern int _menu_draw_x_offset;
extern void Platform_RequestScreenshot(void);

/* the other mods', when they are in the build */
extern int32_t Floodlights_FigureBegin(SpriteGraphics *g, float wx, float wy) __attribute__((weak));
extern void Floodlights_FigureEnd(void) __attribute__((weak));
extern int32_t Floodlights_BallShadow(float wx, float wy) __attribute__((weak));
extern void BallColour_Also(int32_t x, int32_t y, int32_t w, int32_t h) __attribute__((weak));
extern int32_t Gestures_Bent(const SpriteGraphics *g, int32_t image, SpriteGraphics *out) __attribute__((weak));
extern void Light_SpriteOver(const Sprite *spr, const SpriteGraphics *g, int32_t x, int32_t y) __attribute__((weak));

enum { UP, UP_RIGHT, TO_RIGHT, DOWN_RIGHT, DOWN, DOWN_LEFT, TO_LEFT, UP_LEFT, DIRS };
/* a set's running frames, each way clockwise from up; the middle one is him standing */
static const uint8_t kRun[DIRS][3] = {
    { 2, 0, 1 }, { 23, 22, 21 }, { 8, 6, 7 }, { 17, 16, 15 }, { 5, 3, 4 }, { 14, 13, 12 }, { 11, 9, 10 }, { 20, 19, 18 },
};

#define PACE 1.9f                       /* px a frame, a player's run */
#define HURRY 2.7f
#define BEND 12                         /* frames down to the ball, picking it up or putting it down */
#define IN_TIME 160                     /* frames after the foul: about when the taker is at the ball */

enum { NOBODY, FETCH, LIFT, CARRY, PUT, BACK };
static struct {
    int32_t on, phase, t, timer, step, dir, moving, skipped, sprint;
    int32_t team, slot;                 /* 0 / 1, 1 .. 10 */
    float x, y;                         /* where he is drawn */
    float bx, by;                       /* the ball: where it rolled to */
    float fx, fy;                       /* the kick's place */
    int32_t drawn;
} C;
static uint32_t s_last;
static int32_t s_test, s_natural;
static struct { int32_t fouls, chosen, placed, late, jumps, shots; } s_t;

static Sprite *man(int32_t team, int32_t slot)
{
    Sprite **tab = team ? _team2SpritesTable : _team1SpritesTable;
    return tab ? tab[slot] : NULL;
}

static float dist(float ax, float ay, float bx, float by)
{
    return sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
}

static float wx(const Sprite *s) { return (float)s->x.raw / 65536.0f; }
static float wy(const Sprite *s) { return (float)s->y.raw / 65536.0f; }

static int32_t able(const Sprite *s)
{
    return s && s->visible && !s->sentAway && s->playerState == PL_NORMAL && s->imageIndex >= PLAYERS_FIRST &&
           s->imageIndex < PLAYERS_FIRST + SETS * SET_FRAMES;
}

static int32_t way(float dx, float dy)
{
    return (int32_t)lroundf(atan2f(dx, -dy) / 0.785398f) & 7;
}

/* Toward a point, up to `near` px from it; 1 when he is there. */
static int32_t go(float x, float y, float near, float pace)
{
    const float dx = x - C.x, dy = y - C.y, d = sqrtf(dx * dx + dy * dy);
    if (d <= near) {
        C.moving = 0;
        return 1;
    }
    const float s = fminf(pace, d - near);
    C.x += dx / d * s;
    C.y += dy / d * s;
    if (d > 2.0f)
        C.dir = way(dx, dy);
    C.moving = 1;
    C.step++;
    return d - s <= near;
}

/* The man for it: the one who gets there soonest, his own place not far from the kick's. */
static void choose(void)
{
    const float carry = dist(C.bx, C.by, C.fx, C.fy);
    float best = 1e9f;
    int32_t slot = 0;
    for (int32_t i = 1; i < 11; i++) {
        const Sprite *s = man(C.team, i);
        if (!able(s))
            continue;
        const float d = dist(wx(s), wy(s), C.bx, C.by), home = dist(wx(s), wy(s), C.fx, C.fy);
        const float cost = d + 0.4f * home;
        if (cost < best && (float)C.t + (d + carry) / PACE + 2.0f * BEND <= (float)IN_TIME) {
            best = cost;
            slot = i;
        }
    }
    if (!slot)
        return;
    const Sprite *s = man(C.team, slot);
    C.slot = slot;
    C.x = wx(s);
    C.y = wy(s);
    C.dir = way(C.bx - C.x, C.by - C.y);
    C.phase = FETCH;
    C.step = 0;
    s_t.chosen++;
}

static int32_t waiting(void)
{
    return _gameStatePl != ST_GAME_IN_PROGRESS && _gameState >= ST_FREE_KICK_LEFT1 && _gameState <= ST_FOUL;
}

static void done(void)
{
    const Sprite *s = man(C.team, C.slot);
    if (C.phase != NOBODY && s && dist(C.x, C.y, wx(s), wy(s)) > 4.0f) {
        s_t.jumps++;
        if (s_test)
            fprintf(stderr, "[freekickcarrier] he jumped %.0f px back to his place (phase %d)\n",
                    dist(C.x, C.y, wx(s), wy(s)), (int)C.phase);
    }
    C.phase = NOBODY;
}

static void picture(void)
{
    if (s_test && getenv("SWOS_SCREENSHOT_DIR") && s_t.shots++ < 24)
        Platform_RequestScreenshot();
}

static void frame(void)
{
    if (!waiting()) {
        /* (the kick was quick: the last steps to his place at a sprint, a few frames, not a jump) */
        const Sprite *m = man(C.team, C.slot);
        if (C.on && C.phase == BACK && _gameStatePl == ST_GAME_IN_PROGRESS && m && able(m) && C.sprint++ < 12) {
            if (go(wx(m), wy(m), 1.5f, 5.5f))
                C.phase = NOBODY;
            return;
        }
        if (C.on)
            done();
        C.on = 0;
        return;
    }
    const float fx = (float)(int16_t)_foulXCoordinate, fy = (float)(int16_t)_foulYCoordinate;
    if (!C.on || fx != C.fx || fy != C.fy) {
        if (C.on)
            done();
        memset(&C, 0, sizeof C);
        C.on = 1;
        C.fx = fx;
        C.fy = fy;
        C.team = _lastTeamPlayedBeforeBreak && _lastTeamPlayedBeforeBreak->teamNumber == 2;
        C.skipped = !_lastTeamPlayedBeforeBreak;
        s_t.fouls++;
    }
    C.t++;
    const int32_t set = _breakCameraMode >= 2 && _breakCameraMode != 0xFFFF;   /* the game's ball is at the place */
    const int32_t ready = _gameStatePl == ST_WAITING_ON_PLAYER;
    const int32_t rolling = !set && (_ballSprite.deltaX.raw || _ballSprite.deltaY.raw);
    if (!set && C.phase < LIFT) {
        C.bx = wx(&_ballSprite);
        C.by = wy(&_ballSprite);
    }
    if (C.phase == NOBODY) {
        if (C.skipped || C.t < 15 || (rolling && _ballSprite.speed > 450))
            return;
        if (set || ready || dist(C.bx, C.by, C.fx, C.fy) < 14.0f) {
            C.skipped = 1;              /* (too late, or there is nothing to carry) */
            return;
        }
        choose();
        return;
    }
    const Sprite *s = man(C.team, C.slot);
    if (!s || !able(s)) {
        done();
        C.skipped = 1;
        return;
    }
    if (ready && C.phase < BACK) {      /* (the kick is ready: the ball is there) */
        s_t.late++;
        if (s_test)
            fprintf(stderr, "[freekickcarrier] late: phase %d, %d frames after the foul\n", (int)C.phase, (int)C.t);
        C.phase = BACK;
    }
    const float pace = C.t > IN_TIME - 25 || (_breakCameraMode >= 5 && set) ? HURRY : PACE;
    switch (C.phase) {
    case FETCH:
        if (go(C.bx, C.by, 4.0f, pace) && !(rolling && _ballSprite.speed > 130)) {
            C.phase = LIFT;
            C.timer = 0;
            picture();
        }
        break;
    case LIFT:
        C.moving = 0;
        if (++C.timer >= BEND)
            C.phase = CARRY;
        break;
    case CARRY:
        if (go(C.fx, C.fy, 4.0f, pace)) {
            C.phase = PUT;
            C.timer = 0;
            C.moving = 0;
            picture();
        } else if (C.step % 12 == 0)
            picture();
        break;
    case PUT:
        if (++C.timer >= BEND) {
            C.phase = BACK;
            s_t.placed++;
            if (s_test)
                fprintf(stderr, "[freekickcarrier] team %d #%d put it down %d frames after the foul\n", (int)C.team,
                        (int)C.slot, (int)C.t);
        }
        break;
    default:
        if (go(wx(s), wy(s), 1.0f, ready ? 4.5f : fmaxf(pace, 2.2f)))
            C.phase = NOBODY, C.skipped = 1;
        break;
    }
}

/* ---- drawing ---- */
/* the ball where the game has it: not while it is still to be brought there */
static int32_t hide_ball(void)
{
    const int32_t set = _breakCameraMode >= 2 && _breakCameraMode != 0xFFFF;
    if (!C.on || C.phase == NOBODY)
        return 0;
    return C.phase == FETCH ? set : C.phase == BACK ? !set && waiting() : 1;
}

static void draw_ball(float x, float y, float z, int32_t shadow)
{
    const SpriteGraphics *g = ((SpriteGraphics **)_spriteGraphicsPtr)[SPR_BALL_STILL];
    const int16_t ix = (int16_t)lroundf(x), iy = (int16_t)lroundf(y), iz = (int16_t)lroundf(z);
    if (shadow && !(Floodlights_BallShadow && Floodlights_BallShadow(x, y)))
        DrawSpriteHotspotInCameraView(SPR_BALL_SHADOW, ix, iy);
    DrawSpriteHotspotInCameraView(SPR_BALL_STILL, ix, (int16_t)(iy - iz));
    if (BallColour_Also && g)
        BallColour_Also(ix - g->centerX - Render_CameraX() + _menu_draw_x_offset, iy - iz - g->centerY - Render_CameraY(),
                        g->pixWidth, g->nlines);
}

static int32_t in_hands(void)
{
    return C.phase == CARRY || (C.phase == LIFT && C.timer >= BEND / 2) || (C.phase == PUT && C.timer < BEND / 2);
}

static void draw_man(void)
{
    C.drawn = 1;
    const Sprite *s = man(C.team, C.slot);
    if (!s)
        return;
    static const uint8_t kStep[4] = { 0, 1, 2, 1 };
    const int32_t bent = C.phase == LIFT || C.phase == PUT;
    int32_t dir = C.dir;
    if (bent && (dir & 1))              /* (bent, he is drawn from the front, behind or a side) */
        dir = dir < DOWN ? TO_RIGHT : TO_LEFT;
    const int32_t set = (s->imageIndex - PLAYERS_FIRST) / SET_FRAMES;
    const int32_t image = PLAYERS_FIRST + set * SET_FRAMES + kRun[dir][C.moving ? kStep[(C.step / 5) & 3] : 1];
    SpriteGraphics own;
    SpriteGraphics *g = (SpriteGraphics *)PlayerLooks_Graphics(s, ((SpriteGraphics **)_spriteGraphicsPtr)[image]);
    if (!g)
        return;
    if (bent && Gestures_Bent && Gestures_Bent(g, image, &own))
        g = &own;
    static const int8_t kHoldX[DIRS] = { 0, 3, 4, 3, 0, -3, -4, -3 };
    const int32_t ball = in_hands();
    if (ball && (dir == UP || dir == UP_RIGHT || dir == UP_LEFT))    /* (before him: his back hides most of it) */
        draw_ball(C.x + (float)kHoldX[dir], C.y, bent ? 1.0f : 5.0f, 0);
    if (Floodlights_FigureBegin && Floodlights_FigureEnd)
        Floodlights_FigureBegin(g, C.x, C.y);
    const int32_t x = (int32_t)lroundf(C.x) - g->centerX - Render_CameraX(), y = (int32_t)lroundf(C.y) - g->centerY - Render_CameraY();
    if (Light_SpriteOver)               /* (what is on the grass is under him) */
        Light_SpriteOver(s, g, x, y);
    DrawSpriteClipped(g, (int16_t)x, (int16_t)y);
    if (Floodlights_FigureEnd)
        Floodlights_FigureEnd();
    if (ball && dir != UP && dir != UP_RIGHT && dir != UP_LEFT)
        draw_ball(C.x + (float)kHoldX[dir], C.y + (bent ? 1.0f : 0.0f), bent ? 1.0f : 5.0f, 0);
}

static int32_t showing(void)
{
    return C.on && C.phase != NOBODY && ModApi_InMatch() && !ModApi_InReplay();
}

/* Where this man is drawn, when it is not where the game has him: for the mods that draw on the men. */
int32_t FreeKick_Where(const Sprite *s, float *x, float *y)
{
    if (!showing() || !Mods_IsOn(SLUG) || s != man(C.team, C.slot))
        return 0;
    *x = C.x;
    *y = C.y;
    return 1;
}

static int32_t s_ground;                /* the ball on the grass still to draw, under all the men */

static void fk_begin(void)
{
    if (!ModApi_InMatch() || ModApi_InReplay())
        return;
    const uint32_t f = ModApi_MatchFrames();
    int32_t n = f > s_last ? (int32_t)(f - s_last) : f < s_last;
    s_last = f;
    for (n = n > 5 ? 5 : n; n > 0; n--)
        frame();
    C.drawn = 0;
    s_ground = 1;
}

static int32_t fk_sprite(const Sprite *spr, const SpriteGraphics *g, int16_t *x, int16_t *y)
{
    (void)g;
    (void)y;
    if (!showing())
        return 0;
    if (s_ground) {
        s_ground = 0;
        if (hide_ball() && !in_hands()) {
            const int32_t there = C.phase >= PUT;
            draw_ball(there ? C.fx : C.bx, there ? C.fy : C.by, 0.0f, 1);
        }
    }
    const Sprite *s = man(C.team, C.slot);
    if (!C.drawn && spr != s && (float)spr->y.s.i >= C.y)
        draw_man();
    if (spr == s || ((spr == &_ballSprite || spr->imageIndex == SPR_BALL_SHADOW) && hide_ball())) {
        *x = -500;                      /* (and the other mods find nothing there to light or colour) */
        return 1;
    }
    return 0;
}

static void fk_end(void)
{
    if (showing() && !C.drawn)
        draw_man();
}

static void fk_frame(void)
{
    if (!s_test || s_natural)
        return;
    extern void GameTimers_ModRestart(int32_t kind, int32_t teamNumber, int32_t wing, int16_t x, int16_t y);
    static uint32_t next = 200;
    static int32_t made;
    const uint32_t f = ModApi_MatchFrames();
    /* (never near a goal: nobody can take a free kick from a goal area, and the match would wait) */
    if (made < 4 && f >= next && _gameStatePl == ST_GAME_IN_PROGRESS && _ballSprite.y.s.i > 230 && _ballSprite.y.s.i < 670) {
        GameTimers_ModRestart(MODRESTART_FREE_KICK, 1 + (made & 1), 0, _ballSprite.x.s.i, _ballSprite.y.s.i);
        fprintf(stderr, "[freekickcarrier] test foul %d at frame %u: state %d\n", (int)made, (unsigned)f, (int)_gameState);
        made++;
        next = f + 300;
    }
    if (f == 3000) {
        const int32_t ok = s_t.placed + s_t.late >= 1 && s_t.jumps == 0;
        fprintf(stdout, "FREEKICKCARRIER TEST %s: %d fouls, %d fetched, %d put down in time, %d late, %d jumps\n",
                ok ? "PASS" : "FAIL", (int)s_t.fouls, (int)s_t.chosen, (int)s_t.placed, (int)s_t.late, (int)s_t.jumps);
        fflush(stdout);
        exit(ok ? 0 : 1);
    }
}

static void fk_ended(const ModMatchResult *r)
{
    (void)r;
    if (s_natural)
        fprintf(stdout, "FREEKICKCARRIER TEST %s (the match's own): %d fouls, %d fetched, %d put down in time, %d late, %d jumps\n",
                s_t.jumps ? "FAIL" : "PASS", (int)s_t.fouls, (int)s_t.chosen, (int)s_t.placed, (int)s_t.late, (int)s_t.jumps);
}

static void fk_start(void)
{
    memset(&C, 0, sizeof C);
    s_last = 0;
}

static void fk_init(void)
{
    const char *t = getenv("SWOS_FREEKICKCARRIER_TEST");
    s_test = t != NULL;
    s_natural = t && strcmp(t, "natural") == 0;
}

const ModDef ModDef_freekickcarrier = {
    .slug = SLUG,
    .init = fk_init,
    .matchStart = fk_start,
    .matchFrame = fk_frame,
    .matchEnded = fk_ended,
    .spritesBegin = fk_begin,
    .spriteDraw = fk_sprite,
    .spritesEnd = fk_end,
};
#endif
