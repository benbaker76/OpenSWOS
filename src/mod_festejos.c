/*
 * mod_festejos.c -- the Goal celebrations mod (bin/mods/festejos): what they do from a goal to the
 * kick-off, by what the goal was worth. SDL.
 *
 * - PILE: late and level or ahead by one, or the match turned round: the scorer runs for the corner, his
 *   mates after him, and they throw themselves on him. The picture goes with them, and only then.
 * - HURRY: still behind, by two or with the time going: he gets the ball out of the net himself and runs
 *   back with it under his arm, a mate at his side.
 * - CALM: four up or more: a jog with an arm raised, and hands slapped.
 * - SHIRT, BENCH: the same goals as the pile, in turns, the picture with him too. He runs with his shirt off and
 *   whirls it; or, when it was not far from his own bench, runs there and into the coach's arms (the Coaches
 *   mod's own man, where he stands), two substitutes out of the dugout after them.
 * - HATTRICK: a man's third, unless they are behind: he gets the ball, holds it up, his mates bow to him, and (while the kick-off waits) he leaves it on the spot himself; else
 *   he throws it to the man who is to put it on the spot.
 * - EAR: the visitors level or go ahead: he stands before the stand with a hand at his ear, and then both.
 * - KNEES, PLANE, HUG, SKY (a finger up, and then two): any other goal, one of them, never the last one again.
 * - OWN GOAL: nobody celebrates. The picture is with him who did it: his hands to his head, down on his
 *   knees, up with his head hung, and a mate comes to him. The others just go back.
 * - THE BALL never jumps to the centre: the beaten goalkeeper, on his knees first, gets it out of the net
 *   and kicks it upfield, and a man of his puts it on the spot.
 *
 * But for those with the picture they come to where the game's camera waits, short of the centre circle. All in the men's own
 * frames (arms up, the final whistle's two reactions, the throw-in's hands on the head), poses over them.
 *
 * THE PICTURE ONLY. The men are where the game has them and the ball where it set it; meanwhile they are
 * drawn somewhere else. The kick-off waits for them (`wait`: the match state stands still, src/picture_hold.c),
 * at a jog or, ahead, a walk; the fire button only hurries it: nobody kicks off till they are all home. Online, or with `wait` off, nothing does: they leave
 * in time to be home for it. What is still away when it is taken runs into its place. No match state is written; the dice are the mod's own.
 *
 * Under the 3D view the men and the ball go to it (include/view3d.h). The run to the bench is for a build
 * with the Coaches mod: without a coach there, those goals are the pile's or the shirt's.
 *
 * SWOS_FESTEJOS_TEST=1 (with SWOS_MOD_MATCH_TEST=1): goals, two of each celebration, at one end and the
 * other; PASS when all were seen and neither the ball nor a man nor the picture was ever seen to jump.
 * =chosen: goals made as with 1, from the tenth on as if late, each celebrated as the mod chooses; PASS when a
 *   man's third was a hattrick's and every late one, level or one ahead, had the picture with it.
 * =natural: the match's own goals, told at the final whistle; SWOS_FESTEJOS_KIND=<name>: all of them so.
 * =<name> (pile, hurry, knees, plane, hug, calm, shirt, bench, ear, sky, hattrick, own): goals made as with 1, all of them so.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "mods.h"
#include "game_types.h"
#include "long_bench.h"
#include "game_state.h"
#include "display.h"
#include "sprites.h"
#include "player_looks.h"
#include "view3d.h"
#include "festejos.h"
#include "pitch_walls.h"                /* View3D_Instead */
#if __has_include("figures.h")
#include "figures.h"                    /* (the medics mod's: the substitutes are drawn with it) */
extern int32_t Figures_Ready(void) __attribute__((weak));
#define FIGURES 1
#endif

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG "festejos"
#define SPR_BALL_STILL 1068
#define SPR_BALL_SHADOW 1069
#define CENTRE_X 336.0f
#define CENTRE_Y 449.0f

extern Sprite **_team1SpritesTable, **_team2SpritesTable, _ballSprite, *_lastPlayerPlayed;
extern TeamGame *_topTeamPtr, *_bottomTeamPtr, _topTeamInGame;
extern TeamGeneralInfo _topTeamData, _bottomTeamData;
extern uint16_t _gameState, _gameStatePl, _breakCameraMode, _playingPenalties, _trainingGame, _injuriesForever;
extern volatile uintptr_t _spriteGraphicsPtr;
extern int _screen_width, _screen_height, _menu_draw_x_offset;

/* the other mods', when they are in the build */
extern int32_t Floodlights_FigureBegin(SpriteGraphics *g, float wx, float wy) __attribute__((weak));
extern void Floodlights_FigureEnd(void) __attribute__((weak));
extern int32_t Floodlights_BallShadow(float wx, float wy) __attribute__((weak));
extern void BallColour_Also(int32_t x, int32_t y, int32_t w, int32_t h) __attribute__((weak));
extern void Light_SpriteOver(const Sprite *spr, const SpriteGraphics *g, int32_t x, int32_t y) __attribute__((weak));
extern void ModHooks_PlayerDrawn(const Sprite *s, const SpriteGraphics *g, int16_t x, int16_t y);
extern int32_t Tecnicos_At(int32_t team, float *x, float *y) __attribute__((weak));
extern void Tecnicos_DrawTo(float y) __attribute__((weak));
extern int32_t PictureHold_Keep(void) __attribute__((weak));               /* (the kick-off waits, src/picture_hold.c) */
extern int32_t PictureHold_On(void) __attribute__((weak));
extern void Player1StatusProc(void), Player2StatusProc(void);
extern uint8_t _pl1Fire, _pl2Fire;
enum { BENCH_GATE = 3 };
extern float Bench_Way(int32_t dugout, int32_t what) __attribute__((weak));     /* (a bench as long as the substitutes: another mod's) */
extern int32_t FreeKick_Where(const Sprite *s, float *x, float *y) __attribute__((weak));

/* ---- the frames ---- a team's players' sets, 101 frames from 227; its goalkeepers', 58 from 833. The first
 * 24 of both are the same: standing and running, the eight ways clockwise from up. */
enum { MEN = 227, MEN_SET = 101, MEN_SETS = 6, KEEPERS = 833, KEEPERS_SET = 58, KEEPERS_SETS = 4 };
enum { UP, UP_RIGHT, TO_RIGHT, DOWN_RIGHT, DOWN, DOWN_LEFT, TO_LEFT, UP_LEFT, DIRS };
static const uint8_t kRun[DIRS][3] = {
    { 2, 0, 1 }, { 23, 22, 21 }, { 8, 6, 7 }, { 17, 16, 15 }, { 5, 3, 4 }, { 14, 13, 12 }, { 11, 9, 10 }, { 20, 19, 18 },
};
enum { F_FRONT = 3, F_ARMS = 24, F_ARMS_UP = 27, F_HEAD_BACK = 32, F_BALL_UP = 33, F_HEAD = 35, F_FLY_RIGHT = 56, F_FLY_LEFT = 57,
       F_LIES_LEFT = 64, F_LIES_RIGHT = 65, F_SAD = 74, F_SADDER = 75 };

/* ---- the poses ---- '*' the frame's pixel, '.' none, S skin, K shaded skin, T sleeve, W shorts, N hair, B black, C the shirt's chest.
 * `drop`: the frame so many rows lower, its feet cut off (his shadow stays). */
#define MARGIN 8
#define PITCH 32
#define ROWS 24
typedef struct { int8_t ox, drop; const char *row[13]; } Pose;
#define ALL "*************"
static const Pose kKneesFront = { 0, 2, { ALL, ALL, ALL, ALL, ALL, ALL, ALL, ALL, ALL, "*********", ".S*****K.", ".SSK.SKK.", "........." } };
static const Pose kKneesSide = { -3, 2, { ALL, ALL, ALL, ALL, ALL, ALL, "S..*****..S", ".TT*****TT.", "...****....", "...WWWW....", "..KWWWWS...", "BTSSKKKK...", "..........." } };
static const Pose kKneels = { 0, 0, { ".........", ".........", ".........", "...NNN...", "..NNNNN..", "..NNNNN..", ".TTNNNTT.", ".TCCCCCT.", "T.CCCCC.T", "S.WWWWW.K", ".SWWWWWK.", ".SSK.SKK." } };
static const Pose kBent = { 0, 0, { ".........", ".........", ".........", "...NNN...", "..NNNNN..", "..NNNNN..", ".TTNNNTT.", ".TTTTTTT.", "T.WWWWW.T", "S.WWWWW.K", "..SK.SK..", "..BB.BB.." } };
static const Pose kArmUp = { 0, 0, { "", "********S", "********T", "********T", "*******TT", "*******T.", "*******..", "*******.." } };
static const Pose kHips = { -1, 0, { "", "", "", "", "", "T*********T", ".S.*****.K.", "..S*****K.." } };
static const Pose kSlapRight = { 0, 0, { "", "", "*****.S..", "*****TK..", "****TT...", "****T....", "****.....", "****....." } };
static const Pose kSlapLeft = { -2, 0, { "", "", "S.*****", "KT*****", ".TT****", "..T****", "...****", "...****" } };
/* a hand on the shoulder of the one on his left */
static const Pose kConsoles = { -3, 0, { ALL, ALL, ALL, ALL, "KTT*****...", "...*****..." } };
static const Pose kHug = { -2, 0, { "", "", "", "", "..TTT***TTT..", "TTTT*****TTTT", "....*****....", "....*****...." } };
static const Pose kHugBack = { -2, 0, { "", "", "", "", "..TCCCCCCCT..", "KTTCCCCCCCTTK", "....*****....", "....*****...." } };
/* the plane, leaning one way and the other; the two strides start at another column */
#define LEAN_A { "", "", "", "", "...T*****TTK.", "..TT*****TT..", "TTTT*****....", "S...*****....", "....*****...." }
#define LEAN_B { "", "", "", "", ".KTT*****T...", "..TT*****TT..", "....*****TTTT", "....*****...S", "....*****...." }
static const Pose kPlane[2][2] = { { { -1, 0, LEAN_A }, { -1, 0, LEAN_B } }, { { -3, 0, LEAN_A }, { -3, 0, LEAN_B } } };
static const Pose kBare[2] = {
    { 0, 0, { "*********", "********S", "********S", "********S", ".SSSBKSSS", "SSSSSSSS.", "S.SSSSS..", "S.WWWWW.." } },
    { 0, 0, { "*********", "S********", "S********", "S********", "SSSSBKSS.", ".SSSSSSSS", "..SSSSS.S", "..WWWWW.S" } },
};
static const Pose kEar = { 0, 0, { "***********", "********...", "*******SS..", "*******SS..", ".TT***..TT.", "TT*****TTT.", "T.*****....", "S.*****...." } };
static const Pose kEars = { -2, 0, { ALL, ALL, "..SS*****SS..", "..SS*****SS..", ".TT..***..TT.", ".TTT*****TTT.", "....*****....", "....*****...." } };
static const Pose kFinger = { 0, 0, { "*******S.", "*******S.", "*******T.", "*******T.", ".TT***TT.", "TT*****..", "T.*****..", "S.*****.." } };
static const Pose kFingers = { 0, 0, { ".S*****S.", ".S*****S.", ".T*****T.", ".T*****T.", ".TT***TT.", "..*****..", "..*****..", "..*****.." } };
static const Pose kBow[2] = {
    { -1, 0, { "..........", "..........", "..........", "..........", ".....TT...", "....TTTNN.", "...TTTTNNN", "..TTTT.NNS", "..WWW...S.", "..WWW..S..", "...SK.....", "...SK.....", "...BBB...." } },
    { -2, 0, { "..........", "..........", "..........", "..........", "...TT.....", ".NNTTT....", "NNNTTTT...", "SNN.TTTT..", ".S...WWW..", "..S..WWW..", ".....SK...", ".....SK...", "....BBB..." } },
};
/* his shirt, whirled over his head: t its other colour */
static const char *const kShirt[2][3] = { { "TTTTT.", ".TTTTT", "..TTT." }, { ".TTT..", "TTTTT.", ".tTTTT" } };

/* ---- the men ---- */
enum { PILE = 1, HURRY, KNEES, PLANE, HUG, CALM, SHIRT, BENCH, EAR, SKY, HATTRICK, OWN, KINDS };
static const char *const kKind[KINDS] = { "", "pile", "hurry", "knees", "plane", "hug", "calm", "shirt", "bench", "ear", "sky", "hattrick", "own" };
enum { SCORER, MATE, KEEPER, PLACER };                                     /* what he is here for */
enum { AWAY, WAITS, GOES, DOES, FETCHES, LIFTS, CARRIES, PUTS, KICKS, HOME }; /* (WAITS: till he is on his feet) */
enum { RUNS, STANDS, JOY, ARMS, FLIES_ON, LIES, FLIGHT, SLIDE, KNEE, HANDS, SLAP, WAVE, HOLDS_HEAD, HANGS_HEAD, KNEELS, BENT, ON_HIPS,
       BARE, EAR_ONE, FINGER, HOLDS_UP, BOWS, CONSOLES };
typedef struct {
    int32_t role, does, looks, n;       /* n: which of the mates */
    int32_t team, slot, dir, moving, step, t, side, drawn;
    float x, y, z;                      /* z: up from the grass, his shadow with him */
    float tx, ty, fx, fy;               /* where he goes; where he threw himself from */
    int32_t sprint;
    float gait;                         /* his strides, by the ground he covers */
    int32_t hops;                       /* he hops, his arms up with it: 1 on the grass, 2 off it */
} Man;
enum { MAX_MEN = 12, TRAIL = 64 };
enum { GONE = -1 };
enum { GAMES, LIES_THERE, HELD, IN_AIR, PLACED, JOINS };                    /* the ball: the game's own, or ours */
/* A hop, `t` frames in, as the game would draw one: three heights and no more, each held (the grass 10, half
 * way 4, the top 10, half way 4), at about the pace its own arms go up and down at the final whistle. */
#define HOP 28
static int32_t hop(int32_t t, int32_t high)
{
    const int32_t k = t < 0 ? 0 : t % HOP;
    return k < 10 ? 0 : k < 14 || k >= 24 ? (high + 1) / 2 : high;
}

static struct {
    int32_t on, kind, big, t, att, over;    /* att: the side it counts for; over: they go home */
    float v, line, x, y;                /* v: +1 the top goal (the centre is down the picture); the scene's place */
    Man man[MAX_MEN];
    int32_t men;
    int32_t ball, still, flight, flown, landed, nobody;
    float bx, by, sx, sy, sz, ex, ey, high, ox, oy, oz;
    Man *holder;
    float trail[TRAIL][2];
    int32_t camera, held, eased;        /* held: it has stayed for the ball; eased: frames since it left */
    float cx, cy;
    struct { float x, y; int32_t dir, moving, step, does, drawn, round; } sub[2];   /* out of the dugout: AWAY, GOES, DOES, HOME */
    int32_t dugout, skip, fire;         /* (skip: the button was pressed: on with it) */
    float home;                         /* the pace they go back at */
    uint8_t shirt, shorts;
} G;
/* where a man comes out of the top dugout and of the bottom one, by the coach's place */
static const float kDoor[2] = { 392.0f, 500.0f };
#define DUGOUT_X 36.0f
#define COACH_X 63.0f
static uint32_t s_last, s_rng;
#define RUN 2.4f                        /* the fastest of the game's men while the ball is out of play (PlayerSpeedsGameStopped, 1248 / 512) */
#define FASTER 3                        /* a button: so many frames in one */
static int32_t s_fired, s_wait, s_test, s_natural, s_chosen, s_only, s_keeperKicks, s_follows, s_before, s_big, s_worst[2], s_hat[2][11];
static struct { int32_t goals, seen[KINDS], drawn[KINDS], kicked, placed, joined, late, ballJumps, manJumps, viewJumps, piled, lateMen, hugged, bowed, subs, wrong, held, left, waited, pressed, cut, last, consoled, ownMade, ownSeen; float worst; } s_t;

static int32_t pick(int32_t n)
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)(s_rng % (uint32_t)n);
}
static Sprite *sprite_of(int32_t team, int32_t slot)
{
    Sprite **tab = team ? _team2SpritesTable : _team1SpritesTable;
    return tab ? tab[slot] : NULL;
}
static float wx(const Sprite *s) { return (float)s->x.raw / 65536.0f; }
static float wy(const Sprite *s) { return (float)s->y.raw / 65536.0f; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static int32_t way(float dx, float dy) { return (int32_t)lroundf(atan2f(dx, -dy) / 0.785398f) & 7; }

/* the first frame of his set, 0 none */
static int32_t set_of(const Sprite *s)
{
    const int32_t i = s->imageIndex;
    if (i >= MEN && i < MEN + MEN_SET * MEN_SETS)
        return i - (i - MEN) % MEN_SET;
    if (i >= KEEPERS && i < KEEPERS + KEEPERS_SET * KEEPERS_SETS)
        return i - (i - KEEPERS) % KEEPERS_SET;
    return 0;
}
static int32_t s_asking;                                                    /* (FreeKick_Where tells of ours too: not when it is us) */
static int32_t able(const Sprite *s)
{
    float x, y;
    s_asking = 1;
    const int32_t busy = s && FreeKick_Where && FreeKick_Where(s, &x, &y);
    s_asking = 0;
    return s && s->visible && !s->sentAway && s->playerState == PL_NORMAL && set_of(s) && !busy;
}

/* The goalkeeper, beaten: the game leaves him where he dived a good while. */
static int32_t down(const Sprite *s)
{
    return s && s->visible && !s->sentAway && s->playerState != PL_NORMAL && set_of(s) >= KEEPERS && s->z.s.i == 0 &&
           s->deltaX.raw == 0 && s->deltaY.raw == 0;
}

/* ---- time ---- */
static int32_t ready(void) { return _gameStatePl == ST_WAITING_ON_PLAYER; }
static int32_t waiting(void) { return _gameState == ST_PLAYERS_TO_INITIAL_POSITIONS && _gameStatePl != ST_GAME_IN_PROGRESS && !_playingPenalties; }
static int32_t is_set(void) { return _breakCameraMode >= 2 && _breakCameraMode != 0xFFFF; }    /* the game's ball is on the spot */

/* Frames until the kick-off, about: when the last man of the match is at his place. */
static int32_t time_left(void)
{
    float far = 0.0f;
    if (ready())
        return 0;
    for (int32_t t = 0; t < 2; t++)
        for (int32_t i = 0; i < 11; i++) {
            const Sprite *s = sprite_of(t, i);
            if (s && s->visible && !s->sentAway && s->playerState == PL_NORMAL)
                far = fmaxf(far, hypotf((float)s->destX - wx(s), (float)s->destY - wy(s)));
        }
    const int32_t walk = (int32_t)(far / 1.3f) + 6, stop = is_set() ? 0 : G.t < 40 ? 215 - G.t : 175 - (G.t < 95 ? G.t : 95);
    return walk > stop ? walk : stop;
}

extern int32_t TvBoard_Telling(void) __attribute__((weak));                 /* (src/tv_board.c, of another mod) */
/* Does the kick-off wait for them? */
static int32_t holds(void) { return s_wait && PictureHold_Keep && ModApi_OfflineMatch(); }

static int32_t seen(float x, float y)
{
    float px, py;
    ModApi_LightFromWorld(x, y, &px, &py);
    if (ModApi_PitchTilted())                                               /* (it sees more than the frame) */
        return px > -140.0f && px < (float)_screen_width + 140.0f && py > -140.0f && py < (float)_screen_height + 40.0f;
    return px > -12.0f && px < (float)_screen_width + 12.0f && py > -4.0f && py < (float)_screen_height + 20.0f;
}

static int32_t runs_home(void) { return G.big || G.kind == HATTRICK; }

/* How long his way home takes: fast where the centre's picture does not show it. */
static int32_t need(const Man *m)
{
    const Sprite *s = sprite_of(m->team, m->slot);
    const float hx = s->destX, hy = s->destY, d = hypotf(m->x - hx, m->y - hy);
    const float half = (float)_screen_height * 0.5f + 16.0f;
    const float side = fabsf(m->x - CENTRE_X) - (float)_screen_width * 0.5f - 12.0f;
    const float off = fminf(fmaxf(fmaxf(fabsf(m->y - CENTRE_Y) - half, side), 0.0f), d);
    return (int32_t)(off / 7.0f + (d - off) / (runs_home() ? 3.0f : 2.7f)) + (runs_home() ? 9 : 14);
}

/* ---- moving ---- */
/* Toward a point, up to `near` px from it; 1 when he is there. */
static int32_t go(Man *m, float x, float y, float near, float pace)
{
    const float dx = x - m->x, dy = y - m->y, d = hypotf(dx, dy);
    if (d <= near) {
        m->moving = 0;
        return 1;
    }
    /* (the kick-off waits for them: nobody has to run faster than the game's men do; a button is another matter) */
    const float s = fminf(holds() && waiting() ? fminf(pace, RUN) : pace, d - near);
    m->x += dx / d * s;
    m->y += dy / d * s;
    if (d > 2.0f)
        m->dir = way(dx, dy);
    m->moving = 1;
    m->step++;
    m->gait += s < 0.6f ? 0.06f : s / 11.0f;
    return d - s <= near;
}

static Man *join(int32_t team, int32_t slot, int32_t role, int32_t n)
{
    if (G.men == MAX_MEN)
        return NULL;
    Man *m = &G.man[G.men++];
    memset(m, 0, sizeof *m);
    m->team = team;
    m->slot = slot;
    m->role = role;
    m->n = n;
    m->does = WAITS;
    return m;
}
static Man *in_it(int32_t team, int32_t slot)
{
    for (int32_t i = 0; i < G.men; i++)
        if (G.man[i].team == team && G.man[i].slot == slot)
            return &G.man[i];
    return NULL;
}
/* A team's man nearest a place, not in it yet; 0 none. */
static int32_t nearest(int32_t team, float x, float y, float most)
{
    int32_t slot = 0;
    for (int32_t i = 1; i < 11; i++) {
        const Sprite *s = sprite_of(team, i);
        if (!able(s) || in_it(team, i))
            continue;
        const float d = hypotf(wx(s) - x, wy(s) - y);
        if (d < most) {
            most = d;
            slot = i;
        }
    }
    return slot;
}
static Man *who(int32_t role)
{
    for (int32_t i = 0; i < G.men; i++)
        if (G.man[i].role == role && G.man[i].does != AWAY)
            return &G.man[i];
    return NULL;
}
static void begins(Man *m, int32_t does) { m->does = does; m->t = 0; m->moving = 0; }

/* ---- the ball ---- */
static void fly(float x, float y, float z, float ex, float ey, float pace, float high)
{
    const float n = hypotf(ex - x, ey - y) / pace;
    G.ball = IN_AIR;
    G.holder = NULL;
    G.sx = x; G.sy = y; G.sz = z;
    G.ex = ex; G.ey = ey;
    G.high = high;
    G.flown = 0;
    G.flight = n < 3.0f ? 3 : (int32_t)n;
}

static void ball_at(float *x, float *y, float *z)
{
    *z = 0.0f;
    if (G.ball == IN_AIR) {
        const float k = (float)G.flown / (float)G.flight;
        *x = G.sx + (G.ex - G.sx) * k;
        *y = G.sy + (G.ey - G.sy) * k;
        if (G.high > 8.0f) {            /* (kicked: up and down, and a bounce) */
            const float a = k < 0.78f ? k / 0.78f : (k - 0.78f) / 0.22f;
            *z = 4.0f * (k < 0.78f ? G.high : G.high * 0.18f) * a * (1.0f - a) + (k < 0.78f ? G.sz * (1.0f - a) : 0.0f);
        } else
            *z = G.sz * (1.0f - k);
    } else if (G.ball == HELD && G.holder) {
        *x = G.holder->x;
        *y = G.holder->y;
        *z = G.holder->does == DOES ? 14.0f : G.holder->does == CARRIES ? 5.0f : 1.0f;
    } else if (G.ball == PLACED) {
        *x = CENTRE_X;
        *y = CENTRE_Y;
    } else if (G.ball == JOINS) {
        const float k = 1.0f - (float)G.flown / (float)G.flight;
        *x = wx(&_ballSprite) + G.ox * k;
        *y = wy(&_ballSprite) + G.oy * k;
        *z = fmaxf((float)_ballSprite.z.raw / 65536.0f + G.oz * k, 0.0f);
    } else {
        *x = G.bx;
        *y = G.by;
    }
}

static void ball_frame(void)
{
    const int32_t set = is_set();
    if (G.landed == 2 && G.ball == GAMES)
        return;
    if (G.ball == GAMES) {
        if (set) {
            G.ball = LIES_THERE;        /* (it has set it down on the spot: it is still seen in the net) */
            G.still = 99;
            return;
        }
        const float x = wx(&_ballSprite), y = wy(&_ballSprite);
        G.still = hypotf(x - G.bx, y - G.by) < 0.3f ? G.still + 1 : 0;      /* (it may bounce there, or the net hold it some px up) */
        G.bx = x;
        G.by = y;
        return;
    }
    if (G.ball == IN_AIR && ++G.flown >= G.flight) {
        G.bx = G.ex;
        G.by = G.ey;
        G.ball = G.landed ? PLACED : LIES_THERE;
        G.landed = 1;
    }
    if (G.ball == PLACED && set) {
        G.ball = GAMES;
        G.landed = 2;
        s_t.placed++;
    }
}
static int32_t ball_lies(void) { return G.ball == LIES_THERE || (G.ball == GAMES && G.still > 4 && _ballSprite.z.s.i < 5 && G.landed != 2); }

/* Up to the ball, stooping, and it is his. In the net, by the goal's mouth. */
static void fetches(Man *m, float pace)
{
    float x = G.bx, y = G.by;
    const float mouth = G.line + G.v * 5.0f;
    const int32_t inside = (G.by - G.line) * G.v < 0.0f;
    if (inside && (m->y - mouth) * G.v > 1.0f) {
        x = clampf(G.bx, 311.0f, 361.0f);
        if (fabsf(m->x - x) > 3.0f || (m->y - mouth) * G.v > 6.0f) {
            m->looks = RUNS;
            go(m, x, mouth + G.v, 1.0f, pace);
            return;
        }
    }
    m->looks = RUNS;
    if (go(m, x, y - 1.0f, 2.5f, pace) && ball_lies())
        begins(m, LIFTS);
}
static void lifts(Man *m, int32_t then)
{
    m->looks = BENT;
    m->dir = DOWN;
    if (++m->t == 6) {
        G.ball = HELD;
        G.holder = m;
    }
    if (m->t >= 12)
        begins(m, then);
}

/* ---- the scenes ---- */
static float ahead(const Man *m) { return (m->y - G.line) * G.v; }          /* px out from the goal line */

/* Where they gather round the scorer: a ring, seen from a little above. */
static const int8_t kRing[6][3] = { { 0, -7, DOWN }, { 0, 7, UP }, { 12, -3, DOWN_LEFT }, { -12, -3, DOWN_RIGHT }, { 12, 4, UP_LEFT }, { -12, 4, UP_RIGHT } };
/* the pile: where each lies, on the ones before him */
static const int8_t kPile[7][2] = { { 0, 0 }, { 5, 2 }, { -5, 3 }, { 3, 5 }, { -2, 8 }, { 1, 11 }, { 0, 0 } };   /* (the last stays by them) */

static void leaves(Man *m)
{
    if (m->does != HOME && m->does != AWAY && m->does != WAITS) {
        if (G.holder == m) {
            G.bx = m->x;
            G.by = m->y;
            G.ball = LIES_THERE;
            G.holder = NULL;
        }
        begins(m, HOME);
        m->sprint = 0;
    }
}

/* The scorer gets the ball himself: nobody kicks it back. */
static int32_t fetched(void) { return G.kind == HURRY || G.kind == HATTRICK; }

/* To the man who is waiting for it by the spot. */
static void throws(Man *m)
{
    const float d = hypotf(G.ex - m->x, G.ey - m->y);
    fly(m->x, m->y, m->does == DOES ? 14.0f : 5.0f, G.ex, G.ey, d / clampf(d / 4.0f, 18.0f, 45.0f), clampf(d * 0.12f, 9.0f, 24.0f));
    begins(m, HOME);
    m->sprint = 0;
}
/* The side of the spot to leave the ball from: he who kicks off is on it already, and another by him. */
static float free_side(const Man *m)
{
    for (int32_t i = 1; i < 11; i++) {
        const Sprite *s = sprite_of(1 - m->team, i);
        if (s && s->visible && !s->sentAway && s->destX < CENTRE_X - 5.0f && s->destX > CENTRE_X - 45.0f && fabsf((float)s->destY - CENTRE_Y) < 14.0f)
            return 1.0f;
    }
    return -1.0f;
}
static void hattrick(Man *m)
{
    const float beside = CENTRE_X + free_side(m) * 12.0f;
    switch (m->does) {
    case FETCHES: fetches(m, 3.3f); break;
    case LIFTS:   lifts(m, CARRIES); break;
    case CARRIES:
        m->looks = RUNS;
        if (G.over) {                                                       /* (and to the middle with it, himself, in no hurry) */
            const float short_ = CENTRE_Y - G.v * 18.0f;                    /* (round him, not through him) */
            if ((m->y - short_) * G.v < -1.0f)
                go(m, beside, short_, 0.5f, 1.9f);
            else if (go(m, beside, CENTRE_Y, 0.5f, 1.9f))
                begins(m, PUTS);
        } else if (go(m, G.x, G.y, 1.0f, 3.3f))
            begins(m, DOES);
        break;
    case PUTS:                                                              /* there you have it, at his feet: and a look at him */
        m->looks = m->t < 12 ? BENT : STANDS;
        m->dir = way(CENTRE_X - m->x, 0.0f);
        if (++m->t == 6) {
            G.landed = 1;
            fly(m->x, m->y, 1.0f, CENTRE_X, CENTRE_Y, 1.5f, 0.0f);
            s_t.left++;
        }
        if (m->t >= 55)
            leaves(m);
        break;
    default:
        s_t.held += m->t == 20;
        m->looks = HOLDS_UP;
        m->dir = DOWN;
        m->t++;
        break;
    }
}

/* ---- the bench ---- */
static int32_t dugout_of(int32_t team)
{
    return (((uint8_t)_topTeamInGame.teamName[0] & 2) != 0) != ((team ? _bottomTeamPtr : _topTeamPtr) != &_topTeamInGame);
}
/* Has he the time to get there, and back? */
static int32_t near_bench(int32_t team, int32_t slot)
{
    const Sprite *s = slot ? sprite_of(team, slot) : NULL;
    return s && hypotf(wx(s) - COACH_X, wy(s) - kDoor[dugout_of(team)]) < 275.0f;
}
/* Is the scorer in the arms of this side's coach? (the Coaches mod: he stays there) */
int32_t Festejos_Hugs(int32_t team)
{
    if (!G.on || G.kind != BENCH || G.att != team || G.over || !waiting())
        return 0;
    const Man *m = who(SCORER);
    return m && (m->does == DOES || (m->does == GOES && hypotf(m->x - G.x, m->y - G.y) < 50.0f));
}
static void bench_frame(int32_t live)
{
    float x, y;
    const Man *lead = who(SCORER);
    if (G.kind != BENCH)
        return;
    if (lead && lead->does == GOES && Tecnicos_At && hypotf(lead->x - G.x, lead->y - G.y) > 24.0f && Tecnicos_At(G.att, &x, &y)) {
        G.x = x + 1.0f;                                                     /* (before the coach, wherever he is) */
        G.y = y + 9.0f;
    }
    for (int32_t i = 0; i < 2; i++) {
        const float gate = Bench_Way ? Bench_Way(G.dugout, BENCH_GATE) : 0.0f;                 /* (a long bench's men stand there: round them) */
        const float door = gate > 0.0f ? gate + (G.dugout ? -12.0f : 12.0f) * (float)i : kDoor[G.dugout] - 6.0f + 12.0f * (float)i;
        if (!G.sub[i].does) {
            if (live || G.over || !lead || lead->does != GOES || hypotf(lead->x - G.x, lead->y - G.y) > 90.0f - 22.0f * (float)i)
                continue;
            G.sub[i].x = DUGOUT_X;
            G.sub[i].y = door;
            G.sub[i].does = GOES;
        }
        if (G.sub[i].does == GONE)
            continue;
        const int32_t back = G.over || live;
        float tx = back ? DUGOUT_X : G.x - 12.0f + (float)i, ty = back ? door : G.y - 6.0f + 12.0f * (float)i;
        if (gate > 0.0f) {                                                  /* (and no room behind the coach: at his sides) */
            const int32_t inside = G.sub[i].x < 38.0f, level = fabsf(G.sub[i].y - gate) < 1.6f;
            if (!back) {
                G.sub[i].round |= G.sub[i].x > 60.0f;
                tx = G.sub[i].round ? G.x - 1.0f : level ? 62.0f : G.sub[i].x;
                ty = G.sub[i].round ? G.y - 20.0f + 34.0f * (float)i : gate;
            } else if (!inside) {
                tx = level ? DUGOUT_X : G.sub[i].x > 60.0f ? 62.0f : G.sub[i].x;
                ty = gate;
            }
        }
        const float dx = tx - G.sub[i].x, dy = ty - G.sub[i].y;
        const float d = hypotf(dx, dy);
        G.sub[i].step++;
        G.sub[i].moving = d > 1.5f;
        if (G.sub[i].moving) {
            const float pace = fminf(back ? 1.7f : 2.0f, d);
            G.sub[i].x += dx / d * pace;
            G.sub[i].y += dy / d * pace;
            G.sub[i].dir = way(dx, dy);
        } else if (back)
            G.sub[i].does = GONE;                                       /* (seated: not again) */
    }
}

static void scorer(Man *m)
{
    const float pace = G.kind == CALM ? 1.7f : G.kind == SKY ? 2.0f : G.kind == BENCH ? 3.0f : 2.6f;
    if (m->does == GOES) {
        const float d = hypotf(G.x - m->x, G.y - m->y);
        m->looks = G.kind == PLANE ? FLIES_ON : G.kind == CALM ? WAVE : G.kind == SKY ? FINGER : G.kind == SHIRT && m->step > 24 ? BARE : ARMS;
        float x = G.x, y = G.y;
        if (G.kind == PLANE && d > 30.0f)                                   /* (from side to side) */
            x += 34.0f * sinf((float)m->step * 0.075f);
        if (G.kind == KNEES && d < 46.0f) {
            begins(m, DOES);
            m->fx = m->x;
            m->fy = m->y;
            m->side = G.x < m->x ? -1 : 1;
            return;
        }
        if (go(m, x, y, 1.0f, pace) || (G.kind == PLANE && d < 4.0f)) {
            begins(m, DOES);
            m->fx = m->x;
            m->fy = m->y;
            m->side = G.x < CENTRE_X ? -1 : 1;
            s_t.hugged += G.kind == BENCH;
        }
        return;
    }
    m->t++;
    switch (G.kind) {
    case PILE:
        m->looks = m->t < 9 ? FLIGHT : LIES;
        m->x = m->fx + (float)m->side * 1.5f * (float)(m->t < 9 ? m->t : 9);
        break;
    case KNEES:                                                             /* (slowing down on the grass) */
        if (m->t <= 30) {
            const float k = (float)m->t / 30.0f, e = 1.0f - (1.0f - k) * (1.0f - k);
            m->x = m->fx + (G.x - m->fx) * e;
            m->y = m->fy + (G.y - m->fy) * e;
        }
        m->looks = m->t < 34 ? SLIDE : KNEE;
        break;
    case SHIRT: m->looks = BARE; m->dir = DOWN; break;
    case EAR:   m->looks = m->t < 8 ? STANDS : EAR_ONE; m->dir = DOWN; break;
    case SKY:   m->looks = FINGER; m->dir = DOWN; break;
    case BENCH:                                                             /* (his back to us, his arms round the coach) */
        m->looks = HANDS;
        m->dir = UP;
        m->z = (float)hop(m->t, 2);
        break;
    case HUG:
        m->looks = m->t < 26 || G.over || !who(MATE) ? JOY : HANDS;
        m->dir = DOWN;
        break;
    case CALM:
        m->looks = WAVE;
        m->dir = DOWN;
        for (int32_t i = 0; i < G.men; i++)
            if (G.man[i].role == MATE && G.man[i].does == DOES && G.man[i].t < 16) {
                m->looks = SLAP;
                m->side = G.man[i].x < m->x ? -1 : 1;
            }
        break;
    default:
        m->looks = JOY;
        break;
    }
}

/* Up and down by himself, each a little after the one before. */
static void hops(Man *m, int32_t high)
{
    const int32_t z = hop(m->t - 5 * m->n, high);
    m->hops = z ? 2 : 1;
    m->z = (float)z;
}

static void mate(Man *m, Man *lead)
{
    float x = G.x, y = G.y;
    const int32_t there = lead && lead->does == DOES;
    m->t++;
    if (G.kind == HURRY) {                                                  /* (at his side, ahead a little) */
        if (!lead || (lead->does != CARRIES && lead->does != LIFTS && lead->does != FETCHES)) {
            leaves(m);
            return;
        }
        m->looks = lead->does == CARRIES ? RUNS : ARMS;
        x = (lead->does == CARRIES ? lead->x : 336.0f) + (m->n ? -22.0f : 22.0f);
        y = lead->does == CARRIES ? lead->y + G.v * 14.0f : G.line + G.v * 60.0f;
        if (go(m, x, y, 2.0f, 2.7f))
            m->looks = JOY;
        return;
    }
    if (G.kind == PLANE) {                                                  /* (the way he went, behind him) */
        const int32_t back = 9 * (m->n + 1);
        if (m->does == GOES && lead && lead->does == GOES && lead->step > back + 1) {
            const float *p = G.trail[(G.t - back + TRAIL) % TRAIL];
            if (go(m, p[0], p[1], 0.5f, 3.0f) || hypotf(p[0] - m->x, p[1] - m->y) < 14.0f)
                m->looks = FLIES_ON;
            else
                m->looks = RUNS;
            return;
        }
        x += (float)((m->n & 1 ? 1 : -1) * (14 + 6 * (m->n / 2)));
        y += m->n < 2 ? 4.0f : -7.0f;
        m->looks = m->looks == FLIES_ON ? FLIES_ON : ARMS;
        if (there && go(m, x, y, 1.0f, 2.4f))
            m->looks = JOY;
        return;
    }
    if (m->does == DOES) {
        switch (G.kind) {
        case PILE:
            if (m->n >= 4) {                                                /* (no room: he jumps by them) */
                m->looks = JOY;
                hops(m, 3);
                break;
            }
            if (m->t <= 12) {
                const float k = (float)m->t / 12.0f;
                const int32_t step = m->t < 2 ? 0 : m->t < 4 ? 1 : m->t < 9 ? 2 : m->t < 11 ? 3 : 4;
                static const int8_t kLeap[5] = { 0, 3, 5, 3, 0 };           /* (held heights, as every hop here) */
                m->looks = FLIGHT;
                m->x = m->fx + (m->tx - m->fx) * k;
                m->y = m->fy + (m->ty - m->fy) * k;
                m->z = (float)(kLeap[step] + (kPile[m->n + 1][1] * step + 2) / 4);
                s_t.piled += m->t == 12;
            } else
                m->looks = LIES;
            break;
        case CALM:
            m->looks = m->t < 16 ? SLAP : STANDS;
            if (m->t >= 22)
                leaves(m);
            break;
        case HUG:
            m->looks = lead && lead->t > 26 ? HANDS : JOY;
            m->dir = kRing[m->n + 1][2];
            m->z = m->looks == HANDS ? (float)hop(lead->t - 27, 2) : 0.0f;       /* (all of them as one) */
            break;
        case HATTRICK:
            m->looks = there && (m->t + 5 * m->n) % 46 < 30 ? BOWS : STANDS;
            m->side = lead && lead->x < m->x ? -1 : 1;
            m->dir = m->side < 0 ? TO_LEFT : TO_RIGHT;
            s_t.bowed += m->looks == BOWS;
            break;
        default:
            m->looks = JOY;
            hops(m, 3);
            break;
        }
        return;
    }
    m->looks = ARMS;
    float near = 1.0f;
    if (G.kind == PILE) {
        if (lead && lead->does != DOES) {                                   /* (after him) */
            x = lead->x;
            y = lead->y;
            near = 26.0f + 7.0f * (float)m->n;
        } else if (lead) {
            x = lead->x + (float)kPile[m->n + 1][0];
            y = lead->y;
            near = m->n >= 4 ? 24.0f : 20.0f;
        }
    } else if (G.kind == HUG) {
        x += (float)kRing[m->n + 1][0];
        y += (float)kRing[m->n + 1][1];
        if (kRing[m->n + 1][2] == UP && (m->y < G.y - 2.0f) && fabsf(m->x - G.x) < 16.0f)
            x += m->x < G.x ? -20.0f : 20.0f;                               /* (round him, not through him) */
    } else if (G.kind == CALM) {
        const int32_t left = m->n & 1;
        if (m->n && m->t < 34 * m->n)                                       /* (one, and then the next) */
            near = 24.0f;
        if (lead) {
            x = lead->x + (left ? -11.0f : 11.0f);
            y = lead->y;
        }
        m->looks = RUNS;
    } else {
        static const int8_t kBy[5][2] = { { 17, 1 }, { -17, 2 }, { 11, -8 }, { -12, -7 }, { 0, -11 } };
        static const int8_t kByBench[3][2] = { { 13, -3 }, { 13, 8 }, { 26, 3 } };
        static const int8_t kByHim[4][2] = { { 19, 0 }, { -19, 0 }, { 32, 5 }, { -32, 5 } };
        const int8_t *by = G.kind == BENCH ? kByBench[m->n % 3] : G.kind == HATTRICK ? kByHim[m->n & 3] : kBy[m->n];
        x += by[0];
        y += by[1];
    }
    if (go(m, x, y, near, G.kind == CALM ? 2.0f : 2.7f)) {
        if ((G.kind == PILE || G.kind == CALM) && (!there || (G.kind == CALM && near > 2.0f))) {
            m->looks = G.kind == PILE ? JOY : STANDS;
            return;
        }
        if (G.kind == PILE && lead->t < 12 + 6 * m->n) {
            m->looks = JOY;
            return;
        }
        begins(m, DOES);
        m->fx = m->x;
        m->fy = m->y;
        m->tx = x;
        m->ty = y;
        m->side = G.kind == CALM ? (m->n & 1 ? 1 : -1) : x < m->x ? -1 : 1;
    }
}

/* An own goal: where he was (out of the net), his hands to his head, on his knees, and up. */
enum { HEAD_FOR = 55, KNEELS_FOR = 65, OWN_FOR = 190 };
static void culprit(Man *m)
{
    if (m->does == GOES) {
        m->looks = HOLDS_HEAD;
        if (m->t++ < HEAD_FOR)
            ;
        else if (go(m, G.x, G.y, 1.0f, 1.1f))
            begins(m, DOES);
        else
            m->looks = RUNS;
    } else {
        m->t++;
        s_t.ownSeen += seen(m->x, m->y);
        m->looks = m->t < KNEELS_FOR ? KNEELS : HANGS_HEAD;
    }
    if (m->looks != RUNS)
        m->dir = DOWN;
}
static void friend_of(Man *m, const Man *him)
{
    if (!him || him->does == HOME || him->does == AWAY) {
        leaves(m);
        return;
    }
    m->t++;
    m->looks = STANDS;
    if (him->does != DOES)                                                  /* (he lets him be, first) */
        return;
    m->looks = RUNS;
    if (go(m, him->x + 11.0f, him->y, 1.0f, 2.0f)) {
        m->dir = TO_LEFT;
        m->side = 0;
        m->looks = him->t > KNEELS_FOR ? CONSOLES : STANDS;
        s_t.consoled += m->looks == CONSOLES;
    }
}

static int32_t flight_time(void) { return 60; }
static void keeper(Man *m, int32_t left)
{
    const float d = hypotf(m->x - G.bx, m->y - G.by);
    const int32_t after = 12 + 14 + flight_time() + 50;                     /* (lifting it, the kick, its way, the man on the spot) */
    switch (m->does) {
    case GOES:                                                              /* beaten */
        m->looks = KNEELS;
        if (++m->t > 26 && ball_lies() && (m->t > 80 || left < after + (int32_t)(d / 2.2f) + 30))
            begins(m, G.ball != GAMES || G.still ? FETCHES : GOES);
        break;
    case FETCHES:
        fetches(m, left < after + (int32_t)(d / 2.2f) ? 3.0f : 2.2f);
        break;
    case LIFTS:
        lifts(m, CARRIES);
        break;
    case CARRIES:                                                           /* (out of the goal with it) */
        m->looks = RUNS;
        if (ahead(m) > 6.0f || go(m, clampf(m->x, 314.0f, 358.0f), G.line + G.v * 9.0f, 1.0f, 2.2f))
            begins(m, KICKS);
        break;
    case KICKS: {
        const float dx = CENTRE_X + 18.0f - m->x, dy = CENTRE_Y - G.v * 30.0f - m->y;
        m->looks = RUNS;
        m->dir = way(dx, dy);
        m->step = m->t < 5 ? 0 : 10;                                        /* (his leg back; through) */
        if (++m->t == 6) {
            fly(m->x, m->y, 4.0f, m->x + dx, m->y + dy, hypotf(dx, dy) / (float)flight_time(), 40.0f);
            s_t.kicked++;
        }
        if (m->t > 16)
            begins(m, DOES);
        break;
    }
    case DOES:
        m->looks = ON_HIPS;
        m->dir = DOWN;
        if (++m->t > 60)
            leaves(m);
        break;
    default:
        break;
    }
}

/* The man who puts the ball on the spot; the scorer in a hurry is one too. */
static void placer(Man *m, float pace)
{
    switch (m->does) {
    case GOES:
        m->looks = RUNS;
        if (go(m, G.ex, G.ey, 5.0f, 2.2f)) {
            m->looks = STANDS;
            m->dir = way(0.0f, -G.v);                                       /* (he sees it come) */
        }
        if (G.landed == 1 && G.ball == LIES_THERE)
            begins(m, FETCHES);
        break;
    case FETCHES:
        fetches(m, pace);
        break;
    case LIFTS:
        lifts(m, CARRIES);
        break;
    case CARRIES:
        m->looks = RUNS;
        if (go(m, CENTRE_X, CENTRE_Y - 1.0f, 2.5f, pace))
            begins(m, PUTS);
        break;
    case PUTS:
        m->looks = BENT;
        m->dir = DOWN;
        if (++m->t == 6) {
            G.landed = 1;
            fly(m->x, m->y, 1.0f, CENTRE_X, CENTRE_Y, 1.0f, 0.0f);
        }
        if (m->t >= 12)
            leaves(m);
        break;
    default:
        break;
    }
}

static void goes_home(Man *m, int32_t left)
{
    const Sprite *s = sprite_of(m->team, m->slot);
    const float d = hypotf(m->x - wx(s), m->y - wy(s));
    float pace = holds() && waiting() ? (seen(m->x, m->y) ? G.home : fmaxf(G.home, 3.4f)) : !seen(m->x, m->y) ? 7.0f : need(m) > left || runs_home() ? 3.1f : 2.7f;
    if (!waiting()) {                                                       /* (play goes on: into his place) */
        if (!m->sprint) {
            m->sprint = (int32_t)clampf(d / 5.0f, 8.0f, 45.0f);
            s_t.lateMen += d > 40.0f;
            if (s_test && d > 40.0f)
                fprintf(stderr, "[festejos] LATE: %s, t %d, team %d #%d is %.0f px away, state %d/%d\n", kKind[G.kind], (int)G.t, (int)m->team, (int)m->slot, d, (int)_gameStatePl, (int)_gameState);
        }
        pace = 2.5f + d / (float)m->sprint;
        m->sprint -= m->sprint > 1;
    }
    m->looks = G.kind == SHIRT && m->role == SCORER && ++m->t < 36 ? BARE : RUNS;   /* (and puts it on) */
    m->z = fmaxf(m->z - 1.0f, 0.0f);
    if (go(m, wx(s), wy(s), 1.0f, pace))
        m->does = AWAY;
}

/* ---- a goal ---- */
static int32_t late_goal(void) { return ModApi_MatchMinute() >= 80 || (s_chosen && s_t.goals >= 10); }

static int32_t which(const ModMatchEvent *e, int32_t slot)
{
    int16_t g[2];
    ModApi_Score(g);
    const int32_t us = e->team, d = g[us] - g[1 - us], turned = d == 1 && s_worst[us] < 0;
    if (s_only || (s_test && !s_natural && !s_chosen))
        return s_only ? s_only : 1 + (s_t.goals - 1) % (KINDS - 1);
    const int32_t third = slot > 0 && ++s_hat[us][slot] == 3;
    if (e->kind == MODEVENT_OWN_GOAL)
        return OWN;
    if (third && d >= 0)
        return HATTRICK;
    if ((late_goal() && (d == 0 || d == 1)) || turned) {
        if (Tecnicos_At && s_big != BENCH && near_bench(us, slot))
            return s_big = BENCH;
        return s_big = s_big == PILE || (s_big != SHIRT && pick(2)) ? SHIRT : PILE;
    }
    if (d <= -2 || (d < 0 && ModApi_MatchMinute() >= 60))
        return HURRY;
    if (d >= 4)
        return CALM;
    if (us == 1 && (d == 0 || d == 1) && s_before != EAR && pick(3))        /* (the visitors, in this ground) */
        return EAR;
    static const uint8_t kAny[7] = { KNEES, PLANE, HUG, SKY, KNEES, PLANE, HUG };
    int32_t k = pick(7);
    if (kAny[k] == s_before)
        k = (k & 3) == 3 ? pick(3) : (k + 1 + pick(2)) % 4;
    return kAny[k] == s_before ? kAny[(k + 1) % 3] : kAny[k];
}

static void goal(const ModMatchEvent *e)
{
    const int32_t att = e->team, top = _ballSprite.y.s.i < 449;
    memset(&G, 0, sizeof G);
    s_t.goals++;
    G.on = 1;
    G.att = att;
    G.v = top ? 1.0f : -1.0f;
    G.line = top ? 129.0f : 769.0f;
    G.bx = wx(&_ballSprite);
    G.by = wy(&_ballSprite);
    G.kind = which(e, e->kind != MODEVENT_OWN_GOAL && e->player > 0 && e->player < 11 ? e->player : 0);
    const int32_t own = G.kind == OWN;
    G.big = G.kind == PILE || G.kind == SHIRT || G.kind == BENCH;
    s_before = G.kind;
    s_t.last = G.kind;
    s_t.seen[s_t.last]++;
    if (s_test) {
        int16_t now[2];
        ModApi_Score(now);
        const int32_t d = now[att] - now[1 - att];
        s_t.wrong += s_chosen && late_goal() && (d == 0 || d == 1) && !G.big && G.kind != HATTRICK && !own;
        fprintf(stderr, "[festejos] %d' %d-%d\n", (int)ModApi_MatchMinute(), (int)now[0], (int)now[1]);
        fprintf(stderr, "[festejos] goal %d at frame %u: %s, team %d #%d%s\n", (int)s_t.goals, (unsigned)ModApi_MatchFrames(), kKind[G.kind], (int)att, (int)e->player,
                top ? "" : ", the bottom goal");
    }

    /* (whose scene it is: the side's that scored, or, an own goal, his who did it; a goalkeeper is on his knees anyhow) */
    const int32_t side_ = own ? 1 - att : att, keepers = e->kind == MODEVENT_OWN_GOAL && e->player == 0;
    int32_t slot = (e->kind == MODEVENT_OWN_GOAL) == own && e->player > 0 && e->player < 11 ? e->player : 0;
    if (own && !slot && !keepers)
        slot = nearest(side_, G.bx, G.by, 1e9f);
    else if (!own && (!slot || !sprite_of(att, slot) || sprite_of(att, slot)->sentAway))
        slot = nearest(att, G.bx, G.line + G.v * 40.0f, 1e9f);
    const Sprite *s = slot ? sprite_of(side_, slot) : NULL;
    if (s) {
        const float x0 = wx(s), y0 = wy(s), out = (y0 - G.line) * G.v, side = x0 < CENTRE_X ? -1.0f : 1.0f;
        if (own) {
            G.x = clampf(x0, 60.0f, 612.0f);
            G.y = out < 24.0f ? G.line + G.v * 24.0f : y0;
        } else if (G.kind == BENCH) {
            G.dugout = dugout_of(att);
            G.x = COACH_X + 1.0f;
            G.y = kDoor[G.dugout] + 9.0f;
            const SpriteGraphics *f = set_of(s) ? PlayerLooks_Graphics(s, ((SpriteGraphics **)_spriteGraphicsPtr)[set_of(s) + F_FRONT]) : NULL;
            if (f && f->sprData && f->nlines > 8) {
                G.shirt = f->sprData[6 * f->wquads * 16];
                G.shorts = f->sprData[8 * f->wquads * 16 + 4];
            }
        } else if (G.big) {                                                 /* (for the corner: as far as there is time) */
            const float dx = CENTRE_X + side * 205.0f - x0, dy = G.line + G.v * 46.0f - y0, d = hypotf(dx, dy), k = d > 120.0f ? 120.0f / d : 1.0f;
            G.x = x0 + dx * k;
            G.y = y0 + dy * k;
        } else {                                                            /* (where the picture will be) */
            G.x = clampf(x0 + side * 45.0f, 190.0f, 482.0f);
            if (fabsf(G.x - CENTRE_X) < 70.0f)
                G.x = CENTRE_X + side * 70.0f;
            G.y = G.line + G.v * (holds() && s_follows ? clampf(out + 30.0f, 105.0f, 150.0f) : G.kind == HATTRICK ? 190.0f : clampf(out + 40.0f, 254.0f, 288.0f));
        }
        join(side_, slot, SCORER, 0);
        static const uint8_t kMates[KINDS] = { 0, 6, 1, 3, 3, 5, 3, 5, 3, 2, 2, 4, 1 };
        const float qx = G.big ? x0 : G.x, qy = G.big ? y0 : G.y;
        for (int32_t i = 0; i < kMates[G.kind]; i++) {
            const int32_t n = nearest(side_, qx, qy, 1e9f);
            if (n)
                join(side_, n, MATE, i);
        }
    }
    if (s_keeperKicks || fetched())
        join(1 - att, 0, KEEPER, 0);
    if ((G.big || G.kind == HATTRICK || holds()) && s_follows) {
        G.camera = 1;
        G.cx = (float)Render_CameraX16() / 65536.0f;                        /* (from where it is: the medics may have had it) */
        G.cy = (float)Render_CameraY16() / 65536.0f;
    }
    if (s_test)
        fprintf(stderr, "[festejos] they gather at %.0f,%.0f\n", G.x, G.y);
    {   /* (hurried when behind; at their ease when ahead) */
        int16_t g[2];
        ModApi_Score(g);
        const int32_t d = g[att] - g[1 - att];
        G.home = G.kind == HURRY || d < 0 ? 2.4f : d >= 3 || G.kind == CALM ? 0.95f : d >= 1 && ModApi_MatchMinute() >= 75 ? 1.0f : 1.5f;
        G.fire = 1;
    }
    G.ex = CENTRE_X + (G.kind == HATTRICK ? 11.0f : 18.0f);
    G.ey = CENTRE_Y - G.v * (G.kind == HATTRICK ? 14.0f : 30.0f);
}

/* The picture: with the scorer, and back to the game's in time. */
#define HOLDS 25                        /* at most; at least LOOKS, and the ball at rest for RESTS of them */
#define LOOKS 18
#define RESTS 10
#define EASES 15
static void camera(int32_t left)
{
    if (!G.camera)
        return;
    const float gx = (float)Render_GameCameraX16() / 65536.0f, gy = (float)Render_GameCameraY16() / 65536.0f;
    const Man *m = who(SCORER);
    float x = gx, y = gy, most = waiting() ? 5.5f : 9.0f;
    /* First the ball: the picture stays the game's, at the goal, till it lies in the net, and then leaves gently. */
    if (!G.held && (!waiting() || G.over || G.t >= HOLDS || (G.t >= LOOKS && (G.ball != GAMES || G.still >= RESTS))))
        G.held = G.t;
    if (!G.held) {
        const float dx = gx - G.cx, dy = gy - G.cy, d = hypotf(dx, dy), k = d > 6.0f ? 5.5f / d : 1.0f;     /* (the medics may have had it) */
        G.cx += dx * k;
        G.cy += dy * k;
        Render_LookAt((int32_t)(G.cx * 65536.0f), (int32_t)(G.cy * 65536.0f));
        return;
    }
    if (waiting() && !G.over && ++G.eased < EASES)
        most *= (float)G.eased / (float)EASES;
    if (waiting() && !G.over && m) {
        x = clampf(m->x - (float)_screen_width * 0.5f, 0.0f, 672.0f - (float)_screen_width);
        y = clampf(m->y - (float)_screen_height * 0.5f + G.v * 34.0f, 16.0f, 864.0f - (float)_screen_height);   /* (clear of the scoreboard, on the far side) */
    }
    if (G.over && holds() && waiting())                                     /* (with them, not before them) */
        most = 2.3f;
    (void)left;
    const float dx = x - G.cx, dy = y - G.cy, d = hypotf(dx, dy);
    if ((G.over || !waiting()) && d < 0.7f) {
        G.camera = 0;
        return;
    }
    const float s = fminf(fmaxf(d * 0.09f, fminf(d, 0.6f)), most);
    if (d > 0.01f) {
        G.cx += dx / d * s;
        G.cy += dy / d * s;
    }
    Render_LookAt((int32_t)(G.cx * 65536.0f), (int32_t)(G.cy * 65536.0f));
}

/* The scene a step aside from where the others will stand: they know by now. */
static void room(void)
{
    const float side = G.x < CENTRE_X ? -1.0f : 1.0f;
    float best = -1e9f, at = G.x;
    for (int32_t k = 0; k < 10; k++) {
        const float x = CENTRE_X + side * (60.0f + 10.0f * (float)k);
        float near = 40.0f;
        for (int32_t t = 0; t < 2; t++)
            for (int32_t i = 1; i < 11; i++) {
                const Sprite *s = sprite_of(t, i);
                if (s && s->visible && !s->sentAway && !in_it(t, i))
                    near = fminf(near, hypotf((float)s->destX - x, ((float)s->destY - G.y) * 1.3f));
            }
        const float score = near - 0.12f * fabsf(x - G.x);
        if (score > best) {
            best = score;
            at = x;
        }
    }
    G.x = at;
}

static void man_frame(Man *m, int32_t left)
{
    m->hops = 0;
    const Sprite *s = sprite_of(m->team, m->slot);
    if (m->does == AWAY)
        return;
    if (!s || !(able(s) || (m->role == KEEPER && (down(s) || (m->does != WAITS && s->visible && !s->sentAway && set_of(s)))))) {
        if (m->does != WAITS) {                                             /* (the game has something else for him) */
            leaves(m);
            m->does = AWAY;
        } else if (G.t > 90)
            m->does = AWAY;
        return;
    }
    if (m->does == WAITS) {
        if (!waiting() || (G.over && m->role != PLACER && m->role != KEEPER)) {
            m->does = AWAY;
            return;
        }
        if (m->role == KEEPER && G.t < 30)                                  /* (on the grass, first) */
            return;
        m->x = wx(s);
        m->y = wy(s);
        m->dir = DOWN;
        begins(m, m->role == SCORER && fetched() ? FETCHES : GOES);
    }
    if (m->does == HOME) {
        goes_home(m, left);
        return;
    }
    if (left && left <= need(m) && !(m == G.holder || m->role == PLACER || m->role == KEEPER) && !(m->role == SCORER && fetched())) {
        leaves(m);
        return;
    }
    switch (m->role) {
    case SCORER:
        if (G.kind == HURRY)
            placer(m, 2.8f);
        else if (G.kind == OWN)
            culprit(m);
        else if (G.kind == HATTRICK)
            hattrick(m);
        else
            scorer(m);
        break;
    case MATE:
        if (G.kind == OWN)
            friend_of(m, who(SCORER));
        else
            mate(m, who(SCORER));
        break;
    case KEEPER:
        if (!fetched())
            keeper(m, left);
        else {                                                              /* (he looks on) */
            m->looks = KNEELS;
            if (++m->t > 110)
                leaves(m);
        }
        break;
    default:      placer(m, 2.0f); break;
    }
}

static int32_t hide_ball(void) { return G.ball != GAMES; }
static void frame(void)
{
    if (!G.on)
        return;
    G.t++;
    const int32_t live = !waiting(), own = holds(), left = live ? 0 : own ? 9999 : time_left();
    if (s_test && !live && G.t % 20 == 0 && getenv("SWOS_FESTEJOS_TIMES"))
        fprintf(stderr, "[festejos] t %d left %d mode %d over %d ball %d state %d skip %d telling %d\n", (int)G.t, (int)left, (int)(int16_t)_breakCameraMode, (int)G.over, (int)G.ball, (int)_gameStatePl, (int)G.skip, TvBoard_Telling ? (int)TvBoard_Telling() : -1);
    if (!live)
        ball_frame();
    const Man *lead = who(SCORER);
    if (!G.over && G.kind != HURRY) {
        const int32_t most = lead && lead->does != WAITS ? need(lead) : 0;                         /* (a mate from farther goes before, by himself) */
        static const int16_t kShow[KINDS] = { 0, 150, 0, 110, 95, 125, 90, 150, 140, 130, 110, 135, OWN_FOR };
        if (own ? live || G.skip || !lead || lead->does == HOME || lead->does == AWAY || (lead->does == DOES && lead->t > kShow[G.kind]) || G.t > 420 :
            live || !lead || left <= (G.kind == HATTRICK ? (most > 66 ? most : 66) : most) + (G.big ? 14 : 8) || G.t > (G.big ? 330 : 280))
            G.over = 1;
    }
    if (G.kind == HURRY && (live || !lead || lead->does == HOME || lead->does == AWAY))
        G.over = 1;                                                         /* (the ball is on the spot) */
    if (G.over || live)
        for (int32_t i = 0; i < G.men; i++) {
            Man *m = &G.man[i];
            if (!live && G.kind == HATTRICK && m->role == SCORER && m == G.holder && (m->does == CARRIES || m->does == DOES)) {
                if (!own)
                    throws(m);              /* (no time for more) */
                else if (m->does == DOES)
                    begins(m, CARRIES);
                continue;
            }
            const int32_t wait = G.kind == PILE && !live && m->role == MATE && m->n < 4 ? 5 * (3 - m->n) : G.kind == PILE && !live && m->role == SCORER ? 20 : 0;
            if (live || (m->role <= MATE && m->does == GOES) || (m->role <= MATE && m->does == DOES && m->side != 0 && ++m->sprint > wait) || (m->role <= MATE && m->does == DOES && !m->side))
                leaves(m);              /* (the last on the pile is the first off it) */
        }
    if (G.t == 40 && !G.big && G.kind != HURRY && lead && (lead->does == GOES || G.kind == HATTRICK) && hypotf(G.x - lead->x, G.y - lead->y) > 60.0f)
        room();
    if (lead && lead->does != WAITS)
        G.trail[G.t % TRAIL][0] = lead->x, G.trail[G.t % TRAIL][1] = lead->y;

    if (!live && G.kind != HURRY && !(G.kind == HATTRICK && own) && (s_keeperKicks || fetched()) && !who(PLACER) && !G.nobody && G.landed != 2 && (G.ball == IN_AIR || (G.t > 100 && left < 150))) {
        const int32_t n = nearest(1 - G.att, G.ex, G.ey, 1e9f);
        if (n)
            join(1 - G.att, n, PLACER, 0);
    }
    bench_frame(live);
    for (int32_t i = 0; i < G.men; i++)
        man_frame(&G.man[i], left);

    /* nobody for it, or no more time: it is thrown back from the goal, and rolls to the spot */
    if (!live && ball_lies() && !G.landed && is_set() && !s_keeperKicks && !fetched())
        G.landed = 2, G.ball = GAMES;
    const Man *k = who(KEEPER), *p = who(PLACER);
    const int32_t fetching = (k && k->does != HOME) || (fetched() && lead && lead->does != HOME) || (p && p->does != HOME && G.landed);
    if (!live && G.ball == LIES_THERE && is_set() && !fetching && G.landed != 2) {
        const float d = hypotf(G.bx - CENTRE_X, G.by - CENTRE_Y);
        G.landed = 1;
        G.nobody = 1;
        fly(G.bx, G.by, 0.0f, CENTRE_X, CENTRE_Y, fmaxf(d / 55.0f, 2.0f), d > 60.0f ? 34.0f : 0.0f);
        s_t.late++;
    }

    if (live) {
        G.holder = NULL;
        if (G.ball != GAMES && G.ball != JOINS) {
            float x, y, z;
            ball_at(&x, &y, &z);
            G.ox = x - wx(&_ballSprite);
            G.oy = y - wy(&_ballSprite);
            G.oz = z - (float)_ballSprite.z.raw / 65536.0f;
            G.ball = JOINS;
            G.flown = 0;
            G.flight = (int32_t)clampf(hypotf(G.ox, G.oy) / 9.0f + 4.0f, 4.0f, 45.0f);
            s_t.joined++;
        }
        if (G.ball == JOINS && ++G.flown >= G.flight)
            G.ball = GAMES;
        int32_t still = G.ball != GAMES || G.camera || G.sub[0].does > AWAY || G.sub[1].does > AWAY;
        for (int32_t i = 0; i < G.men; i++)
            still |= G.man[i].does != AWAY;
        if (!still)
            G.on = 0;
    }
    camera(left);
    if (s_test && G.t <= 60 && getenv("SWOS_FESTEJOS_TIMES"))
        fprintf(stderr, "[festejos] picture: goal %d t %d held %d still %d ball %.0f,%.0f picture %.1f,%.1f the game's %.1f,%.1f\n", (int)s_t.goals, (int)G.t, (int)G.held, (int)G.still,
                wx(&_ballSprite), wy(&_ballSprite), G.cx, G.cy, (float)Render_GameCameraX16() / 65536.0f, (float)Render_GameCameraY16() / 65536.0f);
    if (!live && own) {                                                     /* the kick-off waits, till they are all home and the ball is there */
        int32_t away = hide_ball() || G.sub[0].does > AWAY || G.sub[1].does > AWAY || G.camera;
        for (int32_t i = 0; i < G.men; i++)
            away |= G.man[i].does != AWAY;
        if (TvBoard_Telling && !G.skip && G.kind != HURRY && G.t < 560)                /* (and the board has told whose it was) */
            away |= TvBoard_Telling();
        if (ready() && away && G.t < 1000)
            PictureHold_Keep();
        if (PictureHold_On && PictureHold_On()) {                           /* (what is read here is put back) */
            Player1StatusProc();
            Player2StatusProc();
            const int32_t fire = _pl1Fire != 0 || _pl2Fire != 0 || (s_fired && G.t > 60 + 40 * (s_t.goals % 5) && !(G.t & 1));
            s_t.pressed += fire && !G.fire && !G.skip;
            G.skip |= fire && !G.fire;                                      /* (faster, and no sooner: nobody kicks off with men still on their way) */
            G.fire = fire;
            s_t.waited++;
        }
    }
}

/* ---- drawing ---- */
static int32_t showing(void) { return G.on && ModApi_InMatch() && !ModApi_InReplay(); }

static int32_t whirl(const Man *m) { return (G.t + 3 * m->slot) / 7 & 3; }    /* (the shirt, round) */

/* What he looks like: the frame of his set, the pose over it. */
static int32_t image_of(const Man *m, const Pose **pose)
{
    static const uint8_t kStep[4] = { 0, 1, 2, 1 };
    const int32_t stride = m->moving || m->does == KICKS ? kStep[(m->does == KICKS ? m->step / 5 : (int32_t)m->gait) & 3] : 1;
    const int32_t vertical = m->dir == UP || m->dir == DOWN, wave = (G.t + 7 * m->slot) / 20 & 1;
    int32_t f = kRun[m->dir][stride];
    *pose = NULL;
    switch (m->looks) {
    case JOY:        f = (m->hops ? m->hops == 2 : wave) ? F_ARMS_UP : F_FRONT; break;                 /* (as the winners at the final whistle) */
    case ARMS:       if (vertical || !m->moving) f = (m->dir == UP ? kRun[UP][stride] : kRun[DOWN][stride]) + F_ARMS; break;
    case STANDS:     f = kRun[m->dir][1]; break;
    case FLIES_ON: {
        const int32_t up = m->dir == UP || m->dir == UP_LEFT || m->dir == UP_RIGHT, leg = (m->step / 6) & 1;
        f = (up ? 0 : 3) + (up ? 2 - leg : 1 + leg);
        *pose = &kPlane[up ? !leg : !leg][(m->step / 20) & 1];
        break;
    }
    case FLIGHT:     f = m->side < 0 ? F_FLY_LEFT : F_FLY_RIGHT; break;
    case LIES:       f = m->side < 0 ? F_LIES_LEFT : F_LIES_RIGHT; break;
    case SLIDE:      f = m->side < 0 ? kRun[TO_LEFT][1] : kRun[TO_RIGHT][1]; *pose = &kKneesSide; break;
    case KNEE:       f = F_ARMS_UP; *pose = &kKneesFront; break;
    case HANDS:      f = kRun[m->dir][1]; *pose = m->dir == DOWN ? &kHug : m->dir == UP ? &kHugBack : NULL; break;
    case SLAP:       f = m->side < 0 ? kRun[TO_LEFT][1] : kRun[TO_RIGHT][1]; *pose = m->side < 0 ? &kSlapLeft : &kSlapRight; break;
    case WAVE:       if (m->dir == DOWN || !m->moving) { f = F_FRONT; *pose = &kArmUp; } break;
    case CONSOLES:   f = kRun[TO_LEFT][1]; *pose = &kConsoles; break;
    case HOLDS_HEAD: f = F_HEAD; break;
    case HANGS_HEAD: f = m->t < 60 ? F_SAD : F_SADDER; break;               /* (as the losers) */
    case KNEELS:     f = F_FRONT; *pose = &kKneels; break;
    case BENT:       f = F_FRONT; *pose = &kBent; break;
    case ON_HIPS:    f = F_FRONT; *pose = &kHips; break;
    case BARE:       if (m->dir == DOWN) *pose = &kBare[whirl(m) >> 1 & 1]; break;
    case EAR_ONE:    f = F_FRONT; *pose = m->t % 120 < 62 ? &kEar : &kEars; break;
    case FINGER:     if (m->dir == DOWN || m->dir == UP) *pose = m->does == DOES && m->t > 24 ? &kFingers : &kFinger; break;
    case HOLDS_UP:   f = F_BALL_UP; break;
    case BOWS:       f = kRun[m->side < 0 ? TO_LEFT : TO_RIGHT][1]; *pose = &kBow[m->side < 0]; break;
    default:         break;
    }
    return f;
}

/* His frame with the pose over it, in his own colours. */
static SpriteGraphics *posed(const Sprite *s, int32_t set, const SpriteGraphics *g, const Pose *p, int32_t mirror, int32_t noShadow, int32_t bare, SpriteGraphics *out)
{
    static uint8_t pix[PITCH * ROWS];
    const SpriteGraphics *front = PlayerLooks_Graphics(s, ((SpriteGraphics **)_spriteGraphicsPtr)[set + F_FRONT]);
    if (!front || !front->sprData || front->nlines < 9 || g->nlines > ROWS || g->pixWidth > 16)
        return NULL;
    static const uint8_t kRole[5][2] = { { 7, 0 }, { 7, 8 }, { 6, 0 }, { 8, 4 }, { 1, 4 } };    /* (skin, its shade, a sleeve, the shorts, hair) */
    uint8_t role[5];
    for (int32_t i = 0; i < 5; i++)
        role[i] = front->sprData[kRole[i][0] * front->wquads * 16 + kRole[i][1]];
    const int32_t from = g->wquads * 16, drop = p ? p->drop : 0;
    memset(pix, 0, sizeof pix);
    for (int32_t r = 0; r < g->nlines; r++)
        for (int32_t c = 0; c < g->pixWidth; c++) {
            const uint8_t v = g->sprData[r * from + c];
            if (!v || (v == 8 && noShadow))
                continue;
            if (v == 8) {
                if (!pix[r * PITCH + MARGIN + c])
                    pix[r * PITCH + MARGIN + c] = v;
            } else if (r + drop < g->nlines && (!drop || r + drop < 13))
                pix[(r + drop) * PITCH + MARGIN + c] = v;
        }
    int32_t chest = 4;                                                     /* (the front frame's row a row of C takes: his shirt as it is, its band too) */
    for (int32_t r = 0; p && r < 13 && r < g->nlines; r++) {
        const int32_t len = p->row[r] ? (int32_t)strlen(p->row[r]) : 0;
        chest += len && strchr(p->row[r], 'C') && chest < 7;
        for (int32_t i = 0; i < len; i++) {
            const char ch = p->row[r][mirror ? len - 1 - i : i];
            const int32_t c = MARGIN + (mirror ? g->pixWidth - p->ox - len : p->ox) + i;
            if (ch == '*' || c < 0 || c >= PITCH)
                continue;
            uint8_t *q = &pix[r * PITCH + c];
            if (ch != '.' || *q != 8)
                *q = ch == '.' ? 0 : ch == 'S' ? role[0] : ch == 'K' ? role[1] : ch == 'T' ? role[2] : ch == 'W' ? role[3] : ch == 'N' ? role[4] : ch == 'C' ? front->sprData[chest * front->wquads * 16 + (c - MARGIN < 2 ? 2 : c - MARGIN > 6 ? 6 : c - MARGIN)] : 3;
        }
    }
    if (bare && !p) {                                                       /* (his chest, whatever way he runs; an arm up with the shirt) */
        int32_t right = 0;
        for (int32_t r = 4; r < 8; r++)
            for (int32_t c = 0; c < PITCH; c++) {
                uint8_t *q = &pix[r * PITCH + c];
                int32_t shirt = *q == role[2];
                for (int32_t k = 2; k < 7 && r > 4; k++)
                    for (int32_t y = 5; y < 8; y++)
                        shirt |= *q == front->sprData[y * front->wquads * 16 + k];
                if (*q && *q != 8 && shirt)
                    *q = role[0];
                if (*q && *q != 8 && r == 5)
                    right = c;
            }
        for (int32_t r = 0; r < 5 && right; r++)
            pix[r * PITCH + right] = role[0];
    }
    *out = *g;
    out->sprData = pix;
    out->wquads = PITCH / 16;
    out->pixWidth = PITCH;
    out->centerX = (int16_t)(g->centerX + MARGIN);
    return out;
}

static void draw_ball(float x, float y, float z, int32_t shadow)
{
    const SpriteGraphics *g = ((SpriteGraphics **)_spriteGraphicsPtr)[SPR_BALL_STILL];
    const int16_t ix = (int16_t)lroundf(x), iy = (int16_t)lroundf(y), iz = (int16_t)lroundf(z);
    if (ModApi_PitchTilted()) {
        const SpriteGraphics *under = ((SpriteGraphics **)_spriteGraphicsPtr)[SPR_BALL_SHADOW];
        if (shadow && under)
            View3D_Figure(under, x, y, 0.0f, 0);
        if (g)
            View3D_Figure(g, x, y + 0.1f, z, 0);
        return;
    }
    if (shadow && !(Floodlights_BallShadow && Floodlights_BallShadow(x, y)))
        DrawSpriteHotspotInCameraView(SPR_BALL_SHADOW, ix, iy);
    DrawSpriteHotspotInCameraView(SPR_BALL_STILL, ix, (int16_t)(iy - iz));
    if (BallColour_Also && g)
        BallColour_Also(ix - g->centerX - Render_CameraX() + _menu_draw_x_offset, iy - iz - g->centerY - Render_CameraY(), g->pixWidth, g->nlines);
}

/* The shirt in his hand, over his head. */
static void draw_shirt(const Man *m, const Sprite *s, int32_t set)
{
    static uint8_t pix[16 * 3];
    static const int8_t kAt[4][2] = { { 7, -14 }, { 2, -16 }, { -7, -14 }, { -2, -16 } };
    const SpriteGraphics *front = PlayerLooks_Graphics(s, ((SpriteGraphics **)_spriteGraphicsPtr)[set + F_FRONT]);
    if (!front || !front->sprData || front->nlines < 9)
        return;
    const int32_t w = whirl(m), side = m->dir == DOWN ? (w >> 1 ? -7 : 7) : kAt[w][0];
    for (int32_t i = 0; i < 48; i++) {
        const char *row = kShirt[w & 1][i / 16];
        const char ch = i % 16 < 6 ? row[i % 16] : '.';
        pix[i] = ch == '.' ? 0 : front->sprData[ch == 'T' ? 6 * front->wquads * 16 : 6 * front->wquads * 16 + 3];
    }
    SpriteGraphics g = *front;
    g.sprData = pix;
    g.wquads = 1;
    g.pixWidth = 16;
    g.nlines = 3;
    g.centerX = 3;
    g.centerY = 1;
    if (ModApi_PitchTilted()) {
        View3D_Figure(&g, m->x + (float)side, m->y + 0.1f, (float)-kAt[w][1], 0);
        return;
    }
    DrawSpriteClipped(&g, (int16_t)((int32_t)lroundf(m->x) + side - 3 - Render_CameraX()), (int16_t)((int32_t)lroundf(m->y) + kAt[w][1] - Render_CameraY()));
}

static float depth(const Man *m);
static void draw_man(Man *m)
{
    m->drawn = 1;
    const Sprite *s = sprite_of(m->team, m->slot);
    const int32_t set = s ? set_of(s) : 0;
    if (!set || !seen(m->x, m->y))
        return;
    const Pose *p;
    const int32_t image = set + image_of(m, &p), keeps = set >= KEEPERS;
    if (keeps && image - set >= 24)                                         /* (his set has other things there) */
        return;
    SpriteGraphics own, *g = (SpriteGraphics *)PlayerLooks_Graphics(s, ((SpriteGraphics **)_spriteGraphicsPtr)[image]);
    const SpriteGraphics *base = g;
    if (!g || !g->sprData)
        return;
    const int32_t onOthers = G.kind == PILE && m->role == MATE && m->looks == LIES;
    const int32_t bare = m->looks == BARE;
    if (p || onOthers || bare) {
        SpriteGraphics *q = posed(s, set, g, p, m->looks == SLIDE && m->side < 0, onOthers, bare, &own);
        g = q ? q : g;
    }
    static const int8_t kHoldX[DIRS] = { 0, 3, 4, 3, 0, -3, -4, -3 };
    const int32_t has = G.ball == HELD && G.holder == m && m->looks != HOLDS_UP, behind = m->dir == UP || m->dir == UP_RIGHT || m->dir == UP_LEFT;
    const float up = m->looks == BENT ? 1.0f : 5.0f, hx = m->x + (m->looks == BENT ? 0.0f : (float)(kHoldX[m->dir] ? kHoldX[m->dir] : 4));
    if (has && behind)
        draw_ball(hx, m->y, up, 0);
    const int32_t tilted = ModApi_PitchTilted();
    const SpriteGraphics *his = p && p->drop ? NULL : base;
    if (tilted)
        View3D_Man(s, g, m->x, m->y, m->z, depth(m), !onOthers, his);
    else if (Floodlights_FigureBegin && Floodlights_FigureEnd)
        Floodlights_FigureBegin(g, m->x, m->y);
    const int32_t x = (int32_t)lroundf(m->x) - g->centerX - Render_CameraX(), y = (int32_t)lroundf(m->y - m->z) - g->centerY - Render_CameraY();
    if (!tilted) {
        if (Light_SpriteOver)
            Light_SpriteOver(s, g, x, y);
        DrawSpriteClipped(g, (int16_t)x, (int16_t)y);
        if (his)                                                            /* (what the hair mod and the like put on him) */
            ModHooks_PlayerDrawn(s, his, (int16_t)(x + g->centerX - his->centerX + _menu_draw_x_offset), (int16_t)y);
    }
    if (bare)
        draw_shirt(m, s, set);
    if (!tilted && Floodlights_FigureEnd)
        Floodlights_FigureEnd();
    if (has && !behind)
        draw_ball(hx, m->y + 1.0f, up, 0);
    s_t.drawn[G.kind]++;
}

/* Where this man is drawn, when it is not where the game has him: for the mods that draw on the men. */
int32_t Festejos_Where(const Sprite *s, float *x, float *y)
{
    if (s_asking || !showing() || !Mods_IsOn(SLUG))
        return 0;
    for (int32_t i = 0; i < G.men; i++) {
        const Man *m = &G.man[i];
        if (m->does > WAITS && s == sprite_of(m->team, m->slot)) {
            *x = m->x;
            *y = m->y - m->z;
            return 1;
        }
    }
    return 0;
}

static const Man *man_of(const Sprite *s)
{
    if (!showing() || !Mods_IsOn(SLUG))
        return NULL;
    for (int32_t i = 0; i < G.men; i++)
        if (G.man[i].does > WAITS && s == sprite_of(G.man[i].team, G.man[i].slot))
            return &G.man[i];
    return NULL;
}
int32_t Festejos_Feet(const Sprite *s, float *x, float *y)
{
    const Man *m = man_of(s);
    if (m) {
        *x = m->x;
        *y = m->y;
    }
    return m != NULL;
}
const SpriteGraphics *Festejos_Frame(const Sprite *s, int32_t *dir)
{
    const Man *m = man_of(s);
    const int32_t set = m ? set_of(s) : 0;
    const Pose *p;
    if (!set)
        return NULL;
    const int32_t f = image_of(m, &p);
    *dir = p && !m->moving ? DOWN : m->dir;
    if (set >= KEEPERS && f >= 24)
        return NULL;
    return PlayerLooks_Graphics(s, ((SpriteGraphics **)_spriteGraphicsPtr)[set + f]);
}
int32_t Festejos_HasBall(void) { return showing() && G.ball != GAMES && Mods_IsOn(SLUG); }

/* Are they at it still, the goal's scoreboard to wait? */
/* Is the picture with the scorer? (the medics leave it to him) */
int32_t Festejos_Camera(void) { return showing() && G.camera && Mods_IsOn(SLUG); }
int32_t Festejos_Showing(void) { return showing() && Mods_IsOn(SLUG) && !G.over && waiting() && G.t < (G.big || G.kind == HATTRICK ? 135 : 90); }

/* The men above `y` still to draw, the farthest first. */
static float depth(const Man *m) { return m->y + (G.kind == PILE && m->role == MATE && m->does == DOES && m->n < 4 ? 0.2f * (float)(m->n + 1) : 0.0f); }
static void draw_sub(int32_t i)
{
    G.sub[i].drawn = 1;
#ifdef FIGURES
    if (!Figures_Ready || !Figures_Ready())
        return;
    uint8_t r = 0, g = 0, b = 0;
    ModApi_PaletteColour(G.shirt, &r, &g, &b);
    FigureLook look = { 0 };
    look.jacket = r > 170 && g < 170 && b < 90 && g > 50 ? ModApi_NearestColour(255, 255, 0) : ModApi_NearestColour(255, 102, 0);  /* (a bib) */
    look.sleeves = G.shirt;
    look.trousers = G.shorts;
    const int32_t high = G.sub[i].moving ? 0 : hop(G.sub[i].step + 13 * i, 3);
    const int32_t image = G.sub[i].moving ? Figure_Runs(G.sub[i].dir, G.sub[i].step) : MEN + (high ? F_ARMS_UP : F_FRONT);
    s_t.subs += Figure_Draw(image, &look, NULL, G.sub[i].x, G.sub[i].y - (float)high);
#endif
}

static void draw_above(float y)
{
    for (;;) {
        Man *next = NULL;
        int32_t sub = -1;
        for (int32_t i = 0; i < G.men; i++) {
            Man *m = &G.man[i];
            if (m->does > WAITS && !m->drawn && depth(m) <= y && (!next || depth(m) < depth(next)))
                next = m;
        }
        for (int32_t i = 0; i < 2; i++)
            if (G.sub[i].does > AWAY && !G.sub[i].drawn && G.sub[i].y <= y && (!next || G.sub[i].y < depth(next)) && (sub < 0 || G.sub[i].y < G.sub[sub].y))
                sub = i;
        if (!next && sub < 0)
            return;
        if (G.kind == BENCH && Tecnicos_DrawTo)                             /* (the coach, if he is farther than this one) */
            Tecnicos_DrawTo(sub >= 0 ? G.sub[sub].y : depth(next));
        if (sub >= 0)
            draw_sub(sub);
        else
            draw_man(next);
    }
}

static void loose_ball(int32_t up)
{
    float x, y, z;
    if (!hide_ball() || G.ball == HELD)
        return;
    ball_at(&x, &y, &z);
    if ((z > 9.0f) == up)
        draw_ball(x, y, z, 1);
}

static void watch(int32_t n);
static void photograph(void);
static int32_t s_ground;                                                    /* the ball on the grass still to draw, under the men */

static void fe_begin(void)
{
    if (!ModApi_InMatch() || ModApi_InReplay())
        return;
    const uint32_t f = ModApi_MatchFrames();
    int32_t n = f > s_last ? (int32_t)(f - s_last) : f < s_last;
    s_last = f;
    n = n > 5 ? 5 : n;
    if (G.on && G.skip && holds())
        n *= FASTER;
    for (int32_t i = 0; i < n; i++)
        frame();
    if (s_test && n) {
        watch(n);
        photograph();
    }
    for (int32_t i = 0; i < G.men; i++)
        G.man[i].drawn = 0;
    G.sub[0].drawn = G.sub[1].drawn = 0;
    s_ground = 1;
}

/* Is this one drawn by us, somewhere else? */
static int32_t is_mine(const Sprite *spr)
{
    int32_t mine = (spr == &_ballSprite || spr->imageIndex == SPR_BALL_SHADOW) && hide_ball();
    for (int32_t i = 0; i < G.men; i++)
        mine |= G.man[i].does > WAITS && spr == sprite_of(G.man[i].team, G.man[i].slot);
    return mine;
}
/* (out of the frame, but the 3D view would show him) */
static void fe_outside(const Sprite *spr, const SpriteGraphics *g, int16_t x, int16_t y)
{
    (void)g; (void)x; (void)y;
    if (showing() && ModApi_PitchTilted() && is_mine(spr))
        View3D_Instead(NULL, 0, 0, 0, 0, 0);
}

static int32_t fe_sprite(const Sprite *spr, const SpriteGraphics *g, int16_t *x, int16_t *y)
{
    (void)g;
    (void)y;
    if (!showing())
        return 0;
    const int32_t mine = is_mine(spr);
    if (mine && ModApi_PitchTilted())
        View3D_Instead(NULL, 0, 0, 0, 0, 0);                                /* (it has him already: out again, before ours go in) */
    if (s_ground) {
        s_ground = 0;
        loose_ball(0);
    }
    if (!mine)
        draw_above((float)spr->y.s.i);
    if (mine)
        *x = -500;                                                          /* (and the other mods find nothing there) */
    return mine;
}

static void fe_end(void)
{
    if (!showing())
        return;
    draw_above(1e9f);
    loose_ball(1);
}

/* ---- the test ---- */
/* Its own eye: where the ball, the men and the picture are SEEN, one frame and the next. */
static void watch(int32_t n)
{
    static float bx, by, mx[2][11], my[2][11], vx, vy;
    static int32_t had, quiet;
    float x = wx(&_ballSprite), y = wy(&_ballSprite) - (float)_ballSprite.z.raw / 65536.0f, z;
    if (G.on && hide_ball()) {
        ball_at(&x, &y, &z);
        y -= z;
    }
    quiet = G.on ? 30 : quiet - n;
    const int32_t on = quiet > 0 && had && G.t > 2;
    const float d = hypotf(x - bx, y - by), cx = (float)Render_CameraX16() / 65536.0f, cy = (float)Render_CameraY16() / 65536.0f;
    if (on && d > 16.0f * (float)n) {
        s_t.ballJumps++;
        s_t.worst = fmaxf(s_t.worst, d);
        fprintf(stderr, "[festejos] THE BALL JUMPED %.0f px, t %d, ball %d, state %d/%d\n", d, (int)G.t, (int)G.ball, (int)_gameState, (int)_gameStatePl);
    }
    if (on && hypotf(cx - vx, cy - vy) > 11.0f * (float)n) {
        s_t.viewJumps++;
        fprintf(stderr, "[festejos] THE PICTURE JUMPED %.0f px, t %d, frames %d, ours %d\n", hypotf(cx - vx, cy - vy), (int)G.t, (int)n, (int)G.camera);
    }
    bx = x; by = y; vx = cx; vy = cy;
    for (int32_t t = 0; t < 2; t++)
        for (int32_t i = 0; i < 11; i++) {
            const Sprite *s = sprite_of(t, i);
            if (!s)
                continue;
            float px = wx(s), py = wy(s);
            Festejos_Where(s, &px, &py);
            const float j = hypotf(px - mx[t][i], py - my[t][i]);
            const TeamGame *tg = t ? _bottomTeamPtr : _topTeamPtr;
            static int8_t who[2][11];                                       /* (another man in his place, from the side) */
            const int32_t same = who[t][i] == tg->players[i].playerIndex;
            who[t][i] = (int8_t)tg->players[i].playerIndex;
            if (on && same && s->visible && !s->sentAway && j > 12.0f * (float)n) {     /* (off, or with the medics: not ours) */
                s_t.manJumps++;
                fprintf(stderr, "[festejos] A MAN JUMPED %.0f px (team %d #%d), t %d\n", j, (int)t, (int)i, (int)G.t);
            }
            mx[t][i] = px;
            my[t][i] = py;
        }
    had = 1;
}

static void tell(int32_t enough)
{
    const int32_t ok = enough && s_t.cut <= 1 && !(s_wait && s_t.lateMen) && !(s_fired && s_t.pressed < 3) && !s_t.ballJumps && !s_t.manJumps && !s_t.viewJumps;
    fprintf(stdout, "FESTEJOS TEST %s: %d goals:", ok ? "PASS" : "FAIL", (int)s_t.goals);
    for (int32_t k = 1; k < KINDS; k++)
        fprintf(stdout, " %s %d", kKind[k], (int)s_t.seen[k]);
    fprintf(stdout, "; %d on a pile, %d at the bench (substitutes %d), %d bows, %d of the hattricks held up, %d left by him on the spot, waited %d frames, a button %d times, %d kicked by the goalkeeper, %d put on the spot, %d thrown back by nobody, %d still coming at the kick-off and %d men, %d cut short by half-time; jumps: the ball %d (%.0f px), a man %d, the picture %d; own goals %d, he on view %d frames, a mate by him %d\n",
            (int)s_t.piled, (int)s_t.hugged, (int)s_t.subs, (int)s_t.bowed, (int)s_t.held, (int)s_t.left, (int)s_t.waited, (int)s_t.pressed, (int)s_t.kicked, (int)s_t.placed, (int)s_t.late, (int)s_t.joined, (int)s_t.lateMen, (int)s_t.cut, (int)s_t.ballJumps, s_t.worst, (int)s_t.manJumps, (int)s_t.viewJumps, (int)s_t.ownMade, (int)s_t.ownSeen, (int)s_t.consoled);
    fflush(stdout);
    exit(ok ? 0 : 1);
}

/* A goal, made: a man and some more of his in the area, the ball going in off him. */
static void test_goal(int32_t n)
{
    const int32_t top = n & 1;
    TeamGeneralInfo *att = top ? &_bottomTeamData : &_topTeamData;          /* (who attacks that goal) */
    const float line = top ? 129.0f : 769.0f, v = top ? 1.0f : -1.0f;
    static const int16_t kAt[5][2] = { { 0, 62 }, { 60, 90 }, { -70, 100 }, { 25, 130 }, { -30, 150 } };
    const int32_t bench = (s_only ? s_only : 1 + s_t.goals % (KINDS - 1)) == BENCH;                 /* (from where he gets there) */
    const int32_t own = (s_only ? s_only : 1 + s_t.goals % (KINDS - 1)) == OWN;
    const float x = bench ? 180.0f : (n / 2) & 1 ? 370.0f : 300.0f, back = bench ? 80.0f : 0.0f;
    for (int32_t i = 0; i < 5; i++) {
        Sprite *s = att->spritesTable[10 - i];
        if (s->playerState != PL_NORMAL || s->sentAway)
            continue;
        s->x.raw = (int32_t)((x + kAt[i][0]) * 65536.0f);
        s->y.raw = (int32_t)((line + v * (kAt[i][1] + back)) * 65536.0f);
    }
    _topTeamData.playerHasBall = _bottomTeamData.playerHasBall = 0;
    _lastPlayerPlayed = att->spritesTable[10];
    if (own) {                                                              /* (off one of their own men) */
        TeamGeneralInfo *def = top ? &_topTeamData : &_bottomTeamData;
        Sprite *s = def->spritesTable[3];
        if (s->playerState == PL_NORMAL && !s->sentAway) {
            s->x.raw = 330 << 16;
            s->y.raw = (int32_t)((line + v * 34.0f) * 65536.0f);
            _lastPlayerPlayed = s;
            s_t.ownMade++;
        }
    }
    _ballSprite.x.raw = 336 << 16;
    _ballSprite.y.raw = (int32_t)((line + v * 12.0f) * 65536.0f);
    _ballSprite.z.raw = 3 << 16;
    _ballSprite.deltaZ.raw = 0;
    _ballSprite.destX = (int16_t)(x < 336.0f ? 350 : 322);
    _ballSprite.destY = (int16_t)(line - v * 200.0f);
    _ballSprite.speed = 1800;
}

/* SWOS_FESTEJOS_HURT=1: a man hurt a few frames before each goal (the Medics mod has the picture then). */
static void test_hurt(int32_t n)
{
    extern void ModMatch_Event(int32_t kind, int32_t team, int32_t player, int32_t arg);
    extern void SetPlayerAnimationTable(AnimTable *animTable, Sprite *player);
    extern AnimTable _playerTackledAnimTable;
    TeamGeneralInfo *team = n & 1 ? &_topTeamData : &_bottomTeamData;       /* (of those it is scored against) */
    const int32_t slot = 2 + n % 5;
    Sprite *s = team->spritesTable[slot];
    if (s->playerState != PL_NORMAL || s->sentAway || s->cards < 0)
        return;
    s->injuryLevel = 70;
    s->playerState = PL_TACKLED;
    s->playerDownTimer = 0x32;
    SetPlayerAnimationTable(&_playerTackledAnimTable, s);
    ModMatch_Event(MODEVENT_INJURY, team->teamNumber, slot, 1);
}

enum { GOALS = 15 };
static void photograph(void)            /* SWOS_FESTEJOS_EVERY=frames from one to the next */
{
    static int32_t s_every;
    if (!s_every) {
        const char *n = getenv("SWOS_FESTEJOS_EVERY");
        s_every = n && atoi(n) > 0 ? atoi(n) : 30;
    }
    extern void Platform_CapturePresentTo(const char *path);
    const char *dir = getenv("SWOS_SCREENSHOT_DIR");
    if (dir && s_only && G.on && s_t.goals <= 2 && G.t % s_every == 10 % s_every) {    /* (of the first goal at each end) */
        char path[600];
        snprintf(path, sizeof path, "%s/%s_%d_%03d.png", dir, kKind[s_only], (int)s_t.goals, (int)G.t);
        Platform_CapturePresentTo(path);
        const char *w = getenv("SWOS_FESTEJOS_LOOK");                       /* (whom the photograph is of) */
        const Man *m = who(w ? atoi(w) : SCORER);
        m = m ? m : G.man;
        fprintf(stderr, "[festejos] foto %s %d %d %d\n", path, (int)s_t.goals, (int)(m->x - Render_CameraX()), (int)(m->y - Render_CameraY()));
    }
}

static void test_frame(void)
{
    const char *dir = getenv("SWOS_SCREENSHOT_DIR");
    static int32_t made, since, enough;                                     /* (made: tried; now and then one is kept out) */
    const int32_t live = _gameStatePl == ST_GAME_IN_PROGRESS && !G.on;
    since = live ? since + 1 : 0;
    if (since == 72 && getenv("SWOS_FESTEJOS_HURT"))
        test_hurt(made);
    if (since == 80 && _injuriesForever == 0) {
        since = 0;
        if (s_t.goals >= (dir ? 2 : GOALS) || made >= GOALS + 9)
            enough = 1;
        else
            test_goal(made++);
    }
    if (enough || ModApi_MatchFrames() > 14000u + (uint32_t)s_t.waited) {      /* (the waits count as frames) */
        if (s_chosen)
            tell(s_t.goals >= 14 && s_t.seen[HATTRICK] >= 1 && s_t.seen[HATTRICK] <= 2 && !s_t.wrong);
        int32_t all = s_t.goals >= 12 && s_t.piled >= 3 && s_t.kicked >= 8 && (s_fired || (s_t.hugged && s_t.bowed && s_t.held && (s_t.left || !s_wait))) /* (a button cuts them short) */ && s_t.placed >= s_t.goals - 2;
        all &= s_fired || !s_t.seen[OWN] || !s_wait || (s_t.ownSeen > 100 && s_t.consoled > 30);      /* (he was seen, and had a mate by him) */
        for (int32_t k = 1; k < KINDS && !s_only; k++)
            all &= s_t.seen[k] >= 1;
        tell(all || s_only);
    }
}

/* ---- the hooks ---- */
static int32_t is_on(const char *key) { return strcmp(ModApi_Setting(SLUG, key, "on"), "off") != 0; }
static int32_t s_men;

static void fe_start(void)
{
    s_men = is_on("celebrations");
    s_keeperKicks = is_on("ball");
    s_follows = is_on("camera");
    s_wait = is_on("wait");
    s_rng = (uint32_t)SDL_GetPerformanceCounter() * 2654435761u | 1u;
    s_before = 0;
    s_worst[0] = s_worst[1] = 0;
    memset(s_hat, 0, sizeof s_hat);
    s_big = 0;
    memset(&G, 0, sizeof G);
    s_last = 0;
}

/* From src/mod_api.c: two men swapped places from the bench, each with his own goals. */
void Festejos_Swapped(int32_t team, int32_t a, int32_t b)
{
    const int32_t g = s_hat[team][a];
    s_hat[team][a] = s_hat[team][b];
    s_hat[team][b] = g;
}

static void fe_event(const ModMatchEvent *e)
{
    if (s_test && !s_natural && e->kind == MODEVENT_HALF_TIME && G.on && !G.over) {
        /* The whistle on top of a goal: the test's shots go in from midfield in a frame, which the last
         * minute's count does not allow for (nor a frame of over a second). That goal is made again. */
        s_t.cut++;
        s_t.goals--;
        s_t.seen[s_t.last]--;
    }
    if (e->kind == MODEVENT_SUBSTITUTION && !ModApi_InReplay() && (e->team == 0 || e->team == 1) && e->player >= 0 && e->player < 11)
        s_hat[e->team][e->player] = 0;                                      /* (another man there now) */
    if (ModApi_InReplay() || (e->kind != MODEVENT_GOAL && e->kind != MODEVENT_PENALTY_GOAL && e->kind != MODEVENT_OWN_GOAL) || (e->team != 0 && e->team != 1))
        return;
    if (s_men && !_playingPenalties && !_trainingGame)
        goal(e);
    int16_t g[2];
    ModApi_Score(g);
    for (int32_t t = 0; t < 2; t++)
        s_worst[t] = g[t] - g[1 - t] < s_worst[t] ? g[t] - g[1 - t] : s_worst[t];
}

static void fe_frame(void)
{
    if (s_test && !s_natural && ModApi_InMatch())
        test_frame();
}

static void fe_ended(const ModMatchResult *r)
{
    (void)r;
    if (s_natural)
        tell(1);
}

static void fe_init(void)
{
    const char *t = getenv("SWOS_FESTEJOS_TEST"), *kind = getenv("SWOS_FESTEJOS_KIND");    /* (natural: all of them this one) */
    s_test = t != NULL;
    s_fired = t && strcmp(t, "fire") == 0;
    s_natural = t && strcmp(t, "natural") == 0;
    s_chosen = t && strcmp(t, "chosen") == 0;
    for (int32_t k = 1; t && k < KINDS; k++)
        if (strcmp(t, kKind[k]) == 0 || (kind && strcmp(kind, kKind[k]) == 0))
            s_only = k;
}

const ModDef ModDef_festejos = {
    .slug = SLUG,
    .init = fe_init,
    .matchStart = fe_start,
    .matchFrame = fe_frame,
    .matchEvent = fe_event,
    .matchEnded = fe_ended,
    .spritesBegin = fe_begin,
    .spriteDraw = fe_sprite,
    .spriteOutside = fe_outside,
    .spritesEnd = fe_end,
};
#endif
