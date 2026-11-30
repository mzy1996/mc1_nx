/* mc1_config.c -- config.ini for Modern Combat: Sandstorm (the runtime's INI
 * engine, rt_cfg.c, reads and writes it; this is the table). MIT. */
#include "rt_cfg.h"
#include "util.h"

#include "mc1.h"

int g_mc1_hud_w, g_mc1_hud_h; /* what getWidth/getHeight answer: the screen */
Mc1Config g_mc1_cfg = {.fps60 = 1, .look_speed = 1.0f, .invert_y = 0, .touch = 1, .upscale = 1,
                       .language = 0};
static int g_boost = 1;
static int g_fps_choice = 0; /* index into "60,30" */

static const CfgOpt k_opts[] = {
    CFG_ROW_RESOLUTION("auto",
                       "Rendering resolution: auto (1080 if docked when the game starts, 720 in\n"
                       "# handheld), 1080 or 720."),
    {"display", "frame_rate", "60",
     "60 or 30 frames a second. The engine was written for 30 on a 2010 phone;\n"
     "# 60 makes the camera smooth on the console.",
     CFG_CHOICE, "60,30", &g_fps_choice, 0, 0, 0, 0},
    {"controls", "look_speed", "1.0",
     "Right stick look speed (0.3 - 3.0).",
     CFG_FLOAT, NULL, &g_mc1_cfg.look_speed, 0.3f, 3.0f, 0, 0},
    {"controls", "invert_y", "false",
     "Invert the right stick's up/down.",
     CFG_BOOL, NULL, &g_mc1_cfg.invert_y, 0, 0, 0, 0},
    {"controls", "touch_screen", "true",
     "The touch screen works in handheld (the game's on-screen buttons, menus).",
     CFG_BOOL, NULL, &g_mc1_cfg.touch, 0, 0, 0, 0},
    /* The engine has seven languages (its own LANGUAGE_NAMES table: English,
     * French, German, Spanish, Italian, Japanese, Russian). This is the one
     * the game starts in; its own settings menu can change it later. The
     * index passed to SandstormRenderer.nativeInit() is this row's. */
    {"display", "language", "en",
     "Starting language: en, fr, de, es, it, jp or ru. The game has no\n"
     "# Chinese; its own settings menu can still change this at run time.",
     CFG_CHOICE, "en,fr,de,es,it,jp,ru", &g_mc1_cfg.language, 0, 0, 0, 0},
    /* The engine's layout assumes 854x480; the port renders at that and lifts
     * the frame to the window. Off: the engine is told the window size, which
     * mis-scales the HUD on 720p (diagnostic switch, not a preference). */
    {"debug", "tex_fix", "true",
     "Upload workarounds for this driver: no mipmap filtering and RGBA4444 expanded to\n"
     "# RGBA8888. Off: the engine's textures as-is (the world then shows stripes).",
     CFG_BOOL, NULL, &g_mc1_cfg.tex_fix, 0, 0, 0, 0},
    {"debug", "model_fix", "true",
     "Render the 3D materials with their unit-0 texture only (the engine's multi-texture\n"
     "# COMBINE does not work on ES 1 here). Off: the engine's own materials, which\n"
     "# leave the models/weapon white on this driver.", CFG_BOOL, NULL, &g_mc1_cfg.model_fix,
     0, 0, 0, 0},
    {"debug", "gl_log", "false",
     "Log every distinct GL draw state, texture upload and material decision. Very\n"
     "# verbose and it costs frame time: turn it on only to file a bug report.", CFG_BOOL, NULL, &g_mc1_cfg.gl_log, 0, 0, 0, 0},
    {"display", "render_size", "854x480",
     "The resolution the game is told to lay its HUD out for. 854x480 is the size\n"
     "# this engine\'s layout assumes (the port scales the picture to the window);\n"
     "# 1280x720 lays the HUD out at the window\'s size (UI looks smaller, but\n"
     "# a few of the engine\'s own 2D elements are sized for 854 and mis-scale).",
     CFG_CHOICE, "854x480,1280x720", &g_mc1_cfg.render_size, 0, 0, 0, 0},
    {"display", "upscale", "true",
     "Render the game at its own 854x480 and scale it up to the window. Off:\n"
     "# the engine is told the window size (its HUD then mis-scales; diagnosis only).",
     CFG_BOOL, NULL, &g_mc1_cfg.upscale, 0, 0, 0, 0},
    CFG_ROW_BOOST("CPU at 1785 MHz while the game loads (frames over 50 ms), normal otherwise.",
                  &g_boost),
    CFG_ROW_GL_SELFTEST(NULL),
    {"debug", "boot_log_on_screen", "true",
     "Show the start-up log on the screen until the game's first frame.",
     CFG_BOOL, NULL, NULL, 0, 0, 0, 0},
    CFG_ROW_LOG_JNI("Write every Java call the game makes to debug.log (slow; for bug reports).",
                    NULL),
};

static void apply(void) {
  g_mc1_cfg.fps60 = g_fps_choice == 0;
  debugPrintf("[config] resolution %s, render %s, language %s, %d fps, look speed %.2f%s, "
              "touch %s, boost %s\n",
              rt_config_get("display", "resolution"), rt_config_get("display", "render_size"),
              rt_config_get("display", "language"),
              g_mc1_cfg.fps60 ? 60 : 30,
              (double)g_mc1_cfg.look_speed, g_mc1_cfg.invert_y ? " (inverted)" : "",
              g_mc1_cfg.touch ? "on" : "off", g_boost ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .migrate = NULL,
    .nmigrate = 0,
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
