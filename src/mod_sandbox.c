/*
 * mod_sandbox.c -- the sandbox: one moment of a match, set up and photographed in seconds, for the
 * work on mods (SDL builds, a test's: SWOS_MOD_MATCH_TEST=sandbox:<scene>, src/mod_match.c).
 *
 * Each scene is the mod match test's match with its own start (a corner, a throw-in, a goal kick, a
 * free kick by the box, the clock a minute before half or full time, a frozen or a wet pitch) and its
 * own moves (a shot into the top goal; balls rolled at the Referee mod's referee). The presented
 * frame (what the player sees: frameDrawn's drawing too) is written at the scene's frames to
 * $SWOS_SANDBOX_DIR/<scene>_<frame>.png (default: the binary's folder), and the match ends at the
 * scene's last frame: "SANDBOX <scene>: done". With SWOS_MOD_PROFILE=1 the mods' cost a frame too.
 *
 *   corner throwin goalkick freekick   the break at kick-off, then played
 *   goal      a shot into the top goal at frame 100 (the net)
 *   ref       balls rolled at the referee at 100, 300, 500 (with SWOS_MODS_ENABLED=referee,...)
 *   halftime fulltime                  the clock at 44 / 89: the break, its stats screens
 *   frozen wet                         the pitch
 *   play      a plain stretch of play
 *
 * SWOS_SANDBOX_SHOTS=a,b,c: the frames to photograph instead of the scene's; SWOS_SANDBOX_PITCH=0..6
 * the pitch (any scene). The scene lasts till the last of them.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "game_types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern Sprite _ballSprite;
extern TeamGeneralInfo _topTeamData, _bottomTeamData;
extern void Platform_CapturePresentTo(const char *path);
extern int32_t RefereeMod_Where(float *x, float *y) __attribute__((weak));   /* (the referee mod: NULL in a build without it) */

typedef struct {
    const char *name;
    int8_t restart;                     /* MODRESTART_*, -1 a kick-off */
    int8_t team, wing;
    int16_t x, y;
    int16_t minute;
    int8_t pitchType;                   /* -1 the game's */
    uint16_t shotFrom, shotEvery, end;
} Scene;

static const Scene kScenes[] = {
    { "corner",   MODRESTART_CORNER,    0, 0,   0,   0, 40, -1,  10,  30,  450 },
    { "throwin",  MODRESTART_THROW_IN,  0, 0,  81, 300, 40, -1,  10,  30,  450 },
    { "goalkick", MODRESTART_GOAL_KICK, 0, 0,   0,   0, 40, -1,  10,  20,  450 },
    { "freekick", MODRESTART_FREE_KICK, 0, 0, 336, 250, 40, -1,  10,  30,  450 },
    { "goal",     -1,                   0, 0,   0,   0, 40, -1,  96,   6,  400 },
    { "ref",      -1,                   0, 0,   0,   0, 40, -1,  96,   8,  700 },
    { "halftime", -1,                   0, 0,   0,   0, 44, -1, 200, 100, 4000 },
    { "fulltime", -1,                   0, 0,   0,   0, 89, -1, 200, 100, 4500 },
    { "frozen",   -1,                   0, 0,   0,   0, 40,  0,  60, 150,  900 },
    { "wet",      -1,                   0, 0,   0,   0, 40,  2,  60, 150,  900 },
    { "play",     -1,                   0, 0,   0,   0, 40, -1, 100, 300, 1500 },
};

static const Scene *s_scene;
static uint32_t s_shots[64];
static uint32_t s_end;                  /* its last frame */
static int32_t s_nShots;

int32_t Sandbox_Active(void) { return s_scene != NULL; }

/* SWOS_MOD_MATCH_TEST=sandbox:<scene>: the scene's setup over the test match's */
int32_t Sandbox_Setup(const char *scene, ModMatchSetup *setup)
{
    for (uint32_t i = 0; i < sizeof kScenes / sizeof kScenes[0]; i++)
        if (strcmp(kScenes[i].name, scene) == 0)
            s_scene = &kScenes[i];
    if (!s_scene) {
        fprintf(stdout, "SANDBOX: no scene \"%s\" (corner throwin goalkick freekick goal ref halftime fulltime frozen wet play)\n", scene);
        exit(2);
    }
    setup->minute = s_scene->minute;
    if (s_scene->pitchType >= 0)
        setup->pitchType = s_scene->pitchType;
    if (getenv("SWOS_SANDBOX_PITCH"))           /* (any scene on any pitch: 0 frozen .. 6) */
        setup->pitchType = (int8_t)atoi(getenv("SWOS_SANDBOX_PITCH"));
    if (s_scene->restart >= 0) {
        setup->restart.kind = (uint8_t)s_scene->restart;
        setup->restart.team = (uint8_t)s_scene->team;
        setup->restart.wing = (uint8_t)s_scene->wing;
        setup->restart.x = s_scene->x;
        setup->restart.y = s_scene->y;
    }
    const char *list = getenv("SWOS_SANDBOX_SHOTS");
    s_nShots = 0;
    if (list)
        for (const char *p = list; *p && s_nShots < 64; ) {
            s_shots[s_nShots++] = (uint32_t)strtoul(p, (char **)&p, 10);
            while (*p == ',' || *p == ' ')
                p++;
        }
    else
        for (uint32_t f = s_scene->shotFrom; f < s_scene->end && s_nShots < 64; f += s_scene->shotEvery)
            s_shots[s_nShots++] = f;
    s_end = s_scene->end;
    if (s_nShots && s_shots[s_nShots - 1] >= s_end)
        s_end = s_shots[s_nShots - 1] + 2;
    fprintf(stderr, "[sandbox] scene %s: %d pictures, %u frames\n", s_scene->name, (int)s_nShots, (unsigned)s_end);
    return 1;
}

/* the ball, free, from (x, y) toward (tx, ty) */
static void roll(float x, float y, float tx, float ty, int16_t speed, int32_t lift)
{
    _topTeamData.playerHasBall = _bottomTeamData.playerHasBall = 0;
    _ballSprite.x.raw = (int32_t)(x * 65536.0f);
    _ballSprite.y.raw = (int32_t)(y * 65536.0f);
    _ballSprite.z.raw = 0;
    _ballSprite.deltaZ.raw = lift;
    _ballSprite.destX = (int16_t)(x + (tx - x) * 20.0f);
    _ballSprite.destY = (int16_t)(y + (ty - y) * 20.0f);
    _ballSprite.speed = speed;
}

/* each frame of the scene's match (mod_match.c, the mod match's matchFrame) */
void Sandbox_Frame(uint32_t frame)
{
    if (!s_scene)
        return;
    if (strcmp(s_scene->name, "goal") == 0 && frame == 100)
        roll(318.0f, 175.0f, 326.0f, 100.0f, 2800, 0);
    if (strcmp(s_scene->name, "ref") == 0 && (frame == 100 || frame == 300 || frame == 500)) {
        float rx, ry;
        if (RefereeMod_Where && RefereeMod_Where(&rx, &ry)) {
            const float a = (float)frame * 0.013f;          /* (from a new side each time) */
            roll(rx + 46.0f * __builtin_cosf(a), ry + 46.0f * __builtin_sinf(a), rx, ry, 1600, 0);
            fprintf(stderr, "[sandbox] a ball at the referee (%.0f,%.0f), frame %u\n", rx, ry, (unsigned)frame);
        } else
            fprintf(stderr, "[sandbox] no referee on the pitch: SWOS_MODS_ENABLED=referee,...\n");
    }
    for (int32_t i = 0; i < s_nShots; i++)
        if (s_shots[i] == frame) {
            const char *dir = getenv("SWOS_SANDBOX_DIR");
            char path[600];
            snprintf(path, sizeof path, "%s%s%s_%04u.png", dir ? dir : "", dir ? "/" : "", s_scene->name, (unsigned)frame);
            Platform_CapturePresentTo(path);
        }
    if (frame >= s_end) {
        fprintf(stdout, "SANDBOX %s: done (%d pictures)\n", s_scene->name, (int)s_nShots);
        fflush(stdout);
        exit(0);
    }
}
#endif
