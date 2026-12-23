/*
 * mod_freekickcarrier.c -- the free kick carrier mod (bin/mods/freekickcarrier): after a foul the
 * ball rolls on and stops, and the game then sets it down where the free kick is taken, by itself.
 * Here it never does: it gets there. A man goes and gets it (of the side that has the kick, or the
 * other when he is much nearer): he runs to the ball, picks it up, carries it to the place, puts it
 * down and goes back to where he was. Too far to carry in time, he throws it there; nobody in reach
 * of it, or off the pitch, it is thrown back from where it lies. A penalty too.
 *
 * THE PICTURE ONLY. The man is where the game has him and the ball where it set it; while he is
 * about it he is drawn somewhere else, in the frames of his own set (his kit, his face), and so is
 * the ball. Nothing waits for them: the kick taken with the ball still on its way, or him, what is
 * seen of them runs into what is, in a few frames. No match state is written and no random number
 * taken: online too.
 *
 * SWOS_FREEKICKCARRIER_TEST=1 (with SWOS_MOD_MATCH_TEST=1): seven free kicks and a penalty, up to 330 px
 * from where the ball is; PASS when neither the ball nor a man was ever seen to jump, frame to frame.
 * =natural: the match's own fouls, told at the final whistle.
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
extern uint16_t _whichCard, _refState, _injuriesForever;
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

#define THROW_PACE 6.0f                 /* the ball's, thrown */
#define WINDUP 8

enum { NOBODY, FETCH, LIFT, CARRY, PUT, THROW, BACK };
enum { GAMES, LIES, HELD, FLIES, THERE, JOINS };    /* the ball: the game's own; ours, on the grass where it stopped, in his
                                                     * hands, on its way, at the kick's place; running into the game's */
static struct {
    int32_t on, phase, t, timer, step, dir, moving, skipped, sprint;
    int32_t team, slot;                 /* 0 / 1, 1 .. 10 */
    float x, y;                         /* where he is drawn */
    float bx, by;                       /* the ball: where it rolled to */
    float fx, fy;                       /* the kick's place */
    int32_t ball, flight, flown, still, extra, came;    /* GAMES ..; a flight's frames; it has not moved for; the clock held; it is there */
    float sx, sy, sz, high;             /* the flight: from where; how high it goes */
    float ox, oy, oz;                   /* JOINS: how far from the game's */
    int32_t drawn;
} C;
static uint32_t s_last;
static int32_t s_test, s_natural;
static struct { int32_t fouls, chosen, placed, late, thrown, tossed, joined, shots, cards, ballJumps, manJumps; float worst; } s_t;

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

/* Frames until the kick is ready, about: the players walk to their places meanwhile. A card or a man
 * down holds everything. */
static int32_t held_up(void) { return _whichCard || _refState || _injuriesForever; }
static int32_t is_set(void) { return _breakCameraMode >= 2 && _breakCameraMode != 0xFFFF; }     /* the game's ball is at the place */
static int32_t time_left(void)
{
    const int32_t left = IN_TIME + C.extra - C.t;
    if (_gameStatePl == ST_WAITING_ON_PLAYER)
        return 0;
    if (held_up())
        return left > 120 ? left : 120;
    if (is_set() && _breakCameraMode >= 5)
        return 4;
    return left > 12 ? left : 12;
}

static int32_t flight_time(float d)
{
    const int32_t n = (int32_t)(d / THROW_PACE);
    return n < 10 ? 10 : n > 48 ? 48 : n;
}

static void fly(float x, float y, float z, int32_t frames)
{
    const float d = dist(x, y, C.fx, C.fy);
    C.ball = FLIES;
    C.sx = x;
    C.sy = y;
    C.sz = z;
    C.flight = frames;
    C.flown = 0;
    if (s_test)
        fprintf(stderr, "[freekickcarrier] frame %u: %s, %.0f px in %d frames, from %.0f,%.0f to %.0f,%.0f\n", (unsigned)ModApi_MatchFrames(),
                z > 9.0f ? "thrown" : z > 0.0f ? "put down" : "thrown back", d, (int)frames, x, y, C.fx, C.fy);
    C.high = d < 24.0f ? 0.0f : fminf(5.0f + d * 0.09f, 26.0f);    /* (a few steps: along the grass) */
}

/* Where our ball is seen: on the ground at x, y, `z` up. */
static void ball_at(float *x, float *y, float *z)
{
    *z = 0.0f;
    if (C.ball == FLIES) {
        const float k = (float)C.flown / (float)C.flight;
        *x = C.sx + (C.fx - C.sx) * k;
        *y = C.sy + (C.fy - C.sy) * k;
        *z = C.sz * (1.0f - k) + 4.0f * C.high * k * (1.0f - k);
    } else if (C.ball == HELD) {
        *x = C.x;
        *y = C.y;
        *z = C.phase == THROW ? 5.0f + (float)C.timer : C.phase == CARRY ? 5.0f : 1.0f;
    } else if (C.ball == THERE) {
        *x = C.fx;
        *y = C.fy;
    } else if (C.ball == JOINS) {
        const float k = 1.0f - (float)C.flown / (float)C.flight;
        *x = wx(&_ballSprite) + C.ox * k;
        *y = wy(&_ballSprite) + C.oy * k;
        *z = fmaxf((float)_ballSprite.z.raw / 65536.0f + C.oz * k, 0.0f);
    } else {
        *x = C.bx;
        *y = C.by;
    }
}

/* The man for it: the one who is there soonest, his own place not far from the kick's; time enough to
 * get there and throw it at least. */
static void choose(void)
{
    if (C.bx < 60.0f || C.bx > 612.0f || C.by < 112.0f || C.by > 786.0f)
        return;                         /* (over the boards: a ball boy's) */
    const float carry = dist(C.bx, C.by, C.fx, C.fy);
    const int32_t left = time_left(), mine = C.team;
    float best = 1e9f;
    int32_t slot = 0;
    for (int32_t t = 0; t < 2; t++)
        for (int32_t i = 1; i < 11; i++) {
            const Sprite *s = man(t, i);
            if (!able(s))
                continue;
            const float d = dist(wx(s), wy(s), C.bx, C.by), home = dist(wx(s), wy(s), C.fx, C.fy);
            const float cost = d + 0.4f * fminf(home, carry) + (t == mine ? 0.0f : 70.0f);
            if (cost < best && d / HURRY + (float)(BEND + WINDUP + flight_time(carry)) <= (float)left) {
                best = cost;
                slot = i;
                C.team = t;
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

static int32_t s_quick;                 /* (the test: this one taken as soon as the ball is set, as a quick player does) */
static int32_t waiting(void)
{
    if (s_quick && _breakCameraMode >= 3 && _breakCameraMode != 0xFFFF)
        return 0;
    return _gameStatePl != ST_GAME_IN_PROGRESS && ((_gameState >= ST_FREE_KICK_LEFT1 && _gameState <= ST_FOUL) || _gameState == ST_PENALTY);
}

static void picture(void)
{
    if (s_test && getenv("SWOS_SCREENSHOT_DIR") && s_t.shots++ < 24)
        Platform_RequestScreenshot();
}

/* Our ball a frame on. */
static void ball_frame(int32_t set)
{
    if (C.came && C.ball == GAMES)
        return;
    if (C.ball == GAMES || C.ball == LIES) {
        if (!set) {
            const float x = wx(&_ballSprite), y = wy(&_ballSprite);
            C.still = x == C.bx && y == C.by ? C.still + 1 : 0;
            C.bx = x;
            C.by = y;
            return;
        }
        C.still++;
        if (C.ball == GAMES && dist(C.bx, C.by, C.fx, C.fy) > 1.0f)
            C.ball = LIES;              /* (the game has set it down there: it is still seen where it stopped) */
        return;
    }
    if (C.ball == FLIES && ++C.flown >= C.flight)
        C.ball = THERE;
    if (C.ball == THERE && set) {
        C.ball = GAMES;
        C.came = 1;
    }
}

/* The kick is taken, or play goes on: the ball on its way runs into the game's own, and the man into his
 * place, neither at once. */
static void after(void)
{
    if (C.ball != GAMES && C.ball != JOINS) {
        float x, y, z;
        ball_at(&x, &y, &z);
        C.ox = x - wx(&_ballSprite);
        C.oy = y - wy(&_ballSprite);
        C.oz = z - (float)_ballSprite.z.raw / 65536.0f;
        C.ball = JOINS;
        C.flown = 0;
        C.flight = (int32_t)(sqrtf(C.ox * C.ox + C.oy * C.oy) / 9.0f) + 4;
        C.flight = C.flight > 45 ? 45 : C.flight;
        s_t.joined++;
    }
    if (C.ball == JOINS && ++C.flown >= C.flight)
        C.ball = GAMES;
    const Sprite *m = man(C.team, C.slot);
    if (C.phase != NOBODY) {
        if (!m || !able(m)) {
            C.phase = NOBODY;
        } else {
            const float d = dist(C.x, C.y, wx(m), wy(m));
            C.phase = BACK;
            if (!C.sprint)
                C.sprint = d / 5.0f < 8.0f ? 8 : d / 5.0f > 45.0f ? 45 : (int32_t)(d / 5.0f);
            if (go(wx(m), wy(m), 1.5f, 2.5f + d / (float)C.sprint))
                C.phase = NOBODY;
            C.sprint -= C.sprint > 1;
        }
    }
    if (C.phase == NOBODY && C.ball == GAMES)
        C.on = 0;
}

static void frame(void)
{
    if (!waiting()) {
        if (C.on)
            after();
        return;
    }
    const float fx = (float)(int16_t)_foulXCoordinate, fy = (float)(int16_t)_foulYCoordinate;
    if (C.on && (C.ball == JOINS || fx != C.fx || fy != C.fy)) {
        after();                        /* (another foul at once: first out of the last one) */
        if (C.on)
            return;
    }
    if (!C.on) {
        memset(&C, 0, sizeof C);
        C.on = 1;
        C.fx = fx;
        C.fy = fy;
        C.bx = wx(&_ballSprite);
        C.by = wy(&_ballSprite);
        C.team = _lastTeamPlayedBeforeBreak && _lastTeamPlayedBeforeBreak->teamNumber == 2;
        s_t.fouls++;
    }
    C.t++;
    C.extra += held_up();
    const int32_t set = is_set();
    const int32_t ready = _gameStatePl == ST_WAITING_ON_PLAYER;
    ball_frame(set);
    const int32_t lies = !C.came && (C.ball == LIES || C.ball == GAMES), slow = set || _ballSprite.speed <= 450 || C.still;
    const float far = dist(C.bx, C.by, C.fx, C.fy);
    if (C.phase == NOBODY && !C.skipped) {
        if (C.t < 15 || !slow)
            return;
        if (far >= 14.0f && !ready)
            choose();
        if (C.phase == NOBODY && (set || C.still > 6))
            C.skipped = 1;              /* (nobody: from where it is, then) */
    }
    if (C.skipped && lies && set && C.phase == NOBODY && far > 1.0f) {
        s_t.tossed += far >= 24.0f;
        fly(C.bx, C.by, 0.0f, flight_time(far));
        return;
    }
    if (C.phase == NOBODY)
        return;
    const Sprite *s = man(C.team, C.slot);
    if (!s || !able(s) || (ready && C.phase < BACK && C.phase != PUT)) {   /* (no more of him, or no more time) */
        float x, y, z;
        ball_at(&x, &y, &z);
        if (C.ball == HELD || (lies && set))
            fly(x, y, z, flight_time(dist(x, y, C.fx, C.fy)));
        s_t.late++;
        C.skipped = 1;
        C.phase = s && able(s) ? BACK : NOBODY;
        return;
    }
    const int32_t left = time_left();
    float pace = PACE;
    switch (C.phase) {
    case FETCH: {
        const float d = dist(C.x, C.y, C.bx, C.by);
        if (d / PACE + (float)(BEND + WINDUP + flight_time(far)) > (float)left)
            pace = HURRY;
        if (go(C.bx, C.by, 4.0f, pace) && (set || C.still || _ballSprite.speed <= 130)) {
            C.phase = LIFT;
            C.timer = 0;
            picture();
        }
        break;
    }
    case LIFT:
        C.moving = 0;
        if (C.timer == 0 && !set && !C.still) {             /* (still rolling: after it) */
            C.phase = FETCH;
            break;
        }
        if (++C.timer >= BEND / 2)
            C.ball = HELD;
        if (C.timer >= BEND) {
            const float d = dist(C.x, C.y, C.fx, C.fy);
            C.phase = d < 30.0f || d / HURRY + (float)BEND <= (float)left ? CARRY : THROW;
            C.timer = 0;
        }
        break;
    case CARRY:
        if (dist(C.x, C.y, C.fx, C.fy) / PACE + (float)BEND > (float)left)
            pace = HURRY;
        if (go(C.fx, C.fy, 4.0f, pace)) {
            C.phase = PUT;
            C.timer = 0;
            C.moving = 0;
            picture();
        } else if (C.step % 12 == 0)
            picture();
        break;
    case PUT:
        if (++C.timer == BEND / 2)
            fly(C.x, C.y, 1.0f, 3);     /* (from his hands to the place: a step) */
        if (C.timer >= BEND) {
            C.phase = BACK;
            s_t.placed++;
        }
        break;
    case THROW:
        C.moving = 0;
        C.dir = way(C.fx - C.x, C.fy - C.y);
        if (++C.timer >= WINDUP) {
            fly(C.x, C.y, 5.0f + (float)WINDUP, flight_time(dist(C.x, C.y, C.fx, C.fy)));
            C.phase = BACK;
            s_t.thrown++;
            picture();
        }
        break;
    default:
        if (go(wx(s), wy(s), 1.0f, ready ? 4.0f : 2.2f)) {
            C.phase = NOBODY;
            C.skipped = 1;
        }
        break;
    }
}

/* ---- drawing ---- */
/* is the ball ours to draw, and not where the game has it? */
static int32_t hide_ball(void) { return C.on && C.ball != GAMES; }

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
    return C.ball == HELD;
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
        draw_ball(C.x + (float)kHoldX[dir], C.y, bent ? 1.0f : C.phase == THROW ? 5.0f + (float)C.timer : 5.0f, 0);
    if (Floodlights_FigureBegin && Floodlights_FigureEnd)
        Floodlights_FigureBegin(g, C.x, C.y);
    const int32_t x = (int32_t)lroundf(C.x) - g->centerX - Render_CameraX(), y = (int32_t)lroundf(C.y) - g->centerY - Render_CameraY();
    if (Light_SpriteOver)               /* (what is on the grass is under him) */
        Light_SpriteOver(s, g, x, y);
    DrawSpriteClipped(g, (int16_t)x, (int16_t)y);
    if (Floodlights_FigureEnd)
        Floodlights_FigureEnd();
    if (ball && dir != UP && dir != UP_RIGHT && dir != UP_LEFT)
        draw_ball(C.x + (float)kHoldX[dir], C.y + (bent ? 1.0f : 0.0f), bent ? 1.0f : C.phase == THROW ? 5.0f + (float)C.timer : 5.0f, 0);
}

static int32_t showing(void);
static void seen_ball(float *x, float *y)
{
    float z;
    if (!showing() || !hide_ball())
        return;
    ball_at(x, y, &z);
    *y -= z;
}

static int32_t showing(void)
{
    return C.on && ModApi_InMatch() && !ModApi_InReplay();
}

/* Where this man is drawn, when it is not where the game has him: for the mods that draw on the men. */
extern int32_t Festejos_Where(const Sprite *s, float *x, float *y) __attribute__((weak));    /* (the Goal celebrations' men too) */
int32_t FreeKick_Where(const Sprite *s, float *x, float *y)
{
    if (Festejos_Where && Festejos_Where(s, x, y))
        return 1;
    if (!showing() || C.phase == NOBODY || !Mods_IsOn(SLUG) || s != man(C.team, C.slot))
        return 0;
    *x = C.x;
    *y = C.y;
    return 1;
}

/* The test's own eye: where the ball and the men are SEEN, one frame and the next, a free kick being waited
 * for (and the moment it is taken). A jump is what nothing that runs, rolls or flies does. */
static void watch(int32_t n)
{
    static float bx, by, mx[2][11], my[2][11];
    static int32_t had, quiet;
    float x = wx(&_ballSprite), y = wy(&_ballSprite) - (float)_ballSprite.z.raw / 65536.0f;
    seen_ball(&x, &y);
    quiet = waiting() ? 30 : quiet - n;
    const int32_t on = quiet > 0 && had;
    const float d = dist(x, y, bx, by), most = 16.0f * (float)n;
    if (on && d > most) {
        s_t.ballJumps++;
        s_t.worst = fmaxf(s_t.worst, d);
        fprintf(stderr, "[freekickcarrier] THE BALL JUMPED %.0f px, %d frames after the foul, state %d/%d, phase %d\n", d, (int)C.t,
                (int)_gameState, (int)_gameStatePl, (int)C.phase);
    }
    bx = x;
    by = y;
    for (int32_t t = 0; t < 2; t++)
        for (int32_t i = 0; i < 11; i++) {
            const Sprite *s = man(t, i);
            if (!s)
                continue;
            float px = wx(s), py = wy(s);
            if (showing() && C.phase != NOBODY && C.team == t && C.slot == i) {
                px = C.x;
                py = C.y;
            }
            const float j = dist(px, py, mx[t][i], my[t][i]);
            if (on && s->visible && j > 12.0f * (float)n) {
                s_t.manJumps++;
                fprintf(stderr, "[freekickcarrier] A MAN JUMPED %.0f px (team %d #%d), %d frames after the foul, phase %d\n", j, (int)t, (int)i, (int)C.t, (int)C.phase);
            }
            mx[t][i] = px;
            my[t][i] = py;
        }
    had = 1;
}

static int32_t s_ground;                /* the ball on the grass still to draw, under all the men */

static void fk_begin(void)
{
    if (!ModApi_InMatch() || ModApi_InReplay())
        return;
    const uint32_t f = ModApi_MatchFrames();
    int32_t n = f > s_last ? (int32_t)(f - s_last) : f < s_last;
    s_last = f;
    const int32_t steps = n > 5 ? 5 : n;
    for (n = steps; n > 0; n--)
        frame();
    if (s_test && steps)
        watch(steps);
    C.drawn = 0;
    s_ground = 1;
}

/* our ball, not in his hands: on the grass before the men, in the air after them */
static void loose_ball(int32_t up)
{
    float x, y, z;
    if (!hide_ball() || in_hands())
        return;
    ball_at(&x, &y, &z);
    if ((z > 9.0f) == up)
        draw_ball(x, y, z, 1);
}

static int32_t fk_sprite(const Sprite *spr, const SpriteGraphics *g, int16_t *x, int16_t *y)
{
    (void)g;
    (void)y;
    if (!showing())
        return 0;
    if (s_ground) {
        s_ground = 0;
        loose_ball(0);
    }
    const Sprite *s = C.phase != NOBODY ? man(C.team, C.slot) : NULL;
    if (s && !C.drawn && spr != s && (float)spr->y.s.i >= C.y)
        draw_man();
    if ((s && spr == s) || ((spr == &_ballSprite || spr->imageIndex == SPR_BALL_SHADOW) && hide_ball())) {
        *x = -500;                      /* (and the other mods find nothing there to light or colour) */
        return 1;
    }
    return 0;
}

static void fk_end(void)
{
    if (!showing())
        return;
    if (C.phase != NOBODY && !C.drawn)
        draw_man();
    loose_ball(1);
}

static void verdict(const char *which)
{
    const int32_t ok = !s_t.ballJumps && !s_t.manJumps && (s_natural || (s_t.fouls >= 3 && s_t.placed + s_t.thrown + s_t.tossed >= 2));
    fprintf(stdout, "FREEKICKCARRIER TEST %s%s: %d fouls (%d cards), %d fetched, %d put down, %d thrown, %d thrown back by nobody near, %d late, %d still coming at the kick; the ball jumped %d times (%.0f px), a man %d\n",
            ok ? "PASS" : "FAIL", which, (int)s_t.fouls, (int)s_t.cards, (int)s_t.chosen, (int)s_t.placed, (int)s_t.thrown, (int)s_t.tossed, (int)s_t.late, (int)s_t.joined, (int)s_t.ballJumps, s_t.worst, (int)s_t.manJumps);
    fflush(stdout);
    exit(ok ? 0 : 1);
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
    static const int16_t kFar[8][2] = { { 60, 40 }, { -150, 90 }, { 230, -160 }, { -260, 240 }, { 20, 10 }, { 120, -330 }, { -330, 60 }, { 0, 0 } };
    if (made < 8 && f >= next && _gameStatePl == ST_GAME_IN_PROGRESS && _ballSprite.y.s.i > 230 && _ballSprite.y.s.i < 670) {
        int32_t x = _ballSprite.x.s.i + kFar[made][0], y = _ballSprite.y.s.i + kFar[made][1];
        x = x < 110 ? 110 : x > 560 ? 560 : x;          /* (the foul so far from where the ball is by now) */
        y = y < 235 ? 235 : y > 665 ? 665 : y;
        GameTimers_ModRestart(made == 7 ? MODRESTART_PENALTY : MODRESTART_FREE_KICK, 1 + (made & 1), 0, (int16_t)x, (int16_t)y);
        fprintf(stderr, "[freekickcarrier] test foul %d at frame %u: state %d, the ball %.0f px away\n", (int)made, (unsigned)f, (int)_gameState,
                dist((float)_foulXCoordinate, (float)_foulYCoordinate, wx(&_ballSprite), wy(&_ballSprite)));
        if (made == 1 || made == 4) {                   /* (two of them with a card: who has it, and all, wait for the referee) */
            extern TeamGeneralInfo _topTeamData, _bottomTeamData;
            extern int16_t TryBookingThePlayer(Sprite *player, TeamGeneralInfo *team);
            extern void ActivateReferee(void);
            TeamGeneralInfo *team = _topTeamData.teamNumber == 2 - (made & 1) ? &_topTeamData : &_bottomTeamData;
            const int16_t coach = team->playerCoachNumber;
            Sprite *who = team->spritesTable[4 + made];
            team->playerCoachNumber = 1;                /* (the computer's men are not booked) */
            if (able(who) && TryBookingThePlayer(who, team) == 0) {
                ActivateReferee();
                s_t.cards++;
            }
            team->playerCoachNumber = coach;
        }
        s_quick = made == 0 || made == 3 || made == 6;
        made++;
        next = f + 300;
    }
    if (f == 5000)
        verdict("");
}

static void fk_ended(const ModMatchResult *r)
{
    (void)r;
    if (s_natural)
        verdict(" (the match's own)");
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
