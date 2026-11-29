#!/usr/bin/env python3
"""Per-draw texture identity and vertex/texcoord pointers (diagnosis)."""
import io


def edit(path, pairs):
    with io.open(path, encoding="utf-8") as f:
        s = f.read()
    for a, b in pairs:
        if a not in s:
            print("MISS", path, repr(a[:60]))
            continue
        s = s.replace(a, b)
    with io.open(path, "w", encoding="utf-8", newline="") as f:
        f.write(s)
    print("ok", path)


edit("source/mc1_gl_oes.c", [
    ("""static void draw_state(const char *what, int count) {""",
     """/* ---- which texture each draw samples, and where its arrays are ---- */
static struct {
  unsigned id;
  int w, h;
  unsigned fmt, type;
} s_texmap[96];
static int s_ntex;
static void (*s_real_getiv)(unsigned, int *);
static void (*s_real_bindtexture)(unsigned, unsigned);
static unsigned s_bound2d;
static int s_tex_logged_full;
static void *s_vptr, *s_tptr;
static int s_vsize, s_tsize, s_vstride, s_tstride;

static void texmap_note(unsigned id, int w, int h, unsigned fmt, unsigned type) {
  for (int i = 0; i < s_ntex; i++)
    if (s_texmap[i].id == id) {
      s_texmap[i].w = w, s_texmap[i].h = h, s_texmap[i].fmt = fmt, s_texmap[i].type = type;
      return;
    }
  if (s_ntex < (int)(sizeof s_texmap / sizeof s_texmap[0])) {
    s_texmap[s_ntex].id = id;
    s_texmap[s_ntex].w = w, s_texmap[s_ntex].h = h;
    s_texmap[s_ntex].fmt = fmt, s_texmap[s_ntex].type = type;
    s_ntex++;
  }
}

static void draw_state(const char *what, int count) {"""),
    ("""  int light = isen ? isen(0x0B50 /*GL_LIGHTING*/) : -1;""",
     """  int texid = -1, texw = 0, texh = 0;
  unsigned texfmt = 0, textype = 0;
  if (s_real_getiv) {
    s_real_getiv(0x8069 /*GL_TEXTURE_BINDING_2D*/, &texid);
    for (int i = 0; i < s_ntex; i++)
      if ((int)s_texmap[i].id == texid) {
        texw = s_texmap[i].w, texh = s_texmap[i].h;
        texfmt = s_texmap[i].fmt, textype = s_texmap[i].type;
      }
  }
  int light = isen ? isen(0x0B50 /*GL_LIGHTING*/) : -1;"""),
    ("""  debugPrintf("[gl] draw %s n=%d: tex2d %d bind %d unit 0x%x clientunit 0x%x mode 0x%x "
              "arrays vtx %d texc %d col %d; lighting %d light0 %d colormat %d\\n",
              what, count, texon, bind, unit, client, mode, vtx, texc, col, light, light0,
              colmat);""",
     """  debugPrintf("[gl] draw %s n=%d: tex2d %d bind %d (%dx%d fmt 0x%x type 0x%x) unit 0x%x "
              "clientunit 0x%x mode 0x%x arrays vtx %d texc %d col %d; lighting %d light0 %d "
              "colormat %d; vptr %p (%d/%d) tptr %p (%d/%d)\\n",
              what, count, texon, bind, texw, texh, texfmt, textype, unit, client, mode, vtx, texc,
              col, light, light0, colmat, s_vptr, s_vsize, s_vstride, s_tptr, s_tsize, s_tstride);"""),
    ("""  if (real && !strcmp(name, "glDrawArrays")) {""",
     """  if (real && !strcmp(name, "glGetIntegerv")) {
    s_real_getiv = (void (*)(unsigned, int *))real;
    return 0;
  }
  if (real && !strcmp(name, "glVertexPointer")) {
    void (*fn)(int, unsigned, int, const void *) = (void (*)(int, unsigned, int, const void *))real;
    s_vsize = 0;
    /* stored by the wrapper below, which needs the call's arguments */
    (void)fn;
    return 0;
  }
  if (real && !strcmp(name, "glBindTexture")) {
    s_real_bindtexture = (void (*)(unsigned, unsigned))real;
    return 0;
  }
  if (real && !strcmp(name, "glDrawArrays")) {"""),
])

# The pointer wrapping has to happen at the call, so add proper wrappers.
edit("source/mc1_gl_oes.c", [
    ("""static void wrap_glDrawArrays(unsigned mode, int first, int count) {""",
     """static void wrap_glVertexPointer(int size, unsigned type, int stride, const void *ptr) {
  s_vptr = (void *)ptr, s_vsize = size, s_vstride = stride;
  typedef void (*fn)(int, unsigned, int, const void *);
  static fn real;
  if (!real)
    real = (fn)dcr_gl_lookup("glVertexPointer"), (void)0;
  if (real)
    real(size, type, stride, ptr);
}

static void wrap_glTexCoordPointer(int size, unsigned type, int stride, const void *ptr) {
  s_tptr = (void *)ptr, s_tsize = size, s_tstride = stride;
  typedef void (*fn)(int, unsigned, int, const void *);
  static fn real;
  if (!real)
    real = (fn)dcr_gl_lookup("glTexCoordPointer");
  if (real)
    real(size, type, stride, ptr);
}

static void wrap_glBindTexture(unsigned target, unsigned id) {
  s_bound2d = id;
  if (s_real_bindtexture)
    s_real_bindtexture(target, id);
}

static void wrap_glDrawArrays(unsigned mode, int first, int count) {"""),
    ("""  if (real && !strcmp(name, "glTexImage2D")) {""",
     """  if (real && !strcmp(name, "glVertexPointer")) {
    return (uintptr_t)wrap_glVertexPointer;
  }
  if (real && !strcmp(name, "glTexCoordPointer")) {
    return (uintptr_t)wrap_glTexCoordPointer;
  }
  if (real && !strcmp(name, "glBindTexture")) {
    s_real_bindtexture = (void (*)(unsigned, unsigned))real;
    return (uintptr_t)wrap_glBindTexture;
  }
  if (real && !strcmp(name, "glTexImage2D")) {"""),
    ("""static void wrap_glTexImage2D(unsigned target, int level, int ifmt, int w, int h, int border,
                              unsigned fmt, unsigned type, const void *px) {
  if (s_tex_logged < 24) {""",
     """static void wrap_glTexImage2D(unsigned target, int level, int ifmt, int w, int h, int border,
                              unsigned fmt, unsigned type, const void *px) {
  if (level == 0) {
    int id = -1;
    if (s_real_getiv)
      s_real_getiv(0x8069 /*GL_TEXTURE_BINDING_2D*/, &id);
    if (id >= 0)
      texmap_note((unsigned)id, w, h, fmt, type);
  }
  if (s_tex_logged < 24) {"""),
])
