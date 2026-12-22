/*
 * matchday_ballboys.c -- the Matchday mod's ball boys (SDL): four along each touchline and two
 * behind each goal, each with a ball in his arms, between the boards and the assistant referee.
 *
 * When the ball goes out the nearest one runs with his to where the restart is taken: he puts it
 * down there for a throw-in or a corner, tosses it to the spot from behind the goal line for a goal
 * kick. The player comes and picks it up. The ball that went out rolls on, stops, and the same boy
 * (another when it is far) fetches it and trots back to his place.
 *
 * THE PICTURE ONLY. The engine lets the ball roll, then sets it at the restart's place well before
 * the taker gets there (some 90-140 frames after it went out; he comes some 45 later): this only
 * chooses when that ball is seen, and draws the others. Nothing waits for a boy: when the taker is
 * ready the ball is simply there.
 */
#ifdef SWOS_SDL_BUILD
#include "matchday_ballboys.h"
#include "mod_api.h"
#include "display.h"
#include "sprites.h"

#include <math.h>
#define MOD_FASTMATH_NAMES
#include "mod_fastmath.h"
#include <string.h>

#define SHADOW_COLOUR 8                 /* (mod_floodlights.c: the figures' own shadow's) */
#define SPR_BALL 1065
#define SPR_BALL_SHADOW 1069
#define PITCH_L 81.0f                   /* the lines (ball_physics.c) */
#define PITCH_R 590.0f
#define PITCH_T 129.0f
#define PITCH_B 769.0f

extern Sprite _ballSprite;
extern uint16_t _gameState, _gameStatePl, _foulXCoordinate, _foulYCoordinate;
extern volatile uintptr_t _frontbufferBasePtr, _spriteGraphicsPtr;
extern int _menu_draw_x_offset, _screen_width, _screen_height;

/* (the other mods' part, when they are in the build and on) */
extern int32_t Floodlights_FigureBegin(SpriteGraphics *g, float wx, float wy) __attribute__((weak));
extern void Floodlights_FigureEnd(void) __attribute__((weak));
extern int32_t Floodlights_BallShadow(float wx, float wy) __attribute__((weak));
extern void BallColour_Also(int32_t x, int32_t y, int32_t w, int32_t h) __attribute__((weak));

/* ---- the drawings: a head, a body and legs put together (side views face right) ----
 * h hair, s skin, w the eye, k black (sleeves, trousers), y the bib. The foot is at column 5 of the
 * last row. */
#define ART_W 11
#define ART_H 13
enum { HEAD_SIDE, HEAD_FRONT, HEAD_BACK, HEADS };
static const char *const kHead[HEADS][5] = {
    { "...hhhh....", "..hhhhhh...", "..hhhsss...", "..hhsswk...", "...ssss...." },
    { "...hhhhh...", "..hhhhhhh..", "..hhssshh..", "..hskskhh..", "....sss...." },
    { "...hhhhh...", "..hhhhhhh..", "..hhhhhhh..", "...hhhhh...", "....sss...." },
};
enum { BODY_SIDE, BODY_SIDE_BALL, BODY_THROW, BODY_FRONT, BODY_FRONT_BALL, BODIES };
static const char *const kBody[BODIES][4] = {
    { "...yyyy....", "...ykyy....", "...ykyy....", "...yysy...." },
    { "...yyyy....", "...ykkyy...", "...yykkkss.", "...yyyy...." },
    { "...yyyykkss", "...yykkk...", "...yyyy....", "...yyyy...." },
    { "..yyyyyyy..", ".kyyyyyyyk.", ".kyyyyyyyk.", ".s.yyyyy.s." },
    { "..yyyyyyy..", ".kyyyyyyyk.", ".kkyyyyykk.", "...syyys..." },
};
enum { LEGS_SIDE, LEGS_SIDE_A, LEGS_SIDE_B, LEGS_FRONT, LEGS_FRONT_A, LEGS_FRONT_B, LEGS };
static const char *const kLegs[LEGS][4] = {
    { "...kkkk....", "...kkkk....", "....kk.....", "....kkk...." },
    { "...kkkk....", "..kkk.kk...", ".kk....kk..", ".k.....kk.." },
    { "...kkkk....", "...kkkk....", "..kk.kk....", "..k...kk..." },
    { "...kkkkk...", "...kk.kk...", "...kk.kk...", "...kk.kk..." },
    { "...kkkkk...", "...kk.kk...", "...kk.kk...", "...kk......" },
    { "...kkkkk...", "...kk.kk...", "...kk.kk...", "......kk..." },
};
static const char *const kCrouch[ART_H] = {
    "...........", "...........", "...........", "...hhhh....", "..hhhhhh...", "..hhhsss...", "..hhsswk...",
    "...ssss....", "..yyyykk...", "..yyyyykkss", ".kkkkkkk...", ".kkkk.kk...", ".kk...kkk..",
};

/* ---- the boys ---- */
enum { LEFT, RIGHT, TOP, BOTTOM };      /* which line he is behind */
enum { IDLE, GO_GIVE, PUT_DOWN, TOSS, GO_FETCH, PICK_UP, GO_HOME };
enum { FACE_SIDE, FACE_FRONT, FACE_BACK };
typedef struct {
    float hx, hy;                       /* his place */
    float x, y;
    uint8_t side, task, ball, face, left, moving, look;
    int16_t timer;                      /* frames into PUT_DOWN, TOSS, PICK_UP; without a ball, at home */
    uint16_t step;
    uint8_t drawn;
} Boy;

/* Behind the assistants' lines (x 77 and 594, src/mod_referee.c) and in front of the boards; the
 * left side's clear of the dugouts (y 389 and 485), the goals' of the nets. */
static const struct { float x, y; uint8_t side; } kPlace[] = {
    { 62, 185, LEFT },  { 62, 315, LEFT },  { 62, 575, LEFT },  { 62, 710, LEFT },
    { 609, 185, RIGHT }, { 609, 315, RIGHT }, { 609, 575, RIGHT }, { 609, 710, RIGHT },
    { 215, 111, TOP }, { 465, 111, TOP }, { 215, 789, BOTTOM }, { 465, 789, BOTTOM },
};
#define BOYS ((int32_t)(sizeof kPlace / sizeof kPlace[0]))
#define RUN 1.75f                       /* (px a frame) */
#define TROT 0.95f
#define PUT_FRAMES 18
#define TOSS_FRAMES 34
#define TOSS_AT 6                       /* (the ball leaves his hands) */
#define LATE 85                         /* a boy still on his way by then tosses it from where he is */

static Boy s_boy[BOYS];
static int32_t s_on, s_coloured;
static uint32_t s_last;
static int32_t s_balls;                 /* this frame's balls on the ground are still to draw */
static uint8_t s_col[3][128];           /* each look's colour for an art letter */
static struct { int32_t drawn, given, fetched; } s_count;

/* the restart being taken */
static struct {
    int32_t on, t, goalKick, placed, set;   /* set: the engine has put the match's ball there */
    float x, y;
    int32_t giver;
} s_re;
/* the ball that went out: the match's own until `set`, then left where it was */
static struct { int32_t on, got, fetcher; float x, y, z; } s_out;
static struct { int32_t on; float x, y, z; } s_air;     /* a toss */

void BallBoys_Start(int32_t on)
{
    memset(s_boy, 0, sizeof s_boy);
    memset(&s_re, 0, sizeof s_re);
    memset(&s_out, 0, sizeof s_out);
    memset(&s_air, 0, sizeof s_air);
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
    }
}

void BallBoys_Counts(int32_t *drawn, int32_t *given, int32_t *fetched)
{
    *drawn = s_count.drawn;
    *given = s_count.given;
    *fetched = s_count.fetched;
}

static int32_t playing(void) { return s_on && ModApi_InMatch() && !ModApi_InReplay(); }

int32_t BallBoys_HideBall(void)
{
    if (!playing() || !s_re.on)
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
    if (fabsf(dx) >= fabsf(dy) * 0.8f) {
        b->face = FACE_SIDE;
        b->left = dx < 0.0f;
    } else
        b->face = dy < 0.0f ? FACE_BACK : FACE_FRONT;
}

/* One step to a point: along behind his line first (the assistant and the players are on the other
 * side of it), then in. 1 when he is there. */
static int32_t run_to(Boy *b, float tx, float ty, float v)
{
    float gx = tx, gy = ty;
    if (fabsf(along_line(b, tx, ty) - along_line(b, b->x, b->y)) > 7.0f) {
        if (b->side <= RIGHT)
            gx = b->hx;
        else
            gy = b->hy;
    }
    const float dx = gx - b->x, dy = gy - b->y, d = sqrtf(dx * dx + dy * dy);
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

static void go(Boy *b, uint8_t task)
{
    b->task = task;
    b->timer = 0;
}

/* where he puts it down from: a step outside the line */
static float give_x(void) { return s_re.x < 336.0f ? s_re.x - 9.0f : s_re.x + 9.0f; }

static void restart_begins(void)
{
    memset(&s_re, 0, sizeof s_re);
    memset(&s_air, 0, sizeof s_air);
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
    s_air.on = 0;
    if (s_re.giver >= 0 && s_boy[s_re.giver].task <= TOSS && s_boy[s_re.giver].task >= GO_GIVE)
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
        s_air.on = 0;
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
        if (s_out.fetcher >= 0)
            go(&s_boy[s_out.fetcher], GO_FETCH);
    }
}

static void boy_frame(int32_t n)
{
    Boy *b = &s_boy[n];
    b->moving = 0;
    switch (b->task) {
    case GO_GIVE:
        if (s_re.goalKick) {
            if (run_to(b, s_re.x, b->hy, RUN) || s_re.t >= LATE - 30)
                go(b, TOSS);
        } else if (run_to(b, give_x(), s_re.y + 1.0f, RUN))
            go(b, PUT_DOWN);
        else if (s_re.t >= LATE)
            go(b, TOSS);
        break;
    case PUT_DOWN:
        b->face = FACE_SIDE;
        b->left = s_re.x < b->x;
        if (++b->timer == PUT_FRAMES / 2) {
            b->ball = 0;
            s_re.placed = 1;
            s_count.given++;
        } else if (b->timer >= PUT_FRAMES)
            go(b, GO_HOME);
        break;
    case TOSS: {
        static float fromX, fromY;
        look_at(b, s_re.x - b->x, s_re.y - b->y);
        if (++b->timer < TOSS_AT)
            break;
        if (b->timer == TOSS_AT) {
            b->ball = 0;
            fromX = b->x;
            fromY = b->y;
        }
        const float t = (float)(b->timer - TOSS_AT) / (float)(TOSS_FRAMES - TOSS_AT);
        s_air.on = t < 1.0f;
        s_air.x = fromX + (s_re.x - fromX) * t;
        s_air.y = fromY + (s_re.y - fromY) * t;
        /* up from his hands and down, then two little bounces */
        const float u = t < 0.6f ? t / 0.6f : t < 0.85f ? (t - 0.6f) / 0.25f : (t - 0.85f) / 0.15f;
        const float h = t < 0.6f ? 17.0f : t < 0.85f ? 5.0f : 1.5f;
        s_air.z = 4.0f * h * u * (1.0f - u) + (t < 0.6f ? 8.0f * (1.0f - u) : 0.0f);
        if (t >= 1.0f) {
            s_re.placed = 1;
            s_count.given++;
            go(b, GO_HOME);
        }
        break;
    }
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
                tx = b->hx;
            else
                ty = b->hy;
        }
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
        if (b->side == TOP)
            b->face = FACE_FRONT;
        else if (b->side == BOTTOM)
            b->face = FACE_BACK;
        else {
            b->face = FACE_SIDE;
            b->left = b->side == RIGHT;
        }
        if (!b->ball) {                         /* (handed another one, out of the picture) */
            float px, py;
            ModApi_LightFromWorld(b->x, b->y, &px, &py);
            const int32_t seen = px > -10.0f && py > -4.0f && px < (float)_screen_width + 10.0f && py < (float)_screen_height + 16.0f;
            if (b->timer < 100)
                b->timer++;
            else if (!seen)
                b->ball = 1;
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
    }
}

/* ---- drawing ---- */
static void colours(void)
{
    static const uint8_t hair[3][3] = { { 102, 34, 0 }, { 0, 0, 0 }, { 187, 68, 0 } };
    static const uint8_t skin[3][3] = { { 255, 102, 0 }, { 187, 68, 0 }, { 255, 102, 0 } };
    for (int32_t i = 0; i < 3; i++) {
        s_col[i]['h'] = ModApi_NearestColour(hair[i][0], hair[i][1], hair[i][2]);
        s_col[i]['s'] = ModApi_NearestColour(skin[i][0], skin[i][1], skin[i][2]);
        s_col[i]['w'] = ModApi_NearestColour(255, 255, 255);
        s_col[i]['k'] = ModApi_NearestColour(0, 0, 0);
        s_col[i]['y'] = ModApi_NearestColour(255, 255, 0);
    }
    s_coloured = 1;
}

/* a ball on the ground or in the air, as the game draws the match's; in hands: no shadow */
static void draw_ball(float x, float y, float z, int32_t shadow)
{
    const int16_t ix = (int16_t)lroundf(x), iy = (int16_t)lroundf(y), iz = (int16_t)lroundf(z);
    SpriteGraphics **table = (SpriteGraphics **)_spriteGraphicsPtr;
    if (shadow && !(Floodlights_BallShadow && Floodlights_BallShadow(x + z * 0.5f, y + z * 0.25f)))
        DrawSpriteHotspotInCameraView(SPR_BALL_SHADOW, (int16_t)(ix + iz / 2), (int16_t)(iy + iz / 4));
    DrawSpriteHotspotInCameraView(SPR_BALL, ix, (int16_t)(iy - iz));
    const SpriteGraphics *g = table[SPR_BALL];
    if (BallColour_Also && g)
        BallColour_Also(ix - g->centerX - Render_CameraX() + _menu_draw_x_offset, iy - iz - g->centerY - Render_CameraY(),
                        g->pixWidth, g->nlines);
}

#define FIG_W 16
#define FIG_H (ART_H + 1)
static void draw_boy(Boy *b)
{
    b->drawn = 1;
    float px, py;
    ModApi_LightFromWorld(b->x, b->y, &px, &py);
    if (px < -12.0f || py < -4.0f || px > (float)_screen_width + 12.0f || py > (float)_screen_height + 16.0f)
        return;
    if (!s_coloured) {
        if (ModApi_MatchFrames() < 3)
            return;                     /* (the match's palette is not up yet) */
        colours();
    }
    /* the figure, then its shadow on the ground beside it (the Floodlights mod's instead, if on) */
    static uint8_t pix[FIG_W * FIG_H];
    memset(pix, 0, sizeof pix);
    const int32_t cycle = b->moving ? (b->step / 5) & 3 : 1;    /* a stride, together, the other, together */
    const int32_t legs = cycle == 0 ? 1 : cycle == 2 ? 2 : 0;
    const int32_t side = b->face == FACE_SIDE, mirror = side && b->left;
    const int32_t bent = b->task == PUT_DOWN || b->task == PICK_UP;
    const int32_t thrown = b->task == TOSS && b->timer >= TOSS_AT && b->timer < TOSS_AT + 12;
    static const int8_t kShadow[3][2] = { { 7, 10 }, { 6, 10 }, { 4, 8 } };     /* (rows 11..13: from, to) */
    for (int32_t r = 0; r < 3; r++)
        for (int32_t c = kShadow[r][0]; c <= kShadow[r][1]; c++)
            pix[(ART_H - 2 + r) * FIG_W + c] = SHADOW_COLOUR;
    for (int32_t r = 0; r < ART_H; r++) {
        const char *row;
        if (bent)
            row = kCrouch[r];
        else if (r < 5)
            row = kHead[side ? HEAD_SIDE : b->face == FACE_BACK ? HEAD_BACK : HEAD_FRONT][r];
        else if (r < 9)
            row = kBody[side ? (thrown ? BODY_THROW : b->ball ? BODY_SIDE_BALL : BODY_SIDE)
                             : b->ball && b->face == FACE_FRONT ? BODY_FRONT_BALL : BODY_FRONT][r - 5];
        else
            row = kLegs[(side ? LEGS_SIDE : LEGS_FRONT) + legs][r - 9];
        for (int32_t c = 0; c < ART_W; c++) {
            const char ch = row[mirror ? ART_W - 1 - c : c];
            if (ch != '.')
                pix[r * FIG_W + c] = s_col[b->look][(int32_t)ch];
        }
    }
    SpriteGraphics g;
    memset(&g, 0, sizeof g);
    g.sprData = pix;
    g.pixWidth = FIG_W;
    g.nlines = FIG_H;
    g.wquads = 1;
    g.centerX = 5;
    g.centerY = ART_H - 1;
    if (Floodlights_FigureBegin && Floodlights_FigureEnd)
        Floodlights_FigureBegin(&g, b->x, b->y);
    const int32_t x0 = fm_floori(px + 0.5f) - g.centerX, y0 = fm_floori(py + 0.5f) - g.centerY;
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    for (int32_t r = 0; r < FIG_H; r++)
        for (int32_t c = 0; c < FIG_W; c++) {
            const int32_t x = x0 + c, y = y0 + r;
            const uint8_t p = pix[r * FIG_W + c];
            if (p && x >= 0 && y >= 0 && x < _screen_width && y < _screen_height)
                fb[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x] = p;
        }
    if (Floodlights_FigureEnd)
        Floodlights_FigureEnd();
    if (b->ball && b->face != FACE_BACK) {
        const float d = side ? (b->left ? -4.0f : 4.0f) : 0.0f;
        draw_ball(b->x + d, b->y, bent ? 2.0f : 4.0f, 0);
    }
    s_count.drawn++;
}

/* Among the sprites, back to front: the balls on the ground before any of them, each boy before the
 * first one nearer the camera than him. */
int32_t BallBoys_Sprite(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x)
{
    (void)gfx;
    if (!playing())
        return 0;
    if (s_balls) {
        s_balls = 0;
        if (s_out.on && !s_out.got && (s_re.set || !s_re.on))
            draw_ball(s_out.x, s_out.y, 0.0f, 1);
        if (s_re.on && s_re.placed && !s_re.set)
            draw_ball(s_re.x, s_re.y, 0.0f, 1);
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
    if (s_air.on)
        draw_ball(s_air.x, s_air.y, s_air.z, 1);
}
#endif
