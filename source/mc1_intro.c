/* mc1_intro.c -- the logo / intro video, played by the port itself.
 *
 * The engine has no video decoder: on Android the video (the game's
 * LOGO.mp4, MPEG-4 video + AAC) was played by the Java MediaPlayer, which this
 * port answers with a stub. The MC2BP_NX port solved the same problem by
 * carrying a small player of its own; this is that player, adapted to this
 * port: it reads logo.mjpeg (built from the video the player already owns by
 * tools/make_intro.py) and draws the frames itself, before the engine's first
 * entry point is called -- exactly where the Gameloft logo belongs.
 *
 * Differences from the MC2 port's player, on purpose:
 *   - the context here is GLES 1.1, so the frame is one fixed-function textured
 *     quad (ortho -1..1), not a GLSL program;
 *   - it draws over the whole window and suspends mc1_scale.c's 854x480 ->
 *     window lift while it runs;
 *   - the file names are the ones this game has: LOGO.mp4 becomes logo.mjpeg.
 *
 * Decoding is stb_image (JPEG only). Any button or a touch skips it, as on the
 * phone. MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "dcr_path.h"
#include "gl_layer.h"
#include "rt_applet.h"
#include "rt_audout.h"
#include "rt_pad.h"
#include "rt_window.h"
#include "util.h"

#include "mc1.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"

typedef struct {
  uint32_t magic, version, count, width, height, fps_num, fps_den;
  uint32_t audio_offset, audio_bytes; /* s16le stereo 48 kHz, after the frames */
} MjpgHeader;

typedef void (*fn_flag)(unsigned);
typedef void (*fn_viewport)(int, int, int, int);
typedef void (*fn_gen)(int, unsigned *);
typedef void (*fn_bind)(unsigned, unsigned);
typedef void (*fn_param)(unsigned, unsigned, int);
typedef void (*fn_teximg)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*fn_texsub)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*fn_matrixmode)(unsigned);
typedef void (*fn_void)(void);
typedef void (*fn_ortho)(float, float, float, float, float, float);
typedef void (*fn_color4f)(float, float, float, float);
typedef void (*fn_texenv)(unsigned, unsigned, int);
typedef void (*fn_clientstate)(unsigned);
typedef void (*fn_ptr2f)(int, unsigned, int, const void *);
typedef void (*fn_draw)(unsigned, int, int);

#define GL_TEXTURE_2D           0x0DE1u
#define GL_RGBA                 0x1908u
#define GL_UNSIGNED_BYTE        0x1401u
#define GL_TEXTURE_MIN_FILTER   0x2801u
#define GL_TEXTURE_MAG_FILTER   0x2800u
#define GL_TEXTURE_WRAP_S       0x2802u
#define GL_TEXTURE_WRAP_T       0x2803u
#define GL_LINEAR               0x2601u
#define GL_CLAMP_TO_EDGE        0x812Fu
#define GL_TEXTURE_ENV          0x2300u
#define GL_TEXTURE_ENV_MODE     0x2200u
#define GL_REPLACE              0x1E01u
#define GL_MODULATE             0x2100u
#define GL_PROJECTION           0x1701u
#define GL_MODELVIEW            0x1700u
#define GL_DEPTH_TEST           0x0B71u
#define GL_CULL_FACE            0x0B44u
#define GL_BLEND                0x0BE2u
#define GL_VERTEX_ARRAY         0x8074u
#define GL_TEXTURE_COORD_ARRAY  0x8078u
#define GL_TRIANGLE_STRIP       0x0005u
#define GL_FLOAT                0x1406u

static struct {
  fn_viewport viewport;
  fn_flag enable, disable, enable_client, disable_client;
  fn_gen gen;
  fn_bind bind;
  fn_param param;
  fn_teximg teximg;
  fn_texsub texsub;
  fn_matrixmode matrixmode;
  fn_void loadidentity;
  fn_ortho ortho;
  fn_color4f color4f;
  fn_texenv texenv;
  fn_ptr2f vertexptr, texcoordptr;
  fn_draw draw;
} gl;

static unsigned s_tex;

static int gfx_init(int w, int h) {
  gl.viewport = (fn_viewport)dcr_gl_lookup("glViewport");
  gl.enable = (fn_flag)dcr_gl_lookup("glEnable");
  gl.disable = (fn_flag)dcr_gl_lookup("glDisable");
  gl.enable_client = (fn_flag)dcr_gl_lookup("glEnableClientState");
  gl.disable_client = (fn_flag)dcr_gl_lookup("glDisableClientState");
  gl.gen = (fn_gen)dcr_gl_lookup("glGenTextures");
  gl.bind = (fn_bind)dcr_gl_lookup("glBindTexture");
  gl.param = (fn_param)dcr_gl_lookup("glTexParameteri");
  gl.teximg = (fn_teximg)dcr_gl_lookup("glTexImage2D");
  gl.texsub = (fn_texsub)dcr_gl_lookup("glTexSubImage2D");
  gl.matrixmode = (fn_matrixmode)dcr_gl_lookup("glMatrixMode");
  gl.loadidentity = (fn_void)dcr_gl_lookup("glLoadIdentity");
  gl.ortho = (fn_ortho)dcr_gl_lookup("glOrthof");
  gl.color4f = (fn_color4f)dcr_gl_lookup("glColor4f");
  gl.texenv = (fn_texenv)dcr_gl_lookup("glTexEnvi");
  gl.vertexptr = (fn_ptr2f)dcr_gl_lookup("glVertexPointer");
  gl.texcoordptr = (fn_ptr2f)dcr_gl_lookup("glTexCoordPointer");
  gl.draw = (fn_draw)dcr_gl_lookup("glDrawArrays");
  if (!gl.viewport || !gl.gen || !gl.bind || !gl.teximg || !gl.texsub || !gl.ortho ||
      !gl.matrixmode || !gl.loadidentity || !gl.draw || !gl.vertexptr || !gl.texcoordptr ||
      !gl.enable_client || !gl.disable_client || !gl.enable || !gl.disable || !gl.texenv ||
      !gl.color4f || !gl.param) {
    debugPrintf("[intro] GL entry points missing: skipping the video\n");
    return -1;
  }
  gl.gen(1, &s_tex);
  gl.bind(GL_TEXTURE_2D, s_tex);
  gl.param(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_LINEAR);
  gl.param(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_LINEAR);
  gl.param(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (int)GL_CLAMP_TO_EDGE);
  gl.param(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (int)GL_CLAMP_TO_EDGE);
  gl.teximg(GL_TEXTURE_2D, 0, (int)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  debugPrintf("[intro] GL ready, texture %dx%d\n", w, h);
  return 0;
}

/* One quad in the ortho -1..1 space, letterboxed by sw/sh, the picture's rows
 * flipped for GL (the JPEG decoder hands them top-down). */
static void draw_frame(float sw, float sh) {
  const float v[] = {-sw, -sh, sw, -sh, -sw, sh, sw, sh};
  const float t[] = {0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
  gl.bind(GL_TEXTURE_2D, s_tex);
  gl.enable(GL_TEXTURE_2D);
  gl.texenv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
  gl.color4f(1.0f, 1.0f, 1.0f, 1.0f);
  gl.enable_client(GL_VERTEX_ARRAY);
  gl.enable_client(GL_TEXTURE_COORD_ARRAY);
  gl.vertexptr(2, GL_FLOAT, 0, v);
  gl.texcoordptr(2, GL_FLOAT, 0, t);
  gl.draw(GL_TRIANGLE_STRIP, 0, 4);
  gl.disable_client(GL_VERTEX_ARRAY);
  gl.disable_client(GL_TEXTURE_COORD_ARRAY);
}

/* The sound track, streamed by the audout pump: 48 kHz stereo s16, exactly the
 * format the device wants, so a copy per buffer is all it takes. */
static const int16_t *s_pcm;
static size_t s_pcm_frames, s_pcm_pos;

static void intro_audio_fill(int16_t *out, int frames, void *ud) {
  (void)ud;
  size_t left = s_pcm_frames - s_pcm_pos;
  size_t n = (size_t)frames < left ? (size_t)frames : left;
  if (n)
    memcpy(out, s_pcm + s_pcm_pos * 2, n * 4);
  if (n < (size_t)frames)
    memset(out + n * 2, 0, ((size_t)frames - n) * 4);
  s_pcm_pos += n;
}

/* Where the listener is, in ns: the pump has RT_AUDOUT_FRAMES*2 frames queued
 * ahead of what the device is playing. */
static int64_t intro_audio_ns(void) {
  const size_t queued = (size_t)RT_AUDOUT_FRAMES * 2;
  size_t played = s_pcm_pos > queued ? s_pcm_pos - queued : 0;
  return (int64_t)(played * 1000000000ULL / 48000ULL);
}

/* Any button or the panel skips, as on the phone. The pad is set up here: the
 * port input layer starts hid only once the engine runs, which is after this
 * video. */
static int wants_skip(void) {
  static PadState pad;
  static int ready;
  if (!ready) {
    rt_pad_setup(8, 1);
    u64 mask = BITL(HidNpadIdType_Handheld);
    for (int i = 0; i < 8; i++)
      mask |= BITL((u32)i);
    padInitializeWithMask(&pad, mask);
    ready = 1;
  }
  padUpdate(&pad);
  if (padGetButtons(&pad) != 0)
    return 1;
  HidTouchScreenState ts;
  memset(&ts, 0, sizeof ts);
  if (hidGetTouchScreenStates(&ts, 1) && ts.count > 0)
    return 1;
  return 0;
}

static int play_one(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  MjpgHeader h;
  if (fread(&h, sizeof h, 1, f) != 1 || memcmp(&h.magic, "MJPG", 4) != 0 || h.count == 0 ||
      h.width == 0 || h.height == 0) {
    debugPrintf("[intro] %s is not an MJPG intro\n", path);
    fclose(f);
    return -1;
  }
  debugPrintf("[intro] %s: %u frames, %ux%u at %u/%u fps\n", path, h.count, h.width, h.height,
              h.fps_num, h.fps_den ? h.fps_den : 1);

  uint32_t *index = malloc((size_t)h.count * 2 * sizeof(uint32_t));
  if (!index || fread(index, 2 * sizeof(uint32_t), h.count, f) != h.count) {
    free(index);
    fclose(f);
    return -1;
  }
  uint32_t biggest = 0;
  for (uint32_t i = 0; i < h.count; i++)
    if (index[i * 2 + 1] > biggest)
      biggest = index[i * 2 + 1];
  unsigned char *jpeg = malloc(biggest);
  if (!jpeg) {
    free(index);
    fclose(f);
    return -1;
  }

  if (gfx_init((int)h.width, (int)h.height) != 0) {
    free(jpeg);
    free(index);
    fclose(f);
    return -1;
  }
  mc1_scale_suspend(1); /* the intro draws the whole window itself */

  const int64_t period = 1000000000LL * h.fps_den / (h.fps_num ? h.fps_num : 24);

  int16_t *pcm = NULL;
  int audio_on = 0;
  if (h.audio_bytes >= 4 * 1024) {
    pcm = malloc(h.audio_bytes);
    if (pcm && fseek(f, (long)h.audio_offset, SEEK_SET) == 0 &&
        fread(pcm, 1, h.audio_bytes, f) == h.audio_bytes) {
      s_pcm = pcm;
      s_pcm_frames = h.audio_bytes / 4;
      s_pcm_pos = 0;
      if (rt_audout_open() == 0 && rt_audout_pump_start(intro_audio_fill, NULL, 0x2A, -2) == 0) {
        audio_on = 1;
        debugPrintf("[intro] audio %u frames\n", (unsigned)s_pcm_frames);
      }
    } else {
      free(pcm);
      pcm = NULL;
    }
  }

  const float aspect = (float)h.width / (float)h.height;
  int win_w = 1280, win_h = 720;
  dcr_window_size(&win_w, &win_h);
  float sw = 1.0f, sh = 1.0f;
  if ((float)win_w / (float)win_h > aspect)
    sw = aspect / ((float)win_w / (float)win_h);
  else
    sh = ((float)win_w / (float)win_h) / aspect;

  gl.viewport(0, 0, win_w, win_h);
  gl.disable(GL_DEPTH_TEST);
  gl.disable(GL_CULL_FACE);
  gl.disable(GL_BLEND);
  gl.matrixmode(GL_PROJECTION);
  gl.loadidentity();
  gl.ortho(-1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
  gl.matrixmode(GL_MODELVIEW);
  gl.loadidentity();

  /* The clock. With sound, the audio device is the master: the pump keeps two
   * buffers queued ahead of what is heard, so (fill position - 2 buffers) is
   * the time the listener is at, and the picture waits for it. (The first
   * build paced nothing at all -- the loop drew as fast as decode + vsync
   * allowed, which ran the picture ahead of the sound.)
   * Without sound (or once the sound track has ended) the wall clock paces. */
  int64_t wall_t0 = armGetSystemTick();
  uint32_t wall_f0 = 0;
  int using_audio = audio_on;
  uint32_t drawn = 0;
  for (uint32_t i = 0; i < h.count; i++) {
    if (!appletMainLoop() || !rt_focused() || wants_skip())
      break;
    const int64_t due = period * (int64_t)i;
    if (using_audio && (s_pcm_pos >= s_pcm_frames)) {
      using_audio = 0; /* the sound is over: pace the rest by the wall clock */
      wall_t0 = armGetSystemTick();
      wall_f0 = i;
      debugPrintf("[intro] sound ended at frame %u, wall clock takes over\n", i);
    }
    if (using_audio) {
      if (intro_audio_ns() > due + 2 * period)
        continue; /* more than two frames late: drop this one */
      int leave = 0;
      while (intro_audio_ns() < due) {
        if (!appletMainLoop() || !rt_focused() || wants_skip()) {
          leave = 1;
          break;
        }
        svcSleepThread(1000000LL);
      }
      if (leave)
        break;
    } else {
      const int64_t due_wall = period * (int64_t)(i - wall_f0);
      const int64_t elapsed = (int64_t)armTicksToNs(armGetSystemTick() - wall_t0);
      if (elapsed < due_wall)
        svcSleepThread(due_wall - elapsed);
    }
    if (fseek(f, (long)index[i * 2], SEEK_SET) != 0)
      break;
    if (fread(jpeg, 1, index[i * 2 + 1], f) != index[i * 2 + 1])
      break;
    int w = 0, ht = 0, comp = 0;
    unsigned char *px = stbi_load_from_memory(jpeg, (int)index[i * 2 + 1], &w, &ht, &comp, 4);
    if (!px)
      continue;
    gl.bind(GL_TEXTURE_2D, s_tex);
    gl.texsub(GL_TEXTURE_2D, 0, 0, 0, w, ht, GL_RGBA, GL_UNSIGNED_BYTE, px);
    stbi_image_free(px);

    gl.viewport(0, 0, win_w, win_h);
    {
      /* clear to black without touching the engine's state more than needed */
      typedef void (*fn_clearcolor)(float, float, float, float);
      typedef void (*fn_clear)(unsigned);
      fn_clearcolor cc = (fn_clearcolor)dcr_gl_lookup("glClearColor");
      fn_clear cl = (fn_clear)dcr_gl_lookup("glClear");
      if (cc && cl) {
        cc(0.0f, 0.0f, 0.0f, 1.0f);
        cl(0x4000u /*GL_COLOR_BUFFER_BIT*/);
      }
    }
    draw_frame(sw, sh);
    mc1_gl_swap();
    drawn++;
  }
  debugPrintf("[intro] %u frames drawn, audio at %u ms\n", drawn,
              (unsigned)(intro_audio_ns() / 1000000));
  /* Put the fixed-function state back to its defaults: the engine's InitGL
   * assumes them, and a REPLACE texture env left here made every 3D material
   * ignore its lighting for the rest of the session. */
  gl.texenv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_MODULATE);
  gl.bind(GL_TEXTURE_2D, 0);
  gl.disable(GL_TEXTURE_2D);
  gl.disable_client(GL_VERTEX_ARRAY);
  gl.disable_client(GL_TEXTURE_COORD_ARRAY);
  if (audio_on)
    rt_audout_pump_stop();
  free(pcm);
  mc1_scale_suspend(0);
  debugPrintf("[intro] done\n");
  {
    typedef void (*fn_deltex)(int, const unsigned *);
    fn_deltex del = (fn_deltex)dcr_gl_lookup("glDeleteTextures");
    if (del)
      del(1, &s_tex);
  }
  free(jpeg);
  free(index);
  fclose(f);
  return 0;
}

/* The game's own video name is LOGO.mp4; make_intro.py turns it into
 * logo.mjpeg. intro.mjpeg is accepted too (the iOS build splits them). */
int mc1_intro_play(void) {
  static const char *const names[] = {"logo.mjpeg", "intro.mjpeg"};
  int played = 0;
  for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
    char path[DCR_PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", dcr_game_root(), names[i]);
    FILE *f = fopen(path, "rb");
    if (!f)
      continue;
    fclose(f);
    if (play_one(path) == 0)
      played++;
  }
  if (!played)
    debugPrintf("[intro] no logo.mjpeg in the game folder (see tools/make_intro.py)\n");
  return 0;
}
