/* mc1.h -- what the port's files share. MIT. */
#ifndef MC1_H
#define MC1_H
#include <stdint.h>

#include "so_util.h"

extern so_module g_mc1_mod;

/* mc1_main.c: the data folder the engine reads, relative to the game root
 * ("gameloft/games/sandstorm"). NULL before port_run picks it. mc1_audio.c and
 * mc1_jni.c resolve file names against it. */
extern const char *g_mc1_data_dir;

/* The surface the ENGINE is told about: its own design size (FWVGA
 * 854x480). The window is 720p/1080p; mc1_scale.c lifts the engine's frame
 * to it. Everything that talks to the engine -- touch coordinates, getWidth/
 * getHeight, nativeInit -- uses this space. */
#define MC1_ENGINE_W 854
#define MC1_ENGINE_H 480

/* mc1_main.c: the size above (kept as variables for the log lines). */
extern int g_mc1_screen_w, g_mc1_screen_h;

/* The engine's own entry points, resolved from the module (mc1_main.c) and
 * used by the input layer. Pointers may be NULL (the engine's private data
 * symbols are not exported by every build): every use checks.
 *
 * The engine is the same "sandstorm" engine family as Modern Combat 2, but its
 * Irrlicht age shows: the touch screen takes position2d<s16>, not floats, and
 * the application methods are androidTouchPress/Moved/Released (the JNI
 * natives the Java activity calls, which the port calls the same way). */
typedef struct Mc1Engine {
  void *app;                                   /* Application* (s_instance) */
  void (*touch_press)(void *env, void *cls, int x, int y, int id);
  void (*touch_move)(void *env, void *cls, int x, int y, int id);
  void (*touch_release)(void *env, void *cls, int x, int y, int id);
  void (*key_down)(void *env, void *cls, int code);
  void (*key_up)(void *env, void *cls, int code);
  volatile int *touch_enabled;                 /* isEnableTouch, if exported */
  void *env;                                   /* JNIEnv* and the jclass the */
  void *cls;                                   /* natives are called with */
} Mc1Engine;

/* mc1_scale.c: the engine's 854x480 frame lifted to the window on every
 * present, and the switch that steps aside while the intro draws the whole
 * window itself. */
void mc1_scale_present(void);
void mc1_scale_suspend(int on);

/* mc1_gl.c: the EGL window + GLES 1.1 context the game's GLSurfaceView would
 * make (libsandstorm.so links no EGL at all). */
/* mc1_gl.c: locate the HUD's orange interaction icon in the last frame
 * (design coordinates). 0: found, -1: not on screen. */
int mc1_gl_find_orange(int *ox, int *oy);

/* mc1_gl_oes.c: log the next N draws with their full state (aim-down-sights
 * diagnosis: the white overlay shows up as extra/mis-stated draws). */
void mc1_gl_trace(int draws);

/* mc1_gl.c: frame boundary counter for the trace lines. */
void mc1_gl_frame_tick(void);


int mc1_gl_init(void);
void mc1_gl_swap(void);
void mc1_gl_set_interval(int interval);
void mc1_gl_capture(void);
const char *mc1_gl_error(void);
/* The rendering size the context was made with. */
void mc1_gl_size(int *w, int *h);

/* mc1_intro.c: the logo/intro movie, played before the engine starts (the
 * engine asks Java's MediaPlayer for it; the port has no decoder, so this is
 * the port's own player over an MJPEG the player converts). */
int mc1_intro_play(void);

/* mc1_input.c: controllers, the touch screen and the sticks -> the engine. */
void mc1_input_init(void);
void mc1_input_poll(Mc1Engine *eng);

/* mc1_path.c: the data folder the engine expects vs. the one on the card. */
const char *mc1_fix_data_path(const char *real, char *out, size_t cap);
int mc1_data_files_present(const char *dir);

/* mc1_config.c: config.ini. */
typedef struct {
  int fps60;        /* 1: 60 fps, 0: 30 */
  float look_speed; /* right stick multiplier */
  int invert_y;     /* right stick Y inverted */
  int touch;        /* touch screen passed to the game */
  int upscale;      /* 1: engine at 854x480 lifted to the window; 0: engine at the window size */
  int render_size;  /* 0: 854x480 (upscaled), 1: 1280x720 (native, like the reference port) */
  int gl_log;       /* verbose GL draw/texture diagnostics (bring-up only) */
  int model_fix;    /* 1: single-texture fix for the 3D materials; 0: engine as-is */
  int tex_fix;      /* 1: mipmap + RGBA4444 upload workarounds; 0: engine as-is */
  int language;     /* 0 en, 1 fr, 2 de, 3 es, 4 it, 5 jp, 6 ru */
} Mc1Config;
extern Mc1Config g_mc1_cfg;
extern int g_mc1_hud_w, g_mc1_hud_h;

void mc1_audio_stats(void);

#endif /* MC1_H */
