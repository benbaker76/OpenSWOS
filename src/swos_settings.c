/*
 * swos_settings.c — INI-backed persistent display + audio settings.
 *
 * Layout (SWOS.ini):
 *
 *   [video]
 *   renderer=accel        ; software | accel (the GPU presenter, else SDL's) | sdl
 *   vsync=false           ; true | false
 *   subpixel_scroll=true  ; true | false — smooth sub-pixel scrolling
 *   scaling=smooth        ; sharp | smooth — even pixels at a non-integer scale
 *   crt_mask=off          ; off | aperture | slot | scanlines
 *   crt_mask_strength=45  ; 0-100
 *   crt_vignette=0        ; 0-100
 *   crt_corners=0         ; 0-100
 *   fullscreen=off        ; off | desktop | exclusive
 *   scale=3               ; 1..4 (windowed only)
 *
 *   [audio]
 *   mode=mono             ; mono | stereo
 *
 *   [dos]                 ; PC-only extras (Amiga is the definitive version)
 *   directory=grafs_dos   ; folder (under bin/) to load DOS assets from
 *   graphics=false        ; true | false — render DOS graphics
 *   gameplay=false        ; true | false — DOS gameplay tweaks (reserved)
 *
 * Boolean values accept on/off, true/false, yes/no, 1/0 — case-insensitive.
 * Unknown keys / sections are silently ignored so the file format can grow
 * without breaking older binaries.
 *
 * The writer (Settings_Save) is NON-DESTRUCTIVE: it rewrites the file
 * line-by-line, changing only the values of known keys that actually changed
 * and appending keys the file is missing. Comments, blank lines, commented-out
 * keys (";resolution=...") and unknown keys are preserved verbatim and in place.
 */

#include "tweaks.h"   /* [tweaks] */
#include "swos_settings.h"
#include "project_identity.h"
#include "swos_io.h"   /* swos_save_commit — Switch save durability */
#include "ini.h"
#include "dos_mode.h"   /* GAMEPLAY_*: [gameplay] style */
#include "touch_controls.h" /* TOUCH_CONTROLS_*: [input] touch_controls */
#include "pixel_filter.h"   /* [video] pixel_filter (launcher options, agent B) */

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int eqi(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (tolower(ca) != tolower(cb)) return 0;
    }
    return *a == 0 && *b == 0;
}

static int parse_bool(const char *v, int *out)
{
    if (eqi(v, "on") || eqi(v, "true") || eqi(v, "yes") || eqi(v, "1")) {
        *out = 1; return 1;
    }
    if (eqi(v, "off") || eqi(v, "false") || eqi(v, "no") || eqi(v, "0")) {
        *out = 0; return 1;
    }
    return 0;
}

/* [chat] quick1 .. quick0: the keys 1..9, 0 (match_chat.h) */
static const char *const kQuickNames[10] = {
    "quick1", "quick2", "quick3", "quick4", "quick5", "quick6", "quick7", "quick8", "quick9", "quick0",
};

/* [input] call_bench_p1 / call_bench_p2 read: the old call_bench (one for both) only fills what
 * they do not say, wherever its line stands in the file (a save keeps a key it no longer writes). */
static int s_benchSeen[2];

/* ---- SWOS 2020's CONTROLS MENU, menu look and MULTIPLAYER SETTINGS (SWOS 2020 port, agent A) ----
 * Read before the sections below; 1 when it was one of these keys. */
static int handler_swos2020_controls(PlatformInitOptions *opts, const char *section,
                                     const char *name, const char *value)
{
    int b;
    if (eqi(section, "input")) {
        if (eqi(name, "pad1") || eqi(name, "pad2"))
            snprintf(opts->pad_pref[name[3] - '1'], sizeof opts->pad_pref[0], "%s", value);
        else if (eqi(name, "auto_detect_pads") && parse_bool(value, &b))
            opts->auto_detect_pads = b;
        else if (eqi(name, "pads_in_background") && parse_bool(value, &b))
            opts->pads_in_background = b;
        else if (eqi(name, "pad_config"))
            snprintf(opts->pad_config, sizeof opts->pad_config, "%s", value);
        else if (eqi(name, "shoulder_buttons"))
            opts->shoulder_buttons_off = !(eqi(value, "on") || eqi(value, "true") || eqi(value, "1"));
        else if (eqi(name, "call_bench")) {     /* (before each player had his own: both, unless */
            const int m = eqi(value, "taps") ? 1 : eqi(value, "button") ? 2 : 0;   /* theirs are there) */
            if (!s_benchSeen[0]) opts->call_bench = m;
            if (!s_benchSeen[1]) opts->call_bench_p2 = m;
        } else if (eqi(name, "call_bench_p1")) {
            opts->call_bench = eqi(value, "taps") ? 1 : eqi(value, "button") ? 2 : 0;
            s_benchSeen[0] = 1;
        } else if (eqi(name, "call_bench_p2")) {
            opts->call_bench_p2 = eqi(value, "taps") ? 1 : eqi(value, "button") ? 2 : 0;
            s_benchSeen[1] = 1;
        }
        else
            return 0;
        return 1;
    }
    if (eqi(section, "video") && eqi(name, "menu_cursor")) {
        opts->menu_cursor = eqi(value, "steady");
        return 1;
    }
    if (eqi(section, "chat")) {         /* (scale and auto_close: the [chat] branch below) */
        if (eqi(name, "controller_off") && parse_bool(value, &b))
            opts->chat_controller_off = b;
        else
            return 0;
        return 1;
    }
    if (eqi(section, "netplay") && eqi(name, "esc_presses")) {
        int n = atoi(value);
        if (n >= 1 && n <= 3) opts->esc_presses = n;
        return 1;
    }
    return 0;
}

/* ---- launcher options (agent A): the SWOS United Launcher's options (SWOS 2020's flags) ----
 * Read before the sections below; 1 when it was one of these keys. docs/SETTINGS.md. */
static int handler_launcher(PlatformInitOptions *opts, const char *section, const char *name,
                            const char *value)
{
    int b;
    if (eqi(section, "general")) {
        if (eqi(name, "skip_intro") && parse_bool(value, &b))
            opts->skip_intro = b;
        else if (eqi(name, "skip_image_reels") && parse_bool(value, &b))
            opts->skip_image_reels = b;
        else if (eqi(name, "no_load_pause") && parse_bool(value, &b))
            opts->no_load_pause = b;
        else
            return 0;
        return 1;
    }
    if (eqi(section, "video")) {
        if (eqi(name, "auto_centering") && parse_bool(value, &b))
            opts->auto_centering = b;
        else if (eqi(name, "show_fps") && parse_bool(value, &b))
            opts->show_fps = b;
        else
            return 0;
        return 1;
    }
    if (eqi(section, "input") && eqi(name, "mouse_cursor")) {
        opts->mouse_cursor = eqi(value, "workbench2") ? 1 : eqi(value, "workbench1") ? 2 : 0;
        return 1;
    }
    if (eqi(section, "gameplay") && eqi(name, "cpu_tactics")) {
        opts->cpu_tactics = eqi(value, "expert");
        return 1;
    }
    return 0;
}

static const char *small_num_str(int v)
{
    static const char *const k[] = { "0", "1", "2", "3", "4", "5", "6" };
    return v >= 0 && v <= 6 ? k[v] : "0";
}


/* ---- launcher options (agent B): DISPLAY OPTIONS ---- */
static int handler_launcher_b(PlatformInitOptions *opts, const char *section, const char *name, const char *value)
{
    int b;
    if (!eqi(section, "video"))
        return 0;
    if (eqi(name, "menu_opacity")) {
        int n = atoi(value);
        if (n >= 0 && n <= 100) opts->menu_opacity = n;
    } else if (eqi(name, "improved_pitch_palette") && parse_bool(value, &b)) {
        opts->improved_pitch_palette = b;
    } else if (eqi(name, "pixel_filter")) {
        const int f = PixelFilter_Parse(value);
        if (f >= 0) opts->pixel_filter = f;
    } else {
        return 0;
    }
    return 1;
}

static int handler(void *user, const char *section,
                   const char *name, const char *value)
{
    PlatformInitOptions *opts = (PlatformInitOptions *)user;

    if (handler_swos2020_controls(opts, section, name, value))
        return 1;
    if (handler_launcher(opts, section, name, value))     /* (launcher options, agent A) */
        return 1;
    if (handler_launcher_b(opts, section, name, value))
        return 1;

    if (eqi(section, "video")) {
        if (eqi(name, "renderer")) {
            if      (eqi(value, "software")) opts->renderer = PLATFORM_RENDERER_SOFTWARE;
            else if (eqi(value, "accel"))    opts->renderer = PLATFORM_RENDERER_ACCEL;
            else if (eqi(value, "gpu"))      opts->renderer = PLATFORM_RENDERER_ACCEL;
            else if (eqi(value, "sdl"))      opts->renderer = PLATFORM_RENDERER_SDL;
        } else if (eqi(name, "vsync")) {
            int b;
            if (parse_bool(value, &b)) opts->vsync = b;
        } else if (eqi(name, "subpixel_scroll")) {
            int b;
            if (parse_bool(value, &b)) opts->subpixel_scroll = b;
        } else if (eqi(name, "crt_mask")) {
            if      (eqi(value, "off"))       opts->crt_mask = 0;
            else if (eqi(value, "aperture"))  opts->crt_mask = 1;
            else if (eqi(value, "slot"))      opts->crt_mask = 2;
            else if (eqi(value, "scanlines")) opts->crt_mask = 3;
        } else if (eqi(name, "crt_mask_strength")) {
            int n = atoi(value); if (n >= 0 && n <= 100) opts->crt_mask_strength = n;
        } else if (eqi(name, "crt_vignette")) {
            int n = atoi(value); if (n >= 0 && n <= 100) opts->crt_vignette = n;
        } else if (eqi(name, "crt_corners")) {
            int n = atoi(value); if (n >= 0 && n <= 100) opts->crt_corners = n;
        } else if (eqi(name, "scaling")) {
            opts->pixel_perfect = eqi(value, "pixel_perfect");
            if      (eqi(value, "smooth")) opts->scaling_smooth = 1;
            else if (eqi(value, "sharp") || opts->pixel_perfect) opts->scaling_smooth = 0;
        } else if (eqi(name, "render_driver")) {
            snprintf(opts->render_driver, sizeof opts->render_driver, "%s", value);
        } else if (eqi(name, "fullscreen")) {
            if      (eqi(value, "off"))       opts->fullscreen = PLATFORM_FULLSCREEN_NONE;
            else if (eqi(value, "desktop"))   opts->fullscreen = PLATFORM_FULLSCREEN_DESKTOP;
            else if (eqi(value, "exclusive")) opts->fullscreen = PLATFORM_FULLSCREEN_EXCLUSIVE;
        } else if (eqi(name, "scale")) {
            int n = atoi(value);
            if (n >= 1 && n <= 4) opts->win_scale = n;
        } else if (eqi(name, "widescreen")) {
            int b;
            if (eqi(value, "stretch"))       opts->widescreen = 2;
            else if (parse_bool(value, &b))  opts->widescreen = b;
        } else if (eqi(name, "resolution")) {
            /* "WxH" (e.g. 2560x1080) drives the render aspect, for testing other
             * resolutions without changing the desktop. "auto"/"desktop"/blank
             * (or unparseable) → 0,0 = use the actual desktop resolution. */
            int w = 0, h = 0;
            if (value && sscanf(value, "%d%*[xX]%d", &w, &h) == 2 && w > 0 && h > 0) {
                opts->res_w = w; opts->res_h = h;
            } else {
                opts->res_w = 0; opts->res_h = 0;
            }
        } else if (eqi(name, "screen")) {
            /* Which monitor to open on (0 = primary). Out-of-range is clamped to
             * a valid display at init, so a stale index just falls back to 0. */
            int n = atoi(value);
            if (n >= 0) opts->screen = n;
        }
    } else if (eqi(section, "audio")) {
        if (eqi(name, "mode")) {
            if      (eqi(value, "mono"))   opts->audio_mono = 1;
            else if (eqi(value, "stereo")) opts->audio_mono = 0;
        }
        else if (eqi(name, "style")) {
            if      (eqi(value, "amiga")) opts->sound_style = 0;
            else if (eqi(value, "pc") || eqi(value, "dos")) opts->sound_style = 1;
        }
        else if (eqi(name, "music_volume") || eqi(name, "chants_volume") || eqi(name, "commentary_volume") ||
                 eqi(name, "effects_volume")) {
            int v = atoi(value);
            v = v < 0 ? 0 : v > 100 ? 100 : v;
            if (eqi(name, "music_volume")) opts->vol_music = v;
            else if (eqi(name, "chants_volume")) opts->vol_chants = v;
            else if (eqi(name, "commentary_volume")) opts->vol_commentary = v;
            else opts->vol_effects = v;
        }
        else if (eqi(name, "commentary_dir"))
            snprintf(opts->commentary_dir, sizeof opts->commentary_dir, "%s", value);
        else if (eqi(name, "menu_music")) {
            if      (eqi(value, "midi")) opts->menu_recording = 0;
            else if (eqi(value, "mp3"))  opts->menu_recording = 1;
        }
        else if (eqi(name, "title_music")) {
            if      (eqi(value, "midi")) opts->title_midi = 1;
            else if (eqi(value, "mp3"))  opts->title_midi = 0;
        }
        else if (eqi(name, "music")) {
            if      (eqi(value, "amiga")) opts->music_style = 0;
            else if (eqi(value, "pc") || eqi(value, "dos")) opts->music_style = 1;
        }
        else if (eqi(name, "commentary")) {
            int b;
            if (eqi(value, "auto")) opts->commentary = 2;
            else if (parse_bool(value, &b)) opts->commentary = b;
        }
    } else if (eqi(section, "gameplay")) {
        int b;
        if (eqi(name, "fire_hold_lockout") && parse_bool(value, &b))
            opts->fire_hold_lockout = b;
        /* ([gameplay] contest_own_ratings: [tweaks] since 2026-11-10 -- an old SWOS.ini's
         * "false", written by every earlier build whatever the player chose, is not read) */
        else if (eqi(name, "style")) {
            if      (eqi(value, "amiga")) opts->dos_gameplay = GAMEPLAY_AMIGA;
            else if (eqi(value, "dos"))   opts->dos_gameplay = GAMEPLAY_DOS;
            else if (eqi(value, "xbox"))  opts->dos_gameplay = GAMEPLAY_XBOX;
            else if (eqi(value, "amiga60")) opts->dos_gameplay = GAMEPLAY_AMIGA60;
            else if (eqi(value, "moon"))  opts->dos_gameplay = GAMEPLAY_MOON;
        }
        /* `view` is gone (2026-09-29): the view is part of the style, one setting.
         * An old line is ignored rather than honoured -- a view that differs from the
         * style was a hybrid matching neither original, and online it was a second
         * rule two players had to agree on. --view on the command line still pins it,
         * for replaying a recording made that way (docs/PLAYBACK.md). */
    } else if (eqi(section, "input")) {
        if (eqi(name, "stick_deadzone")) {
            int n = atoi(value);
            if (n >= 5 && n <= 90) opts->stick_deadzone = n;
        } else if (eqi(name, "latch_presses")) {
            int b;
            if (parse_bool(value, &b)) opts->latch_presses = b;
        } else if (eqi(name, "p2_keyboard")) {
            int b;
            if (parse_bool(value, &b)) opts->p2_keyboard = b;
        } else if (eqi(name, "touch_controls")) {
            if      (eqi(value, "auto"))   opts->touch_controls = TOUCH_CONTROLS_AUTO;
            else if (eqi(value, "always")) opts->touch_controls = TOUCH_CONTROLS_ALWAYS;
            else if (eqi(value, "never"))  opts->touch_controls = TOUCH_CONTROLS_NEVER;
        } else {
            static const char *const keys[5] = { "key_up", "key_down", "key_left", "key_right", "key_fire" };
            int i;
            static const char *const p2keys[5] = { "p2_key_up", "p2_key_down", "p2_key_left", "p2_key_right",
                                                   "p2_key_fire" };
            for (i = 0; i < 5; i++) {
                if (eqi(name, keys[i]))
                    snprintf(opts->key_bind[i], sizeof opts->key_bind[i], "%s", value);
                if (eqi(name, p2keys[i]))
                    snprintf(opts->p2_key_bind[i], sizeof opts->p2_key_bind[i], "%s", value);
            }
        }
    } else if (eqi(section, "replays")) {
        int b;
        if (eqi(name, "auto_save") && parse_bool(value, &b))
            opts->replay_auto_save = b;
        else if (eqi(name, "frame_overlay") && parse_bool(value, &b))
            opts->replay_frame_overlay = b;
        else if (eqi(name, "speed"))
            opts->replay_half_speed = eqi(value, "half");
    } else if (eqi(section, "netplay")) {
        if (eqi(name, "matchmaker"))
            snprintf(opts->matchmaker, sizeof opts->matchmaker, "%s", value);
        else if (eqi(name, "name"))
            snprintf(opts->netplay_name, sizeof opts->netplay_name, "%s", value);
        else if (eqi(name, "remember_login")) {
            int b;
            if (parse_bool(value, &b))
                opts->netplay_remember = b;
        } else if (eqi(name, "record"))
            snprintf(opts->record, sizeof opts->record, "%s", value);
        else if (eqi(name, "live_cast")) {
            int b;
            if (parse_bool(value, &b))
                opts->live_cast = b;
        }
        else if (eqi(name, "reports")) {
            int b;
            if (parse_bool(value, &b))
                opts->reports = b;
        } else if (eqi(name, "prediction")) {
            int b;
            if (parse_bool(value, &b))
                opts->prediction = b;
        }
    } else if (eqi(section, "chat")) {
        for (int qi = 0; qi < 10; qi++)
            if (eqi(name, kQuickNames[qi]))
                snprintf(opts->chat_quick[qi], sizeof opts->chat_quick[qi], "%s", value);
        /* the chat's window (SWOS 2020 port, agent C) */
        if (eqi(name, "scale")) {
            int v = atoi(value);
            if (v >= 0 && v <= 8) opts->chat_scale = v;
        } else if (eqi(name, "auto_close")) {
            int v = atoi(value);
            if (v >= 0 && v <= 5) opts->chat_auto_close = v;
        }
    } else if (eqi(section, "graphics")) {
        int b;
        if (eqi(name, "style")) {
            /* amiga | dos | 2020 -- one key for the art pipeline, because that is
             * what the engine has: DOS graphics plus a directory. "2020" is SWOS
             * 2020's art, which is why a path in the file was always a smell. */
            if (eqi(value, "amiga")) opts->dos_graphics = 0;
            else if (eqi(value, "dos")) {
                opts->dos_graphics = 1;
                snprintf(opts->dos_dir, sizeof opts->dos_dir, "grafs_dos");
            } else if (eqi(value, "2020")) {
                opts->dos_graphics = 1;
                snprintf(opts->dos_dir, sizeof opts->dos_dir, "grafs_2020");
            }
        }
        else if (eqi(name, "sprites")) {
            if      (eqi(value, "amiga"))  opts->jag_graphics = 0;
            else if (eqi(value, "jaguar")) opts->jag_graphics = 1;
            /* "auto" keeps the built-in default, which is the Amiga's on every
             * build (the web one included, since 2026-10-01). */
        }
        else if (eqi(name, "outfit_shading") && parse_bool(value, &b)) opts->outfit_shading = b;
        else if (eqi(name, "shadow_shading") && parse_bool(value, &b)) opts->shadow_shading = b;
        else if (eqi(name, "hair_shading") && parse_bool(value, &b)) opts->hair_shading = b;
        else if (eqi(name, "shade_step")) {
            int v = atoi(value);
            if (v >= 1 && v <= 5) opts->shade_step = v;
        }
        else if (eqi(name, "clash_kits") && parse_bool(value, &b))   /* (SWOS 2020 port, agent D) */
            opts->clash_kits = b;
        else if (eqi(name, "kit_colours")) {                           /* (kit_variants.h) */
            if      (eqi(value, "extended")) opts->kit_colours = 1;
            else if (eqi(value, "original")) opts->kit_colours = 0;
        }
        else if (eqi(name, "kit_art")) {
            if      (eqi(value, "amiga"))  opts->kit_art = 0;
            else if (eqi(value, "jaguar")) opts->kit_art = 1;
        }
    } else if (eqi(section, "arcade")) {
        int b;
        if (eqi(name, "enabled") && parse_bool(value, &b)) opts->arcade = b;
        else if (eqi(name, "mode") && value && value[0])   /* (a mode of the arcade mod's: the cabinet checks it) */
            snprintf(opts->arcade_mode, sizeof opts->arcade_mode, "%s", value);
        else if (eqi(name, "game_seconds")) {
            int v = atoi(value); if (v >= 10 && v <= 600) opts->arcade_game_seconds = v;
        }
        else if (eqi(name, "golden_goal") && parse_bool(value, &b)) opts->arcade_golden_goal = b;
        else if (eqi(name, "penalties_on_draw") && parse_bool(value, &b)) opts->arcade_penalties = b;
        else if (eqi(name, "goal_replay") && parse_bool(value, &b)) opts->arcade_goal_replay = b;
        else if (eqi(name, "attract_audio") && value && value[0]) {
            if (eqi(value, "music+sfx") || eqi(value, "both")) opts->arcade_attract_audio = 2;
            else if (eqi(value, "sfx")) opts->arcade_attract_audio = 1;
            else if (eqi(value, "music")) opts->arcade_attract_audio = 0;
        }
        else if (eqi(name, "gameplay") && value && value[0]) {
            if (eqi(value, "dos")) opts->arcade_gameplay = 1;
            else if (eqi(value, "amiga")) opts->arcade_gameplay = 0;
        }
        else if (eqi(name, "key_p1_credit") && value && value[0])
            snprintf(opts->arcade_key_p1_credit, sizeof opts->arcade_key_p1_credit, "%s", value);
        else if (eqi(name, "key_p1_start") && value && value[0])
            snprintf(opts->arcade_key_p1_start, sizeof opts->arcade_key_p1_start, "%s", value);
        else if (eqi(name, "key_p2_credit") && value && value[0])
            snprintf(opts->arcade_key_p2_credit, sizeof opts->arcade_key_p2_credit, "%s", value);
        else if (eqi(name, "key_p2_start") && value && value[0])
            snprintf(opts->arcade_key_p2_start, sizeof opts->arcade_key_p2_start, "%s", value);
        else if (eqi(name, "key_service") && value && value[0])
            snprintf(opts->arcade_key_service, sizeof opts->arcade_key_service, "%s", value);
    } else if (eqi(section, "career")) {
        int b;
        if (eqi(name, "exact_continuation") && parse_bool(value, &b))
            opts->career_exact_continuation = b;
    } else if (eqi(section, "testing")) {
        int b;
        if (eqi(name, "no_injuries_cards") && parse_bool(value, &b))
            opts->no_injuries_cards = b;
    } else if (eqi(section, "options")) {
        static const char *const kLength[] = { "3", "5", "7", "10" };
        static const char *const kPitch[]  = { "seasonal", "random", "frozen", "muddy", "wet",
                                               "soft", "normal", "dry", "hard" };
        int b, i;
        if (eqi(name, "game_length")) {
            for (i = 0; i < 4; i++)
                if (value && eqi(value, kLength[i])) opts->opt_game_length = i;
        } else if (eqi(name, "pitch_type")) {
            for (i = 0; i < 9; i++)
                if (value && eqi(value, kPitch[i])) opts->opt_pitch_type = i - 2;
        } else if (eqi(name, "auto_replays") && parse_bool(value, &b))
            opts->opt_auto_replays = b;
        else if (eqi(name, "all_teams_equal") && parse_bool(value, &b))
            opts->opt_all_teams_equal = b;
        else if (eqi(name, "auto_save_highlights") && parse_bool(value, &b))
            opts->opt_auto_save_highlights = b;
        else if (eqi(name, "menu_music") && parse_bool(value, &b))
            opts->opt_menu_music = b;
    } else if (eqi(section, "general")) {
        if (eqi(name, "language") && value && value[0])
            snprintf(opts->language, sizeof opts->language, "%s", value);
        else if (eqi(name, "currency") && value && value[0])
            snprintf(opts->currency, sizeof opts->currency, "%s", value);
        else if (eqi(name, "assets_reminder_off"))
            snprintf(opts->assets_reminder_off, sizeof opts->assets_reminder_off, "%s", value ? value : "");
        else if (eqi(name, "world") && value && value[0])
            snprintf(opts->world, sizeof opts->world, "%s", value);
        else if (eqi(name, "original_main_menu"))
            opts->original_main_menu = value && (eqi(value, "true") || eqi(value, "on") || eqi(value, "1"));
        else if (eqi(name, "file_sort") && value && (eqi(value, "name") || eqi(value, "date")))
            snprintf(opts->file_sort, sizeof opts->file_sort, "%s", value);
        else if (eqi(name, "quick_access")) {
            int on;
            if (parse_bool(value, &on))
                opts->quick_access = on;
        }
    } else if (eqi(section, "mods")) {
        if (eqi(name, "enabled"))
            snprintf(opts->mods, sizeof opts->mods, "%s", value ? value : "");
        else if (eqi(name, "disabled"))
            snprintf(opts->mods_disabled, sizeof opts->mods_disabled, "%s", value ? value : "");
    }
#if SWOS_TWEAKS_ANY   /* (Tweaks_Bit names only the tweaks this build has) */
    else if (eqi(section, "tweaks")) {
        const uint32_t bit = Tweaks_Bit(name);
        int b;
        if (bit && parse_bool(value, &b))
            opts->tweaks = b ? (opts->tweaks | bit) : (opts->tweaks & ~bit);
    }
#endif
    /* Return nonzero on success, even for ignored keys — we don't want
     * inih to flag unknown sections as parse errors. */
    return 1;
}

/* What SWOS.ini said when the game read it (Settings_Load): Settings_Save writes only what the
 * player changed since -- every other setting is left as the file has it NOW, so OpenSWOS Setup's
 * changes (a mod it turned on, a world it installed) and a hand edit made while the game runs are
 * not put back by the game's next save. (2026-11-08: the Retro TV mod's [mods] line, put back by
 * leaving OPTIONS -- the game wrote the list it had started with.) */
static PlatformInitOptions s_baseline;
static int                 s_haveBaseline;
static char                s_baselinePath[1024];   /* (it is that file's: a save to another writes all) */
/* What the file holds after this game's last save, key by key (SETTINGS_MAX entries in
 * settings_build's order): the baseline from then on. Compared with the values at the start
 * instead, a setting changed and changed back (AUTO -> 32:9 -> AUTO, AMIGA -> .. MOON -> AMIGA)
 * counted as untouched and the file kept the last value saved in between (2026-11-25). */
#define SETTINGS_VALUE_MAX MODS_LIST_MAX   /* (a value as long as [mods] enabled may be) */
static char                s_savedVal[192][SETTINGS_VALUE_MAX];   /* (SETTINGS_MAX, below) */
static int                 s_haveSaved;

void Settings_Load(PlatformInitOptions *opts, const char *path)
{
    if (!opts || !path) return;
    /* ini_parse returns 0 on success, line# on parse error, -1 if the
     * file can't be opened. Missing file is fine — we'll create it on
     * Settings_Save. Parse errors don't abort load; the keys before
     * the bad line still apply. */
    int rc = ini_parse(path, handler, opts);
    if (rc > 0) {
        fprintf(stderr, "[settings] %s: parse error at line %d (continuing)\n",
                path, rc);
    }
    s_baseline = *opts;
    s_haveBaseline = 1;
    s_haveSaved = 0;
    snprintf(s_baselinePath, sizeof s_baselinePath, "%s", path);
}

static const char *renderer_str(PlatformRendererMode m)
{
    return m == PLATFORM_RENDERER_SOFTWARE ? "software" : m == PLATFORM_RENDERER_SDL ? "sdl" : "accel";
}

static const char *fullscreen_str(PlatformFullscreenMode m)
{
    switch (m) {
    case PLATFORM_FULLSCREEN_DESKTOP:   return "desktop";
    case PLATFORM_FULLSCREEN_EXCLUSIVE: return "exclusive";
    case PLATFORM_FULLSCREEN_NONE:
    default:                            return "off";
    }
}

/* ===========================================================================
 * Non-destructive writer
 *
 * settings_build() is the single source of truth for the file: section, key,
 * comment and the current value (from `opts`). Settings_Save() uses it both to
 * create a fresh file and to update an existing one in place.
 * ========================================================================= */

typedef struct { const char *section, *key, *comment, *value; } IniEntry;

static const char *crt_mask_str(int m)
{
    switch (m) {
    case 1:  return "aperture";
    case 2:  return "slot";
    case 3:  return "scanlines";
    default: return "off";
    }
}

/* settings_build() fills a stack array of this size. 50 entries as of [audio] music;
 * at 49 the four [audio] keys of the PC sounds wrote one entry past the array, and the
 * next setting saved -- OPTIONS -> GAMEPLAY first of all -- crashed the macOS build,
 * which checks its stack, and corrupted it quietly everywhere else (2026-10-05). Every
 * append is bounded now (SETTING), and a full table says so. */
#define SETTINGS_MAX 192
_Static_assert(sizeof s_savedVal / sizeof s_savedVal[0] == SETTINGS_MAX, "s_savedVal holds every key");
#define SETTING(n)  if ((n) < SETTINGS_MAX) items[(n)++]

/* Inline comment appended to a section-header line in a freshly-created file. */
static const char *section_intro(const char *sec)
{
    if (eqi(sec, "gameplay")) return "         ; deliberate departures from the original Amiga game";
    if (eqi(sec, "dos"))    return "              ; PC-only extras (Amiga is the definitive version)";
    if (eqi(sec, "arcade")) return "           ; coin-op mode (PC-only). See docs/ARCADE.md";
    return "";
}

/* Fill `items` with the canonical list and return the count. `vbuf` provides
 * scratch storage for the three non-constant values (resolution, scale,
 * game_seconds) and must outlive any use of `items`. */
/* live: the window's scale and fullscreen as they are now (what a save writes); 0: opts' own (the
 * file's, for Settings_Save's baseline). */
static int settings_build(const PlatformInitOptions *opts, IniEntry *items, char vbuf[10][24], int live)
{
    int scale_now = live ? Platform_GetWindowScale() : opts->win_scale;
    PlatformFullscreenMode fs_now = live ? Platform_GetFullscreenMode() : opts->fullscreen;
    if (scale_now < 1 || scale_now > 4) scale_now = opts->win_scale;

    if (opts->res_w > 0 && opts->res_h > 0)
        snprintf(vbuf[0], 24, "%dx%d", opts->res_w, opts->res_h);
    else
        snprintf(vbuf[0], 24, "auto");
    snprintf(vbuf[1], 24, "%d", scale_now);
    snprintf(vbuf[2], 24, "%d", opts->arcade_game_seconds > 0 ? opts->arcade_game_seconds : 45);
    snprintf(vbuf[3], 24, "%d", opts->screen > 0 ? opts->screen : 0);
    snprintf(vbuf[4], 24, "%d", opts->crt_mask_strength);
    snprintf(vbuf[5], 24, "%d", opts->crt_vignette);
    snprintf(vbuf[6], 24, "%d", opts->crt_corners);

    /* Keep every comment below INI_MAX_LINE (200, include/ini.h): the writer
     * happily emits a longer line and the READER then reports "parse error at
     * line N" on our own generated file. Cost me one round-trip to notice. */
    int n = 0;
    SETTING(n) = (IniEntry){ "video",  "renderer",   "; renderer: accel (the GPU presenter, else SDL's) | sdl (SDL's renderer) | software", renderer_str(opts->renderer) };
    SETTING(n) = (IniEntry){ "video",  "vsync",      "; vsync: true | false  (accel renderer only)", opts->vsync ? "true" : "false" };
    SETTING(n) = (IniEntry){ "video",  "subpixel_scroll", "; subpixel_scroll: true | false. Smooths scrolling by shifting the frame by the camera's sub-pixel remainder. Never blurs. Off = compare", opts->subpixel_scroll ? "true" : "false" };
    SETTING(n) = (IniEntry){ "video",  "scaling",    "; scaling: sharp | smooth | pixel_perfect. A fullscreen scale is rarely a whole number (1080/272 = 3.97), so a plain nearest copy makes some pixels bigger than others. smooth evens them. pixel_perfect: whole multiples only, all pixels alike; a screen it does not fill leaves a border (1080p and 2160p it fills)", opts->scaling_smooth ? "smooth" : opts->pixel_perfect ? "pixel_perfect" : "sharp" };
    SETTING(n) = (IniEntry){ "video",  "crt_mask",   "; crt_mask: off | aperture | slot | scanlines. Synthetic CRT shadow-mask drawn over the finished frame. Costs one full-screen draw however many effects are on", crt_mask_str(opts->crt_mask) };
    SETTING(n) = (IniEntry){ "video",  "crt_mask_strength", "; crt_mask_strength: 0-100. How dark the grille's off-phase gets. 0 = invisible, 100 = black between phosphors", vbuf[4] };
    SETTING(n) = (IniEntry){ "video",  "crt_vignette", "; crt_vignette: 0-100. Darkens towards the corners like a tube's edges. 0 = off", vbuf[5] };
    SETTING(n) = (IniEntry){ "video",  "crt_corners", "; crt_corners: 0-100. Rounded-glass corner size. 0 = square screen", vbuf[6] };
    SETTING(n) = (IniEntry){ "video",  "render_driver", "; render_driver: auto | opengl | direct3d11 | direct3d | software-backend. auto = SDL default (D3D11 on Windows). Use opengl if replays/attract run in slow motion on Windows", opts->render_driver[0] ? opts->render_driver : "auto" };
    SETTING(n) = (IniEntry){ "video",  "fullscreen", "; fullscreen: off | desktop | exclusive", fullscreen_str(fs_now) };
    SETTING(n) = (IniEntry){ "video",  "scale",      "; scale: window scale 1-4 (windowed only)", vbuf[1] };
    SETTING(n) = (IniEntry){ "video",  "widescreen",
        "; widescreen: true | false | stretch. true fills the display's shape, showing\n"
        "; more of the pitch at the sides; false draws the view's own width -- 336 the\n"
        "; Amiga way, 320 the DOS way -- with bars; stretch draws that same picture\n"
        "; pulled out to fill the display. It does NOT change the game either way: the\n"
        "; simulation sees a fixed view, so the extra columns are margin it cannot use.\n",
        opts->widescreen == 2 ? "stretch" : opts->widescreen ? "true" : "false" };

    SETTING(n) = (IniEntry){ "video",  "resolution", "; resolution: WxH (e.g. 2560x1080) drives the render ASPECT, or 'auto' for the desktop.\n; It is not the render SIZE: the picture is always 272 lines tall and 336..672 wide,\n; so a wider shape shows more pitch and a small one (320x200) just clamps to 336x272", vbuf[0] };
    SETTING(n) = (IniEntry){ "video",  "screen",     "; screen: monitor index to open on, 0 = primary. Auto-clamped if out of range; window size auto-fits that screen", vbuf[3] };
    SETTING(n) = (IniEntry){ "video",  "menu_cursor", "; menu_cursor: flashing | steady. The menus' cursor frame (SWOS 2020's flashing menu cursor)",
        opts->menu_cursor ? "steady" : "flashing" };   /* (SWOS 2020 port, agent A) */
    SETTING(n) = (IniEntry){ "audio",  "mode",       "; mode: mono | stereo", opts->audio_mono ? "mono" : "stereo" };
    SETTING(n) = (IniEntry){ "audio",  "style",
        "; style: amiga | pc. A match's sounds: the Amiga's, or the PC game's sampled\n"
        "; effects, crowd and chants (sound_dos/). The menus' music is the Amiga's either\n"
        "; way. It changes nothing in a match: online, each player hears their own.\n",
        opts->sound_style ? "pc" : "amiga" };
    SETTING(n) = (IniEntry){ "audio",  "music",
        "; music: amiga | pc. The music: the Amiga's, or the PC game's -- the CD\n"
        "; release's title song in the intro, and menu.xmi on an emulated AdLib card with\n"
        "; the game's own instruments in the menus.\n",
        opts->music_style ? "pc" : "amiga" };
    SETTING(n) = (IniEntry){ "audio",  "commentary_dir",
        "; commentary_dir: a folder of your own commentary, one sub-folder per category\n"
        "; (goal, own_goal, corner, ... -- docs/DOS_SOUND.md), .wav, .mp3 or .raw files of\n"
        "; any length. Empty: sound_dos/commentary. A category without files keeps the PC\n"
        "; game's lines.\n",
        opts->commentary_dir };
    SETTING(n) = (IniEntry){ "audio",  "menu_music",
        "; menu_music: midi | mp3. With music = pc, the menus' music is the game's\n"
        "; menu.xmi played live on the emulated card (midi), or a recording of it,\n"
        "; sound_dos/menu.mp3 (mp3).\n",
        opts->menu_recording ? "mp3" : "midi" };
    SETTING(n) = (IniEntry){ "audio",  "title_music",
        "; title_music: mp3 | midi. With music = pc, the intro plays the CD's title song,\n"
        "; sound_dos/title.mp3 (mp3), or sound_dos/title.xmi live on the emulated card\n"
        "; (midi: SWOS 2020's floppy title song, which a mod brings). Without its file, the\n"
        "; Amiga's.\n",
        opts->title_midi ? "midi" : "mp3" };
    SETTING(n) = (IniEntry){ "audio",  "commentary",
        "; commentary: auto | true | false. The PC game's commentary. auto (the\n"
        "; default): with style = pc only. true: always, over the Amiga's sounds too.\n",
        opts->commentary == 2 ? "auto" : opts->commentary ? "true" : "false" };
    snprintf(vbuf[7], 24, "%d", opts->stick_deadzone);
    SETTING(n) = (IniEntry){ "input", "stick_deadzone",
        "; stick_deadzone: 5-90. How far an analog stick must be pushed, in percent of\n"
        "; its travel, before it counts as a direction. Raise it if the stick drifts or\n"
        "; feels twitchy; lower it for a lighter touch. Past it, the stick gives whichever\n"
        "; of the eight directions it points nearest to. The D-pad is not affected.",
        vbuf[7] };
    SETTING(n) = (IniEntry){ "input", "latch_presses",
        "; latch_presses: true | false. The match reads the fire button once a frame.\n"
        "; true (the default): a press that was down and up again between two reads\n"
        "; still counts as pressed for one frame, so a very short tap is never lost.\n"
        "; false: only what is held at the moment of the read counts, as before.",
        opts->latch_presses ? "true" : "false" };
    SETTING(n) = (IniEntry){ "input", "touch_controls",
        "; touch_controls: auto | always | never -- a phone's on-screen stick and buttons.\n"
        "; auto (the default): hidden while a game controller is played, back on a touch;\n"
        "; always: always on screen; never: never (a handheld with controls of its own).\n"
        "; OPTIONS -> CONTROLS sets it. The desktops have none.",
        opts->touch_controls == TOUCH_CONTROLS_NEVER ? "never"
        : opts->touch_controls == TOUCH_CONTROLS_ALWAYS ? "always" : "auto" };
    SETTING(n) = (IniEntry){ "input", "key_up",
        "; key_up, key_down, key_left, key_right, key_fire: your own keys, BESIDE the\n"
        "; built-in ones (the cursor keys; either CTRL or ENTER to fire), which keep\n"
        "; working. A key's name as SDL writes it: W, A, S, D, Space, Left Shift,\n"
        "; Right Ctrl, Keypad 8 ... Empty: none. A key named here is a control and\n"
        "; nothing else: it no longer does what it did in the game (W called the bench,\n"
        "; S the statistics), except in a text field. Use these rather than an external\n"
        "; key remapper, which feeds the game key presses of its own timing.",
        opts->key_bind[0] };
    SETTING(n) = (IniEntry){ "input", "key_down",  NULL, opts->key_bind[1] };
    SETTING(n) = (IniEntry){ "input", "key_left",  NULL, opts->key_bind[2] };
    SETTING(n) = (IniEntry){ "input", "key_right", NULL, opts->key_bind[3] };
    SETTING(n) = (IniEntry){ "input", "key_fire",  NULL, opts->key_bind[4] };
    /* SWOS 2020's CONTROLS MENU and CONTROLLER SETUP (SWOS 2020 port, agent A; src/input_sdl.c) */
    SETTING(n) = (IniEntry){ "input", "pad1",
        "; pad1, pad2: whose controller is whose (OPTIONS -> SETTINGS -> CONTROLS). auto: the\n"
        "; pads as they come, the first player 1's; keyboard (pad1): no pad, the keyboard alone;\n"
        "; none (pad2): player 2 has no control; or a pad by its GUID (#2 for the second alike).",
        opts->pad_pref[0][0] ? opts->pad_pref[0] : "auto" };
    SETTING(n) = (IniEntry){ "input", "pad2", NULL, opts->pad_pref[1][0] ? opts->pad_pref[1] : "auto" };
    SETTING(n) = (IniEntry){ "input", "auto_detect_pads",
        "; auto_detect_pads: true | false. A pad plugged in later goes to a free auto player;\n"
        "; false: it waits until SELECT JOYPAD gives it to one.",
        opts->auto_detect_pads ? "true" : "false" };
    SETTING(n) = (IniEntry){ "input", "pads_in_background",
        "; pads_in_background: true | false. The pads play on while another window has the keyboard.",
        opts->pads_in_background ? "true" : "false" };
    SETTING(n) = (IniEntry){ "input", "pad_config",
        "; pad_config: CONTROLLER SETUP's, per pad GUID: guid:fire:bench:x+:x-:y+:y- separated by ;\n"
        "; (a button number, -1 the default; a stick cut-off in percent, 0 = stick_deadzone).",
        opts->pad_config };
    SETTING(n) = (IniEntry){ "input", "shoulder_buttons",
        "; shoulder_buttons: off | on. Off (DISABLE SHOULDER BUTTONS): the shoulder buttons and\n"
        "; stick clicks cannot be a pad's FIRE or BENCH.",
        opts->shoulder_buttons_off ? "off" : "on" };
    SETTING(n) = (IniEntry){ "input", "call_bench_p1",
        "; call_bench_p1, call_bench_p2: both | taps | button. How each player calls his bench, in\n"
        "; every match he plays, offline and online, Amiga or PC style: the second fire button or\n"
        "; three taps (both, the PC's way), the taps alone (the Amiga's), or the button alone.",
        opts->call_bench == 1 ? "taps" : opts->call_bench == 2 ? "button" : "both" };
    SETTING(n) = (IniEntry){ "input", "call_bench_p2", NULL,
        opts->call_bench_p2 == 1 ? "taps" : opts->call_bench_p2 == 2 ? "button" : "both" };
    SETTING(n) = (IniEntry){ "input", "p2_keyboard",
        "; p2_keyboard: true | false. P1 AND P2 ON KEYBOARD (OPTIONS -> CONTROLS): player 2\n"
        "; plays on this keyboard too, with p2_key_up, p2_key_down, p2_key_left, p2_key_right,\n"
        "; p2_key_fire (empty: W, S, A, D and Left Shift). Player 1 keeps all his keys. Many\n"
        "; keyboards cannot read many keys held at once: if a key of one player does not\n"
        "; answer while both press a lot, choose player 2's keys far from player 1's.\n"
        "; Offline only: online each game plays its own player 1. Default false.",
        opts->p2_keyboard ? "true" : "false" };
    SETTING(n) = (IniEntry){ "input", "p2_key_up",    NULL, opts->p2_key_bind[0] };
    SETTING(n) = (IniEntry){ "input", "p2_key_down",  NULL, opts->p2_key_bind[1] };
    SETTING(n) = (IniEntry){ "input", "p2_key_left",  NULL, opts->p2_key_bind[2] };
    SETTING(n) = (IniEntry){ "input", "p2_key_right", NULL, opts->p2_key_bind[3] };
    SETTING(n) = (IniEntry){ "input", "p2_key_fire",  NULL, opts->p2_key_bind[4] };
    SETTING(n) = (IniEntry){ "gameplay", "fire_hold_lockout",
        "; fire_hold_lockout: true | false — true restores a BUG IN THE ORIGINAL\n"
        "; AMIGA GAME: an OPPONENT's tackle wipes your held fire button's shot charge,\n"
        "; and it cannot restart while the button is down, so holding fire through a\n"
        "; challenge never shoots until you let go and press again. Default false\n"
        "; (fixed). Your OWN tackle still spends the press either way — that half is\n"
        "; deliberate in the original. See team_control.c.",
        opts->fire_hold_lockout ? "true" : "false" };


    SETTING(n) = (IniEntry){ "gameplay", "style",
        "; style: amiga | dos | xbox | amiga60 | moon. The Amiga release is the definitive one and what\n"
        "; this port is reverse engineered from; dos is the PC release's 70 FPS physics,\n"
        "; timers and formations, and its 320x200 view -- the view is part of how it\n"
        "; plays (what is on screen decides which players the game picks), so the\n"
        "; style sets both; xbox is SWOS 2020's XBOX style: 60 FPS, the Amiga's ball\n"
        "; physics and view, the DOS goalkeepers; amiga60 is SWOS 2020's AMIGA (60FPS): the\n"
        "; Amiga's game at 60 FPS; moon is its MOON SOCCER: the Amiga's, with a moon's\n"
        "; gravity. Online, the game plays the HOST's style.\n",
        opts->dos_gameplay == GAMEPLAY_DOS ? "dos" : opts->dos_gameplay == GAMEPLAY_XBOX ? "xbox"
        : opts->dos_gameplay == GAMEPLAY_AMIGA60 ? "amiga60" : opts->dos_gameplay == GAMEPLAY_MOON ? "moon"
        : "amiga" };
    SETTING(n) = (IniEntry){ "replays", "auto_save",
        "; auto_save: true | false — every match is recorded to LATEST.SRP in the save\n"
        "; folder and can be watched from HIGHLIGHTS -> MATCH REPLAYS. true also keeps a dated\n"
        "; copy of each (replays/<year-month>/), so a match is not overwritten by the next one.",
        opts->replay_auto_save ? "true" : "false" };
    {
        static char vols[4][8];
        snprintf(vols[0], sizeof vols[0], "%d", opts->vol_music);
        snprintf(vols[1], sizeof vols[1], "%d", opts->vol_chants);
        snprintf(vols[2], sizeof vols[2], "%d", opts->vol_commentary);
        snprintf(vols[3], sizeof vols[3], "%d", opts->vol_effects);
        SETTING(n) = (IniEntry){ "audio", "music_volume",
            "; music_volume, chants_volume, commentary_volume, effects_volume: 0..100 (SWOS 2020's\n"
            "; AUDIO OPTIONS) -- the menus' music, the crowd (its noise, cheers and chants), the\n"
            "; commentary, the ball and the whistle. In a match Shift+1 / Shift+2\n"
            "; turn the crowd down / up, Shift+3 / 4 the commentary, Shift+5 / 6 the effects.", vols[0] };
        SETTING(n) = (IniEntry){ "audio", "chants_volume", NULL, vols[1] };
        SETTING(n) = (IniEntry){ "audio", "commentary_volume", NULL, vols[2] };
        SETTING(n) = (IniEntry){ "audio", "effects_volume", NULL, vols[3] };
    }
    SETTING(n) = (IniEntry){ "replays", "frame_overlay",
        "; frame_overlay: true | false — the box at the bottom left of a recording being\n"
        "; watched (its speed, paused or not, the frame and a bar); I shows or hides it.\n"
        "; The keys: P pause, Up / Down speed, Left / Right backwards / forwards (paused: a\n"
        "; frame), Home / End the first / last frame, PgDn / PgUp a tenth back / on.",
        opts->replay_frame_overlay ? "true" : "false" };
    SETTING(n) = (IniEntry){ "replays", "speed",
        "; speed: normal | half — the speed a recording starts at in the viewer.",
        opts->replay_half_speed ? "half" : "normal" };
    SETTING(n) = (IniEntry){ "netplay", "matchmaker",
        "; matchmaker: the server MULTIPLAYER logs in to, as \"host\" or \"host:port\"\n"
        "; (default port 19602). Empty means the public server, " PROJECT_MM_HOST ". You can type it\n"
        "; on the login screen instead -- it is saved back here.",
        opts->matchmaker };
    SETTING(n) = (IniEntry){ "netplay", "name",
        "; name: your name on the MULTIPLAYER login screen. Typed there and saved back\n"
        "; here while REMEMBER LOGIN INFO is on.",
        opts->netplay_name };
    SETTING(n) = (IniEntry){ "netplay", "remember_login",
        "; remember_login: true | false -- the login screen's REMEMBER LOGIN INFO switch.",
        opts->netplay_remember ? "true" : "false" };
    SETTING(n) = (IniEntry){ "netplay", "record",
        "; record: stream every live match to a recorder, which keeps it and compares the\n"
        "; two players' frames to catch a desync: \"server\" (the default: the matchmaker\n"
        "; above, for the matches it arranges), a recorder of your own as \"host\" or\n"
        "; \"host:port\" (every match), or \"off\". Empty means the default.",
        opts->record };
    SETTING(n) = (IniEntry){ "netplay", "live_cast",
        "; live_cast: true | false -- let LIVE CAST's viewers watch your online matches on the\n"
        "; recorder (false keeps them off its list; recording for desync checks goes on).",
        opts->live_cast ? "true" : "false" };
    SETTING(n) = (IniEntry){ "netplay", "reports",
        "; reports: true | false -- after an online match, send both players' SWOS.log and\n"
        "; HOW WAS THE MATCH? to the other player and the server, zipped (a copy is kept in\n"
        "; save/netplay either way). false: nothing leaves this machine.",
        opts->reports ? "true" : "false" };
    SETTING(n) = (IniEntry){ "netplay", "prediction",
        "; prediction: true | false -- keep what each player SAW of an online match in its\n"
        "; replay: how many of the other player's inputs were guesses on each frame, the\n"
        "; rollbacks, and where players were drawn against where they really were. The\n"
        "; playback page shows it (docs/PLAYBACK.md). A replay plays the same without it.",
        opts->prediction ? "true" : "false" };
    /* (SWOS 2020's MULTIPLAYER SETTINGS, agent A) */
    SETTING(n) = (IniEntry){ "netplay", "esc_presses",
        "; esc_presses: 1-3. ESC PRESSING TO QUIT: how many ESC presses, each within two seconds,\n"
        "; leave an online match.",
        small_num_str(opts->esc_presses) };
    for (int qi = 0; qi < 10; qi++)
        SETTING(n) = (IniEntry){ "chat", kQuickNames[qi], qi ? NULL :
            "; quick1 .. quick0: in an online match, the keys 1 .. 0 send these lines to the other\n"
            "; player (TAB types one of your own, F3 hides the chat). Empty: that key sends nothing.",
            opts->chat_quick[qi] };
    {   /* the chat's window (SWOS 2020 port, agent C) */
        static char scale[4], close[4];
        snprintf(scale, sizeof scale, "%d", opts->chat_scale);
        snprintf(close, sizeof close, "%d", opts->chat_auto_close);
        SETTING(n) = (IniEntry){ "chat", "scale",
            "; scale: 0 .. 8, the chat box 1x, 1.5x .. 5x (SWOS 2020's CHAT WINDOW SCALE). In an\n"
            "; online match Page Up / Page Down change it, and it is kept here.",
            scale };
        SETTING(n) = (IniEntry){ "chat", "auto_close",
            "; auto_close: 0 .. 5, the seconds the chat box stays after the newest line, then it\n"
            "; fades (SWOS 2020's AUTO CLOSE CHATBOX); 0: never, it stays until F3 hides it.",
            close };
    }
    /* SWOS 2020's MULTIPLAYER SETTINGS (SWOS 2020 port, agent A; src/match_chat.c) */
    SETTING(n) = (IniEntry){ "chat", "controller_off",
        "; controller_off: true | false. DISABLE CONTROLLER IN CHAT: while your chat is on (TAB)\n"
        "; nothing of yours steers -- keyboard, pad or touch. Off: the arrows, Ctrl and your pad play on.",
        opts->chat_controller_off ? "true" : "false" };


    SETTING(n) = (IniEntry){ "graphics", "style",
        "; style: amiga | dos | 2020. Which artwork the pitch, HUD and menus are drawn\n"
        "; from. Gameplay is unaffected -- this is only what it looks like.\n",
        !opts->dos_graphics ? "amiga" :
        (opts->dos_dir[0] && !strcmp(opts->dos_dir, "grafs_2020")) ? "2020" : "dos" };

    SETTING(n) = (IniEntry){ "graphics", "sprites",
        "; sprites: auto | amiga | jaguar. The Atari Jaguar redrew the players at 256\n"
        "; colours -- same animations, more shades (docs/JAGUAR.md). auto is the\n"
        "; built-in default, amiga.\n",
        opts->jag_graphics ? "jaguar" : "amiga" };



    SETTING(n) = (IniEntry){ "graphics", "outfit_shading",
        "; outfit_shading: true | false. Shade the kit into four tones per colour, the\n"
        "; way the Jaguar art does. false draws each kit colour flat, exactly as the\n"
        "; 16-colour Amiga game does.\n",
        opts->outfit_shading ? "true" : "false" };

    SETTING(n) = (IniEntry){ "graphics", "shadow_shading",
        "; shadow_shading: true | false. Shade the drop shadow, tinted from the grass of\n"
        "; the pitch being played on. false uses SWOS's own colour 8 -- one near-black\n"
        "; that reads on any pitch, and costs the palette nothing.\n",
        opts->shadow_shading ? "true" : "false" };

    SETTING(n) = (IniEntry){ "graphics", "hair_shading",
        "; hair_shading: true | false. Shade hair the game draws in a single colour (a\n"
        "; black head), by shade_step like the kit. false draws it flat, exactly as the\n"
        "; 16-colour Amiga game does. Hair the game shades itself (ginger, blond) is\n"
        "; the game's own either way.\n",
        opts->hair_shading ? "true" : "false" };

    {
        char *stepBuf = vbuf[8];        /* (not static: Settings_Save builds two tables at once) */
        snprintf(stepBuf, 24, "%d", opts->shade_step);
        SETTING(n) = (IniEntry){ "graphics", "shade_step",
            "; shade_step: 1..5. How far apart the four kit shades are, in sixteenths:\n"
            "; 16, 16-N, 16-2N, 16-3N. The Jaguar's own artwork used about 3, which takes\n"
            "; a near-white sock down to 37.5% and reads as dark grey; 2 keeps it white.\n"
            "; Hair shading uses it too: black hair's highlight is lifted by 3 x N.\n",
            stepBuf };
    }
    SETTING(n) = (IniEntry){ "graphics", "clash_kits",     /* (SWOS 2020 port, agent D) */
        "; clash_kits: true | false -- SWOS 2020's GK/REF CLASH KITS: keepers and referee in a colour that\n"
        "; stands out against both teams. With kit_colours extended: keepers dark green, the referee\n"
        "; black, each changing to the colour that differs most when a team is too alike; with\n"
        "; original: against a dark kit, keepers green (or grey), referee yellow (or light blue).\n"
        "; Only how they look.\n"
        "; On by default, as in SWOS 2020 (DISPLAY OPTIONS: GK/REF CLASH KITS).",
        opts->clash_kits ? "true" : "false" };
    SETTING(n) = (IniEntry){ "graphics", "kit_colours",
        "; kit_colours: extended | original -- which kits are too alike, so that one team changes.\n"
        "; extended: judged by how alike the colours look (CIEDE2000), for every kit colour; original:\n"
        "; the original's own tables. A net game plays extended only if both players do. Default extended\n"
        "; (DISPLAY OPTIONS: KIT COLOURS).",
        opts->kit_colours ? "extended" : "original" };
    SETTING(n) = (IniEntry){ "graphics", "kit_art",
        "; kit_art: amiga | jaguar. The shirts, shorts and socks drawn on the UNIFORM\n"
        "; screen: the Amiga's flat drawings, or the Atari Jaguar's shaded ones (shaded by\n"
        "; shade_step, like its sprites). That screen only: it changes nothing in a match,\n"
        "; and does not follow the sprites setting.\n",
        opts->kit_art ? "jaguar" : "amiga" };
    SETTING(n) = (IniEntry){ "arcade", "enabled",    "; enabled: true | false — boot straight to attract mode, no main menu", opts->arcade ? "true" : "false" };
    SETTING(n) = (IniEntry){ "arcade", "mode",       "; mode: arcade game mode (F2 service menu), one of the arcade mod's. Currently: GOLDEN GOAL", opts->arcade_mode[0] ? opts->arcade_mode : "GOLDEN GOAL" };
    SETTING(n) = (IniEntry){ "arcade", "game_seconds", "; game rules (F2 service menu). game_seconds 10..600;  golden_goal/penalties_on_draw/goal_replay: true | false", vbuf[2] };
    SETTING(n) = (IniEntry){ "arcade", "golden_goal", NULL, opts->arcade_golden_goal ? "true" : "false" };
    SETTING(n) = (IniEntry){ "arcade", "penalties_on_draw", NULL, opts->arcade_penalties ? "true" : "false" };
    SETTING(n) = (IniEntry){ "arcade", "goal_replay", NULL, opts->arcade_goal_replay ? "true" : "false" };
    SETTING(n) = (IniEntry){ "arcade", "attract_audio",
        "; attract_audio: music (HERO only) | sfx (reel crowd only) | music+sfx (both, default)",
        opts->arcade_attract_audio == 2 ? "music+sfx" : opts->arcade_attract_audio == 1 ? "sfx" : "music" };
    SETTING(n) = (IniEntry){ "arcade", "gameplay",   "; gameplay: amiga (50fps feel) | dos (70fps). Picks attract_mode/<mode> reels too", opts->arcade_gameplay ? "dos" : "amiga" };
    SETTING(n) = (IniEntry){ "arcade", "key_p1_credit", "; cabinet key bindings (SDL key names; MAME layout 5/6 = coin P1/P2, 1/2 = start, F2 = service)", opts->arcade_key_p1_credit[0] ? opts->arcade_key_p1_credit : "5" };
    SETTING(n) = (IniEntry){ "arcade", "key_p1_start", NULL, opts->arcade_key_p1_start[0]  ? opts->arcade_key_p1_start  : "1" };
    SETTING(n) = (IniEntry){ "arcade", "key_p2_credit", NULL, opts->arcade_key_p2_credit[0] ? opts->arcade_key_p2_credit : "6" };
    SETTING(n) = (IniEntry){ "arcade", "key_p2_start", NULL, opts->arcade_key_p2_start[0]  ? opts->arcade_key_p2_start  : "2" };
    SETTING(n) = (IniEntry){ "arcade", "key_service", NULL, opts->arcade_key_service[0]   ? opts->arcade_key_service   : "F2" };
    SETTING(n) = (IniEntry){ "career", "exact_continuation",
        "; exact_continuation: true | false -- a career's saves also keep its random state and clock,\n"
        "; so a loaded career plays on exactly as it would have. Off: as the original (a load plays\n"
        "; on differently).",
        opts->career_exact_continuation ? "true" : "false" };
#ifdef SWOS_TEST_RULES
    SETTING(n) = (IniEntry){ "testing", "no_injuries_cards",
        "; no_injuries_cards: true | false -- FOR TESTING A CAREER: nobody is booked, sent off,\n"
        "; injured or suspended, so VIEW RESULT runs through a season without stopping.\n"
        "; Offline only: an online match always plays the real rules.",
        opts->no_injuries_cards ? "true" : "false" };
#endif
    SETTING(n) = (IniEntry){ "general","language",   "; language: en | de | fr | es | it | nl", opts->language[0] ? opts->language : "en" };
    SETTING(n) = (IniEntry){ "general","currency",   "; currency: pound | dollar | euro", opts->currency[0] ? opts->currency : "pound" };
    SETTING(n) = (IniEntry){ "general","assets_reminder_off",
        "; assets_reminder_off: set by \"Don't remind me\" on the reminder that your game data was made by\n"
        "; an older " PROJECT_SETUP_NAME " -- the data versions it was about. Empty: remind (src/assets_check.c).",
        opts->assets_reminder_off };
    SETTING(n) = (IniEntry){ "general","world",
        "; world: 9697 | 2627 | 8485 -- the football world: its countries, clubs and competitions\n"
        "; (docs/WORLD_2026_27.md): SWOS 96/97, World 2026-27 or Europe 1984-85 once " PROJECT_SETUP_NAME "\n"
        "; has imported its data. A save is played in the world it was made in.",
        opts->world[0] ? opts->world : "9697" };
    SETTING(n) = (IniEntry){ "general","original_main_menu",
        "; original_main_menu: true | false -- the main menu as 96/97's (no WORLD button, CAREER in\n"
        "; the middle) and 96/97 the world played, whatever world says (the SWOS 96/97 Mod 4.1's\n"
        "; \"Original main menu\", Marco's idea). world is kept for when it is off again.",
        opts->original_main_menu ? "true" : "false" };
    SETTING(n) = (IniEntry){ "general","file_sort",
        "; file_sort: name | date -- the order of the LOAD and SAVE screens' files (SWOS 2020's SORT\n"
        "; OPTION; their SORTED BY button switches it): by name, as the game always had them, or the\n"
        "; newest first.",
        opts->file_sort[0] ? opts->file_sort : "name" };
    SETTING(n) = (IniEntry){ "general","quick_access",
        "; quick_access: true | false -- SWOS 2020's QUICK ACCESS after a friendly: SAVE HIGHLIGHTS,\n"
        "; FULL MATCH REPLAYS (the match just played) or CONTINUE.",
        opts->quick_access ? "true" : "false" };
    SETTING(n) = (IniEntry){ "mods",   "enabled",
        "; enabled: the mods to play with, by their folder's name in the mods folder beside this file,\n"
        "; in that order: a file two of them have comes from the first, e.g. enabled = classics, hall.\n"
        "; Empty: none (docs/MODS.md). A downloaded (DLC) mod that is not cosmetic keeps the game off line.",
        opts->mods };
    SETTING(n) = (IniEntry){ "mods",   "disabled",
        "; disabled: the game's own (canonical) mods to turn off, by name; they are on by default.",
        opts->mods_disabled };
    /* ---- launcher options (agent B) ---- */
    {
        static char opacity[8];
        snprintf(opacity, sizeof opacity, "%d", opts->menu_opacity);
        SETTING(n) = (IniEntry){ "video", "menu_opacity",
            "; menu_opacity: 0-100 -- the menus' buttons over the backdrop (SWOS 2020's alpha-blended\n"
            "; menus): 100 solid, less lets the backdrop or the background picture show through them.\n"
            "; Their text and frames stay solid. Menus only, never a match.", opacity };
    }
    SETTING(n) = (IniEntry){ "video", "improved_pitch_palette",
        "; improved_pitch_palette: true | false -- SWOS 2020's: the wet and soft pitches' stripes show\n"
        "; (their second grass colour a little lighter). Drawing only.",
        opts->improved_pitch_palette ? "true" : "false" };
    SETTING(n) = (IniEntry){ "video", "pixel_filter",
        "; pixel_filter: none | simple2x | scale2x | scale3x -- SWOS 2020's filters: the picture made 2 or\n"
        "; 3 times bigger by the filter before it is scaled to the window. The GPU renderer only, and not\n"
        "; with a RetroArch shader preset (the retrotv mod), which is a filter of its own.",
        PixelFilter_Name(opts->pixel_filter) };
#if SWOS_TWEAKS   /* (PROJECT_TWEAKS 0: no [tweaks] but the stronger keepers, with PROJECT_TWEAK_STRONGER_GK) */
    SETTING(n) = (IniEntry){ "tweaks", "cpu_cards",
        "; [tweaks]: small changes to the original's behaviour, each off by default and only off line\n"
        "; (online, and in the test rigs, the original plays): docs/MODS.md.\n"
        "; cpu_cards: true | false -- the computer's players are booked and sent off too\n"
        "; (the original cards only a side a human controls).",
        (opts->tweaks & TWEAK_CPU_CARDS) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "no_teammate_tackles",
        "; no_teammate_tackles: true | false -- a team-mate leaves your player on the ball alone\n"
        "; (in the original the nearest team-mate runs onto the ball and can slide or take it off you).",
        (opts->tweaks & TWEAK_NO_TEAMMATE_TACKLES) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "tackle_controlled_player",
        "; tackle_controlled_player: true | false -- fire slides the player you control\n"
        "; (in the original a nearer team-mate may slide instead).",
        (opts->tweaks & TWEAK_TACKLE_CONTROLLED_PLAYER) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "more_fouls",
        "; more_fouls: true | false -- one borderline tackle in 16, from the side, is a foul\n"
        "; (the original gives a foul only from behind; benefactorr's Career+).",
        (opts->tweaks & TWEAK_MORE_FOULS) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "ai_injury_subs",
        "; ai_injury_subs: true | false -- the computer replaces an injured player at a stoppage\n"
        "; (the original's computer never substitutes; benefactorr's Career+).",
        (opts->tweaks & TWEAK_AI_INJURY_SUBS) ? "true" : "false" };
#endif
#if SWOS_TWEAK_STRONGER_GK   /* (also alone, in a fork without the others: PROJECT_TWEAK_STRONGER_GK) */
    /* ---- SWOS 2020 port (agent D) ---- */
    SETTING(n) = (IniEntry){ "tweaks", "stronger_goalkeeper_ai",
        "; stronger_goalkeeper_ai: true | false -- SWOS 2020's stronger goalkeeper AI: in the\n"
        "; gameplay styles with the Amiga's keepers (amiga, amiga60, moon) they reach one step\n"
        "; further for a shot (dos and xbox keep theirs). Off line only; GAMEPLAY OPTIONS' STRONGER KEEPERS.",
        (opts->tweaks & TWEAK_STRONGER_GOALKEEPER_AI) ? "true" : "false" };
#endif
#if SWOS_TWEAKS
    SETTING(n) = (IniEntry){ "tweaks", "unlimited_transfers",
        "; unlimited_transfers: true | false -- SWOS 2020's UNLIMITED TRANSFERS: in a career,\n"
        "; BUY PLAYER is not held to the season's transfer quota (\"the club is unwilling to\n"
        "; purchase players\"), only to the room left in the career's player pool.",
        (opts->tweaks & TWEAK_UNLIMITED_TRANSFERS) ? "true" : "false" };
#endif
#if SWOS_TWEAK_FIXES   /* (ON by default -- TWEAKS_DEFAULT_ON; also alone: PROJECT_TWEAK_FIXES) */
    SETTING(n) = (IniEntry){ "tweaks", "contest_own_ratings",
        "; The tweaks below are ON by default (RULES OPTIONS); off line only, like every tweak.\n"
        "; contest_own_ratings: true | false -- when two players contest the ball, each side is\n"
        "; rated by the man at it. Both originals rate one side by a team-mate (the player with\n"
        "; the opponent's line-up number): docs/BALL_CONTEST.md.",
        (opts->tweaks & TWEAK_CONTEST_OWN_RATINGS) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "league_crash_fixes",
        "; league_crash_fixes: true | false -- SWOS 2020's career fixes 1-3: a division sized by the\n"
        "; teams in its file, and when one grew a longer season and fewer meetings. They change\n"
        "; nothing in 96/97's own leagues; they guard against a database whose leagues differ.",
        (opts->tweaks & TWEAK_LEAGUE_CRASH_FIXES) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "league_rules_2020",
        "; league_rules_2020: true | false -- SWOS 2020's career fixes 4-7 in 96/97: Greece's season\n"
        "; from October (its cup September to June), Israel plays each other twice (not three times),\n"
        "; Italy relegates and promotes 3 (not 4), Scotland plays each other three times (not four).",
        (opts->tweaks & TWEAK_LEAGUE_RULES_2020) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "three_points_for_a_win",
        "; three_points_for_a_win: true | false -- every 96/97 league gives 3 points for a win\n"
        "; (SWOS 2020's --always-points-per-win-3).",
        (opts->tweaks & TWEAK_THREE_POINTS) ? "true" : "false" };
    SETTING(n) = (IniEntry){ "tweaks", "five_substitutes",
        "; five_substitutes: true | false -- every 96/97 league and cup: 5 substitutes from a bench\n"
        "; of 5 (SWOS 2020's, with its 3 points). These four apply to a career started with them:\n"
        "; a saved career keeps the rules it was started with.",
        (opts->tweaks & TWEAK_FIVE_SUBSTITUTES) ? "true" : "false" };
#endif
    /* ---- launcher options (agent A) ---- */
    SETTING(n) = (IniEntry){ "general", "skip_intro",
        "; skip_intro: true | false -- straight to the menus, no intro (SWOS 2020's --no-intro;\n"
        "; GAMEPLAY OPTIONS' SKIP INTRO).",
        opts->skip_intro ? "true" : "false" };
    SETTING(n) = (IniEntry){ "general", "skip_image_reels",
        "; skip_image_reels: true | false -- the intro is its title picture and tune alone, without\n"
        "; the pictures before and after it (SWOS 2020's --no-image-reels).",
        opts->skip_image_reels ? "true" : "false" };
    SETTING(n) = (IniEntry){ "general", "no_load_pause",
        "; no_load_pause: true | false -- the stadium screen before a match goes at once instead of\n"
        "; after its 3 seconds (SWOS 2020's --no-load-pause). Off line only.",
        opts->no_load_pause ? "true" : "false" };
    SETTING(n) = (IniEntry){ "video", "auto_centering",
        "; auto_centering: true | false -- a window resized or moved goes back to the middle of its\n"
        "; display (SWOS 2020's --auto-centering). Windowed only.",
        opts->auto_centering ? "true" : "false" };
    SETTING(n) = (IniEntry){ "video", "show_fps",
        "; show_fps: true | false -- the frames shown a second, in the window's top right corner.",
        opts->show_fps ? "true" : "false" };
    SETTING(n) = (IniEntry){ "input", "mouse_cursor",
        "; mouse_cursor: system | workbench2 | workbench1 -- the mouse pointer: the system's, or\n"
        "; SWOS 2020's Amiga Workbench 2.04 or 1.x pointer (--mouse-cursor=0|1|2).",
        opts->mouse_cursor == 1 ? "workbench2" : opts->mouse_cursor == 2 ? "workbench1" : "system" };
    SETTING(n) = (IniEntry){ "gameplay", "cpu_tactics",
        "; cpu_tactics: normal | expert -- expert plays SWOS 2020's improved formations (its\n"
        "; --improved-cpu-tactics: every team's 4-4-2 to DEFEND, named 4132, 5131, ...). Off line only.",
        opts->cpu_tactics ? "expert" : "normal" };
    {   /* [options]: unset = the game's defaults (SetDefaultOptions) */
        static const char *const kLength[] = { "3", "5", "7", "10" };
        static const char *const kPitch[]  = { "seasonal", "random", "frozen", "muddy", "wet",
                                               "soft", "normal", "dry", "hard" };
        int len = opts->opt_game_length, pitch = opts->opt_pitch_type;
#define OPT_BOOL(v, def) ((v) == OPTION_UNSET ? (def) : (v)) ? "true" : "false"
        SETTING(n) = (IniEntry){ "options", "game_length",
            "; The OPTIONS screen, as it was left (a loaded career plays its own).\n"
            "; game_length: 3 | 5 | 7 | 10 (minutes)",
            kLength[len >= 0 && len < 4 ? len : 0] };
        SETTING(n) = (IniEntry){ "options", "pitch_type",
            "; pitch_type: seasonal | random | frozen | muddy | wet | soft | normal | dry | hard",
            kPitch[pitch >= -2 && pitch <= 6 ? pitch + 2 : 0] };
        SETTING(n) = (IniEntry){ "options", "auto_replays", "; auto_replays, all_teams_equal, auto_save_highlights, menu_music: true | false",
            OPT_BOOL(opts->opt_auto_replays, 1) };
        SETTING(n) = (IniEntry){ "options", "all_teams_equal", NULL, OPT_BOOL(opts->opt_all_teams_equal, 0) };
        SETTING(n) = (IniEntry){ "options", "auto_save_highlights", NULL, OPT_BOOL(opts->opt_auto_save_highlights, 1) };
        SETTING(n) = (IniEntry){ "options", "menu_music", NULL, OPT_BOOL(opts->opt_menu_music, 1) };
#undef OPT_BOOL
    }
    if (n >= SETTINGS_MAX)
        fprintf(stderr, "[settings] the settings table is full (%d): raise SETTINGS_MAX\n", n);
    return n;
}

/* Create a full default file. Only used when SWOS.ini doesn't exist yet. */
static void settings_write_full(const PlatformInitOptions *opts, const char *path)
{
    IniEntry items[SETTINGS_MAX];
    char vbuf[10][24];
    int n = settings_build(opts, items, vbuf, 1);

    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "[settings] cannot create %s: %s\n", path, strerror(errno));
        return;
    }
    fprintf(f,
        "; SWOS — display, audio and gameplay settings.\n"
        "; Hand-edit freely: SWOS only updates values you change and adds missing\n"
        "; keys; your comments, blank lines and commented-out keys are preserved.\n"
        "; Booleans accept true/false, on/off, yes/no, 1/0 (case-insensitive).\n");
    /* Each section once, in the order the table first names it, with every key of it in the
     * table's order: a block of keys added later in another section's place (the launcher
     * options') joins its own section instead of opening it again. */
    uint8_t done[SETTINGS_MAX] = { 0 };
    for (int i = 0; i < n; i++) {
        if (done[i])
            continue;
        fprintf(f, "\n[%s]%s\n", items[i].section, section_intro(items[i].section));
        for (int j = i; j < n; j++) {
            if (done[j] || !eqi(items[j].section, items[i].section))
                continue;
            done[j] = 1;
            if (items[j].comment) fprintf(f, "%s\n", items[j].comment);
            fprintf(f, "%s=%s\n", items[j].key, items[j].value);
        }
    }
    fclose(f);
    swos_save_commit();   /* as Settings_Save does -- a fresh ini must survive the launch */
}

/* Trim a value string (after '=') into `out`: skip leading blanks, stop at
 * end-of-line, drop trailing blanks. */
static void copy_value(const char *v, char *out, size_t outsz)
{
    while (*v == ' ' || *v == '\t') v++;
    size_t len = 0;
    while (v[len] && v[len] != '\n' && v[len] != '\r' && len + 1 < outsz) len++;
    while (len > 0 && (v[len-1] == ' ' || v[len-1] == '\t')) len--;
    memcpy(out, v, len);
    out[len] = '\0';
}

/* Write every still-missing key that belongs to section `sec` (comment + value),
 * marking each seen. Called when Pass 2 leaves a section block, so a missing key
 * is inserted into the FIRST existing occurrence of its section rather than in a
 * brand-new duplicate section at the end of the file. */
static void flush_section_missing(FILE *out, const char *sec,
                                  const IniEntry *items, int n, unsigned char *seen)
{
    for (int k = 0; k < n; k++) {
        if (seen[k] || !eqi(items[k].section, sec)) continue;
        if (items[k].comment) fprintf(out, "%s\n", items[k].comment);
        fprintf(out, "%s=%s\n", items[k].key, items[k].value);
        seen[k] = 1;
    }
}

/*
 * Non-destructive save. If `path` is absent, write a full default file.
 * Otherwise rewrite it line-by-line: update ONLY the values of known keys whose
 * value changed, drop duplicate occurrences of a known key, add each missing key
 * to the end of the FIRST block of its section (a new section only if the file
 * has none), and preserve everything else (comments, blank lines, commented-out
 * keys, unknown keys, ordering) verbatim. If nothing changed, nothing is missing
 * and nothing is duplicated, the file is left untouched.
 */
/* The whole file, a line each -- each with its '\n' when it had one -- however many lines and
 * however long they are; NULL (count 0) when it cannot be read. The writers here and in mod_api.c
 * read SWOS.ini into fixed tables before (400 lines here, 512 there, 255 characters a line) and
 * wrote back only what fitted: a SWOS.ini past 400 lines lost its end -- the mods' sections, the
 * PC menu look's among them -- at every save. Settings_FreeLines gives it back. */
char **Settings_ReadLines(const char *path, int *count)
{
    FILE *f = fopen(path, "r");
    char **lines = NULL, *cur = NULL;
    size_t len = 0, cap = 0;
    int n = 0, nCap = 0, c;
    *count = 0;
    if (!f)
        return NULL;
    for (;;) {
        c = fgetc(f);
        if (c != EOF) {
            if (len + 2 > cap) {
                char *grown = (char *)realloc(cur, cap = cap ? cap * 2 : 128);
                if (!grown) break;
                cur = grown;
            }
            cur[len++] = (char)c;
        }
        if ((c == '\n' || c == EOF) && len) {
            if (n + 1 > nCap) {
                char **grown = (char **)realloc(lines, (size_t)(nCap = nCap ? nCap * 2 : 256) * sizeof *lines);
                if (!grown) break;
                lines = grown;
            }
            cur[len] = '\0';
            lines[n++] = cur;
            cur = NULL;
            len = cap = 0;
        }
        if (c == EOF)
            break;
    }
    free(cur);
    fclose(f);
    *count = n;
    if (!lines)
        lines = (char **)calloc(1, sizeof *lines);  /* (an empty file: read, no lines) */
    return lines;
}

void Settings_FreeLines(char **lines, int count)
{
    for (int i = 0; i < count; i++)
        free(lines[i]);
    free(lines);
}

void Settings_Save(const PlatformInitOptions *opts, const char *path)
{
    if (!opts || !path) return;

    IniEntry items[SETTINGS_MAX];
    char vbuf[10][24];
    int n = settings_build(opts, items, vbuf, 1);
    /* Each value copied out before the baseline's table is built below: some entries' values are
     * settings_build's static buffers (the volumes, menu_opacity, the chat's), and
     * the second build wrote the baseline's into them -- the change then read as none and was
     * never saved (AUDIO OPTIONS' volumes, Playa 2026-11-26). */
    static char curVal[SETTINGS_MAX][SETTINGS_VALUE_MAX];
    for (int k = 0; k < n; k++) {
        snprintf(curVal[k], sizeof curVal[k], "%s", items[k].value ? items[k].value : "");
        items[k].value = curVal[k];
    }

    /* The settings the player has NOT changed since the file was read: the file's value stands
     * (s_baseline). Built from the same table, so entry k is the same key in both. */
    unsigned char keep[SETTINGS_MAX];
    memset(keep, 0, sizeof keep);
    if (s_haveBaseline && strcmp(s_baselinePath, path) == 0 && s_haveSaved) {
        for (int k = 0; k < n; k++)
            keep[k] = strcmp(s_savedVal[k], items[k].value) == 0;
    } else if (s_haveBaseline && strcmp(s_baselinePath, path) == 0) {
        IniEntry was[SETTINGS_MAX];
        char wbuf[10][24];
        const int nw = settings_build(&s_baseline, was, wbuf, 0);
        for (int k = 0; k < n && k < nw; k++)
            keep[k] = eqi(was[k].section, items[k].section) && eqi(was[k].key, items[k].key) &&
                      strcmp(was[k].value, items[k].value) == 0;
    }

    /* Slurp the existing file. */
    int n_lines = 0;
    char **lines = Settings_ReadLines(path, &n_lines);
    if (!lines) {                                           /* absent -> create it */
        settings_write_full(opts, path);
        for (int k = 0; k < n; k++)                         /* (the file is ours, whole) */
            snprintf(s_savedVal[k], sizeof s_savedVal[k], "%s", items[k].value);
        s_haveSaved = strcmp(s_baselinePath, path) == 0;
        swos_save_commit();     /* as below: the web's localStorage copy, the Switch's commit */
        return;
    }

    /* Pass 1: detect whether anything actually needs writing, and which keys
     * the file already has. This keeps an unchanged file (the common case)
     * byte-for-byte identical — not even the mtime moves. */
    unsigned char seen[SETTINGS_MAX];
    memset(seen, 0, sizeof seen);
    int dirty = 0;
    {
        char cur_sec[32] = "";
        for (int i = 0; i < n_lines; i++) {
            const char *t = lines[i];
            while (*t == ' ' || *t == '\t') t++;
            if (*t == '[') {
                const char *e = strchr(t, ']');
                if (e) {
                    int len = (int)(e - (t + 1));
                    if (len < 0) len = 0; else if (len > 31) len = 31;
                    memcpy(cur_sec, t + 1, (size_t)len); cur_sec[len] = '\0';
                }
                continue;
            }
            const char *eq;
            if (*t == ';' || *t == '#' || *t == '\0' || *t == '\n' || *t == '\r'
                || (eq = strchr(t, '=')) == NULL)
                continue;
            int klen = (int)(eq - t);
            while (klen > 0 && (t[klen-1] == ' ' || t[klen-1] == '\t')) klen--;
            char key[48];
            if (klen > 47) klen = 47;
            memcpy(key, t, (size_t)klen); key[klen] = '\0';
            for (int k = 0; k < n; k++) {
                if (eqi(cur_sec, items[k].section) && eqi(key, items[k].key)) {
                    if (seen[k]) { dirty = 1; break; }  /* duplicate known key -> clean it */
                    seen[k] = 1;
                    char fileval[SETTINGS_VALUE_MAX];
                    copy_value(eq + 1, fileval, sizeof fileval);
                    if (!keep[k] && strcmp(fileval, items[k].value) != 0) dirty = 1;
                    break;
                }
            }
        }
        for (int k = 0; k < n; k++) if (!seen[k]) { dirty = 1; break; }
    }
    if (!dirty) {         /* nothing to change — leave the file exactly as it is */
        Settings_FreeLines(lines, n_lines);
        return;
    }
    char (*finalVal)[SETTINGS_VALUE_MAX] = (char (*)[SETTINGS_VALUE_MAX])calloc((size_t)SETTINGS_MAX, SETTINGS_VALUE_MAX);  /* (each key's, as written) */

    /* Pass 2: rewrite, updating changed values and preserving everything else. */
    memset(seen, 0, sizeof seen);
    FILE *out = fopen(path, "w");
    if (!out) {
        fprintf(stderr, "[settings] cannot write %s: %s\n", path, strerror(errno));
        Settings_FreeLines(lines, n_lines);
        return;
    }
    char cur_sec[32] = "";
    for (int i = 0; i < n_lines; i++) {
        char *ln = lines[i];
        const char *t = ln;
        while (*t == ' ' || *t == '\t') t++;

        if (*t == '[') {                                   /* section header */
            /* Leaving cur_sec: drop any of its still-missing keys in HERE, at the
             * end of this (the first) block of the section — not in a duplicate
             * section appended to the file's tail. */
            if (cur_sec[0]) flush_section_missing(out, cur_sec, items, n, seen);
            const char *e = strchr(t, ']');
            if (e) {
                int len = (int)(e - (t + 1));
                if (len < 0) len = 0; else if (len > 31) len = 31;
                memcpy(cur_sec, t + 1, (size_t)len); cur_sec[len] = '\0';
            }
            fputs(ln, out);
            continue;
        }
        const char *eq;
        if (*t == ';' || *t == '#' || *t == '\0' || *t == '\n' || *t == '\r'
            || (eq = strchr(t, '=')) == NULL) {
            fputs(ln, out);                                /* comment / blank / no '=' */
            continue;
        }
        int klen = (int)(eq - t);
        while (klen > 0 && (t[klen-1] == ' ' || t[klen-1] == '\t')) klen--;
        char key[48];
        if (klen > 47) klen = 47;
        memcpy(key, t, (size_t)klen); key[klen] = '\0';

        int idx = -1;
        for (int k = 0; k < n; k++)
            if (eqi(cur_sec, items[k].section) && eqi(key, items[k].key)) { idx = k; break; }
        if (idx < 0) { fputs(ln, out); continue; }         /* unknown key -> verbatim */

        if (seen[idx]) continue;    /* duplicate of a known key already written -> drop it */

        seen[idx] = 1;
        char fileval[SETTINGS_VALUE_MAX];
        copy_value(eq + 1, fileval, sizeof fileval);
        if (finalVal)
            snprintf(finalVal[idx], SETTINGS_VALUE_MAX, "%s", keep[idx] ? fileval : items[idx].value);
        if (keep[idx] || strcmp(fileval, items[idx].value) == 0) {
            fputs(ln, out);                                /* unchanged (or not ours) -> verbatim */
        } else {
            size_t prefix = (size_t)(eq - ln) + 1;         /* keep "key=" verbatim */
            fwrite(ln, 1, prefix, out);
            fprintf(out, "%s\n", items[idx].value);        /* ...replace the value */
        }
    }
    /* EOF: flush the final section's still-missing keys into its block. */
    if (cur_sec[0]) flush_section_missing(out, cur_sec, items, n, seen);

    /* Append keys whose section never appeared in the file at all (a genuinely
     * new section), with a fresh header. Keys for sections already present were
     * injected in-place above, so this never duplicates an existing section. */
    int missing = 0;
    for (int k = 0; k < n; k++) if (!seen[k]) missing++;
    if (missing) {
        fputs("\n; --- keys added by a newer SWOS build (defaults; edit as you like) ---\n", out);
        const char *cur = NULL;
        for (int k = 0; k < n; k++) {
            if (seen[k]) continue;
            if (!cur || !eqi(cur, items[k].section)) {
                cur = items[k].section;
                fprintf(out, "[%s]\n", cur);
            }
            if (items[k].comment) fprintf(out, "%s\n", items[k].comment);
            fprintf(out, "%s=%s\n", items[k].key, items[k].value);
        }
    }
    if (fclose(out) == 0 && finalVal && strcmp(s_baselinePath, path) == 0) {
        for (int k = 0; k < n; k++)             /* (the file as it is now: the next save's baseline) */
            snprintf(s_savedVal[k], sizeof s_savedVal[k], "%s", seen[k] && finalVal[k][0] ? finalVal[k] : items[k].value);
        s_haveSaved = 1;
    }
    free(finalVal);
    Settings_FreeLines(lines, n_lines);
    /* Closed first — the Switch's save commit requires it, and without the
     * commit SWOS.ini reads back fine all session and is gone next launch.
     * Nothing on any other target (swos_io.h). */
    swos_save_commit();
}

/* Back-compat alias for the startup/shutdown path: now identical to the
 * non-destructive Settings_Save. */
void Settings_AppendMissing(const PlatformInitOptions *opts, const char *path)
{
    Settings_Save(opts, path);
}

/* --game-options-selftest: every value OpenSWOS Setup may write (include/game_options.h) read
 * by this file's reader and written back by its writer, unchanged. Fails when the game renames
 * a key or a value the setup still writes. 0 when every one comes back. */
#include "game_options.h"
int Settings_GameOptionsSelfTest(void)
{
    char in[512], out[512], line[512];
    const char *tmp = getenv("TMPDIR");
    int32_t i, k, bad = 0, checked = 0;

    snprintf(in, sizeof in, "%s/swos-game-options-in.ini", tmp && *tmp ? tmp : "/tmp");
    snprintf(out, sizeof out, "%s/swos-game-options-out.ini", tmp && *tmp ? tmp : "/tmp");
    for (i = 0; i < GAME_OPTION_COUNT(kGameOptions); i++) {
        const GameOption *o = &kGameOptions[i];
        for (k = 0; k < o->count; k++) {
            PlatformInitOptions opts;
            FILE *f = fopen(in, "w");
            char got[64] = "";
            int32_t inSection = 0;
            if (!f) { fprintf(stderr, "game-options: cannot write %s\n", in); return 1; }
            fprintf(f, "[%s]\n%s=%s\n", o->section, o->key, o->values[k].value);
            fclose(f);
            memset(&opts, 0, sizeof opts);
            Settings_Load(&opts, in);
            if (!strcmp(o->section, "video") && !strcmp(o->key, "fullscreen")) {
                /* (written from the window's own state, not the setting: read it as loaded) */
                snprintf(got, sizeof got, "%s", opts.fullscreen == PLATFORM_FULLSCREEN_DESKTOP ? "desktop"
                                                : opts.fullscreen == PLATFORM_FULLSCREEN_EXCLUSIVE ? "exclusive" : "off");
            } else {
                Settings_Save(&opts, out);
                if (!(f = fopen(out, "r"))) { fprintf(stderr, "game-options: cannot read %s\n", out); return 1; }
                while (fgets(line, sizeof line, f)) {
                    size_t n = strlen(o->key);
                    if (line[0] == '[')
                        inSection = !strncmp(line + 1, o->section, strlen(o->section)) && line[1 + strlen(o->section)] == ']';
                    else if (inSection && !strncmp(line, o->key, n) && line[n] == '=') {
                        sscanf(line + n + 1, "%63[^ \t\r\n;]", got);
                        break;
                    }
                }
                fclose(f);
            }
            checked++;
            if (strcmp(got, o->values[k].value)) {
                fprintf(stderr, "game-options: [%s] %s=%s came back as '%s'\n", o->section, o->key,
                        o->values[k].value, got);
                bad++;
            }
        }
    }
    remove(in);
    remove(out);
    {   /* A setting changed and changed back in one run: the file has it back (2026-11-25: AUTO ->
         * 32:9 -> AUTO left 32:9 there, AMIGA -> .. MOON -> AMIGA left MOON). */
        PlatformInitOptions o;
        FILE *f = fopen(in, "w");
        char line[256];
        int back = 0;
        if (f) {
            fputs("[gameplay]\nstyle=amiga\n[video]\nresolution=auto\n", f);
            fclose(f);
            memset(&o, 0, sizeof o);
            Settings_Load(&o, in);
            o.dos_gameplay = GAMEPLAY_MOON;
            o.res_w = 3840; o.res_h = 1080;
            Settings_Save(&o, in);
            o.dos_gameplay = GAMEPLAY_AMIGA;
            o.res_w = o.res_h = 0;
            Settings_Save(&o, in);
            if ((f = fopen(in, "r")) != NULL) {
                char sec[32] = "";
                while (fgets(line, sizeof line, f)) {
                    if (line[0] == '[')
                        sscanf(line, "[%31[^]]", sec);
                    back += (!strcmp(sec, "gameplay") && !strncmp(line, "style=amiga", 11)) ||
                            (!strcmp(sec, "video") && !strncmp(line, "resolution=auto", 15));
                }
                fclose(f);
            }
            remove(in);
        }
        checked += 2;
        if (back != 2) {
            bad += 2 - back;
            fprintf(stderr, "game-options: a setting changed and changed back is not back in the file\n");
        }
    }
    printf("game-options self-test: %d of %d values come back%s\n", (int)(checked - bad), (int)checked,
           bad ? " -- FAILED" : "");
    return bad ? 1 : 0;
}

/* SWOS_SETTINGS_CHANGE_TEST=1: what the game does when a setting is changed in its menus -- the
 * file read, a value changed, saved to the same file -- for the keys whose value settings_build
 * formats into a buffer of its own (Settings_Save builds a second table, the baseline's, which
 * once wrote over them: the change read as none, never saved). Twice: the first save and a later
 * one. PASS / FAIL on stdout. */
int Settings_ChangeSelfTest(void)
{
    char path[512], line[512];
    const char *tmp = getenv("TMPDIR");
    int32_t bad = 0, checked = 0;
    snprintf(path, sizeof path, "%s/swos-change-test.ini", tmp && *tmp ? tmp : "/tmp");
    FILE *f = fopen(path, "w");
    if (!f) { printf("[settings-change-test] FAIL: cannot write %s\n", path); return 1; }
    fputs("[audio]\nmusic_volume=100\nchants_volume=100\ncommentary_volume=100\neffects_volume=100\n"
          "[video]\nmenu_opacity=100\n[chat]\nscale=2\nauto_close=3\n", f);
    fclose(f);
    static PlatformInitOptions opts;
    memset(&opts, 0, sizeof opts);
    Settings_Load(&opts, path);
    for (int32_t round = 0; round < 2; round++) {
        const int32_t v = round ? 30 : 0;           /* (0 first: 0% must be kept too) */
        static const struct { const char *section, *key; } k[] = {
            { "audio", "music_volume" }, { "audio", "chants_volume" }, { "audio", "commentary_volume" },
            { "audio", "effects_volume" }, { "video", "menu_opacity" },
            { "chat", "scale" }, { "chat", "auto_close" },   /* (United's: the replay box too) */
        };
        opts.vol_music = v; opts.vol_chants = v + 1; opts.vol_commentary = v + 2; opts.vol_effects = v + 3;
        opts.menu_opacity = v + 4;
        opts.chat_scale = round ? 4 : 1; opts.chat_auto_close = round ? 5 : 0;
        const int32_t want[] = { v, v + 1, v + 2, v + 3, v + 4, round ? 4 : 1, round ? 5 : 0 };
        Settings_Save(&opts, path);
        for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
            char got[64] = "";
            int32_t inSection = 0;
            if (!(f = fopen(path, "r"))) { printf("[settings-change-test] FAIL: cannot read %s\n", path); return 1; }
            while (fgets(line, sizeof line, f)) {
                const size_t n = strlen(k[i].key);
                if (line[0] == '[')
                    inSection = !strncmp(line + 1, k[i].section, strlen(k[i].section)) &&
                                line[1 + strlen(k[i].section)] == ']';
                else if (inSection && !strncmp(line, k[i].key, n) && line[n] == '=') {
                    sscanf(line + n + 1, "%63[^ \t\r\n;]", got);
                    break;
                }
            }
            fclose(f);
            checked++;
            if (atoi(got) != want[i] || !got[0]) {
                printf("[settings-change-test] save %d: [%s] %s=%d came back as '%s'\n", (int)round + 1,
                       k[i].section, k[i].key, (int)want[i], got);
                bad++;
            }
        }
    }
    remove(path);
    printf("[settings-change-test] %s (%d of %d values saved)\n", bad ? "FAIL" : "PASS",
           (int)(checked - bad), (int)checked);
    return bad ? 1 : 0;
}

/* ---- launcher options (agent A) ----
 * SWOS_LAUNCHER_SETTINGS_TEST=1: every value of the launcher options' keys read and written back
 * as it was (and stronger_goalkeeper_ai, when the build has it). PASS / FAIL on stdout. */
int Settings_LauncherSelfTest(void)
{
    static const struct { const char *section, *key, *values[3]; } k[] = {
        { "general",  "skip_intro",       { "true", "false" } },
        { "general",  "skip_image_reels", { "true", "false" } },
        { "general",  "no_load_pause",    { "true", "false" } },
        { "video",    "auto_centering",   { "true", "false" } },
        { "video",    "show_fps",         { "true", "false" } },
        { "video",    "resolution",       { "2560x1080", "auto" } },
        { "input",    "mouse_cursor",     { "system", "workbench2", "workbench1" } },
        { "gameplay", "cpu_tactics",      { "normal", "expert" } },
        { "graphics", "style",            { "amiga", "dos", "2020" } },
#if SWOS_TWEAK_STRONGER_GK
        { "tweaks",   "stronger_goalkeeper_ai", { "true", "false" } },
#endif
    };
    char in[512], out[512], line[512];
    const char *tmp = getenv("TMPDIR");
    int32_t bad = 0, checked = 0;
    snprintf(in, sizeof in, "%s/swos-launcher-in.ini", tmp && *tmp ? tmp : "/tmp");
    snprintf(out, sizeof out, "%s/swos-launcher-out.ini", tmp && *tmp ? tmp : "/tmp");
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        for (int32_t v = 0; v < 3 && k[i].values[v]; v++) {
            PlatformInitOptions opts;
            char got[64] = "";
            int32_t inSection = 0;
            FILE *f = fopen(in, "w");
            if (!f) { printf("[launcher-settings-test] FAIL: cannot write %s\n", in); return 1; }
            fprintf(f, "[%s]\n%s=%s\n", k[i].section, k[i].key, k[i].values[v]);
            fclose(f);
            memset(&opts, 0, sizeof opts);
            Settings_Load(&opts, in);
            remove(out);
            Settings_Save(&opts, out);
            if (!(f = fopen(out, "r"))) { printf("[launcher-settings-test] FAIL: cannot read %s\n", out); return 1; }
            while (fgets(line, sizeof line, f)) {
                const size_t n = strlen(k[i].key);
                if (line[0] == '[')
                    inSection = !strncmp(line + 1, k[i].section, strlen(k[i].section)) &&
                                line[1 + strlen(k[i].section)] == ']';
                else if (inSection && !strncmp(line, k[i].key, n) && line[n] == '=') {
                    sscanf(line + n + 1, "%63[^ \t\r\n;]", got);
                    break;
                }
            }
            fclose(f);
            checked++;
            if (strcmp(got, k[i].values[v])) {
                printf("[launcher-settings-test] [%s] %s=%s came back as '%s'\n", k[i].section, k[i].key,
                       k[i].values[v], got);
                bad++;
            }
        }
    {   /* (and no line of the whole file longer than the reader takes, INI_MAX_LINE: a comment
         * that was -- [video] scaling's, 266 -- was a parse error at every start) */
        FILE *f = fopen(out, "r");
        int32_t no = 0;
        while (f && fgets(line, sizeof line, f)) {
            const size_t len = strlen(line);
            no++;
            if (len >= INI_MAX_LINE - 1 || (len == sizeof line - 1 && line[len - 1] != '\n')) {
                printf("[launcher-settings-test] line %d is longer than %d: %.40s...\n", (int)no,
                       INI_MAX_LINE - 2, line);
                bad++;
            }
        }
        if (f)
            fclose(f);
    }
    remove(in);
    if (strcmp(getenv("SWOS_LAUNCHER_SETTINGS_TEST") ? getenv("SWOS_LAUNCHER_SETTINGS_TEST") : "", "keep") != 0)
        remove(out);                    /* (=keep: the last file written, to read) */
    printf("[launcher-settings-test] %s (%d of %d values come back)\n", bad ? "FAIL" : "PASS",
           (int)(checked - bad), (int)checked);
    return bad ? 1 : 0;
}
