/* mc1_jni.c -- the Java side of Modern Combat: Sandstorm, answered in C.
 *
 * The engine walks the Java calls it makes through method IDs it caches at
 * load: it never calls FindClass (its library holds no class-name string), so
 * the jclass handed to each native is what it takes its GetStaticMethodIDs
 * from. This file answers those calls by NAME through the runtime's
 * port_jni_invoke hook, which sees every call before the handler tables --
 * the same approach as the Modern Combat 2 port, whose engine is the same
 * Gameloft "sandstorm" family, and as the Vita ports' FalsoJNI tables.
 *
 * The names and signatures are the engine's own: the .rodata block at file
 * offset 0x40ccf8 of libsandstorm.so holds them all (sendAppToBackground,
 * getHostName, useAtc, IsDemo, loadSound, playSound, getResourceFull,
 * getResourceBytes, getResourceLength, getSoundRaw, ...).
 *
 * Differences from the Modern Combat 2 port, on purpose:
 *   - the resource API is answered for real (getResourceFull/Bytes/Length read
 *     the file the Java side would have read out of the APK's assets or the
 *     data folder), because this engine asks Java for some of them;
 *   - the platform answers are the Xperia Play's (the device the game was
 *     bundled with), and useAtc() says 0: Mesa has no ATC texture format, so
 *     the engine is told the device has none and takes its own decode path;
 *   - the audio methods never carry a file name (this engine registers ids
 *     with registerSoundFile or loads by id), so the mixer resolves names the
 *     engine registered and otherwise stays silent.
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dcr_path.h"
#include "dcr_setup.h"
#include "dcr_time.h"
#include "jni.h"
#include "mc1_jni_args.h"
#include "port_config.h"
#include "util.h"

/* mc1_main.c: the rendering size and the size the Flash stage is told. */
extern int g_mc1_screen_w, g_mc1_screen_h;
extern int g_mc1_hud_w, g_mc1_hud_h;
/* mc1_main.c: the data folder the port picked, relative to the game root. */
extern const char *g_mc1_data_dir;

/* The device the engine is told it runs on: the Xperia Play (Sony Ericsson
 * R800i, Android 2.3.4), the phone this APK shipped with. */
#define MC1_DEVICE_MODEL "sony ericsson_R800i"
#define MC1_ANDROID_RELEASE "2.3.4"
#define MC1_BUILD_ID "GL_00"
#define MC1_COUNTRY "US"
#define MC1_HOST_NAME "localhost"

/* ============================================================== strings
 * Strings handed to the game must outlive the call: the engine does
 *   chars = GetStringUTFChars(s); DeleteLocalRef(s); ... use chars ...
 * which is fine on Android (the chars are a copy), but here the runtime's
 * GetStringUTFChars returns the string's own buffer and DeleteLocalRef frees
 * it. Every answer is one of a handful of fixed strings, so they are kept. */
static volatile int g_str_lock;

static void lock_strs(void) {
  while (__atomic_exchange_n(&g_str_lock, 1, __ATOMIC_ACQUIRE)) {
  }
}

static void unlock_strs(void) { __atomic_store_n(&g_str_lock, 0, __ATOMIC_RELEASE); }

static jvalue ret_str(const char *s) {
  static struct {
    char *val;
    JObj *o;
  } cache[32];
  static int n;
  if (!s)
    return jv_l(NULL);
  lock_strs();
  for (int i = 0; i < n; i++)
    if (!strcmp(cache[i].val, s)) {
      JObj *o = cache[i].o;
      unlock_strs();
      return jv_l(o);
    }
  JObj *o = jni_str(s);
  if (o) {
    o->immortal = 1;
    if (n < (int)(sizeof cache / sizeof cache[0])) {
      char *copy = strdup(s);
      if (copy) {
        cache[n].val = copy;
        cache[n].o = o;
        n++;
      }
    }
  }
  unlock_strs();
  return jv_l(o);
}

/* A byte[] the engine may keep: the same immortality rules as strings (it
 * reads the bytes after DeleteLocalRef). */
static JObj *bytes_of(const void *p, int n) {
  if (n < 0)
    n = 0;
  JObj *o = jni_array('B', n);
  if (!o)
    return NULL;
  if (n > 0 && p)
    memcpy(o->a.data, p, (size_t)n);
  return o;
}

static jvalue ret_bytes(const void *p, int n) { return jv_l(bytes_of(p, n)); }

/* ============================================================== arguments
 * The runtime marshals arguments by signature, so a handler that reads a[3]
 * of a two-argument call would read past the array. These helpers count the
 * signature's parameters first and answer a default when the engine called
 * the method with fewer arguments than expected. */
static jint arg_i(const jvalue *a, const JMethod *m, int i, jint dflt) {
  if (!a || i < 0 || i >= sig_argc(m->sig))
    return dflt;
  char t = arg_type_at(m->sig, i);
  if (t != 'I' && t != 'S' && t != 'B' && t != 'Z' && t != 'C')
    return dflt;
  return a[i].i;
}

static jdouble arg_d(const jvalue *a, const JMethod *m, int i, jdouble dflt) {
  if (!a || i < 0 || i >= sig_argc(m->sig))
    return dflt;
  char t = arg_type_at(m->sig, i);
  if (t != 'F' && t != 'D')
    return dflt;
  return t == 'D' ? a[i].d : (jdouble)a[i].f;
}

static const char *arg_s(const jvalue *a, const JMethod *m, int i) {
  if (!a || i < 0 || i >= sig_argc(m->sig))
    return "";
  if (arg_type_at(m->sig, i) != 'L')
    return "";
  return jni_utf(a[i].l);
}

/* A placeholder object of the method's own return class, else of its class. */
static jvalue ret_obj_of(const JMethod *m, const char *fallback_cls) {
  const char *r = strchr(m->sig, ')');
  if (r && r[1] == 'L') {
    char cls[112];
    const char *b = r + 2, *e = strchr(b, ';');
    size_t n = e ? (size_t)(e - b) : strlen(b);
    if (n >= sizeof cls)
      n = sizeof cls - 1;
    memcpy(cls, b, n);
    cls[n] = 0;
    if (!strcmp(cls, "java/lang/String"))
      return ret_str("");
    if (!strcmp(cls, "java/lang/Object") && fallback_cls)
      return jv_l(jni_singleton(fallback_cls));
    return jv_l(jni_singleton(cls));
  }
  if (r && r[1] == '[')
    return ret_bytes(NULL, 0);
  return jv_l(jni_singleton(fallback_cls ? fallback_cls : m->cls->name));
}

/* ============================================================ resources
 * GLResLoader's Java side reads a resource the engine names (from the APK's
 * assets on a phone, from the data folder here) and hands back the bytes.
 * Names arrive both as "data/Res.array" and as absolute Android paths. */
static int resource_path(const char *name, char *out, size_t cap) {
  if (!name || !name[0])
    return -1;

  if (name[0] == '/') {
    char tmp[DCR_PATH_MAX];
    const char *t = dcr_translate_path(name, tmp, sizeof tmp);
    if (rt_file_size(t) > 0) {
      snprintf(out, cap, "%s", t);
      return 0;
    }
  }

  static const char *const forms[] = {
      "%s/%s/%s",          /* <root>/<data dir>/<name> */
      "%s/%s/sandstorm/%s",/* <root>/<data dir>/sandstorm/<name> (the deep layout) */
      "%s/%s/data/%s",     /* <root>/<data dir>/data/<name> */
      "%s/%s",             /* <root>/<name> */
  };
  static char buf[DCR_PATH_MAX];
  for (unsigned i = 0; i < sizeof forms / sizeof forms[0]; i++) {
    if (i == 3)
      snprintf(buf, sizeof buf, forms[i], dcr_game_root(), name);
    else
      snprintf(buf, sizeof buf, forms[i], dcr_game_root(),
               g_mc1_data_dir ? g_mc1_data_dir : "gameloft/games/sandstorm", name);
    if (rt_file_size(buf) > 0) {
      snprintf(out, cap, "%s", buf);
      return 0;
    }
  }
  return -1;
}

/* The whole file (or its [off, off+len) slice) as a new byte[]. */
static JObj *read_resource(const char *name, int off, int len) {
  char path[DCR_PATH_MAX];
  if (resource_path(name, path, sizeof path) != 0) {
    if (g_jni_log)
      debugPrintf("[jni] resource %s: not found\n", name ? name : "(null)");
    return bytes_of(NULL, 0);
  }
  long size = rt_file_size(path);
  if (size <= 0)
    return bytes_of(NULL, 0);
  if (off < 0)
    off = 0;
  if (len < 0 || (long)off + len > size)
    len = (int)(size - off);
  if (len < 0)
    len = 0;
  FILE *f = fopen(path, "rb");
  if (!f)
    return bytes_of(NULL, 0);
  unsigned char *buf = malloc((size_t)len ? (size_t)len : 1);
  if (!buf) {
    fclose(f);
    return bytes_of(NULL, 0);
  }
  if (fseek(f, off, SEEK_SET) != 0 || fread(buf, 1, (size_t)len, f) != (size_t)len) {
    free(buf);
    fclose(f);
    return bytes_of(NULL, 0);
  }
  fclose(f);
  JObj *o = bytes_of(buf, len);
  free(buf);
  if (g_jni_log)
    debugPrintf("[jni] resource %s: %s [%d, %d) -> %d bytes\n", name, path, off, off + len, len);
  return o;
}

/* ============================================================== audio
 * The engine's audio is the GLMediaPlayer Java API: load/play/stop by id.
 * Those calls land here; the mixer behind them is a set of WEAK hooks, so
 * this file links and behaves sensibly before mc1_audio.c exists. */
#define MC1_AUDIO_IDS 2048

extern void mc1_audio_load_music(int id, const char *name) __attribute__((weak));
extern void mc1_audio_load_sound(int id, const char *name) __attribute__((weak));
extern void mc1_audio_play_music(int id, int loop) __attribute__((weak));
extern void mc1_audio_play_sound(int id, int loop, const char *fallback_name,
                                 float volume) __attribute__((weak));
extern void mc1_audio_pause_music(int id) __attribute__((weak));
extern void mc1_audio_resume_music(int id) __attribute__((weak));
extern void mc1_audio_stop_music(int id) __attribute__((weak));
extern void mc1_audio_pause_sound(int id) __attribute__((weak));
extern void mc1_audio_resume_sound(int id) __attribute__((weak));
extern void mc1_audio_stop_sound(int id) __attribute__((weak));
extern void mc1_audio_pause_all(void) __attribute__((weak));
extern void mc1_audio_resume_all(void) __attribute__((weak));
extern void mc1_audio_stop_all(void) __attribute__((weak));
extern void mc1_audio_set_volume(int id, float volume) __attribute__((weak));
extern void mc1_audio_unload_music(int id) __attribute__((weak));
extern void mc1_audio_unload_sound(int id) __attribute__((weak));
extern void mc1_audio_reset_sound(int id) __attribute__((weak));
extern int mc1_audio_is_sound_loaded(int id) __attribute__((weak));
extern int mc1_audio_is_music_playing(int id) __attribute__((weak));
extern int mc1_audio_is_sound_playing(int id) __attribute__((weak));
extern int mc1_audio_get_music_duration(int id) __attribute__((weak));
extern int mc1_audio_get_sound_duration(int id) __attribute__((weak));
/* registerSoundFile only records the path; the mixer decodes on first use. */
extern void mc1_audio_register_name(int id, const char *name) __attribute__((weak));

static uint8_t g_loaded[MC1_AUDIO_IDS / 8];
static uint8_t g_snd_playing[MC1_AUDIO_IDS / 8];
static int g_music_id = -1;
static int g_music_playing;
static int g_music_paused;

static int id_ok(int id) { return id >= 0 && id < MC1_AUDIO_IDS; }
static int bit_get(const uint8_t *m, int id) { return (m[id >> 3] >> (id & 7)) & 1; }
static void bit_set(uint8_t *m, int id, int v) {
  if (v)
    m[id >> 3] |= (uint8_t)(1u << (id & 7));
  else
    m[id >> 3] &= (uint8_t)~(1u << (id & 7));
}
static int bits_any(const uint8_t *m) {
  for (unsigned i = 0; i < MC1_AUDIO_IDS / 8; i++)
    if (m[i])
      return 1;
  return 0;
}
static void bits_clear(uint8_t *m) { memset(m, 0, MC1_AUDIO_IDS / 8); }

static int music_playing(int id) {
  if (mc1_audio_is_music_playing && mc1_audio_is_music_playing(id))
    return 1;
  if (!g_music_playing || g_music_paused)
    return 0;
  return id_ok(id) ? g_music_id == id : 1;
}

static int sound_playing(int id) {
  if (mc1_audio_is_sound_playing && mc1_audio_is_sound_playing(id))
    return 1;
  return id_ok(id) ? bit_get(g_snd_playing, id) : bits_any(g_snd_playing);
}

static int sound_loaded(int id) {
  if (mc1_audio_is_sound_loaded && mc1_audio_is_sound_loaded(id))
    return 1;
  return id_ok(id) ? bit_get(g_loaded, id) : bits_any(g_loaded);
}

/* ============================================================== handlers
 * Every handler is a JNI_H_DECL, i.e. (JObj *self, const jvalue *a,
 * const JMethod *m). */

/* ---- strings ---------------------------------------------------------- */
static JNI_H_DECL(h_sd_path) { return ret_str(MC1_SD_PATH); }
static JNI_H_DECL(h_package) { return ret_str(PORT_PACKAGE); }
static JNI_H_DECL(h_country) { return ret_str(MC1_COUNTRY); }
static JNI_H_DECL(h_empty_str) { return ret_str(""); }
static JNI_H_DECL(h_device_model) { return ret_str(MC1_DEVICE_MODEL); }
static JNI_H_DECL(h_android_release) { return ret_str(MC1_ANDROID_RELEASE); }
static JNI_H_DECL(h_host_name) { return ret_bytes(MC1_HOST_NAME, (int)strlen(MC1_HOST_NAME)); }

/* ---- objects ---------------------------------------------------------- */
static JNI_H_DECL(h_object) { return ret_obj_of(m, NULL); }

/* ---- values ----------------------------------------------------------- */
/* The Flash HUD lays itself out from these. The screen size keeps the
 * engine's own scaling in one step; the values are the same ones the engine
 * is given in SandstormRenderer.nativeInit(). */
static JNI_H_DECL(h_width) { return jv_i(g_mc1_hud_w); }
static JNI_H_DECL(h_height) { return jv_i(g_mc1_hud_h); }
static JNI_H_DECL(h_manufacture) { return jv_i(4); }

/* Wall clock for the engine's timers (a Java System.currentTimeMillis()
 * stand-in): the monotonic clock leaves out suspensions. */
static JNI_H_DECL(h_current_time) { return jv_j((jlong)(dcr_monotonic_ns() / 1000000ULL)); }

/* ---- saving ----------------------------------------------------------- */
static JNI_H_DECL(h_write_file) {
  if (g_jni_log)
    debugPrintf("[jni] WriteFile(\"%s\") -> true (not written)\n", arg_s(a, m, 0));
  return jv_z(1);
}

/* ---- the activity ----------------------------------------------------- */
static JNI_H_DECL(h_exit) {
  debugPrintf("[jni] %s: the game asked to leave (kept running, as the Vita port)\n", m->name);
  return jv_none();
}

/* useAtc(): "does this device have Adreno's ATC texture compression?". Mesa
 * has no ATC (and the engine has its own decoder for the Adreno data set), so
 * the answer is no. */
static JNI_H_DECL(h_use_atc) { return jv_i(0); }

/* ---- resources -------------------------------------------------------- */
/* getResourceFull(String) / getResourceFull(int) / getRawResource(int, Context):
 * the byte[] the Java side would have read out of the APK's assets. The
 * by-id forms are answered empty: this engine names the resource it wants. */
static JNI_H_DECL(h_resource_full) {
  if (arg_type_at(m->sig, 0) == 'L')
    return jv_l(read_resource(arg_s(a, m, 0), 0, -1));
  return jv_l(bytes_of(NULL, 0));
}

static JNI_H_DECL(h_resource_bytes) {
  const char *name = arg_s(a, m, 0);
  const int off = arg_i(a, m, 1, 0);
  const int len = arg_i(a, m, 2, -1);
  return jv_l(read_resource(name, off, len));
}

static JNI_H_DECL(h_resource_length) {
  char path[DCR_PATH_MAX];
  if (arg_type_at(m->sig, 0) == 'L' && resource_path(arg_s(a, m, 0), path, sizeof path) == 0) {
    long n = rt_file_size(path);
    return jv_i(n > 0 ? (jint)n : 0);
  }
  return jv_i(0);
}

/* getSoundRaw(int): the raw sound pool data for an id. The engine names its
 * files through loadSound/registerSoundFile instead, so an empty array. */
static JNI_H_DECL(h_sound_raw) { return jv_l(bytes_of(NULL, 0)); }

/* ---- audio: loading --------------------------------------------------- */
/* The engine's audio signatures (classes.dex, GLMediaPlayer):
 *   loadSound(I)V  loadMusic(I)V  registerSoundFile(I, String)V
 *   playSound(I F F)V  playSoundAsync(I F)V  playMusic(I F I)V
 *   setVolume(F)V  setVolumeMusic(F)V  setPitch(I I F)V
 *   isSoundLoaded(I I)I  isMusicLoaded(I)I  (both -1 = loaded, 0 = not)
 * The file name comes from registerSoundFile, as in the Java class. */
static int arg_first_i(const jvalue *a, const JMethod *m) {
  int i = arg_index_of(m->sig, 'I');
  return (a && i >= 0) ? (int)a[i].i : -1;
}

static const char *arg_first_s(const jvalue *a, const JMethod *m) {
  int i = arg_index_of(m->sig, 'L');
  return (a && i >= 0) ? jni_utf(a[i].l) : "";
}

static JNI_H_DECL(h_register_sound) {
  const int id = arg_i(a, m, 0, -1);
  const char *name = arg_s(a, m, 1);
  if (mc1_audio_register_name)
    mc1_audio_register_name(id, name); /* decode on the first load/play */
  if (id_ok(id))
    bit_set(g_loaded, id, 1);
  if (g_jni_log)
    debugPrintf("[jni] registerSoundFile(%d, \"%s\")\n", id, name);
  return jv_none();
}

static JNI_H_DECL(h_load_music) {
  const int id = arg_first_i(a, m);
  const char *name = arg_first_s(a, m);
  if (mc1_audio_load_music)
    mc1_audio_load_music(id, name);
  if (g_jni_log)
    debugPrintf("[jni] loadMusic(%d)\n", id);
  return jv_none();
}

static JNI_H_DECL(h_load_sound) {
  const int id = arg_first_i(a, m);
  if (mc1_audio_load_sound)
    mc1_audio_load_sound(id, NULL);
  if (id_ok(id))
    bit_set(g_loaded, id, 1);
  if (g_jni_log)
    debugPrintf("[jni] loadSound(%d)\n", id);
  return jv_none();
}

/* ---- audio: playing --------------------------------------------------- */
static JNI_H_DECL(h_play_music) {
  const int id = arg_i(a, m, 0, -1);
  const jdouble vol = arg_d(a, m, 1, 1.0);
  const int loop = arg_i(a, m, 2, 0);
  if (mc1_audio_play_music)
    mc1_audio_play_music(id, loop);
  if (mc1_audio_set_volume)
    mc1_audio_set_volume(id, (float)vol);
  if (id_ok(id)) {
    g_music_id = id;
    g_music_playing = 1;
    g_music_paused = 0;
  }
  if (g_jni_log)
    debugPrintf("[jni] playMusic(%d, vol %.2f, loop %d)\n", id, vol, loop);
  return jv_none();
}

static JNI_H_DECL(h_play_sound) {
  const int id = arg_i(a, m, 0, -1);
  const jdouble vol = arg_d(a, m, 1, 1.0);
  if (mc1_audio_play_sound)
    mc1_audio_play_sound(id, 0, NULL, (float)vol);
  if (id_ok(id))
    bit_set(g_snd_playing, id, 1);
  if (g_jni_log)
    debugPrintf("[jni] playSound(%d, vol %.2f)\n", id, vol);
  return jv_none();
}

/* ---- audio: transport ------------------------------------------------- */
static JNI_H_DECL(h_pause_music) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_pause_music)
    mc1_audio_pause_music(id);
  g_music_paused = 1;
  return jv_none();
}

static JNI_H_DECL(h_resume_music) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_resume_music)
    mc1_audio_resume_music(id);
  g_music_paused = 0;
  return jv_none();
}

static JNI_H_DECL(h_stop_music) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_stop_music)
    mc1_audio_stop_music(id);
  if (id_ok(id) && g_music_id == id)
    g_music_playing = 0;
  else if (!id_ok(id)) {
    g_music_playing = 0;
    g_music_id = -1;
  }
  return jv_none();
}

static JNI_H_DECL(h_pause_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_pause_sound)
    mc1_audio_pause_sound(id);
  return jv_none();
}

static JNI_H_DECL(h_resume_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_resume_sound)
    mc1_audio_resume_sound(id);
  return jv_none();
}

static JNI_H_DECL(h_stop_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_stop_sound)
    mc1_audio_stop_sound(id);
  if (id_ok(id))
    bit_set(g_snd_playing, id, 0);
  else
    bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_reset_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_reset_sound)
    mc1_audio_reset_sound(id);
  if (id_ok(id))
    bit_set(g_snd_playing, id, 0);
  else
    bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_stop_all_sounds) {
  (void)arg_i(a, m, 0, -1);
  if (mc1_audio_stop_sound)
    mc1_audio_stop_sound(-1);
  bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_pause_all) {
  if (mc1_audio_pause_all)
    mc1_audio_pause_all();
  g_music_paused = 1;
  return jv_none();
}

static JNI_H_DECL(h_resume_all) {
  if (mc1_audio_resume_all)
    mc1_audio_resume_all();
  g_music_paused = 0;
  return jv_none();
}

static JNI_H_DECL(h_stop_all) {
  if (mc1_audio_stop_all)
    mc1_audio_stop_all();
  g_music_playing = 0;
  g_music_id = -1;
  bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_set_volume) {
  /* setVolume(F)V (every sound) and setVolumeMusic(F)V (the music player). */
  const jdouble vol = arg_d(a, m, 0, 1.0);
  const int is_music = !strcmp(m->name, "setVolumeMusic") || !strcmp(m->name, "setVolumeMusicBG");
  const int id = is_music ? g_music_id : -1;
  if (mc1_audio_set_volume)
    mc1_audio_set_volume(id, (float)vol);
  return jv_none();
}

static JNI_H_DECL(h_set_pitch) {
  const int id = arg_i(a, m, 0, -1);
  const jdouble pitch = arg_d(a, m, 2, 1.0);
  (void)pitch; /* the mixer has no resampler yet: pitch is accepted and ignored */
  (void)id;
  return jv_none();
}

static JNI_H_DECL(h_unload_music) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_unload_music)
    mc1_audio_unload_music(id);
  if (id_ok(id) && g_music_id == id)
    g_music_playing = 0;
  return jv_none();
}

static JNI_H_DECL(h_unload_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (mc1_audio_unload_sound)
    mc1_audio_unload_sound(id);
  if (id_ok(id)) {
    bit_set(g_loaded, id, 0);
    bit_set(g_snd_playing, id, 0);
  }
  return jv_none();
}

/* ---- audio: state ----------------------------------------------------- */
/* isSoundLoaded(I I)I and isMusicLoaded(I)I answer -1 for loaded and 0 for
 * not, as the Java class does; the engine tests the sign. */
static JNI_H_DECL(h_is_sound_loaded) {
  return jv_i(sound_loaded(arg_i(a, m, 0, -1)) ? -1 : 0);
}
static JNI_H_DECL(h_is_music_playing) { return jv_i(music_playing(arg_i(a, m, 0, -1))); }
static JNI_H_DECL(h_is_sound_playing) { return jv_i(sound_playing(arg_i(a, m, 0, -1))); }

static JNI_H_DECL(h_is_media_playing) {
  const int id = arg_i(a, m, 0, -1);
  return jv_i(music_playing(id) || sound_playing(id));
}

static JNI_H_DECL(h_music_duration) {
  const int id = arg_i(a, m, 0, -1);
  return jv_i(mc1_audio_get_music_duration ? mc1_audio_get_music_duration(id) : 0);
}

static JNI_H_DECL(h_sound_duration) {
  const int id = arg_i(a, m, 0, -1);
  return jv_i(mc1_audio_get_sound_duration ? mc1_audio_get_sound_duration(id) : 0);
}

static JNI_H_DECL(h_sound_status) { return jv_i(sound_playing(arg_i(a, m, 0, -1))); }

/* getSoundReady(I)I: the Java class hands out sound instances round-robin; the
 * engine only needs a valid index. */
static JNI_H_DECL(h_sound_ready) { return jv_i(0); }

/* ---- empty byte[] (GetDoubleOptionText*, getSoundRaw) ------------------ */
static JNI_H_DECL(h_empty_bytes) { return jv_l(bytes_of(NULL, 0)); }

/* ============================================================== the table
 * name, the class it must be on (NULL: any -- the engine's Java names are
 * unique, so name-only matching keeps the Vita ports' coverage without
 * knowing which class declares what), the handler. */
typedef struct {
  const char *name;
  const char *cls;
  JMethodFn fn;
} Mc1Method;

static const Mc1Method k_methods[] = {
    /* --- the data folder and the package --- */
    {"getPath", NULL, h_sd_path},
    {"getAbsolutePath", NULL, h_sd_path},
    {"getSDFolder", NULL, h_sd_path},
    {"getExternalStorageDirectory", NULL, h_sd_path},
    {"getFilesDir", NULL, h_sd_path},
    {"getExternalFilesDir", NULL, h_sd_path},
    {"getCacheDir", NULL, h_sd_path},
    {"getPackageName", NULL, h_package},
    {"getCountry", NULL, h_country},

    /* --- context/resources handles --- */
    {"getContext", NULL, h_object},
    {"getResources", NULL, h_object},
    {"getDefault", NULL, h_object},
    {"getByName", NULL, h_object},
    {"getParent", NULL, h_object},
    {"getSource", NULL, h_object},
    {"getInstance", NULL, h_object},
    {"getSystemService", NULL, h_object},
    {"getWindow", NULL, h_object},
    {"getSoundRawIS", NULL, h_object},

    /* --- strings the Vita port answered "" --- */
    {"UserName", NULL, h_empty_str},
    {"Password", NULL, h_empty_str},
    {"getMessage", NULL, h_empty_str},
    {"getName", NULL, h_empty_str},
    {"getString", NULL, h_empty_str},
    {"getText", NULL, h_empty_str},
    {"getValue", NULL, h_empty_str},
    {"toString", NULL, h_empty_str},
    {"ReadFile", NULL, h_empty_str},
    {"GetPlayListName", NULL, h_empty_str},

    /* --- saving --- */
    {"WriteFile", NULL, h_write_file},

    /* --- capabilities --- */
    {"IsWifiEnable", NULL, jni_h_false},
    {"IsWifiEnabled", NULL, jni_h_false},
    {"exists", NULL, jni_h_false},
    {"isConnected", NULL, jni_h_false},
    {"isDirectory", NULL, jni_h_false},
    {"isEmpty", NULL, jni_h_false},
    {"ready", NULL, jni_h_true},

    /* --- the display and the device profile --- */
    {"getWidth", NULL, h_width},
    {"getHeight", NULL, h_height},
    {"getManufacture", NULL, h_manufacture},
    {"getDeviceModel", NULL, h_device_model},
    {"getAndroidRelease", NULL, h_android_release},
    {"getHostName", NULL, h_host_name},
    {"getLanguage", NULL, jni_h_zero},

    /* --- zero-answer integers --- */
    {"GetPhoneLanguage", NULL, jni_h_zero},
    {"GetNumPlaylists", NULL, jni_h_zero},
    {"DisablePlaylist", NULL, jni_h_zero},
    {"isWifiEnabled", NULL, jni_h_zero},
    {"available", NULL, jni_h_zero},
    {"getCount", NULL, jni_h_zero},
    {"getId", NULL, jni_h_zero},
    {"length", NULL, jni_h_zero},
    {"IsDemo", NULL, jni_h_zero},
    {"IsDoubleOption", NULL, jni_h_zero},
    {"getResourceLengthSoundRaw", NULL, jni_h_zero},
    {"getVoiceDuration", NULL, jni_h_zero},

    /* --- time --- */
    {"GetCurrentTime", NULL, h_current_time},

    /* --- the activity --- */
    {"Exit", NULL, h_exit},
    {"sendAppToBackground", NULL, h_exit},
    {"useAtc", NULL, h_use_atc},

    /* --- store, trophies, browser: nothing to reach --- */
    {"ChangeMusic", NULL, jni_h_void},
    {"SetPlaylist", NULL, jni_h_void},
    {"launchGLLive", NULL, jni_h_void},
    {"launchIGP", NULL, jni_h_void},
    {"OpenGLive", NULL, jni_h_void},
    {"NotifyTrophy", NULL, jni_h_void},
    {"openBrowser", NULL, jni_h_void},
    {"LaunchBilling", NULL, jni_h_void},
    {"ReleaseBillingContext", NULL, jni_h_void},
    {"sendUnlockMessage", NULL, jni_h_void},
    {"sendSMS", NULL, jni_h_void},
    {"SendSMS", NULL, jni_h_void},
    {"createNomedia", NULL, jni_h_void},
    {"readFromFile", NULL, jni_h_void},
    {"initialize_Trophy", NULL, jni_h_void},
    {"nativeChangeStep", NULL, jni_h_void},
    {"nativeSmsUnlockerEnd", NULL, jni_h_void},
    {"stopVoice", NULL, jni_h_void},
    {"loadMovie", NULL, jni_h_void},
    {"openCamera", NULL, jni_h_void},

    /* --- generic object lifecycle: harmless no-ops --- */
    {"close", NULL, jni_h_void},
    {"connect", NULL, jni_h_void},
    {"disconnect", NULL, jni_h_void},
    {"flush", NULL, jni_h_void},
    {"release", NULL, jni_h_void},
    {"start", NULL, jni_h_void},
    {"stop", NULL, jni_h_void},
    {"resume", NULL, h_resume_all},
    {"suspend", NULL, h_pause_all},
    {"pauseAllSFX", NULL, h_pause_all},
    {"resumeAllSFX", NULL, h_resume_all},

    /* --- resources (GLResLoader) --- */
    {"getResourceFull", NULL, h_resource_full},
    {"getRawResource", NULL, h_resource_full},
    {"getResourceBytes", NULL, h_resource_bytes},
    {"getResourceLength", NULL, h_resource_length},
    {"getSoundRaw", NULL, h_sound_raw},
    {"GetDoubleOptionText1", NULL, h_empty_bytes},
    {"GetDoubleOptionText2", NULL, h_empty_bytes},
    {"GetDoubleOptionText3", NULL, h_empty_bytes},

    /* --- audio: the mixer behind these is weak (see above) --- */
    {"registerSoundFile", NULL, h_register_sound},
    {"loadMusic", NULL, h_load_music},
    {"loadSound", NULL, h_load_sound},
    {"loadSoundPool", NULL, h_load_sound},
    {"playMusic", NULL, h_play_music},
    {"playSound", NULL, h_play_sound},
    {"playSoundAsync", NULL, h_play_sound},
    {"pauseMusic", NULL, h_pause_music},
    {"resumeMusic", NULL, h_resume_music},
    {"stopMusic", NULL, h_stop_music},
    {"pauseSound", NULL, h_pause_sound},
    {"resumeSound", NULL, h_resume_sound},
    {"stopSound", NULL, h_stop_sound},
    {"resetSound", NULL, h_reset_sound},
    {"unloadMusic", NULL, h_unload_music},
    {"unloadSound", NULL, h_unload_sound},
    {"setVolume", NULL, h_set_volume},
    {"setVolumeMusic", NULL, h_set_volume},
    {"setPitch", NULL, h_set_pitch},
    {"Pause", NULL, h_pause_all},
    {"PauseMusicBG", NULL, h_pause_all},
    {"pauseAllMusic", NULL, h_pause_all},
    {"pauseAllSound", NULL, h_pause_all},
    {"pauseAllSounds", NULL, h_pause_all},
    {"PauseAll", NULL, h_pause_all},
    {"PlayBGMusic", NULL, h_resume_all},
    {"ResumeMusicBG", NULL, h_resume_all},
    {"resumeAllSound", NULL, h_resume_all},
    {"ResumeAll", NULL, h_resume_all},
    {"StopMusicBG", NULL, h_stop_all},
    {"stopAllMusic", NULL, h_stop_all},
    {"stopAll", NULL, h_stop_all},
    {"stopAllSounds", NULL, h_stop_all_sounds},
    {"stopAllSFX", NULL, h_stop_all_sounds},
    {"destroySoundPool", NULL, h_stop_all},
    {"initSoundPoolArray", NULL, jni_h_void},
    {"resumeSoundEngine", NULL, h_resume_all},
    {"updateSoundEngine", NULL, jni_h_void},

    /* --- audio: state --- */
    {"isSoundLoaded", NULL, h_is_sound_loaded},
    {"isSoundPlaying", NULL, h_is_sound_playing},
    {"isMusicPlaying", NULL, h_is_music_playing},
    {"isMusicLoaded", NULL, h_is_sound_loaded},
    {"isMediaPlaying", NULL, h_is_media_playing},
    {"getSoundStatus", NULL, h_sound_status},
    {"getMusicDuration", NULL, h_music_duration},
    {"getSoundDuration", NULL, h_sound_duration},
    {"getSoundReady", NULL, h_sound_ready},
};

#define NMETHODS (sizeof k_methods / sizeof k_methods[0])

static int is_class(const JMethod *m, const JObj *self, const char *cls) {
  if (!strcmp(m->cls->name, cls))
    return 1;
  return self && self->cls && jni_is(self, cls);
}

int port_jni_invoke(JObj *self, JMethod *m, const jvalue *args, jvalue *out) {
  if (!m || !m->cls)
    return 0;
  for (unsigned i = 0; i < NMETHODS; i++) {
    const Mc1Method *e = &k_methods[i];
    if (strcmp(e->name, m->name))
      continue;
    if (e->cls && !is_class(m, self, e->cls))
      continue;
    if (g_jni_log)
      debugPrintf("[jni] %s%s.%s%s\n", m->is_static ? "static " : "", m->cls->name, m->name, m->sig);
    *out = e->fn(self, args, m);
    return 1;
  }
  /* An unhandled String getter: the runtime's fresh "" would be freed under
   * the engine (see ret_str); answer the immortal one and log it once. */
  const char *r = strchr(m->sig, ')');
  if (r && !strcmp(r + 1, "Ljava/lang/String;")) {
    if (!m->warned) {
      ((JMethod *)m)->warned = 1;
      debugPrintf("[jni] unhandled %s%s.%s%s: \"\"\n", m->is_static ? "static " : "",
                  m->cls->name, m->name, m->sig);
    }
    *out = ret_str("");
    return 1;
  }
  /* An unhandled method that returns an object: a real placeholder rather
   * than nothing (the engine stores these handles and dereferences them). */
  if (r && (r[1] == 'L' || r[1] == '[')) {
    if (!m->warned) {
      ((JMethod *)m)->warned = 1;
      debugPrintf("[jni] unhandled %s%s.%s%s: placeholder object\n",
                  m->is_static ? "static " : "", m->cls->name, m->name, m->sig);
    }
    *out = ret_obj_of(m, NULL);
    return 1;
  }
  return 0;
}

/* ============================================================== the tables
 * Everything is answered through port_jni_invoke above; these stay as the
 * runtime expects them (a NULL-first-row sentinel each). */
const JMethodDef jni_method_defs[] = {{NULL, NULL, NULL, NULL}};

/* Build.VERSION.SDK_INT: Android 2.3.4 is API 10, the release the Xperia Play
 * build declares; Context.WINDOW_SERVICE is the int field id holding the
 * string. */
const JFieldDef jni_field_defs[] = {
    {"android/os/Build$VERSION", "SDK_INT", NULL, 10, NULL},
    {"android/os/Build", "SDK_INT", NULL, 10, NULL},
    {"android/content/Context", "WINDOW_SERVICE", NULL, 0, "window"},
    {NULL, NULL, NULL, 0, NULL},
};

/* The framework hierarchy the engine can be asked about by name. */
const char *const jni_class_supers[][2] = {
    {"com/gameloft/android/GAND/GloftMCHP/Sandstorm", "android/app/Activity"},
    {"com/gameloft/android/GAND/GloftMCHP/SandstormGLSurfaceView", "android/opengl/GLSurfaceView"},
    {"android/app/Activity", "android/content/Context"},
    {"android/app/Application", "android/content/Context"},
    {"android/content/ContextWrapper", "android/content/Context"},
    {"android/view/SurfaceView", "android/view/View"},
    {"android/opengl/GLSurfaceView", "android/view/SurfaceView"},
    {NULL, NULL},
};

/* Classes the engine may ask about that must look absent. Empty: the Vita
 * ports' FindClass always succeeded, so the engine must see the same Java
 * world it saw there. */
const char *const jni_missing_classes[] = {NULL};

