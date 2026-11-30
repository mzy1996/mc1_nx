/* mc1_gl_oes.c -- the GL entry points the engine imports that Mesa's AArch32
 * build may not hand out by name, plus the port's GL-side workarounds for
 * this engine and the diagnostics the bring-up needs.
 *
 * libsandstorm.so imports 97 gl* entry points, all OpenGL ES 1.1: the fixed
 * pipeline, the client arrays, the OES framebuffer extension. Mesa's glapi
 * carries the ES 1 API and the OES aliases, so eglGetProcAddress is expected
 * to serve them; this file is the safety net for the ones it does not, and
 * the place where the fixes measured on hardware live:
 *
 *   - glXxxOES with a core equivalent is served by the core entry;
 *   - anything else the backend cannot name becomes a logging no-op;
 *   - mipmap min filters are forced to GL_LINEAR: the engine builds its own
 *     mip chains and on Mesa's ES 1 path they came out banded (the world was
 *     a mess of stripes until level 0 only was sampled);
 *   - RGBA4444 textures are expanded to RGBA8888 before they reach Mesa;
 *   - GL_COMBINE in the texture env is replaced by GL_MODULATE (ES 1 has
 *     COMBINE only as an extension; this is the multi-textured model path).
 *
 * The logging is bounded and only reports changes: viewport/scissor values,
 * one line per distinct draw state (with the bound texture's size and the
 * client array pointers), the first texture uploads with their average colour,
 * and the texture env settings the engine asks for.
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

#include "dcr_path.h"
#include "gl_layer.h"
#include "mc1.h"
#include "util.h"

typedef struct {
  const char *oes;
  const char *core;
} Alias;

static const Alias k_aliases[] = {
    {"glBindFramebufferOES", "glBindFramebuffer"},
    {"glBindRenderbufferOES", "glBindRenderbuffer"},
    {"glCheckFramebufferStatusOES", "glCheckFramebufferStatus"},
    {"glDeleteFramebuffersOES", "glDeleteFramebuffers"},
    {"glDeleteRenderbuffersOES", "glDeleteRenderbuffers"},
    {"glFramebufferRenderbufferOES", "glFramebufferRenderbuffer"},
    {"glFramebufferTexture2DOES", "glFramebufferTexture2D"},
    {"glGenFramebuffersOES", "glGenFramebuffers"},
    {"glGenRenderbuffersOES", "glGenRenderbuffers"},
    {"glGetFramebufferAttachmentParameterivOES", "glGetFramebufferAttachmentParameteriv"},
    {"glRenderbufferStorageOES", "glRenderbufferStorage"},
    {"glGenerateMipmapOES", "glGenerateMipmap"},
    {"glBlendEquationOES", "glBlendEquation"},
    {"glBlendEquationSeparateOES", "glBlendEquationSeparate"},
    {"glBlendFuncSeparateOES", "glBlendFuncSeparate"},
    {"glTexImage3DOES", "glTexImage3D"},
    {"glTexSubImage3DOES", "glTexSubImage3D"},
    {"glCompressedTexImage3DOES", "glCompressedTexImage3D"},
    {"glCompressedTexSubImage3DOES", "glCompressedTexSubImage3D"},
    {"glMapBufferOES", "glMapBufferRange"},
    {"glUnmapBufferOES", "glUnmapBuffer"},
    {"glTexGenfOES", "glTexGenf"},
    {"glTexGenfvOES", "glTexGenfv"},
    {"glTexGeniOES", "glTexGeni"},
    {"glTexGenivOES", "glTexGeniv"},
    {"glGetTexGenfvOES", "glGetTexGenfv"},
    {"glGetTexGenivOES", "glGetTexGeniv"},
    {"glIsRenderbufferOES", "glIsRenderbuffer"},
    {"glIsFramebufferOES", "glIsFramebuffer"},
};
#define NALIASES (sizeof k_aliases / sizeof k_aliases[0])

/* ------------------------------------------------------------- constants */
#define GL_TEXTURE_2D            0x0DE1u
#define GL_RGBA                  0x1908u
#define GL_UNSIGNED_BYTE         0x1401u
#define GL_UNSIGNED_SHORT_4444   0x8033u
#define GL_TEXTURE_ENV           0x2300u
#define GL_TEXTURE_ENV_MODE      0x2200u
#define GL_MODULATE              0x2100u
#define GL_REPLACE               0x1E01u
#define GL_COMBINE               0x8570u
#define GL_TEXTURE_MIN_FILTER    0x2801u
#define GL_TEXTURE_BINDING_2D    0x8069u
#define GL_LIGHTING              0x0B50u
#define GL_LIGHT0                0x4000u
#define GL_COLOR_MATERIAL        0x0B57u
#define GL_DEPTH_TEST            0x0B71u
#define GL_BLEND                 0x0BE2u
#define GL_ALPHA_TEST            0x0BC0u
#define GL_CULL_FACE             0x0B44u
#define GL_FOG                   0x0C32u
#define GL_SCISSOR_TEST          0x0C11u
#define GL_STENCIL_TEST          0x0B90u
#define GL_TRIANGLE_STRIP        0x0005u
#define GL_VERTEX_ARRAY          0x8074u
#define GL_TEXTURE_COORD_ARRAY   0x8078u
#define GL_COLOR_ARRAY           0x8076u
#define GL_NORMAL_ARRAY          0x8075u

/* ---------------------------------------------------------------- helpers */
static int s_missing;
static void gl_missing(void) {
  if (s_missing < 64) {
    s_missing++;
    debugPrintf("[gl] an entry the GL backend does not have was called\n");
  }
}

static void (*s_real_getiv)(unsigned, int *);
static void (*s_real_getfv)(unsigned, float *);
static void getf(unsigned pname, float *out) {
  out[0] = out[1] = out[2] = out[3] = 0.0f;
  if (s_real_getfv)
    s_real_getfv(pname, out);
}
static int geti(unsigned pname) {
  int v = 0;
  if (s_real_getiv)
    s_real_getiv(pname, &v);
  return v;
}

/* ------------------------------------------------------- texture records */
typedef struct {
  unsigned id;
  int w, h;
  unsigned fmt, type;
} TexRec;
static TexRec s_texmap[128];
static int s_ntex;

static void texmap_note(unsigned id, int w, int h, unsigned fmt, unsigned type) {
  for (int i = 0; i < s_ntex; i++)
    if (s_texmap[i].id == id) {
      s_texmap[i].w = w, s_texmap[i].h = h, s_texmap[i].fmt = fmt, s_texmap[i].type = type;
      return;
    }
  if (s_ntex < (int)(sizeof s_texmap / sizeof s_texmap[0])) {
    s_texmap[s_ntex++] = (TexRec){id, w, h, fmt, type};
  }
}

/* ------------------------------------------------ viewport / scissor trace */
static void (*s_real_viewport)(int, int, int, int);
static int s_vp_logged;
static void wrap_glViewport(int x, int y, int w, int h) {
  static int lx = -1, ly = -1, lw = -1, lh = -1;
  if (s_vp_logged < 48 && (x != lx || y != ly || w != lw || h != lh)) {
    s_vp_logged++;
    lx = x, ly = y, lw = w, lh = h;
    debugPrintf("[gl] glViewport(%d, %d, %d, %d)\n", x, y, w, h);
  }
  if (s_real_viewport)
    s_real_viewport(x, y, w, h);
}

static void (*s_real_scissor)(int, int, int, int);
static int s_sc_logged;
static void wrap_glScissor(int x, int y, int w, int h) {
  static int lx = -1, ly = -1, lw = -1, lh = -1;
  if (s_sc_logged < 32 && (x != lx || y != ly || w != lw || h != lh)) {
    s_sc_logged++;
    lx = x, ly = y, lw = w, lh = h;
    debugPrintf("[gl] glScissor(%d, %d, %d, %d)\n", x, y, w, h);
  }
  if (s_real_scissor)
    s_real_scissor(x, y, w, h);
}

/* ------------------------------------------------------ client array trace */
static void (*s_real_cptr)(int, unsigned, int, const void *);
static void *s_cptr;
static int s_csize, s_cstride;
static unsigned s_last_bind;
static void (*s_real_bindtex)(unsigned, unsigned);
static void wrap_glBindTexture(unsigned target, unsigned id) {
  s_last_bind = id;
  if (s_real_bindtex)
    s_real_bindtex(target, id);
}

static void (*s_real_vptr)(int, unsigned, int, const void *);
static void (*s_real_tptr)(int, unsigned, int, const void *);
static void *s_vptr, *s_tptr;
static int s_vsize, s_tstride, s_vstride, s_tsize;

static void wrap_glVertexPointer(int size, unsigned type, int stride, const void *ptr) {
  s_vptr = (void *)ptr, s_vsize = size, s_vstride = stride;
  if (s_real_vptr)
    s_real_vptr(size, type, stride, ptr);
}

static void wrap_glColorPointer(int size, unsigned type, int stride, const void *ptr) {
  s_cptr = (void *)ptr, s_csize = size, s_cstride = stride;
  if (s_real_cptr)
    s_real_cptr(size, type, stride, ptr);
}

static void wrap_glTexCoordPointer(int size, unsigned type, int stride, const void *ptr) {
  s_tptr = (void *)ptr, s_tsize = size, s_tstride = stride;
  if (s_real_tptr)
    s_real_tptr(size, type, stride, ptr);
}

/* ------------------------------------------------------------------ draws */
static void (*s_real_drawarrays)(unsigned, int, int);
static void (*s_real_drawelements)(unsigned, int, unsigned, const void *);
static int s_draw_logged;

typedef struct {
  int bind0, on0, env0, bind1, on1, env1, light, mode, unit;
} Seen;
static Seen s_seen[96];

static int s_forced;
static void (*s_act_tex)(unsigned);
static void (*s_enable)(unsigned);
static void (*s_disable)(unsigned);
static unsigned char (*s_isen)(unsigned);
static int s_force_ready;

static void force_init(void) {
  if (s_force_ready)
    return;
  s_act_tex = (void (*)(unsigned))dcr_gl_lookup("glActiveTexture");
  s_enable = (void (*)(unsigned))dcr_gl_lookup("glEnable");
  s_disable = (void (*)(unsigned))dcr_gl_lookup("glDisable");
  s_isen = (unsigned char (*)(unsigned))dcr_gl_lookup("glIsEnabled");
  s_force_ready = 1;
}


static int s_trace_left;
static unsigned s_frame_no;

void mc1_gl_trace(int draws) { s_trace_left = draws > 0 ? draws : 0; }

void mc1_gl_frame_tick(void) { s_frame_no++; }

static void draw_state(const char *what, int count) {
  /* Off by default: the state queries below cost about ten GL calls per draw,
   * which the game cannot spare at 60 fps. [debug] gl_log turns them back on. */
  if (!g_mc1_cfg.gl_log && !s_trace_left)
    return;
  if (!s_trace_left && s_draw_logged >= 96)
    return; /* the dedup table is full; tracing keeps going regardless */
  typedef unsigned char (*isen_fn)(unsigned);
  isen_fn isen = (isen_fn)dcr_gl_lookup("glIsEnabled");
  const int texon = isen ? isen(GL_TEXTURE_2D) : -1;
  const int bind = geti(GL_TEXTURE_BINDING_2D);
  const int unit = geti(0x84E0u /*GL_ACTIVE_TEXTURE*/);
  const int client = geti(0x84E1u /*GL_CLIENT_ACTIVE_TEXTURE*/);
  const int vtx = geti(GL_VERTEX_ARRAY), texc = geti(GL_TEXTURE_COORD_ARRAY);
  const int col = geti(GL_COLOR_ARRAY);
  const int light = isen ? isen(GL_LIGHTING) : -1;
  const int light0 = isen ? isen(GL_LIGHT0) : -1;
  const int colmat = isen ? isen(GL_COLOR_MATERIAL) : -1;
  int mode = -1;
  {
    typedef void (*gette_fn)(unsigned, unsigned, int *);
    gette_fn gte = (gette_fn)dcr_gl_lookup("glGetTexEnviv");
    if (gte)
      gte(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &mode);
  }
  const int depth = isen ? isen(GL_DEPTH_TEST) : -1;
  const int blend = isen ? isen(GL_BLEND) : -1;
  float m[16];
  getf(0x0BA7u /*GL_PROJECTION_MATRIX*/, m);
  int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
  int b0 = 0, on0 = 0, e0 = -1, b1 = 0, on1 = 0, e1 = -1;
  if (s_act_tex) {
    const int prev = geti(0x84E0u);
    s_act_tex(0x84C0u);
    b0 = geti(GL_TEXTURE_BINDING_2D);
    on0 = isen ? isen(GL_TEXTURE_2D) : 0;
    if (isen)
      e0 = 0;
    s_act_tex(0x84C1u);
    b1 = geti(GL_TEXTURE_BINDING_2D);
    on1 = isen ? isen(GL_TEXTURE_2D) : 0;
    s_act_tex((unsigned)prev);
  }
  for (int i = 0; i < s_ntex; i++) {
    if ((int)s_texmap[i].id == b0)
      w0 = s_texmap[i].w, h0 = s_texmap[i].h;
    if ((int)s_texmap[i].id == b1)
      w1 = s_texmap[i].w, h1 = s_texmap[i].h;
  }
  for (int i = 0; i < s_draw_logged; i++)
    if (s_seen[i].bind0 == b0 && s_seen[i].on0 == on0 && s_seen[i].bind1 == b1 &&
        s_seen[i].on1 == on1 && s_seen[i].light == light && s_seen[i].unit == unit)
      if (!s_trace_left)
        return;
  if (s_draw_logged < (int)(sizeof s_seen / sizeof s_seen[0]))
    s_seen[s_draw_logged++] = (Seen){b0, on0, e0, b1, on1, e1, light, mode, unit};
  if (g_mc1_cfg.gl_log) {
    const int tracing = s_trace_left > 0;
    debugPrintf("[gl] draw%s f=%u %s n=%d: u0 %d/%d(%dx%d) u1 %d/%d(%dx%d) active 0x%x cli 0x%x "
                "arrays vtx %d texc %d col %d light %d light0 %d cm %d depth %d blend %d proj11 "
                "%.2f; vptr %p (%d/%d) tptr %p (%d/%d) cptr %p (%d/%d)\n",
                tracing ? "(trace)" : "", s_frame_no, what, count, on0, b0, w0, h0, on1, b1, w1,
                h1, unit,
                client, vtx, texc, col, light, light0, colmat, depth, blend, m[11], s_vptr,
                s_vsize, s_vstride, s_tptr, s_tsize, s_tstride, s_cptr, s_csize, s_cstride);
    if (tracing)
      s_trace_left--;
  }
}

static unsigned s_gate_seen[24];
static int s_gate_n;
static int s_simp_unit1;
static int s_simp_env = 0x2100;
static int s_simp_color;

/* The engine draws its 3D materials through multi-texturing with GL_COMBINE,
 * an extension in ES 1 that Mesa's fixed pipeline does not reproduce: the
 * model and the first-person weapon came out white. Turning unit 1 off for
 * those draws makes them show unit 0's diffuse texture. The gate is the
 * geometry, not a state heuristic: the real 3D meshes are interleaved
 * (position + normal + uv + colour, stride 20..36) and sample an RGBA atlas;
 * the 2D layers are stride 12 and the glyph atlases are GL_ALPHA. */
static void material_simplify(int count) {
  force_init();
  if (!g_mc1_cfg.model_fix)
    return;
  if (count < 24)
    return;
  const int texc_on = geti(GL_TEXTURE_COORD_ARRAY);
  const int vsize = geti(0x807Au /*GL_VERTEX_ARRAY_SIZE*/);
  const int vstride = geti(0x807Cu /*GL_VERTEX_ARRAY_STRIDE*/);
  force_init();
  if (!s_act_tex || !s_isen)
    return;
  const int prev = geti(0x84E0u);
  s_act_tex(0x84C0u);
  const int b0 = geti(GL_TEXTURE_BINDING_2D);
  s_act_tex((unsigned)prev);
  unsigned fmt = 0;
  for (int i = 0; i < s_ntex; i++)
    if ((int)s_texmap[i].id == b0)
      fmt = s_texmap[i].fmt;
  const int blend_on = s_isen ? s_isen(GL_BLEND) : 0;
  const int alpha_on = s_isen ? s_isen(GL_ALPHA_TEST) : 0;
  /* Blended 3D draws are overlays (the ADS scope among them): REPLACE there
   * throws away the tint/blend they rely on, so they keep the engine's own
   * material. The opaque meshes (models, world) keep the fix. */
  const int ok = (texc_on && vsize == 3 && vstride >= 20 && b0 != 0 && fmt == GL_RGBA &&
                  !blend_on && !alpha_on);
  {
    int seen = 0;
    for (int i = 0; i < s_gate_n; i++)
      if (s_gate_seen[i] == (unsigned)b0)
        seen = 1;
    if (!seen && s_gate_n < (int)(sizeof s_gate_seen / sizeof s_gate_seen[0])) {
      s_gate_seen[s_gate_n++] = (unsigned)b0;
      if (g_mc1_cfg.gl_log) {
        typedef unsigned char (*isen_fn)(unsigned);
        isen_fn isen = (isen_fn)dcr_gl_lookup("glIsEnabled");
        debugPrintf("[gl] model gate: n=%d b0=%d fmt=0x%x texc=%d vsize=%d vstride=%d "
                    "blend=%d depth=%d alpha=%d -> %s\n",
                    count, b0, fmt, texc_on, vsize, vstride,
                    isen ? isen(GL_BLEND) : -1, isen ? isen(GL_DEPTH_TEST) : -1,
                    isen ? isen(GL_ALPHA_TEST) : -1, ok ? "apply" : "skip");
      }
    }
  }
  if (!ok)
    return;
  {
    typedef void (*gette_fn)(unsigned, unsigned, int *);
    typedef void (*env_fn)(unsigned, unsigned, int);
    typedef void (*flag_fn)(unsigned);
    gette_fn gte = (gette_fn)dcr_gl_lookup("glGetTexEnviv");
    env_fn env = (env_fn)dcr_gl_lookup("glTexEnvi");
    flag_fn en = (flag_fn)dcr_gl_lookup("glEnable");
    flag_fn dis = (flag_fn)dcr_gl_lookup("glDisable");
    s_act_tex(0x84C0u);
    if (gte)
      gte(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &s_simp_env);
    s_act_tex(0x84C1u);
    if (s_isen(GL_TEXTURE_2D)) {
      if (dis)
        dis(GL_TEXTURE_2D);
      s_simp_unit1 = 1;
    }
    s_act_tex(0x84C0u);
    if (en)
      en(GL_TEXTURE_2D);
    if (env)
      env(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
    if (s_isen(GL_COLOR_ARRAY)) {
      if (dis)
        dis(GL_COLOR_ARRAY);
      s_simp_color = 1;
    }
    s_act_tex((unsigned)prev);
  }
}

static void material_restore(void) {
  /* Called after every draw, including ones material_simplify turned down;
   * the GL pointers are only resolved by force_init(), so check first. */
  if (!s_act_tex || !s_isen)
    return;
  if (!s_simp_unit1 && !s_simp_color)
    return;
  if (s_simp_color) {
    typedef void (*flag_fn)(unsigned);
    flag_fn en = (flag_fn)dcr_gl_lookup("glEnableClientState");
    if (en)
      en(GL_COLOR_ARRAY);
    s_simp_color = 0;
  }
  const int prev = geti(0x84E0u);
  s_act_tex(0x84C0u);
  {
    typedef void (*env_fn)(unsigned, unsigned, int);
    env_fn env = (env_fn)dcr_gl_lookup("glTexEnvi");
    if (env)
      env(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, s_simp_env);
  }
  if (s_simp_unit1) {
    s_act_tex(0x84C1u);
    {
      typedef void (*flag_fn)(unsigned);
      flag_fn en = (flag_fn)dcr_gl_lookup("glEnable");
      if (en)
        en(GL_TEXTURE_2D);
    }
    s_simp_unit1 = 0;
  }
  s_act_tex((unsigned)prev);
}

static void wrap_glDrawArrays(unsigned mode, int first, int count) {
  draw_state("arrays", count);
  material_simplify(count);
  if (s_real_drawarrays)
    s_real_drawarrays(mode, first, count);
  material_restore();
}

static void wrap_glDrawElements(unsigned mode, int count, unsigned type, const void *indices) {
  draw_state("elements", count);
  material_simplify(count);
  if (s_real_drawelements)
    s_real_drawelements(mode, count, type, indices);
  material_restore();
}

/* -------------------------------------------------------------- textures */
static void (*s_real_teximg)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static void (*s_real_texsub)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static int s_tex_logged, s_sub_logged, s_nomip_logged, s_combine_logged;

static void tex_stats(int w, int h, unsigned fmt, unsigned type, const void *px) {
  if (!px || w <= 0 || h <= 0 || w > 4096 || h > 4096)
    return;
  const long n = (long)w * h;
  const long step = n / 512 + 1;
  unsigned long r = 0, g = 0, b = 0, k = 0;
  for (long i = 0; i < n; i += step) {
    unsigned rr, gg, bb;
    if (type == GL_UNSIGNED_SHORT_4444) {
      unsigned v = ((const unsigned short *)px)[i];
      rr = ((v >> 12) & 0xF) * 17, gg = ((v >> 8) & 0xF) * 17, bb = ((v >> 4) & 0xF) * 17;
    } else if (fmt == GL_RGBA && type == GL_UNSIGNED_BYTE) {
      const unsigned char *p = (const unsigned char *)px + i * 4;
      rr = p[0], gg = p[1], bb = p[2];
    } else {
      return;
    }
    r += rr, g += gg, b += bb, k++;
  }
  if (k)
    debugPrintf("[gl] tex %dx%d type 0x%x avg RGB %lu,%lu,%lu\n", w, h, type, r / k, g / k, b / k);
}

/* RGBA4444 -> RGBA8888: Mesa's ES 1 path took the 4444 atlases wrong (the
 * world was stripes until this). */
static unsigned char *expand_4444(const void *px, int w, int h) {
  if (!px || w <= 0 || h <= 0 || w > 4096 || h > 4096)
    return NULL;
  const long n = (long)w * h;
  unsigned char *out = malloc((size_t)n * 4);
  if (!out)
    return NULL;
  const unsigned short *in = (const unsigned short *)px;
  for (long i = 0; i < n; i++) {
    unsigned v = in[i];
    out[i * 4 + 0] = (unsigned char)(((v >> 12) & 0xF) * 17);
    out[i * 4 + 1] = (unsigned char)(((v >> 8) & 0xF) * 17);
    out[i * 4 + 2] = (unsigned char)(((v >> 4) & 0xF) * 17);
    out[i * 4 + 3] = (unsigned char)((v & 0xF) * 17);
  }
  return out;
}

/* Write one decoded texture out as a 24-bit BMP (plus its alpha as grey) so
 * the textures the game actually samples can be looked at on a PC. Used to
 * find out why the iron-sight texture renders white. Bounded: only the
 * square sizes the HUD/weapons use, at most ten files. */
static int s_dumped;

static void dump_texture(int w, int h, unsigned fmt, unsigned type, const void *px) {
  static int n128, n256, n512;
  if (!px || w != h)
    return;
  /* The first ten square uploads were all 512x512 placeholders, so cap by
   * size: the sight/weapon atlases are the small ones. */
  if (w == 128 && n128 < 8)
    n128++;
  else if (w == 256 && n256 < 8)
    n256++;
  else if (w == 512 && n512 < 4)
    n512++;
  else
    return;
  const long n = (long)w * h;
  unsigned char *rgba = malloc((size_t)n * 4);
  if (!rgba)
    return;
  if (type == 0x8033u) { /* 4444 */
    const unsigned short *in = (const unsigned short *)px;
    for (long i = 0; i < n; i++) {
      const unsigned v = in[i];
      rgba[i * 4 + 0] = (unsigned char)(((v >> 12) & 0xF) * 17);
      rgba[i * 4 + 1] = (unsigned char)(((v >> 8) & 0xF) * 17);
      rgba[i * 4 + 2] = (unsigned char)(((v >> 4) & 0xF) * 17);
      rgba[i * 4 + 3] = (unsigned char)((v & 0xF) * 17);
    }
  } else if (fmt == 0x1908u && type == 0x1401u) { /* RGBA8888 */
    memcpy(rgba, px, (size_t)n * 4);
  } else if (fmt == 0x1906u && type == 0x1401u) { /* GL_ALPHA */
    const unsigned char *in = (const unsigned char *)px;
    for (long i = 0; i < n; i++) {
      rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = in[i];
      rgba[i * 4 + 3] = 255;
    }
  } else {
    free(rgba);
    return;
  }
  char dir[DCR_PATH_MAX];
  snprintf(dir, sizeof dir, "%s/texdump", dcr_game_root());
  mkdir(dir, 0777);
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/tex%02d_%dx%d.bmp", dir, s_dumped, w, h);
  FILE *f = fopen(path, "wb");
  if (!f) {
    free(rgba);
    return;
  }
  const int stride = (w * 3 + 3) & ~3;
  const unsigned datasize = (unsigned)stride * (unsigned)h;
  unsigned char hdr[54] = {0};
  hdr[0] = 'B', hdr[1] = 'M';
  const unsigned filesize = 54 + datasize;
  memcpy(hdr + 2, &filesize, 4);
  const unsigned off = 54;
  memcpy(hdr + 10, &off, 4);
  const unsigned dib = 40;
  memcpy(hdr + 14, &dib, 4);
  memcpy(hdr + 18, &w, 4);
  memcpy(hdr + 22, &h, 4);
  hdr[26] = 1, hdr[28] = 24;
  memcpy(hdr + 34, &datasize, 4);
  fwrite(hdr, 1, 54, f);
  unsigned char *row = malloc((size_t)stride);
  if (row) {
    for (int y = 0; y < h; y++) {
      memset(row, 0, (size_t)stride);
      for (int x = 0; x < w; x++) {
        const unsigned char *p4 = rgba + ((size_t)y * w + x) * 4;
        row[x * 3 + 0] = p4[2];
        row[x * 3 + 1] = p4[1];
        row[x * 3 + 2] = p4[0];
      }
      fwrite(row, 1, (size_t)stride, f);
    }
    free(row);
  }
  fclose(f);
  free(rgba);
  s_dumped++;
  debugPrintf("[gl] texture dumped: %s (avg alpha row0 %d)\n", path, rgba ? 0 : 0);
}

static void wrap_glTexImage2D(unsigned target, int level, int ifmt, int w, int h, int border,
                              unsigned fmt, unsigned type, const void *px) {
  if (!s_real_teximg)
    return;
  if (level == 0 && px)
    dump_texture(w, h, fmt, type, px);
  if (level == 0) {
    int id = (int)s_last_bind;
    if (id <= 0)
      id = geti(GL_TEXTURE_BINDING_2D);
    if (id > 0)
      texmap_note((unsigned)id, w, h, fmt, type);
  }
  if (s_tex_logged < 24 && g_mc1_cfg.gl_log) {
    s_tex_logged++;
    debugPrintf("[gl] glTexImage2D(level %d, %dx%d, ifmt 0x%x, fmt 0x%x, type 0x%x, %s)\n", level,
                w, h, ifmt, fmt, type, px ? "pixels" : "null");
    tex_stats(w, h, fmt, type, px);
  }
  if (g_mc1_cfg.tex_fix && level == 0 && type == GL_UNSIGNED_SHORT_4444 && px) {
    unsigned char *wide = expand_4444(px, w, h);
    if (wide) {
      s_real_teximg(target, level, (int)GL_RGBA, w, h, border, GL_RGBA, GL_UNSIGNED_BYTE, wide);
      free(wide);
      return;
    }
  }
  s_real_teximg(target, level, ifmt, w, h, border, fmt, type, px);
}

static void wrap_glTexSubImage2D(unsigned target, int level, int x, int y, int w, int h,
                                 unsigned fmt, unsigned type, const void *px) {
  if (!s_real_texsub)
    return;
  if (s_sub_logged < 12) {
    s_sub_logged++;
    debugPrintf("[gl] glTexSubImage2D(level %d, %dx%d at %d,%d, fmt 0x%x, type 0x%x)\n", level, w, h,
                x, y, fmt, type);
  }
  if (g_mc1_cfg.tex_fix && type == GL_UNSIGNED_SHORT_4444 && px) {
    unsigned char *wide = expand_4444(px, w, h);
    if (wide) {
      s_real_texsub(target, level, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, wide);
      free(wide);
      return;
    }
  }
  s_real_texsub(target, level, x, y, w, h, fmt, type, px);
}

static void (*s_real_texparam)(unsigned, unsigned, int);
static void wrap_glTexParameteri(unsigned target, unsigned pname, int param) {
  if (g_mc1_cfg.tex_fix && pname == GL_TEXTURE_MIN_FILTER &&
      (param == 0x2700 || param == 0x2701 || param == 0x2702 || param == 0x2703)) {
    param = 0x2601; /* GL_LINEAR */
    if (!s_nomip_logged++) {
      s_nomip_logged++;
      debugPrintf("[gl] mipmap filtering replaced by GL_LINEAR (level 0 only)\n");
    }
  }
  if (s_real_texparam)
    s_real_texparam(target, pname, param);
}

/* ------------------------------------------------------------ PVRTC ----
 * The game's textures are PVRTC (BTEX files) and the engine's own software
 * decoder gets the 2 bpp ones wrong (white models, striped alpha). The
 * mcsandstorm_nx port solved it by advertising GL_IMG_texture_compression_pvrtc
 * so the engine uploads the compressed levels, which are decoded here. */
extern int mc1_pvrtc_decode(const uint8_t *src, size_t src_len, int w, int h, int two_bpp, uint8_t *dst);

static const unsigned char *(*s_real_getstring)(unsigned);
static unsigned long s_pvrtc_count;

static const unsigned char *wrap_glGetString(unsigned name) {
  const unsigned char *s = s_real_getstring ? s_real_getstring(name) : NULL;
  if (name == 0x1F03u /*GL_EXTENSIONS*/ && s) {
    static char *ext;
    if (!ext) {
      const size_t n = strlen((const char *)s);
      ext = malloc(n + 48);
      if (ext)
        snprintf(ext, n + 48, "%s%sGL_IMG_texture_compression_pvrtc ", (const char *)s,
                 n && s[n - 1] != ' ' ? " " : "");
    }
    if (ext)
      s = (const unsigned char *)ext;
  }
  return s;
}

static void (*s_real_cti2d)(unsigned, int, unsigned, int, int, int, int, const void *);
static int s_pv_logged;

static void wrap_glCompressedTexImage2D(unsigned target, int level, unsigned ifmt, int w, int h,
                                        int border, int size, const void *data) {
  if (ifmt < 0x8C00u || ifmt > 0x8C03u) {
    if (s_real_cti2d)
      s_real_cti2d(target, level, ifmt, w, h, border, size, data);
    return;
  }
  if (!s_real_teximg)
    s_real_teximg = (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *))
        dcr_gl_lookup("glTexImage2D");
  /* 2 or 4 bpp by the data size: the engine names this game's 2 bpp levels
   * with the 4 bpp formats. */
  int two = ifmt == 0x8C01u || ifmt == 0x8C03u;
  {
    const int nb2 = (w / 8 > 2 ? w / 8 : 2) * (h / 4 > 2 ? h / 4 : 2) * 8;
    const int nb4 = (w / 4 > 2 ? w / 4 : 2) * (h / 4 > 2 ? h / 4 : 2) * 8;
    if (size == nb2 && size != nb4)
      two = 1;
    else if (size == nb4 && size != nb2)
      two = 0;
    if (s_pv_logged < 12) {
      s_pv_logged++;
      debugPrintf("[gl] PVRTC %dx%d level %d format 0x%x, %d bytes: as %d bpp\n", w, h, level, ifmt,
                  size, two ? 2 : 4);
    }
  }
  unsigned char *rgba = (w > 0 && h > 0) ? malloc((size_t)w * (size_t)h * 4) : NULL;
  if (!rgba || !data ||
      mc1_pvrtc_decode((const uint8_t *)data, size > 0 ? (size_t)size : 0, w, h, two, rgba) != 0) {
    debugPrintf("[gl] PVRTC %dx%d level %d (format 0x%x, %d bytes): not decoded\n", w, h, level, ifmt,
                size);
    free(rgba);
    return;
  }
  s_pvrtc_count++;
  if (s_real_teximg)
    s_real_teximg(target, level, (int)0x1908u, w, h, border, 0x1908u, 0x1401u, rgba);
  free(rgba);
}

/* ---------------------------------------------------------------- lights
 * The engine hands its lights colours far above 1 (a colour multiplied by an
 * intensity: 50, 45.5, 41...). The phones' ES 1 drivers clamped light colours
 * to 0..1; Mesa does not, so every lit surface -- characters, weapons, and the
 * iron sight when aiming down it -- was drawn blown-out white. Clamp AMBIENT,
 * DIFFUSE and SPECULAR here, exactly as the phones did. (This is the same fix
 * the mcsandstorm_nx port documents for its white models.) */
static void (*s_real_lightfv)(unsigned, unsigned, const float *);
static int s_light_logged;

static void wrap_glLightfv(unsigned light, unsigned pname, const float *params) {
  if (params && pname >= 0x1200u && pname <= 0x1202u) {
    float c[4];
    for (int i = 0; i < 4; i++) {
      const float v = params[i];
      c[i] = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    }
    if (g_mc1_cfg.gl_log && s_light_logged < 8) {
      s_light_logged++;
      debugPrintf("[gl] glLightfv clamped (0x%x, 0x%x): %g %g %g -> %g %g %g\n", light, pname,
                  (double)params[0], (double)params[1], (double)params[2], (double)c[0],
                  (double)c[1], (double)c[2]);
    }
    if (s_real_lightfv)
      s_real_lightfv(light, pname, c);
    return;
  }
  if (s_real_lightfv)
    s_real_lightfv(light, pname, params);
}

/* ---------------------------------------------------------- texture env */
static void (*s_real_texenvi)(unsigned, unsigned, int);
static void (*s_real_texenvf)(unsigned, unsigned, float);
static int s_env_logged;

static int env_param(unsigned pname, int param) {
  if (pname == GL_TEXTURE_ENV_MODE && param == (int)GL_COMBINE) {
    if (!s_combine_logged++) {
      s_combine_logged++;
      debugPrintf("[gl] GL_COMBINE replaced by GL_MODULATE (ES 1 combine experiment)\n");
    }
    return (int)GL_MODULATE;
  }
  return param;
}

static void wrap_glTexEnvi(unsigned target, unsigned pname, int param) {
  if (s_env_logged < 24) {
    s_env_logged++;
    debugPrintf("[gl] glTexEnvi(target 0x%x, pname 0x%x, param 0x%x)\n", target, pname,
                (unsigned)param);
  }
  if (s_real_texenvi)
    s_real_texenvi(target, pname, env_param(pname, param));
}

static void wrap_glTexEnvf(unsigned target, unsigned pname, float param) {
  if (s_env_logged < 24) {
    s_env_logged++;
    debugPrintf("[gl] glTexEnvf(target 0x%x, pname 0x%x, param %d)\n", target, pname, (int)param);
  }
  if (s_real_texenvf)
    s_real_texenvf(target, pname, (float)env_param(pname, (int)param));
}

/* -------------------------------------------------------------- the hook */
uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  if (!name)
    return 0;
  if (real) {
    if (!strcmp(name, "glGetIntegerv")) {
      s_real_getiv = (void (*)(unsigned, int *))real;
      return 0;
    }
    if (!strcmp(name, "glGetFloatv")) {
      s_real_getfv = (void (*)(unsigned, float *))real;
      return 0;
    }
    if (!strcmp(name, "glViewport")) {
      s_real_viewport = (void (*)(int, int, int, int))real;
      return (uintptr_t)wrap_glViewport;
    }
    if (!strcmp(name, "glScissor")) {
      s_real_scissor = (void (*)(int, int, int, int))real;
      return (uintptr_t)wrap_glScissor;
    }
    if (!strcmp(name, "glGetString")) {
      s_real_getstring = (const unsigned char *(*)(unsigned))real;
      return (uintptr_t)wrap_glGetString;
    }
    if (!strcmp(name, "glCompressedTexImage2D")) {
      s_real_cti2d =
          (void (*)(unsigned, int, unsigned, int, int, int, int, const void *))real;
      return (uintptr_t)wrap_glCompressedTexImage2D;
    }
    if (!strcmp(name, "glLightfv")) {
      s_real_lightfv = (void (*)(unsigned, unsigned, const float *))real;
      return (uintptr_t)wrap_glLightfv;
    }
    if (!strcmp(name, "glBindTexture")) {
      s_real_bindtex = (void (*)(unsigned, unsigned))real;
      return (uintptr_t)wrap_glBindTexture;
    }
    if (!strcmp(name, "glVertexPointer")) {
      s_real_vptr = (void (*)(int, unsigned, int, const void *))real;
      return (uintptr_t)wrap_glVertexPointer;
    }
    if (!strcmp(name, "glColorPointer")) {
      s_real_cptr = (void (*)(int, unsigned, int, const void *))real;
      return (uintptr_t)wrap_glColorPointer;
    }
    if (!strcmp(name, "glTexCoordPointer")) {
      s_real_tptr = (void (*)(int, unsigned, int, const void *))real;
      return (uintptr_t)wrap_glTexCoordPointer;
    }
    if (!strcmp(name, "glDrawArrays")) {
      s_real_drawarrays = (void (*)(unsigned, int, int))real;
      return (uintptr_t)wrap_glDrawArrays;
    }
    if (!strcmp(name, "glDrawElements")) {
      s_real_drawelements = (void (*)(unsigned, int, unsigned, const void *))real;
      return (uintptr_t)wrap_glDrawElements;
    }
    if (!strcmp(name, "glTexImage2D")) {
      s_real_teximg =
          (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *))real;
      return (uintptr_t)wrap_glTexImage2D;
    }
    if (!strcmp(name, "glTexSubImage2D")) {
      s_real_texsub = (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned,
                                const void *))real;
      return (uintptr_t)wrap_glTexSubImage2D;
    }
    if (!strcmp(name, "glTexParameteri")) {
      s_real_texparam = (void (*)(unsigned, unsigned, int))real;
      return (uintptr_t)wrap_glTexParameteri;
    }
    if (!strcmp(name, "glTexEnvi")) {
      s_real_texenvi = (void (*)(unsigned, unsigned, int))real;
      return (uintptr_t)wrap_glTexEnvi;
    }
    if (!strcmp(name, "glTexEnvf")) {
      s_real_texenvf = (void (*)(unsigned, unsigned, float))real;
      return (uintptr_t)wrap_glTexEnvf;
    }
    return 0; /* the backend has it: leave it alone */
  }
  for (unsigned i = 0; i < NALIASES; i++)
    if (!strcmp(name, k_aliases[i].oes)) {
      uintptr_t core = dcr_gl_lookup(k_aliases[i].core);
      if (core) {
        if (s_missing < 40) {
          s_missing++;
          debugPrintf("[gl] %s -> %s (OES alias)\n", name, k_aliases[i].core);
        }
        return core;
      }
      break;
    }
  if (s_missing < 40) {
    s_missing++;
    debugPrintf("[gl] %s is not in the GL backend: a no-op stands in\n", name);
  }
  return (uintptr_t)gl_missing;
}
