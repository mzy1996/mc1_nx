/* mc1_main.c -- Modern Combat: Sandstorm on android32: from the player's APK
 * to the engine's frame loop.
 *
 * What the game's Java activity does on a phone, in the order this engine was
 * built to see it (the activity's own classes are the reference:
 * Sandstorm.nativeInit, SandstormRenderer.nativeInit/onDrawFrame):
 *
 *   System.loadLibrary("sandstorm")        -> the engine's constructors
 *   Sandstorm.nativeInit()                 -> caches its Java callback ids
 *   SandstormRenderer.nativeInit(5 ints)   -> appInit: Irrlicht device,
 *                                             Application::InitAndroid, Resume
 *   SandstormRenderer.nativeRender()       -> one engine frame, per frame
 *
 * The engine links no EGL and no ES 2: on Android the activity's
 * SandstormGLSurfaceView gave it a current OpenGL ES 1.1 context, and the port
 * makes that context itself before init (mc1_gl.c).
 *
 * MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <switch.h>

#include "dcr_boost.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "jni.h"
#include "port_config.h"
#include "rt_applet.h"
#include "rt_boot.h"
#include "rt_apkfind.h"
#include "rt_pad.h"
#include "rt_cfg.h"
#include "rt_window.h"
#include "so_util.h"
#include "util.h"

#include "mc1.h"

so_module g_mc1_mod;
static unsigned long g_lib_size; /* which engine build: 6965992 = the Xperia Play one */

/* ---------------------------------------------------------------- setup */
static const char *const k_libs[] = {MC1_LIB};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 1,
    .apk_requirement = "Modern Combat: Sandstorm for armeabi",
    .libs_p0 = 0,
    .libs_p1 = 150,
    .steps = NULL,
    .nsteps = 0,
};

const char *port_apk_help(void) {
  return "Copy an APK of your own Modern Combat: Sandstorm to /switch/" PORT_NAME "/\n"
         "(any name; it must contain " MC1_LIB " under lib/armeabi-v7a/ or\n"
         "lib/armeabi/), and the game's data to\n"
         "/switch/" PORT_NAME "/gameloft/games/sandstorm/sandstorm/\n"
         "(data_common.pak, data_scenes.pak, ..., gll_res.pak, HUD.swf, sfx/).";
}

const char *g_mc1_data_dir;
int g_mc1_screen_w = MC1_ENGINE_W, g_mc1_screen_h = MC1_ENGINE_H;

static int has_file(const char *dir, const char *name) {
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/%s/%s", dcr_game_root(), dir, name);
  return rt_file_size(path) > 0;
}

/* The data folder the engine reads. Two layouts are accepted: the files
 * straight in gameloft/games/sandstorm/ (where the engine's absolute paths
 * point) and one level deeper (how the data pack unpacks). The chosen folder
 * is what mc1_audio.c and mc1_jni.c resolve names against; mc1_path.c makes
 * the deep layout reachable for the engine's own opens either way. */
static void pick_data_dir(void) {
  static const char *const dirs[] = {"gameloft/games/sandstorm",
                                     "gameloft/games/sandstorm/sandstorm"};
  for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
    if (has_file(dirs[i], "data_common.pak") && has_file(dirs[i], "data_characters.pak") &&
        has_file(dirs[i], "gll_res.pak")) {
      g_mc1_data_dir = dirs[i];
      debugPrintf("[mc1] data: %s (%s)\n", g_mc1_data_dir,
                  i == 0 ? "flat layout" : "the data pack's inner folder");
      return;
    }
  }
  fatal_error("The game's data is missing or incomplete. It needs at least\n"
              "data_common.pak, data_characters.pak and gll_res.pak in one of:\n"
              "  %s/%s/\n  %s/%s/\n\n%s",
              dcr_game_root(), dirs[0], dcr_game_root(), dirs[1], port_apk_help());
}

int port_after_apk_find(void) { return 0; }

int port_load(const char *apk) {
  /* Whatever library an earlier run took out of a different APK goes first:
   * the setup below extracts the chosen APK's own copy. */
  dcr_setup_from_apk(apk);

  /* The GL context is made BEFORE the engine is loaded, so that the import
   * binder sees a live EGL/GLES context when it asks Mesa for the engine's 97
   * gl* entry points (eglGetProcAddress answers differently before a context
   * exists on some builds). On Android the context belongs to the Java
   * GLSurfaceView, so the engine never depends on being loaded first. */
  if (mc1_gl_init() != 0)
    fatal_error("The graphics could not start:\n%s\n\n(debug.log has the EGL details.)",
                mc1_gl_error());

  char path[DCR_PATH_MAX];
  rt_root_path(path, sizeof path, MC1_LIB);
  if (so_load(&g_mc1_mod, path, NULL, PORT_SO_REGION_BYTES) != 0)
    fatal_error("Could not load %s.", path);
  so_relocate(&g_mc1_mod);
  so_resolve(&g_mc1_mod, NULL, 0, 1);
  so_fix_kuser_helpers(&g_mc1_mod);
  /* The image is writable at its final addresses between these two calls;
   * after so_finalize the text and .rodata are read-only. No patch is applied
   * yet: the engine boots unmodified. */
  so_map_writable(&g_mc1_mod);
  so_finalize(&g_mc1_mod);

  g_lib_size = (unsigned long)rt_file_size(path);
  debugPrintf("[mc1] %s (%lu bytes) mapped at %p\n", MC1_LIB, g_lib_size,
              g_mc1_mod.load_virtbase);
  if (g_lib_size != MC1_LIB_SIZE_103)
    debugPrintf("[mc1] note: this is an engine build this port was not developed against "
                "(%lu bytes); it boots with the same entry points.\n", g_lib_size);
  return 0;
}

/* ---------------------------------------------------------------- symbols */
typedef void (*fn_void)(void *, void *);
typedef void (*fn_int)(void *, void *, int);
typedef void (*fn_int5)(void *, void *, int, int, int, int, int);

/* The engine's own globals, by name (this build exports them):
 *   Application::s_instance     the Application* the input goes to
 *   MenuManager::s_instance     the Flash menu manager (viewport, diagnostics)
 *   RenderFX::SetViewport       how the menu is told the window size
 *   mbAppRunning                the engine's "up and running" flag (a log line)
 *   mHasKeyboard                "the device has a hardware keyboard"
 */
static void **s_app_slot;
static void **s_menu_manager;
static void (*s_set_viewport)(void *, int, int, int, int);
static volatile int *s_app_running;
static volatile int *s_has_keyboard;

/* The engine's Java namespace. This build has one; the check below is also
 * what tells a wrong library apart. */
static const char *s_pfx = MC1_PFX;
static const char *s_pkg = "com/gameloft/android/GAND/GloftMCHP";

static char s_name[192];

static void *lookup(const char *prefix, const char *name) {
  snprintf(s_name, sizeof s_name, "%s%s", prefix, name);
  return (void *)so_try_find_addr_rx(&g_mc1_mod, s_name);
}

static void detect_prefix(void) {
  if (lookup(MC1_PFX, "Sandstorm_nativeInit")) {
    debugPrintf("[mc1] engine namespace %s\n", s_pfx);
    return;
  }
  fatal_error("%s has no Sandstorm_nativeInit under %s\n"
              "It is not a Modern Combat: Sandstorm build this port can run.",
              MC1_LIB, MC1_PFX);
}

static void *need(const char *name) {
  void *p = lookup(s_pfx, name);
  if (!p)
    fatal_error("%s has no %s%s: not a Modern Combat: Sandstorm build?", MC1_LIB, s_pfx, name);
  return p;
}

static void *try_(const char *name) {
  void *p = lookup(s_pfx, name);
  if (!p)
    debugPrintf("[mc1] no %s%s (optional)\n", s_pfx, name);
  return p;
}

static void resolve_engine_globals(void) {
  s_app_slot = (void **)so_try_find_addr_rx(&g_mc1_mod, "_ZN11Application10s_instanceE");
  s_menu_manager = (void **)so_try_find_addr_rx(&g_mc1_mod, "_ZN11MenuManager10s_instanceE");
  s_set_viewport =
      (void (*)(void *, int, int, int, int))so_try_find_addr_rx(&g_mc1_mod,
                                                                "_ZN8RenderFX11SetViewportEiiii");
  s_app_running = (volatile int *)so_try_find_addr_rx(&g_mc1_mod, "mbAppRunning");
  s_has_keyboard = (volatile int *)so_try_find_addr_rx(&g_mc1_mod, "mHasKeyboard");
  debugPrintf("[mc1] globals: s_instance %s, MenuManager %s, RenderFX::SetViewport %s, "
              "mbAppRunning %s\n",
              s_app_slot ? "by name" : "MISSING", s_menu_manager ? "by name" : "MISSING",
              s_set_viewport ? "by name" : "MISSING", s_app_running ? "by name" : "MISSING");
}

/* ------------------------------------------------------------- JNI side */
static JClass *jni_class_path(const char *pkg, const char *cls) {
  char name[192];
  snprintf(name, sizeof name, "%s/%s", pkg, cls);
  return jni_class(name);
}

static void *need_cls(JClass *c, const char *what) {
  if (!c || !c->obj)
    fatal_error("The JNI class %s for this game could not be created.", what);
  return c->obj;
}

/* ------------------------------------------------------------------- run */
static Mc1Engine g_eng;
static int g_ready_logged;

void port_run(void) {
  jni_init();

  /* The classes the engine's natives belong to (the names are the JNI
   * symbols' own: Java_com_gameloft_android_GAND_GloftMCHP_<Class>_<method>).
   * They are real JNI class objects: the engine takes the jclass it is handed
   * and caches its static method ids from it. */
  JClass *sandstorm_cls = jni_class_path(s_pkg, "Sandstorm");
  JClass *renderer_cls = jni_class_path(s_pkg, "SandstormRenderer");
  JClass *view_cls = jni_class_path(s_pkg, "SandstormGLSurfaceView");
  JClass *media_cls = jni_class_path(s_pkg, "GLMediaPlayer");
  JClass *res_cls = jni_class_path(s_pkg, "GLResLoader");
  void *sandstorm = need_cls(sandstorm_cls, "Sandstorm");
  void *renderer = need_cls(renderer_cls, "SandstormRenderer");
  void *view = need_cls(view_cls, "SandstormGLSurfaceView");
  void *media = need_cls(media_cls, "GLMediaPlayer");
  void *res = need_cls(res_cls, "GLResLoader");
  debugPrintf("[mc1] JNI classes ready\n");

  /* System.loadLibrary: the engine's own static constructors, before any
   * context exists -- exactly as on Android. */
  debugPrintf("[mc1] running the engine's constructors\n");
  so_execute_init_array(&g_mc1_mod);
  debugPrintf("[mc1] constructors done\n");

  resolve_engine_globals();
  detect_prefix();
  pick_data_dir();

  /* The engine is told its own design surface (854x480): that is the space
   * its HUD/Flash layout assumes, and mc1_scale.c lifts the result to the
   * window. The window itself is config.ini's resolution. */
  {
    int ww = 0, wh = 0;
    dcr_window_size(&ww, &wh);
    if (ww <= 0)
      ww = 1280;
    if (wh <= 0)
      wh = 720;
    /* [display] render_size: 854x480 (the size this engine's HUD layout
     * assumes, lifted to the window here) or 1280x720 (the HUD laid out at
     * the window's own size; the reference port offers the same choice). */
    const int native_size = g_mc1_cfg.render_size == 1 || !g_mc1_cfg.upscale;
    if (native_size) {
      g_mc1_screen_w = ww;
      g_mc1_screen_h = wh;
    } else {
      g_mc1_screen_w = MC1_ENGINE_W;
      g_mc1_screen_h = MC1_ENGINE_H;
    }
    g_mc1_hud_w = g_mc1_screen_w;
    g_mc1_hud_h = g_mc1_screen_h;
    debugPrintf("[mc1] engine surface %dx%d, window %dx%d, lift %s\n", g_mc1_screen_w,
                g_mc1_screen_h, ww, wh, native_size ? "off (native)" : "on");
  }

  /* The Gameloft logo / intro, played by the port itself: the engine has no
   * video decoder (on Android the Java MediaPlayer played logo.mp4). Same
   * solution as MC2BP_NX: tools/make_intro.py turns the player's own video
   * into logo.mjpeg, mc1_intro.c plays it here, before the engine starts. */
  mc1_intro_play();
  /* The intro draws the whole window itself and leaves the lift suspended; put
   * it back the way the config asks (off also when upscale=false). */
  mc1_scale_suspend(g_mc1_screen_w == g_mc1_hud_w && g_mc1_screen_w != MC1_ENGINE_W ? 1 : 0);

  /* The Java-side entry points, in the order the game's
   * SandstormRenderer.onSurfaceCreated() calls them (read out of
   * classes.dex):
   *
   *   nativeGetJNIEnv()                 env for the Java callbacks
   *   GLResLoader.init()                -> nativeInit(0)
   *   GLMediaPlayer.init()              -> nativeGetTotalSounds(),
   *                                        nativeGetTotalSoundsOfSameInstance(),
   *                                        then init(w,h) -> nativeInit()
   *   Sandstorm.nativeInit()            caches every Java method id
   *   SandstormRenderer.nativeInit(m_bEnableKeyboard, 1, w, h, language)
   *
   * The five ints are (hardware keyboard present, 1, surface width, surface
   * height, language index). No keyboard: the game then keeps its on-screen
   * touch controls, which is what this port drives. */
  fn_void get_env = (fn_void)need("SandstormRenderer_nativeGetJNIEnv");
  fn_int res_init = (fn_int)need("GLResLoader_nativeInit");
  fn_void total_sounds = (fn_void)need("GLMediaPlayer_nativeGetTotalSounds");
  fn_void total_same = (fn_void)need("GLMediaPlayer_nativeGetTotalSoundsOfSameInstance");
  fn_void media_init = (fn_void)need("GLMediaPlayer_nativeInit");
  fn_void sandstorm_init = (fn_void)need("Sandstorm_nativeInit");
  fn_int5 renderer_init = (fn_int5)need("SandstormRenderer_nativeInit");
  fn_void render = (fn_void)need("SandstormRenderer_nativeRender");
  fn_void view_resume = (fn_void)try_("SandstormGLSurfaceView_nativeResume");
  fn_void view_pause = (fn_void)try_("SandstormGLSurfaceView_nativePause");
  fn_void native_resize = (fn_void)try_("SandstormRenderer_nativeResize");

  debugPrintf("[mc1] SandstormRenderer.nativeGetJNIEnv\n");
  get_env(g_jni_env, renderer);
  debugPrintf("[mc1] GLResLoader.nativeInit(0)\n");
  res_init(g_jni_env, res, 0);
  debugPrintf("[mc1] GLMediaPlayer.nativeGetTotalSounds / OfSameInstance\n");
  total_sounds(g_jni_env, media);
  total_same(g_jni_env, media);
  debugPrintf("[mc1] GLMediaPlayer.nativeInit\n");
  media_init(g_jni_env, media);
  debugPrintf("[mc1] Sandstorm.nativeInit (Java callback ids)\n");
  sandstorm_init(g_jni_env, sandstorm);

  /* SandstormRenderer.nativeInit(int, int, int, int, int):
   *   a0 says the device has a hardware keyboard (only when > 1 the engine
   *   stores a1 in mHasKeyboard); a1 is the literal 1 from the Java source;
   *   a2/a3 are the surface size; a4 is the language index (0 = English). */
  const int has_keyboard = 0;
  const int language = g_mc1_cfg.language >= 0 && g_mc1_cfg.language <= 6 ? g_mc1_cfg.language : 0;
  debugPrintf("[mc1] SandstormRenderer.nativeInit(%d, %d, %d, %d, %d) [language %s]\n", has_keyboard, 1,
              g_mc1_screen_w, g_mc1_screen_h, language,
              rt_config_get("display", "language"));
  renderer_init(g_jni_env, renderer, has_keyboard, 1, g_mc1_screen_w, g_mc1_screen_h, language);
  debugPrintf("[mc1] engine init done\n");
  /* What the engine believes the surface is, and the layout scale it derived
   * from it (Application::GetViewPortWidth/Height; +0x88 is width/854, the
   * HUD design width, computed in InitAndroid). These three numbers are the
   * first thing to look at if the HUD or the Flash menu sits off-centre. */
  if (s_app_slot && *s_app_slot) {
    typedef int (*get_int_fn)(void *);
    get_int_fn vw = (get_int_fn)so_try_find_addr_rx(&g_mc1_mod, "_ZN11Application16GetViewPortWidthEv");
    get_int_fn vh = (get_int_fn)so_try_find_addr_rx(&g_mc1_mod, "_ZN11Application17GetViewPortHeightEv");
    if (vw && vh)
      debugPrintf("[mc1] engine viewport %dx%d, layout scale %.4f\n", vw(*s_app_slot),
                  vh(*s_app_slot), (double)*(float *)((char *)*s_app_slot + 0x88));
  }
  if (native_resize) {
    debugPrintf("[mc1] SandstormRenderer.nativeResize(%d, %d)\n", g_mc1_screen_w, g_mc1_screen_h);
    native_resize(g_jni_env, renderer);
  }
  if (view_resume) {
    debugPrintf("[mc1] SandstormGLSurfaceView.nativeResume\n");
    view_resume(g_jni_env, view);
  }
  debugPrintf("[mc1] resumed, frame loop\n");

  g_eng.env = g_jni_env;
  g_eng.cls = sandstorm;
  g_eng.app = s_app_slot ? *s_app_slot : NULL;
  g_eng.touch_press = (void (*)(void *, void *, int, int, int))need("Sandstorm_nativeTouchPressed");
  g_eng.touch_move = (void (*)(void *, void *, int, int, int))need("Sandstorm_nativeTouchMoved");
  g_eng.touch_release =
      (void (*)(void *, void *, int, int, int))need("Sandstorm_nativeTouchReleased");
  g_eng.key_down = (void (*)(void *, void *, int))try_("Sandstorm_nativeSetOnKeyDown");
  g_eng.key_up = (void (*)(void *, void *, int))try_("Sandstorm_nativeSetOnKeyUp");
  mc1_input_init();

  uint64_t frame = 0;
  while (!rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000LL);
      continue;
    }
    dcr_boost_frame_begin();
    g_eng.app = s_app_slot ? *s_app_slot : NULL;
    mc1_input_poll(&g_eng);
    u64 t0 = armGetSystemTick();
    render(g_jni_env, renderer);
    u64 dt_us = armTicksToNs(armGetSystemTick() - t0) / 1000ull;
    mc1_gl_swap();
    dcr_boost_frame_end(++frame);
    if (frame <= 5 || dt_us > 2000000ull)
      debugPrintf("[mc1] frame %llu: render %llu us\n", (unsigned long long)frame,
                  (unsigned long long)dt_us);
    /* A heartbeat every 10 s of wall time: a log that stops getting these is
     * frozen, one that keeps getting them is merely slow. */
    static u64 hb_last;
    static u64 hb_frames;
    u64 now_ticks = armGetSystemTick();
    if (!hb_last) {
      hb_last = now_ticks;
      hb_frames = frame;
    } else if (armTicksToNs(now_ticks - hb_last) >= 10000000000ull) {
      double secs = (double)armTicksToNs(now_ticks - hb_last) / 1e9;
      u64 done = frame - hb_frames;
      debugPrintf("[mc1] %llu frames, %.1f fps, app %s\n", (unsigned long long)frame,
                  secs > 0.0 ? (double)done / secs : 0.0,
                  (s_app_running && *s_app_running) ? "running" : "not running yet");
      mc1_audio_stats();
      hb_last = now_ticks;
      hb_frames = frame;
    }
    if (s_app_running && *s_app_running && !g_ready_logged) {
      g_ready_logged = 1;
      debugPrintf("[mc1] the engine reports its app loop running at frame %llu\n",
                  (unsigned long long)frame);
    }
    if (frame == 1)
      debugPrintf("[mc1] first frame presented\n");
  }
  rt_applet_stop();
  /* surfaceDestroyed -> nativeDestroy: the engine's own teardown (it flushes
   * its save/config files there). */
  {
    fn_void destroy = (fn_void)lookup(s_pfx, "SandstormRenderer_nativeDestroy");
    if (destroy)
      destroy(g_jni_env, renderer);
  }
  debugPrintf("[mc1] exit after %llu frames\n", (unsigned long long)frame);
  log_flush_ring();
  (void)view_pause;
  (void)s_has_keyboard;
  (void)s_menu_manager;
  (void)s_set_viewport;
  (void)g_lib_size;
}

/* ---------------------------------------------------------------- focus */
void port_focus_lost(void) {
  if (g_eng.env && g_eng.cls) {
    fn_void pause = (fn_void)lookup(s_pfx, "SandstormGLSurfaceView_nativePause");
    if (pause)
      pause(g_jni_env, g_eng.cls);
  }
}

void port_focus_gained(void) {
  fn_void resume = (fn_void)lookup(s_pfx, "SandstormGLSurfaceView_nativeResume");
  if (resume && g_eng.cls)
    resume(g_jni_env, g_eng.cls);
}

