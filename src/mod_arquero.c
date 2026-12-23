/*
 * mod_arquero.c -- the Goalkeepers mod (bin/mods/arquero): what a keeper does while play waits. SDL.
 *
 * - THE WALL: a free kick against him, near: he points it to one side, to the other, and calls it closer.
 * - A CORNER: a jump for his crossbar.  A PENALTY: his arms out, up and down, to look bigger.
 * - The rest: he claps his men (from behind, an arm up), waits hands on hips -- longer when he has just let
 *   one in --, drinks; and if he happens to stand by a post he touches it, or knocks his studs on it.
 * - A BOTTLE AND A TOWEL lie by each goal; the bottle is not there while he drinks.
 *
 * His own frames, the poses over them in his own colours. Only while he stands and play is stopped: the
 * moment it starts, or he moves, he is as the game draws him.
 *
 * THE PICTURE ONLY: the match is read, never written; the dice are the mod's own.
 *
 * SWOS_ARQUERO_TEST=1 (with SWOS_MOD_MATCH_TEST=1): free kicks, near and wide, corners and penalties are
 * given one after another; PASS when everything was drawn, and nothing with the ball in play or on a man moving.
 * SWOS_ARQUERO_TEST=natural: nothing given; what was seen in the match is told at its end.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "game_types.h"
#include "display.h"
#include "sprites.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG "arquero"

extern volatile uintptr_t _frontbufferBasePtr, _spriteGraphicsPtr;
extern int _screen_width, _screen_height;
extern Sprite **_team1SpritesTable, **_team2SpritesTable, _ballSprite;
extern uint16_t _gameState, _gameStatePl, _trainingGame, _pitchNumberAndType;
extern TeamGeneralInfo *_lastTeamPlayedBeforeBreak;
extern int32_t ModHooks_PitchBare(void);
extern ModPitchTileFn ModHooks_PitchTiles(void);
extern void Light_SpriteOver(const Sprite *spr, const SpriteGraphics *g, int32_t x, int32_t y) __attribute__((weak));
extern void Ropa_Off(void) __attribute__((weak));

/* ---- the poses ---- '*' his pixel, '.' none, S skin, K shaded skin, T shirt, W shorts, H white, V blue */
#define MARGIN 4
typedef struct { int8_t ox; const char *row[8]; } Pose;
static const Pose kPointRight = { 0, { "", "", "", "", "*********S", "*******TT.", "*******...", "*******..." } };
static const Pose kPointLeft = { -2, { "", "", "", "", "S***********", ".TT*********", "....********", "....********" } };
static const Pose kCall = { 0, { "", "********.S", "********.S", "********TT", "********T.", "*******...", "*******...", "*******..." } };
static const Pose kClap[2] = { { 0, { "", "", "", "", "", "", ".SS***SK.", "..*****.." } }, { 0, { "", "", "", "", "", "", ".S*SSS*K.", "..*****.." } } };
static const Pose kArms[2] = {
    { -2, { "", "", "", "", "", ".T*********T.", "S..*******..K", "...*******..." } },
    { -2, { "", "", "", "", "S...*****...K", ".T*********T.", "...*******...", "...*******..." } },
};
static const Pose kHips = { -1, { "", "", "", "", "", "T*********T", ".S.*****.K.", "..S*****K.." } };
static const Pose kPostRight = { 0, { "", "", "", "******S", "****TT.", "****...", "****...", "*WW*..." } };
static const Pose kPostLeft = { -2, { "", "", "", "S******", ".TT****", "...****", "...****", "...*WW*" } };
static const Pose kDrink = { 0, { "**HV.....", "***V*....", "***SK....", "***TT....", "****T....", "****.....", "****.....", "*WW*....." } };
static const char *const kBottle[4] = { ".H.", ".v.", "vVv", "vVv" };
static const char *const kTowel[4] = { "hhhhhh", "rrrrrr", "hhhhhh", "ghhhhg" };

/* ---- the frames ---- a keeper's set, 58 of them from 833: a team's first keeper and its second */
enum { FIRST = 833, SET = 58, SETS = 4 };
enum { F_UP = 0, F_DOWN = 3, F_RIGHT = 6, F_LEFT = 9, F_CATCH_UP = 52, F_CATCH_DOWN = 55 };

static int32_t stands(int16_t image)                        /* on both feet, still, any direction */
{
    if (image < FIRST || image >= FIRST + SET * SETS)
        return 0;
    switch ((image - FIRST) % SET) {
    case 0: case 3: case 6: case 9: case 13: case 16: case 19: case 22: return 1;
    default: return 0;
    }
}

/* ---- the men ---- */
enum { NOTHING, POINT_LEFT, POINT_RIGHT, CALL, CLAP, HIPS, ARMS, JUMP, POST, STUDS, DRINK, KINDS };
static const char *const kName[KINDS] = { "", "left", "right", "call", "clap", "hips", "arms", "jump", "post", "studs", "drink" };
typedef struct {
    int32_t kind, t, until, wait, still;
    int32_t did;                                            /* in this stoppage, so many */
    int32_t sulks;                                          /* frames since he let one in; 0 no */
    int16_t x, y;
} Keeper;
static Keeper s_k[2];
static uint16_t s_state;
static int32_t s_ready, s_wall, s_corner, s_penalty, s_rest, s_things, s_test, s_natural;
static uint32_t s_rng;
static uint8_t s_colour[256];
static struct { int32_t frames, started[KINDS], drawn[KINDS], live, moved, things, given; uint32_t last; } s_t;

static int32_t pick(int32_t n)
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (int32_t)(s_rng % (uint32_t)n);
}

static int32_t playing(void) { return s_ready && ModApi_InMatch() && !ModApi_InReplay(); }
static const Sprite *keeper(int32_t t) { Sprite **m = t ? _team2SpritesTable : _team1SpritesTable; return m ? m[0] : NULL; }

static int32_t seen(const Keeper *k)                        /* the camera has him, whole */
{
    float px, py;
    ModApi_LightFromWorld((float)k->x, (float)k->y, &px, &py);
    return px > 10.0f && px < (float)_screen_width - 10.0f && py > 24.0f && py < (float)_screen_height - 4.0f;
}

/* ---- what he does now ---- */
static void starts(Keeper *k, int32_t kind, int32_t frames)
{
    k->kind = kind;
    k->t = 0;
    k->until = frames;
    k->did++;
    s_t.started[kind]++;
    if (s_test && !s_natural)
        fprintf(stdout, "ARQUERO: frame %d %s at %d,%d for %d\n", (int)ModApi_MatchFrames(), kName[kind], k->x, k->y, (int)frames);
}

static void does_next(Keeper *k, int32_t t)
{
    const float goal = k->y < 449 ? 129.0f : 769.0f, bx = _ballSprite.x.s.i, by = _ballSprite.y.s.i;
    const float near = fabsf(by - goal);
    const int32_t back = k->y >= 449, waits = _gameStatePl == ST_WAITING_ON_PLAYER;    /* (the kick is about to come) */
    const int32_t theirs = _lastTeamPlayedBeforeBreak && _lastTeamPlayedBeforeBreak->teamNumber != t + 1;    /* (whose kick it is) */
    const int32_t left = k->x >= 304 && k->x <= 311, right = k->x >= 361 && k->x <= 368;
    if (fabsf((float)k->y - goal) > 34.0f)                  /* (off his line: he has something else to do) */
        return;
    if (_gameState == ST_PENALTY || _gameState == ST_PENALTIES) {
        if (s_penalty && near < 90.0f && k->x > 320 && k->x < 352)
            starts(k, ARMS, 100000);
        return;
    }
    if (_gameState >= ST_FREE_KICK_LEFT1 && _gameState <= ST_FREE_KICK_RIGHT3 && near < 260.0f && theirs) {
        if (s_wall && k->did < 5)
            starts(k, k->did == 2 || k->did == 4 ? CALL : (k->did == 0) == (bx < 336.0f) ? POINT_LEFT : POINT_RIGHT, 38 + pick(20));
        return;
    }
    if ((_gameState == ST_CORNER_LEFT || _gameState == ST_CORNER_RIGHT) && near < 60.0f) {
        if (s_corner && !k->did && !waits)
            starts(k, JUMP, 34);
        else if (s_rest && k->did == 1 && !waits)
            starts(k, back || pick(2) ? CALL : CLAP, 45);
        return;
    }
    if (!s_rest || waits || k->did || !seen(k))             /* (one thing a stoppage, and not for nobody) */
        return;
    if (s_test && !s_natural) {                             /* (the test: all of them in turn) */
        static const uint8_t kAll[5] = { CLAP, HIPS, DRINK, POST, STUDS };
        int32_t next = 0;
        for (int32_t i = 1; i < 5; i++)                     /* (the one seen the least: a walk cuts some short) */
            next = s_t.drawn[kAll[i]] < s_t.drawn[kAll[next]] ? i : next;
        starts(k, kAll[next], 40);
        return;
    }
    if (k->sulks) {
        starts(k, HIPS, 100 + pick(60));
        k->sulks = 0;
        return;
    }
    if ((left || right) && pick(3)) {
        starts(k, pick(2) ? POST : STUDS, 48);
        return;
    }
    const int32_t d = pick(100);
    if (d < 25 && s_things && k->x > 330)
        starts(k, DRINK, 70);
    else if (d < 60)
        starts(k, back ? CALL : CLAP, 50 + pick(20));
    else if (d < 80)
        starts(k, HIPS, 80 + pick(60));
    else
        k->did++;                                           /* (nothing, this time) */
}

static void keeper_frame(Keeper *k, int32_t t)
{
    const Sprite *s = keeper(t);
    if (!s)
        return;
    const int32_t ok = _gameStatePl != ST_GAME_IN_PROGRESS && s->visible && !s->sentAway && s->playerState == PL_NORMAL &&
                       s->x.s.i == k->x && s->y.s.i == k->y && stands(s->imageIndex);
    k->x = s->x.s.i;
    k->y = s->y.s.i;
    if (k->sulks && ++k->sulks > 500)
        k->sulks = 0;
    if (!ok) {
        k->kind = NOTHING;
        k->still = 0;
        k->wait = 8 + pick(14);
        return;
    }
    k->still++;
    if (k->kind) {
        if (++k->t >= k->until) {
            k->kind = NOTHING;
            k->wait = 8 + pick(12);
        }
    } else if (--k->wait <= 0) {
        k->wait = 10;
        does_next(k, t);
    }
}

/* ---- drawing ---- */
static int32_t find_shadow(const SpriteGraphics *g)
{
    for (int32_t r = 0; r < g->nlines; r++)
        for (int32_t c = 0; c < g->pixWidth; c++)
            if (g->sprData[r * g->wquads * 16 + c] == 8)
                return 1;
    return 0;
}

static int32_t ar_sprite(const Sprite *spr, const SpriteGraphics *g, int16_t *x, int16_t *y)
{
    enum { P = 32, ROWS = 24 };
    static uint8_t s_pix[2][P * ROWS];
    if (!g || !g->sprData || !playing() || _gameStatePl == ST_GAME_IN_PROGRESS || (spr != keeper(0) && spr != keeper(1)))
        return 0;
    const int32_t t = spr == keeper(1);
    const Keeper *k = &s_k[t];
    if (!k->kind || !stands(spr->imageIndex) || spr->x.s.i != k->x || spr->y.s.i != k->y)
        return 0;

    const int32_t up = k->y >= 449, half = (k->t / 10) & 1, right = k->x > 336;
    int32_t frame = up ? F_UP : F_DOWN, lift = 0;
    const Pose *p = NULL;
    switch (k->kind) {
    case POINT_LEFT:  p = &kPointLeft; break;
    case POINT_RIGHT: p = &kPointRight; break;
    case CALL:        p = half ? &kCall : &kPointRight; break;
    case CLAP:        p = &kClap[(k->t / 5) & 1]; break;
    case HIPS:        p = &kHips; break;
    case ARMS:        p = &kArms[half]; break;
    case POST:        frame = right ? F_RIGHT : F_LEFT; p = right ? &kPostRight : &kPostLeft; break;
    case STUDS:       frame = (right ? F_RIGHT : F_LEFT) + (half ? 1 : 0); break;
    case DRINK:       frame = F_RIGHT; p = k->t > 8 && k->t < k->until - 8 ? &kDrink : NULL; break;
    default: {                                              /* the jump: the game's own three, and up a little */
        static const int8_t kUp[34] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 5, 6, 6, 6, 5, 5, 4, 3, 2, 1, 0 };
        frame = (up ? F_CATCH_UP : F_CATCH_DOWN) + (k->t < 6 || k->t > 28 ? 0 : k->t < 10 || k->t > 23 ? 1 : 2);
        lift = kUp[k->t < 34 ? k->t : 33];
        break;
    }
    }
    const int32_t set = (spr->imageIndex - FIRST) / SET;
    const SpriteGraphics *n = ((SpriteGraphics **)_spriteGraphicsPtr)[FIRST + set * SET + frame];
    if (!n || !n->sprData || n->nlines > ROWS || n->pixWidth > 16 || n->wquads * 16 < n->pixWidth || n->nlines < 12)
        return 0;
    if (FIRST + set * SET + frame == spr->imageIndex)
        n = g;                                              /* (as it comes: dressed, his shadow taken out) */

    uint8_t *pix = s_pix[t], role[4] = { 0 };
    const int32_t pitch = n->wquads * 16, noShadow = n != g && !find_shadow(g), side = frame >= F_RIGHT && frame < F_CATCH_UP;
    memset(pix, 0, sizeof s_pix[t]);
    for (int32_t r = 0; r < n->nlines; r++)
        for (int32_t c = 0; c < n->pixWidth; c++) {
            const uint8_t v = n->sprData[r * pitch + c];
            pix[r * P + MARGIN + c] = v == 8 && noShadow ? 0 : v;
        }
    static const uint8_t kRole[2][4][2] = { { { 7, 0 }, { 7, 8 }, { 5, 4 }, { 8, 4 } }, { { 8, 2 }, { 8, 1 }, { 5, 2 }, { 7, 2 } } };
    for (int32_t i = 0; i < 4; i++)                         /* (his skin, its shade, his shirt, his shorts) */
        role[i] = n->sprData[kRole[side][i][0] * pitch + kRole[side][i][1]];
    for (int32_t r = 0; p && r < 8; r++)
        for (int32_t i = 0; p->row[r] && p->row[r][i]; i++) {
            const char ch = p->row[r][i];
            const int32_t c = MARGIN + p->ox + i;
            if (ch != '*' && c >= 0 && c < P)
                pix[r * P + c] = ch == '.' ? 0 : ch == 'S' ? role[0] : ch == 'K' ? role[1] : ch == 'T' ? role[2] : ch == 'W' ? role[3] : s_colour[(uint8_t)ch];
        }
    SpriteGraphics own = *n;
    own.sprData = pix;
    own.wquads = P / 16;
    own.pixWidth = (int16_t)(n->pixWidth + 2 * MARGIN);
    own.centerX = (int16_t)(n->centerX + MARGIN);
    const int32_t ox = *x + g->centerX - own.centerX, oy = *y + g->centerY - n->centerY - lift;
    if (Light_SpriteOver)
        Light_SpriteOver(spr, &own, ox, oy);
    DrawSpriteClipped(&own, (int16_t)ox, (int16_t)oy);
    if (Ropa_Off)                                           /* (Kit Details dressed the frame this came from) */
        Ropa_Off();
    s_t.drawn[k->kind]++;
    s_t.live += _gameStatePl == ST_GAME_IN_PROGRESS;
    s_t.moved += !k->still;
    return 1;
}

static void thing(const char *const *art, int32_t rows, float wx, float wy)
{
    float px, py;
    ModApi_LightFromWorld(wx, wy, &px, &py);
    const int32_t w = (int32_t)strlen(art[0]), sx = (int32_t)floorf(px + 0.5f) - w / 2, sy = (int32_t)floorf(py + 0.5f) - rows + 1;
    for (int32_t r = 0; r < rows; r++)
        for (int32_t c = 0; c < w; c++) {
            const int32_t x = sx + c, y = sy + r;
            if (art[r][c] == '.' || x < 0 || y < 0 || x >= _screen_width || y >= _screen_height)
                continue;
            ((uint8_t *)_frontbufferBasePtr)[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + (size_t)x] = s_colour[(uint8_t)art[r][c]];
            s_t.things++;
        }
}

static void ar_begin(void)
{
    if (!playing() || !s_things)
        return;
    for (int32_t down = 0; down < 2; down++) {
        int32_t drinks = 0;
        for (int32_t t = 0; t < 2; t++)
            drinks |= s_k[t].kind == DRINK && (s_k[t].y >= 449) == down;
        if (!drinks)
            thing(kBottle, 4, 379.0f, down ? 775.0f : 126.0f);
        thing(kTowel, 4, 389.0f, down ? 775.0f : 126.0f);
    }
}

/* ---- the test ---- */
static void tell(int32_t ok)
{
    fprintf(stdout, "ARQUERO TEST %s:", ok ? "PASS" : "FAIL");
    for (int32_t i = 1; i < KINDS; i++)
        fprintf(stdout, " %s %d/%d", kName[i], (int)s_t.started[i], (int)s_t.drawn[i]);
    fprintf(stdout, " (times/frames drawn); in play %d, moving %d, bottles and towels %d, given %d\n", (int)s_t.live, (int)s_t.moved, (int)s_t.things, (int)s_t.given);
    fflush(stdout);
}

static void test_frame(void)
{
    const uint32_t f = ModApi_MatchFrames();
    s_t.frames++;
    if (_gameStatePl != ST_GAME_IN_PROGRESS)
        s_t.last = f;
    else if (f > 60 && f - s_t.last > 25) {                 /* one break after another, at one goal and the other */
        const int32_t n = s_t.given, down = (n / 5) & 1, t0 = keeper(0) && (keeper(0)->y.s.i >= 449) == down;    /* (t0: his is team 0) */
        const int32_t att = t0 ? 1 : 0;
        static const uint8_t kWhat[5] = { MODRESTART_FREE_KICK, MODRESTART_FREE_KICK, MODRESTART_CORNER, MODRESTART_FREE_KICK, MODRESTART_PENALTY };
        const int32_t wide = n % 5 & 1, x = wide ? 215 : (n / 10) & 1 ? 380 : 290, y = wide ? 180 : 258;    /* (wide: by the area, no wall: he rests) */
        if (ModApi_Restart(kWhat[n % 5], att, (n / 10) & 1, x, down ? 898 - y : y) == 0)
            s_t.given++;
        s_t.last = f;
    }
    if (s_t.frames < 9000)
        return;
    int32_t ok = !s_t.live && !s_t.moved && s_t.things > 0 && s_colour['v'] != s_colour['g'] && s_colour['r'] != s_colour['g'] && s_colour['H'] != s_colour['g'];
    for (int32_t i = 1; i < KINDS; i++)
        ok &= s_t.drawn[i] > 10;
    tell(ok);
    exit(ok ? 0 : 1);
}

/* ---- the hooks ---- */
static int32_t is_on(const char *key) { return strcmp(ModApi_Setting(SLUG, key, "on"), "off") != 0; }

static void ar_start(void)
{
    s_wall = is_on("wall");
    s_corner = is_on("corner");
    s_penalty = is_on("penalty");
    s_rest = is_on("waiting");
    s_things = is_on("bottle");
    s_rng = s_test && !s_natural ? 20231u : ((uint32_t)SDL_GetPerformanceCounter() * 2654435761u) | 1u;
    memset(s_k, 0, sizeof s_k);
    s_state = 0xFFFF;
    s_ready = 0;
}

/* (again and again: at the kick-off the palette is still fading in) */
static void colours(void)
{
    s_colour['H'] = ModApi_NearestColour(0xff, 0xff, 0xff);
    s_colour['h'] = ModApi_NearestColour(0xd8, 0xd8, 0xd8);
    s_colour['g'] = ModApi_NearestColour(0x99, 0x99, 0x99);
    s_colour['v'] = ModApi_NearestColour(0x30, 0x90, 0xff);
    s_colour['V'] = ModApi_NearestColour(0x10, 0x50, 0xc0);
    s_colour['r'] = ModApi_NearestColour(0xe0, 0x30, 0x30);
}

static void ar_frame(void)
{
    if (!s_ready) {
        if (_trainingGame || (_pitchNumberAndType >> 8) == 5 || ModHooks_PitchTiles() || ModHooks_PitchBare())
            return;                                         /* (another pitch: its goals are elsewhere) */
        s_ready = 1;
    }
    if (!playing())
        return;
    if (ModApi_MatchFrames() < 150 || ModApi_MatchFrames() % 50 == 0)
        colours();
    if (_gameState != s_state || _gameStatePl == ST_GAME_IN_PROGRESS) {
        s_state = _gameState;
        for (int32_t t = 0; t < 2; t++) {
            s_k[t].did = 0;
            s_k[t].kind = NOTHING;
        }
    }
    for (int32_t t = 0; t < 2; t++)
        keeper_frame(&s_k[t], t);
    if (s_test && !s_natural)
        test_frame();
}

static void ar_event(const ModMatchEvent *e)
{
    if ((e->kind == MODEVENT_GOAL || e->kind == MODEVENT_PENALTY_GOAL || e->kind == MODEVENT_OWN_GOAL) && (e->team == 0 || e->team == 1))
        s_k[1 - e->team].sulks = 1;                         /* (e->team: the side it counts for) */
}

static void ar_ended(const ModMatchResult *r)
{
    (void)r;
    if (s_natural)
        tell(!s_t.live && !s_t.moved);
}

static void ar_init(void)
{
    const char *t = getenv("SWOS_ARQUERO_TEST");
    s_test = t != NULL;
    s_natural = t && strcmp(t, "natural") == 0;
}

const ModDef ModDef_arquero = {
    .slug = SLUG,
    .init = ar_init,
    .matchStart = ar_start,
    .matchFrame = ar_frame,
    .matchEvent = ar_event,
    .matchEnded = ar_ended,
    .spritesBegin = ar_begin,
    .spriteDraw = ar_sprite,
};
#endif
