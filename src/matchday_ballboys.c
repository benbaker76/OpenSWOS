/*
 * matchday_ballboys.c -- the Matchday mod's ball boys (SDL): four along each touchline and two
 * behind each goal, each with a ball in his arms, between the boards and the assistant referee.
 *
 * They are the players themselves, small, in a tracksuit: a player's own raw frames (playerSetsRaw), each two or
 * three rows shorter, all in one of six kits (the match's, drawn before it). With nothing to do they
 * sit on the grass, the ball beside them. No picture of theirs is kept anywhere.
 *
 * When the ball goes out the nearest one runs with his to where the restart is taken: he puts it
 * down there for a throw-in or a corner, rolls it to the spot from behind the goal line for a goal
 * kick -- along the ground, by the game's own ball: its pace, its friction, its spin. The player comes and picks it up. The ball that went out rolls on, stops, and the same boy
 * (another when it is far) fetches it and trots back to his place.
 *
 * THE PICTURE ONLY. The engine lets the ball roll, then sets it at the restart's place well before
 * the taker gets there (some 90-140 frames after it went out; he comes some 45 later): this only
 * chooses when that ball is seen, and draws the others. Nothing waits for a boy: when the taker is
 * ready the ball is simply there.
 */
#ifdef SWOS_SDL_BUILD
#include "festejos.h"
#include "matchday_ballboys.h"
#include "mod_api.h"
#include "display.h"
#include "sprites.h"
#include "math68k.h"
#include "view3d.h"
#include "pitch_walls.h"                /* View3D_Instead */

#include <math.h>
#define MOD_FASTMATH_NAMES
#include "mod_fastmath.h"
#include <stdlib.h>
#include <string.h>

#define SPR_BALL 1065                   /* .. 1068: its spin; 1068 lying still */
#define SPR_BALL_STILL 1068
#define SPR_BALL_SHADOW 1069
#define PITCH_L 81.0f                   /* the lines (ball_physics.c) */
#define PITCH_R 590.0f
#define PITCH_T 129.0f
#define PITCH_B 769.0f

extern Sprite _ballSprite;
extern uint16_t _gameState, _gameStatePl, _foulXCoordinate, _foulYCoordinate;
extern volatile uintptr_t _frontbufferBasePtr, _spriteGraphicsPtr;
extern int _menu_draw_x_offset, _screen_width, _screen_height;
extern int16_t _kBallGroundConstant, _pitchBallSpeedFactor;
extern void ConvertColorTableToSkinColor(uint16_t color, uint16_t *destTable);

/* (the other mods' part, when they are in the build and on) */
extern int32_t Floodlights_FigureBegin(SpriteGraphics *g, float wx, float wy) __attribute__((weak));
extern void Floodlights_FigureEnd(void) __attribute__((weak));
extern int32_t Floodlights_BallShadow(float wx, float wy) __attribute__((weak));
/* the boys' lane on the left while the substitutes warm up there (the Touchline mod); 0 their own */
extern uint8_t Jugadores_Colour(int32_t face, int32_t raw) __attribute__((weak));   /* (src/mod_jugadores.c: skin and hair as that mod paints them) */
extern float Suplentes_BoysLane(void) __attribute__((weak));
extern int32_t Tecnicos_Out(void) __attribute__((weak));     /* (the coaches there: the same lane) */
extern int32_t Medicos_At(int32_t i, float *x, float *y, int32_t *moving) __attribute__((weak));
extern void BallColour_Also(int32_t x, int32_t y, int32_t w, int32_t h) __attribute__((weak));

/* ---- the drawings: team 1's first set, raw (the colours still their parts': 1..3 eyes and boots,
 * 4..6 skin, 8 the shadow, 9, 12, 13 hair, 10, 11 the shirt, 14 shorts, 15 socks) ----
 * Clockwise from up the screen, as the game's directions: a stride, standing, the other stride. */
enum { DIRS = 8, STEPS = 3, FRAME_BYTES = 16 * 20 };
static const uint16_t kRun[DIRS][STEPS] = {
    { 229, 227, 228 }, { 250, 249, 248 }, { 235, 233, 234 }, { 244, 243, 242 },
    { 232, 230, 231 }, { 241, 240, 239 }, { 238, 236, 237 }, { 247, 246, 245 },
};
static struct { int32_t ok; SpriteGraphics hdr[DIRS][STEPS]; uint8_t pix[DIRS][STEPS][FRAME_BYTES]; } s_raw;

void BallBoys_SetsRaw(void)
{
    SpriteGraphics **table = (SpriteGraphics **)_spriteGraphicsPtr;
    s_raw.ok = 0;
    for (int32_t d = 0; d < DIRS; d++)
        for (int32_t f = 0; f < STEPS; f++) {
            const SpriteGraphics *g = table[kRun[d][f]];
            if (!g || !g->sprData || g->wquads != 1 || g->nlines * 16 > FRAME_BYTES || g->centerY < 11 || g->centerY >= g->nlines)
                return;                 /* (other players' art: no boys rather than wrong ones) */
            s_raw.hdr[d][f] = *g;
            memcpy(s_raw.pix[d][f], g->sprData, (size_t)g->nlines * 16);
        }
    s_raw.ok = 1;
}

/* ---- the boys ---- */
enum { LEFT, RIGHT, TOP, BOTTOM };      /* which line he is behind */
enum { IDLE, GO_GIVE, PUT_DOWN, ROLL, GO_FETCH, PICK_UP, GO_HOME };
enum { UP, UP_RIGHT, TO_RIGHT, DOWN_RIGHT, DOWN, DOWN_LEFT, TO_LEFT, UP_LEFT };     /* (kRun's) */
typedef struct {
    float hx, hy;                       /* his place */
    float x, y;
    uint8_t side, task, ball, dir, moving, look;
    uint8_t spare;                      /* his own ball, left at his place while he fetches the other */
    int16_t timer;                      /* frames into PUT_DOWN, ROLL, PICK_UP; without a ball, at home */
    uint16_t step;
    uint8_t drawn;
    uint8_t rise;                       /* frames he still needs to stand up */
    int16_t rest;                       /* frames with nothing to do */
} Boy;

/* Behind the assistants' lines (x 77 and 594, src/mod_referee.c) and in front of the boards; the
 * left side's clear of the dugouts (y 389 and 485), the goals' of the nets. */
static const struct { float x, y; uint8_t side; } kPlace[] = {
    { 62, 185, LEFT },  { 64, 315, LEFT },  { 64, 575, LEFT },  { 62, 710, LEFT },     /* (64: room to go by) */
    { 609, 185, RIGHT }, { 609, 315, RIGHT }, { 609, 575, RIGHT }, { 609, 710, RIGHT },
    { 215, 111, TOP }, { 465, 111, TOP }, { 215, 789, BOTTOM }, { 465, 789, BOTTOM },
};
#define BOYS ((int32_t)(sizeof kPlace / sizeof kPlace[0]))
#define RUN 1.75f                       /* (px a frame) */
#define TROT 0.95f
#define PUT_FRAMES 18
#define ROLL_AT 8                       /* (bent, then the ball leaves his hands) */
#define ROLL_FRAMES 20
#define LATE 85                         /* a boy still on his way by then rolls it from where he is */
#define IN_TIME 112                     /* a rolled ball is at the spot by then */

static Boy s_boy[BOYS];
static int32_t s_on, s_coloured;
static uint32_t s_last;
static struct { uint8_t body, sleeve, trousers, stripe, shoe, shade; } s_kit;      /* shade: the top's dark side */
static int32_t s_balls;                 /* this frame's balls on the ground are still to draw */
static uint8_t s_col[3][16];           /* each look's colour for a raw one */
static struct { int32_t drawn, given, fetched; } s_count;

/* the restart being taken */
static struct {
    int32_t on, t, goalKick, placed, set;   /* set: the engine has put the match's ball there */
    float x, y;
    int32_t giver;
} s_re;
/* the ball that went out: the match's own until `set`, then left where it was */
static struct { int32_t on, got, fetcher; float x, y, z; } s_out;
/* the ball a boy rolled: the engine's units (speed, taken down by the ground each frame) */
static struct { int32_t on, image; float x, y, z, speed, brake, ux, uy; int16_t timer; } s_roll;

void BallBoys_Start(int32_t on)
{
    memset(s_boy, 0, sizeof s_boy);
    memset(&s_re, 0, sizeof s_re);
    memset(&s_out, 0, sizeof s_out);
    memset(&s_roll, 0, sizeof s_roll);
    memset(&s_count, 0, sizeof s_count);
    s_re.giver = s_out.fetcher = -1;
    s_on = on;
    s_coloured = 0;
    s_last = 0;
    for (int32_t i = 0; i < BOYS; i++) {
        Boy *b = &s_boy[i];
        b->x = b->hx = kPlace[i].x;
        b->y = b->hy = kPlace[i].y;
        b->side = kPlace[i].side;
        b->ball = 1;
        b->look = (uint8_t)(i % 3);
        b->rest = 1000;                         /* (sitting already) */
    }
}

void BallBoys_Counts(int32_t *drawn, int32_t *given, int32_t *fetched)
{
    *drawn = s_count.drawn;
    *given = s_count.given;
    *fetched = s_count.fetched;
}

static int32_t playing(void) { return s_on && s_raw.ok && ModApi_InMatch() && !ModApi_InReplay(); }

/* (the Touchline mod: who must not be run into) */
int32_t BallBoys_At(int32_t i, float *x, float *y, int32_t *moving)
{
    if (!playing() || i < 0 || i >= BOYS)
        return 0;
    *x = s_boy[i].x;
    *y = s_boy[i].y;
    *moving = s_boy[i].moving;
    return 1;
}

int32_t BallBoys_HideBall(void)
{
    if (!playing() || !s_re.on || Festejos_HasBall())           /* (the celebrations' own) */
        return 0;
    return s_re.set ? !s_re.placed : s_out.got;
}

/* a throw-in, a corner or a goal kick waiting to be taken */
static int32_t restart_waits(void)
{
    if (_gameStatePl == ST_GAME_IN_PROGRESS)
        return 0;
    return (_gameState >= ST_THROW_IN_FORWARD_RIGHT && _gameState <= ST_THROW_IN_BACK_LEFT) ||
           _gameState == ST_CORNER_LEFT || _gameState == ST_CORNER_RIGHT ||
           _gameState == ST_GOAL_OUT_LEFT || _gameState == ST_GOAL_OUT_RIGHT;
}

static inline float along_line(const Boy *b, float x, float y) { return b->side <= RIGHT ? y : x; }

/* how far he has to run: along behind his line, then in; not across the back of a goal */
static float way(const Boy *b, float x, float y)
{
    const float lane = b->side <= RIGHT ? b->hx : b->hy;
    const float a = fabsf(along_line(b, x, y) - along_line(b, b->x, b->y));
    const float in = fabsf((b->side <= RIGHT ? x : y) - lane);
    const int32_t crosses = b->side >= TOP && (b->x < 336.0f) != (x < 336.0f);
    return a + in + (crosses ? 400.0f : 0.0f);
}

/* how far from his line a ball is, towards the pitch: he does not go further in than FAR_IN */
#define FAR_IN 95.0f
static float in_from_line(const Boy *b, float x, float y)
{
    return b->side == LEFT ? x - PITCH_L : b->side == RIGHT ? PITCH_R - x : b->side == TOP ? y - PITCH_T : PITCH_B - y;
}

/* the boy nearest to a point, on his way or not; -1 none. ball: only one who has a ball */
static int32_t nearest(float x, float y, int32_t ball, int32_t goalLine, int32_t but)
{
    int32_t best = -1;
    float d = 1e9f;
    for (int32_t i = 0; i < BOYS; i++) {
        const Boy *b = &s_boy[i];
        if (i == but || (ball && !b->ball) || (goalLine && b->side < TOP) || (b->task != IDLE && b->task != GO_HOME))
            continue;
        if (in_from_line(b, x, y) > FAR_IN)
            continue;
        const float w = way(b, x, y);
        if (w < d) {
            d = w;
            best = i;
        }
    }
    return d < 330.0f ? best : -1;
}

static void look_at(Boy *b, float dx, float dy)
{
    const float ax = fabsf(dx), ay = fabsf(dy);
    if (ax < 0.01f && ay < 0.01f)
        return;
    if (ay < ax * 0.414f)
        b->dir = dx < 0.0f ? TO_LEFT : TO_RIGHT;
    else if (ax < ay * 0.414f)
        b->dir = dy < 0.0f ? UP : DOWN;
    else
        b->dir = dy < 0.0f ? (dx < 0.0f ? UP_LEFT : UP_RIGHT) : (dx < 0.0f ? DOWN_LEFT : DOWN_RIGHT);
}

/* The x he runs along at the side: his own, or further out while there are coaches or substitutes there. */
static float lane_of(const Boy *b)
{
    const float lane = b->side != LEFT ? 0.0f : Tecnicos_Out && Tecnicos_Out() ? 66.0f : Suplentes_BoysLane ? Suplentes_BoysLane() : 0.0f;
    return lane > 0.0f ? lane : b->hx;
}

/* The medics run across his way: he lets them by. */
static int32_t medics_cross(const Boy *b, float dy)
{
    float mx, my;
    int32_t moving;
    for (int32_t i = 0; Medicos_At && Medicos_At(i, &mx, &my, &moving); i++)
        if (moving && fabsf(mx - b->x) < 45.0f && fabsf(my - b->y) < 34.0f && fabsf(my - b->y) > 13.0f && (my - b->y) * dy > 0.0f)
            return 1;
    return 0;
}

/* One step to a point: along behind his line first (the assistant and the players are on the other
 * side of it), then in. 1 when he is there. */
static int32_t run_to(Boy *b, float tx, float ty, float v)
{
    float gx = tx, gy = ty;
    if (fabsf(along_line(b, tx, ty) - along_line(b, b->x, b->y)) > 7.0f) {
        if (b->side <= RIGHT) {
            gx = lane_of(b);
        } else
            gy = b->hy;
    }
    const float dx = gx - b->x, dy = gy - b->y, d = sqrtf(dx * dx + dy * dy);
    if (b->side <= RIGHT && medics_cross(b, dy))
        return 0;
    if (d <= v) {
        b->x = gx;
        b->y = gy;
        return gx == tx && gy == ty;
    }
    b->x += dx / d * v;
    b->y += dy / d * v;
    b->moving = 1;
    b->step++;
    look_at(b, dx, dy);
    return 0;
}

/* He sits down a while after he has come back, each in his own time. */
#define RISE 6
static int32_t sits_after(const Boy *b) { return 110 + (int32_t)(b - s_boy) * 37 % 90; }
static int32_t sitting(const Boy *b) { return b->task == IDLE && b->rest >= sits_after(b); }

static void go(Boy *b, uint8_t task)
{
    if (task != IDLE && sitting(b))
        b->rise = RISE;
    b->rest = 0;
    b->task = task;
    b->timer = 0;
}

/* where he puts it down from: a step outside the line */
static float give_x(void) { return s_re.x < 336.0f ? s_re.x - 9.0f : s_re.x + 9.0f; }

static void restart_begins(void)
{
    memset(&s_re, 0, sizeof s_re);
    memset(&s_roll, 0, sizeof s_roll);
    for (int32_t i = 0; i < BOYS; i++)          /* (whatever the one before left undone) */
        if (s_boy[i].task != IDLE)
            go(&s_boy[i], GO_HOME);
    s_re.on = 1;
    s_re.x = (float)(int16_t)_foulXCoordinate;
    s_re.y = (float)(int16_t)_foulYCoordinate;
    s_re.goalKick = _gameState == ST_GOAL_OUT_LEFT || _gameState == ST_GOAL_OUT_RIGHT;
    s_out.on = 1;
    s_out.got = 0;
    s_out.fetcher = -1;
    s_re.giver = s_re.goalKick ? nearest(s_re.x, s_re.y < 449.0f ? PITCH_T : PITCH_B, 1, 1, -1)
                               : nearest(s_re.x, s_re.y, 1, 0, -1);
    if (s_re.giver >= 0)
        go(&s_boy[s_re.giver], GO_GIVE);
    else
        s_re.placed = 1;                        /* (no one with a ball near: as the game does it) */
}

static void restart_ends(void)
{
    s_re.on = 0;
    s_roll.on = 0;
    if (s_re.giver >= 0 && s_boy[s_re.giver].task <= ROLL && s_boy[s_re.giver].task >= GO_GIVE)
        go(&s_boy[s_re.giver], GO_HOME);
    s_re.giver = -1;
    /* one still on the pitch as play goes on would be a second ball: it is gone */
    if (s_out.on && !s_out.got && s_out.x > PITCH_L && s_out.x < PITCH_R && s_out.y > PITCH_T && s_out.y < PITCH_B)
        s_out.on = 0;
}

/* The ball's side of a restart: the match's ball followed until the engine takes it to the spot. */
static void restart_frame(void)
{
    const float bx = (float)_ballSprite.x.raw / 65536.0f, by = (float)_ballSprite.y.raw / 65536.0f,
                bz = (float)_ballSprite.z.raw / 65536.0f;
    s_re.t++;
    if (!s_re.set && _ballSprite.speed == 0 && fabsf(bx - s_re.x) < 1.5f && fabsf(by - s_re.y) < 1.5f &&
        _ballSprite.destX == _ballSprite.x.s.i)
        s_re.set = 1;
    if (!s_re.set && !s_out.got) {
        s_out.x = bx;
        s_out.y = by;
        s_out.z = bz;
    } else
        s_out.z = 0.0f;
    if (_gameStatePl == ST_WAITING_ON_PLAYER && !s_re.placed) {     /* the taker is ready: it is there */
        s_re.placed = 1;
        s_roll.on = 0;
        if (s_re.giver >= 0) {
            s_boy[s_re.giver].ball = 0;
            go(&s_boy[s_re.giver], GO_HOME);
        }
    }
    /* who fetches the other one: the boy who gave his, or another when it is far from him */
    if (s_out.on && !s_out.got && s_out.fetcher < 0 && s_re.t >= 15) {
        const float dx = s_out.x - s_re.x, dy = s_out.y - s_re.y;
        const int32_t far = s_re.giver < 0 || dx * dx + dy * dy > 120.0f * 120.0f;
        if (far)
            s_out.fetcher = nearest(s_out.x, s_out.y, 0, 0, s_re.giver);
        if (s_out.fetcher < 0 && s_re.giver >= 0 && s_re.placed && s_boy[s_re.giver].task == GO_HOME)
            s_out.fetcher = s_re.giver;
        if (s_out.fetcher >= 0) {
            Boy *b = &s_boy[s_out.fetcher];
            b->spare |= b->ball;
            b->ball = 0;
            go(b, GO_FETCH);
        }
    }
}

/* From x, y to the restart's spot, to stop there: as fast as the ground's friction asks for, a
 * firmer push (and more friction) when the time is short. */
static void roll_starts(float x, float y)
{
    const float dx = s_re.x - x, dy = s_re.y - y, d = sqrtf(dx * dx + dy * dy);
    int32_t ex, ey;                     /* (what the engine moves a ball of this speed a frame) */
    CalculateDeltaXAndY(1000, 0, 0, 0, 1024, &ex, &ey);
    const float pace = (float)ex / 65536.0f / 1024.0f;
    float brake = (float)(_kBallGroundConstant + _pitchBallSpeedFactor);
    if (d < 1.0f || pace <= 0.0f || brake < 1.0f) {
        s_re.placed = 1;
        return;
    }
    const float left = s_re.t < IN_TIME - 30 ? (float)(IN_TIME - s_re.t) : 30.0f;
    brake = fmaxf(brake, 2.0f * d / (pace * left * left));
    s_roll.on = 1;
    s_roll.image = SPR_BALL_STILL;
    s_roll.x = x;
    s_roll.y = y;
    s_roll.z = 2.0f;
    s_roll.brake = brake;
    s_roll.speed = sqrtf(2.0f * brake * d / pace);
    s_roll.ux = dx / d * pace;
    s_roll.uy = dy / d * pace;
    s_roll.timer = 0;
}

static void roll_frame(void)
{
    if (!s_roll.on)
        return;
    s_roll.x += s_roll.ux * s_roll.speed;
    s_roll.y += s_roll.uy * s_roll.speed;
    s_roll.z = fmaxf(s_roll.z - 1.0f, 0.0f);
    s_roll.timer = (int16_t)(s_roll.timer - (((int32_t)s_roll.speed >> 9) + 1));    /* (ball_physics.c) */
    if (s_roll.timer < 0) {
        s_roll.timer = _ballSprite.frameDelay;
        s_roll.image = s_roll.image > SPR_BALL ? s_roll.image - 1 : SPR_BALL_STILL;
    }
    s_roll.speed -= s_roll.brake;
    if (s_roll.speed <= 0.0f) {
        s_roll.on = 0;
        s_re.placed = 1;
        s_count.given++;
    }
}

static void boy_frame(int32_t n)
{
    Boy *b = &s_boy[n];
    b->moving = 0;
    if (b->rise) {
        b->rise--;
        return;
    }
    switch (b->task) {
    case GO_GIVE:
        if (s_re.goalKick) {
            if (run_to(b, s_re.x, b->hy, RUN) || s_re.t >= LATE - 30)
                go(b, ROLL);
        } else if (run_to(b, give_x(), s_re.y + 1.0f, RUN))
            go(b, PUT_DOWN);
        else if (s_re.t >= LATE)
            go(b, ROLL);
        break;
    case PUT_DOWN:
        b->dir = s_re.x < b->x ? TO_LEFT : TO_RIGHT;
        if (++b->timer == PUT_FRAMES / 2) {
            b->ball = 0;
            s_re.placed = 1;
            s_count.given++;
        } else if (b->timer >= PUT_FRAMES)
            go(b, GO_HOME);
        break;
    case ROLL:
        look_at(b, s_re.x - b->x, s_re.y - b->y);
        if (++b->timer == ROLL_AT) {
            b->ball = 0;
            roll_starts(b->x, b->y);
        } else if (b->timer >= ROLL_FRAMES)
            go(b, GO_HOME);
        break;
    case GO_FETCH: {
        if (!s_out.on || s_out.got) {
            go(b, GO_HOME);
            break;
        }
        /* on the pitch only once it has nearly stopped, and never far in */
        const int32_t rolls = s_re.on && !s_re.set && _ballSprite.speed > 260;
        if (in_from_line(b, s_out.x, s_out.y) > FAR_IN) {
            go(b, GO_HOME);
            break;
        }
        float tx = s_out.x + (s_out.x < b->x ? 7.0f : -7.0f), ty = s_out.y + 1.0f;
        if (rolls) {                            /* (level with it, behind his line) */
            if (b->side <= RIGHT)
                tx = lane_of(b);
            else
                ty = b->hy;
        } else if (b->side == LEFT && s_out.x > 52.0f && lane_of(b) > b->hx)
            tx = fmaxf(tx, lane_of(b));         /* (he reaches for it: somebody may be standing beside it) */
        if (run_to(b, tx, ty, RUN) && !rolls)
            go(b, PICK_UP);
        break;
    }
    case PICK_UP:
        look_at(b, s_out.x - b->x, 0.0f);
        if (++b->timer == PUT_FRAMES / 2) {
            s_out.got = 1;
            b->ball = 1;
            s_count.fetched++;
        } else if (b->timer >= PUT_FRAMES)
            go(b, GO_HOME);
        break;
    case GO_HOME:
        if (run_to(b, b->hx, b->hy, b->x > PITCH_L && b->x < PITCH_R && b->y > PITCH_T && b->y < PITCH_B ? RUN : TROT))
            go(b, IDLE);
        break;
    default:                                    /* watching the play */
        b->dir = b->side == TOP ? DOWN : b->side == BOTTOM ? UP : b->side == RIGHT ? TO_LEFT : TO_RIGHT;
        if (!b->ball && b->spare) {
            b->ball = 1;
            b->spare = 0;
        }
        if (b->rest < 1000)
            b->rest++;
        if (!b->ball || b->spare) {             /* (handed another one, or the second taken, out of the picture) */
            float px, py;
            ModApi_LightFromWorld(b->x, b->y, &px, &py);
            const int32_t seen = px > -10.0f && py > -4.0f && px < (float)_screen_width + 10.0f && py < (float)_screen_height + 16.0f;
            if (b->timer < 100)
                b->timer++;
            else if (!seen) {
                b->ball = 1;
                b->spare = 0;
            }
        }
        break;
    }
}

void BallBoys_Begin(void)
{
    if (!playing())
        return;
    for (int32_t i = 0; i < BOYS; i++)
        s_boy[i].drawn = 0;
    s_balls = 1;
    const uint32_t f = ModApi_MatchFrames();
    if (f == s_last)
        return;
    int32_t n = f > s_last ? (int32_t)(f - s_last) : 1;
    s_last = f;
    if (n > 5)
        n = 5;
    while (n-- > 0) {
        const int32_t waits = restart_waits();
        if (waits && (!s_re.on || (float)(int16_t)_foulXCoordinate != s_re.x || (float)(int16_t)_foulYCoordinate != s_re.y))
            restart_begins();
        else if (!waits && s_re.on)
            restart_ends();
        if (s_re.on)
            restart_frame();
        for (int32_t i = 0; i < BOYS; i++)
            boy_frame(i);
        roll_frame();
    }
}

/* ---- drawing ---- */
/* The match's kit: one of six, by the mod's own dice, none whose shirt is a team's while there is
 * another. */
static void kit(void)
{
    static const struct { uint8_t c[5][3]; } kKits[] = {     /* a tracksuit: the top, its sleeves, the trousers, their stripe, the shoes */
        { { { 255, 255, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 255, 255, 0 }, { 255, 255, 255 } } },
        { { { 255, 255, 0 }, { 0, 0, 187 }, { 0, 0, 187 }, { 255, 255, 255 }, { 255, 255, 255 } } },
        { { { 221, 17, 34 }, { 255, 255, 255 }, { 0, 0, 102 }, { 255, 255, 255 }, { 255, 255, 255 } } },
        { { { 255, 255, 0 }, { 102, 0, 34 }, { 102, 0, 34 }, { 255, 255, 0 }, { 255, 255, 255 } } },
        { { { 0, 153, 255 }, { 0, 153, 255 }, { 0, 0, 102 }, { 255, 255, 255 }, { 255, 255, 255 } } },
        { { { 255, 102, 0 }, { 255, 102, 0 }, { 0, 0, 0 }, { 255, 102, 0 }, { 255, 255, 255 } } },
    };
    enum { KITS = sizeof kKits / sizeof kKits[0] };
    static uint32_t dice;
    int32_t shirt[2] = { -1, -1 }, other;
    for (int32_t i = 0; i < 2; i++)
        if (!ModApi_MatchKit(i, &other, &shirt[i], &other, &other))
            shirt[i] = -1;
    dice = (dice ^ ModApi_Ticks()) * 1664525u + 1013904223u;
    uint32_t k = (dice >> 16) % KITS;
    for (int32_t i = 0; i < KITS; i++, k = (k + 1) % KITS) {
        const int32_t c = ModApi_NearestColour(kKits[k].c[0][0], kKits[k].c[0][1], kKits[k].c[0][2]);
        if (c != shirt[0] && c != shirt[1])
            break;
    }
    const char *asked = getenv("SWOS_MATCHDAY_KIT");    /* (0 .. 5: to look at one) */
    if (asked)
        k = (uint32_t)atoi(asked) % KITS;
    uint8_t c[5];
    for (int32_t i = 0; i < 5; i++)
        c[i] = ModApi_NearestColour(kKits[k].c[i][0], kKits[k].c[i][1], kKits[k].c[i][2]);
    s_kit.body = c[0];
    s_kit.shade = ModApi_NearestColour(kKits[k].c[0][0] * 3 / 4, kKits[k].c[0][1] * 3 / 4, kKits[k].c[0][2] * 3 / 4);
    s_kit.sleeve = c[1];
    s_kit.trousers = c[2];
    s_kit.stripe = c[3];
    s_kit.shoe = c[4];
}

static void colours(void)
{
    for (uint16_t i = 0; i < 3; i++) {          /* (the game's three faces) */
        uint16_t t[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 3, 3, 12, 13, 3, 3 };
        ConvertColorTableToSkinColor(i, t);
        for (int32_t c = 0; c < 16; c++)
            s_col[i][c] = (uint8_t)t[c];
    }
    s_col[0][9] = s_col[0][12] = s_col[0][13] = ModApi_NearestColour(102, 34, 0);     /* (brown hair) */
    for (int32_t i = 0; Jugadores_Colour && i < 3; i++)
        for (int32_t c = 4; c < 14; c++)
            if (Jugadores_Colour(i, c) != c)
                s_col[i][c] = Jugadores_Colour(i, c);
    kit();
    s_coloured = 1;
}

/* a ball on the ground or in the air, as the game draws the match's; in hands: no shadow */
static void draw_ball(int32_t image, float x, float y, float z, int32_t shadow)
{
    const int16_t ix = (int16_t)lroundf(x), iy = (int16_t)lroundf(y), iz = (int16_t)lroundf(z);
    SpriteGraphics **table = (SpriteGraphics **)_spriteGraphicsPtr;
    if (ModApi_PitchTilted()) {
        if (shadow && table[SPR_BALL_SHADOW])
            View3D_Figure(table[SPR_BALL_SHADOW], x + z * 0.5f, y + z * 0.25f, 0.0f, 0);
        if (table[image])
            View3D_Figure(table[image], x, y + 0.1f, z, 0);
        return;
    }
    if (shadow && !(Floodlights_BallShadow && Floodlights_BallShadow(x + z * 0.5f, y + z * 0.25f)))
        DrawSpriteHotspotInCameraView(SPR_BALL_SHADOW, (int16_t)(ix + iz / 2), (int16_t)(iy + iz / 4));
    DrawSpriteHotspotInCameraView((uint16_t)image, ix, (int16_t)(iy - iz));
    const SpriteGraphics *g = table[image];
    if (BallColour_Also && g)
        BallColour_Also(ix - g->centerX - Render_CameraX() + _menu_draw_x_offset, iy - iz - g->centerY - Render_CameraY(),
                        g->pixWidth, g->nlines);
}

/* The boy's picture from a player's frame: a row less of the shirt and of the shorts, and from in
 * front or behind one of the hair, a column less of the head and two of the shoulders; bent, the knees and the waist folded and the head and shoulders
 * forward. The shirt is what lies within the body's width (the shorts'), the rest its sleeves. */
#define FIG_W 32                        /* (a row: two of the game's 16s) */
#define FIG_H 20
#define FIG_X 4                         /* (room to lean, and for the legs of one sitting) */

/* One of the raw picture's parts in his tracksuit. `side`: 0 outside the body's width (the arms), 1 within it, 2 its
 * last column: the top's dark side, the trousers' stripe. One of the three wears a cap. */
static uint8_t part(const Boy *b, uint8_t v, int32_t up, int32_t side)
{
    if (up >= 6 && v && v <= 3)         /* (no eyes, as nobody has them: mod_jugadores.c's no_eyes) */
        v = v == 2 ? 6 : 5;
    if ((v == 9 || v == 12 || v == 13) && up >= 11 && b->look == 2)
        return s_kit.trousers;
    if (v == 10 || v == 11)
        return up <= 5 || !side ? s_kit.sleeve : side == 2 ? s_kit.shade : s_kit.body;
    if (up == 0 && v && v <= 3)
        return s_kit.shoe;
    if (v == 14 || v == 15 || (v >= 4 && v <= 6 && (up < 5 || (up == 5 && side))) || (up < 4 && v && v <= 3))
        return side == 2 && up > 1 ? s_kit.stripe : s_kit.trousers;
    return v < 16 ? s_col[b->look][v] : v;
}

/* Sitting on the grass: his own head and shirt, and under them the legs, crossed or the knees drawn
 * up. b the top, w the trousers, t their stripe, s an arm, 3 a shoe, 8 the shadow. */
static const char *const kSide[] = { "......ww", "bbbbswwt", "bbbssswt", "bwwww.wt", "wwww..33", "..88888888" };
static const char *const kFront[] = { ".swwwwws.", ".twwwwwt.", ".wwt.tww.", "..33.33..", "...8888888" };
static const char *const kBack[] = { ".swwwwws.", ".wwwwwww.", "...8888888" };

/* Where a column of his goes, -1 nowhere: a child's head is narrower than a man's, and his shoulders. */
static int32_t narrow(int32_t c, int32_t up, int32_t across, int32_t head)
{
    if (up >= 9)
        return c == head ? -1 : c - (c > head);
    if (!across || up < 5)
        return c;
    return c == 1 || c == 7 ? -1 : c == 0 ? 1 : c == 8 ? 7 : c;
}

static void make_boy(const Boy *b, int32_t step, int32_t bent, int32_t sits, uint8_t *pix, SpriteGraphics *out)
{
    const SpriteGraphics *g = &s_raw.hdr[b->dir][step];
    const uint8_t *src = s_raw.pix[b->dir][step];
    const int32_t foot = g->centerY;    /* (its boots' row; the parts are counted from it) */
    const int32_t lean = !bent ? 0 : b->dir >= UP_RIGHT && b->dir <= DOWN_RIGHT ? 1 : b->dir >= DOWN_LEFT ? -1 : 0;
    const int32_t across = b->dir == UP || b->dir == DOWN;      /* (seen from in front or behind) */
    int32_t x0 = 16, x1 = -1;           /* the body's width: the shorts' */
    for (int32_t c = 0; c < 16; c++)
        if (src[(foot - 5) * 16 + c] == 14 || src[(foot - 5) * 16 + c] == 15) {
            x0 = c < x0 ? c : x0;
            x1 = c;
        }
    int32_t n = 0, centre = 0;
    memset(pix, 0, FIG_W * FIG_H);
    for (int32_t r = 0; r < g->nlines; r++) {
        const int32_t up = foot - r;    /* rows above the boots */
        if (((up == 3 || up == 4) && !sits) || (across && up == 11) || (bent && (up == 5 || up == 6)))
            continue;
        if (sits && up < (across ? 6 : 8))
            break;
        if (up == 0)
            centre = n;
        const int32_t dx = FIG_X + (up >= 7 ? lean : 0);
        for (int32_t c = 0, to; c < 16; c++)
            if (src[r * 16 + c] && (to = src[r * 16 + c] == 8 ? c : narrow(c, up, across, across ? 3 : 1)) >= 0)
                pix[n * FIG_W + dx + to] = part(b, src[r * 16 + c], up, c < x0 || c > x1 ? 0 : c == x1 && x1 - x0 > 1 ? 2 : 1);
        n++;
    }
    if (sits) {
        const char *const *legs = b->dir == UP ? kBack : b->dir == DOWN ? kFront : kSide;
        const int32_t rows = b->dir == UP ? 3 : b->dir == DOWN ? 5 : 6;
        const uint8_t skin = s_col[b->look][5];
        if (!across)
            n--;                        /* (the first row of it goes on the last of his own) */
        for (int32_t r = 0; r < rows; r++, n++)
            for (int32_t c = 0; legs[r][c]; c++) {
                const char v = legs[r][c];
                const int32_t x = FIG_X + (b->dir == TO_LEFT && v != '8' ? 4 - c : c);
                if (v != '.')
                    pix[n * FIG_W + x] = v == 'b' ? s_kit.body : v == 'w' ? s_kit.trousers : v == 't' ? s_kit.stripe : v == 's' ? skin
                                       : v == '3' ? s_kit.shoe : 8;
            }
        centre = n - 2;
    }
    memset(out, 0, sizeof *out);
    out->sprData = pix;
    out->pixWidth = (int16_t)(g->pixWidth + 2 * FIG_X);
    out->nlines = (int16_t)n;
    out->wquads = FIG_W / 16;
    out->centerX = (int16_t)(g->centerX + FIG_X);
    out->centerY = (int16_t)centre;
}

static void draw_boy(Boy *b)
{
    b->drawn = 1;
    float px, py;
    const int32_t tilted = ModApi_PitchTilted();
    ModApi_LightFromWorld(b->x, b->y, &px, &py);
    if (tilted) {                       /* (the 3D view sees more than the frame) */
    } else if (px < -12.0f || py < -4.0f || px > (float)_screen_width + 12.0f || py > (float)_screen_height + 16.0f)
        return;
    if (!s_coloured) {
        if (ModApi_MatchFrames() < 3)
            return;                     /* (the match's palette is not up yet) */
        colours();
    }
    /* the figure, then its shadow on the ground beside it (the Floodlights mod's instead, if on) */
    static uint8_t pix[FIG_W * FIG_H];
    SpriteGraphics g;
    static const uint8_t kStep[4] = { 0, 1, 2, 1 };     /* (the players' own) */
    const int32_t bent = b->task == PUT_DOWN || b->task == PICK_UP || (b->task == ROLL && b->timer < ROLL_AT + 5) ||
                         b->rise || (b->task == IDLE && b->rest >= sits_after(b) - RISE);
    const int32_t sits = sitting(b);
    make_boy(b, !bent && b->moving ? kStep[(b->step / 5) & 3] : 1, bent && !sits, sits, pix, &g);
    if (tilted)
        View3D_Figure(&g, b->x, b->y, 0.0f, 1);
    else if (Floodlights_FigureBegin && Floodlights_FigureEnd)
        Floodlights_FigureBegin(&g, b->x, b->y);
    const int32_t x0 = fm_floori(px + 0.5f) - g.centerX, y0 = fm_floori(py + 0.5f) - g.centerY;
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    for (int32_t r = 0; !tilted && r < g.nlines; r++)
        for (int32_t c = 0; c < FIG_W; c++) {
            const int32_t x = x0 + c, y = y0 + r;
            const uint8_t p = pix[r * FIG_W + c];
            if (p && x >= 0 && y >= 0 && x < _screen_width && y < _screen_height)
                fb[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x] = p;
        }
    if (b->ball && sits)                /* (on the grass by him; no further in than x 71: the assistant) */
        draw_ball(SPR_BALL_STILL, b->x + (b->dir == TO_LEFT ? -9.0f : b->dir == TO_RIGHT ? (b->x > 63.0f && b->x < 65.0f ? 7.0f : 9.0f) : 8.0f), b->y + 1.0f, 0.0f, 1);
    if (!tilted && Floodlights_FigureEnd)
        Floodlights_FigureEnd();
    if (b->ball && !sits && b->dir != UP) {
        static const int8_t kHold[DIRS] = { 0, 3, 3, 2, 0, -2, -3, -3 };
        draw_ball(SPR_BALL_STILL, b->x + kHold[b->dir] + (bent ? kHold[b->dir] / 2 : 0), b->y, bent ? 0.0f : 1.0f, 0);
    }
    s_count.drawn++;
}

/* (out of the frame, but the 3D view would show it: the ball somebody has) */
void BallBoys_Outside(const Sprite *spr)
{
    if (playing() && ModApi_PitchTilted() && (spr == &_ballSprite || spr->imageIndex == SPR_BALL_SHADOW) && BallBoys_HideBall())
        View3D_Instead(NULL, 0, 0, 0, 0, 0);
}

/* Among the sprites, back to front: the balls on the ground before any of them, each boy before the
 * first one nearer the camera than him. */
int32_t BallBoys_Sprite(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x)
{
    (void)gfx;
    if (!playing())
        return 0;
    if ((spr == &_ballSprite || spr->imageIndex == SPR_BALL_SHADOW) && BallBoys_HideBall() && ModApi_PitchTilted())
        View3D_Instead(NULL, 0, 0, 0, 0, 0);    /* (it has it already: out again, before the boys go in) */
    if (s_balls) {
        s_balls = 0;
        if (s_out.on && !s_out.got && (s_re.set || !s_re.on))
            draw_ball(SPR_BALL_STILL, s_out.x, s_out.y, 0.0f, 1);
        if (s_re.on && s_re.placed && !s_re.set)
            draw_ball(SPR_BALL_STILL, s_re.x, s_re.y, 0.0f, 1);
        for (int32_t i = 0; i < BOYS; i++)
            if (s_boy[i].spare)
                draw_ball(SPR_BALL_STILL, s_boy[i].hx, s_boy[i].hy, 0.0f, 1);
        if (s_roll.on)
            draw_ball(s_roll.image, s_roll.x, s_roll.y, s_roll.z, 1);
    }
    for (int32_t i = 0; i < BOYS; i++)
        if (!s_boy[i].drawn && (float)spr->y.s.i >= s_boy[i].y)
            draw_boy(&s_boy[i]);
    if ((spr == &_ballSprite || spr->imageIndex == SPR_BALL_SHADOW) && BallBoys_HideBall()) {
        *x = -500;                      /* (and the ball colour mod finds nothing to colour there) */
        return 1;
    }
    return 0;
}

void BallBoys_End(void)
{
    if (!playing())
        return;
    for (int32_t i = 0; i < BOYS; i++)
        if (!s_boy[i].drawn)
            draw_boy(&s_boy[i]);
}
#endif
