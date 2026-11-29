/* mc1_path.c -- where the engine looks for its data vs. where the data packs
 * put it.
 *
 * The engine opens absolute Android paths:
 *
 *   /sdcard/gameloft/games/sandstorm/data_common.pak
 *   /sdcard/gameloft/games/sandstorm/gll_res.pak        (through GetResourcePath)
 *
 * The runtime maps that prefix into the game folder (dcr_path.c):
 *
 *   <game folder>/gameloft/games/sandstorm/data_common.pak
 *
 * The data packs as Gameloft shipped them, however, unpack with one more
 * "sandstorm" level (the download's inner folder):
 *
 *   <game folder>/gameloft/games/sandstorm/sandstorm/data_common.pak
 *
 * This hook is the last step of that translation: when the translated path is
 * not there but the same file one level deeper is, the deeper one is used. It
 * runs for every open, stat and opendir, so both layouts work, and the
 * launcher's check accepts both too.
 *
 * MIT.
 */
#include <stdio.h>
#include <string.h>

#include "dcr_path.h"
#include "dcr_setup.h"
#include "rt_settings.h"

#include "mc1.h"

static int exists(const char *p) { return rt_file_size(p) > 0; }

/* The runtime hands this hook the path it translated AND the same buffer as
 * `out` when it had to build the translation itself (dcr_path.h: "real may be
 * `out` itself"). Writing the result into `out` while reading `real` then
 * overlaps: the "sandstorm/" insert lands on the source string's own head, and
 * the strcpy that follows reads back what it just wrote -- it never meets a
 * NUL and runs up the stack until it hits an unmapped page (the first hardware
 * crash: data abort in strcpy, far = the page above the thread's stack).
 * Build the candidate in a private buffer, then copy it out. */
const char *mc1_fix_data_path(const char *real, char *out, size_t cap) {
  if (!real)
    return real;
  /* Only the engine's own folder is a candidate: a stray "sandstorm" level
   * under anything else is none of the port's business. */
  const char *mark = strstr(real, "gameloft/games/sandstorm/");
  if (!mark || exists(real))
    return real;
  const char *rest = mark + strlen("gameloft/games/sandstorm/");
  if (!strncmp(rest, "sandstorm/", 10))
    return real; /* already the deep layout */
  const size_t head = (size_t)(rest - real);
  const size_t tail = strlen(rest);
  char tmp[DCR_PATH_MAX];
  if (head + 10 + tail + 1 > sizeof tmp || cap < head + 10 + tail + 1)
    return real;
  memcpy(tmp, real, head);
  memcpy(tmp + head, "sandstorm/", 10);
  memcpy(tmp + head + 10, rest, tail + 1);
  if (!exists(tmp))
    return real;
  memcpy(out, tmp, head + 10 + tail + 1);
  return out;
}

/* The engine's data is complete enough to start when these are there: its
 * boot opens the common and characters paks and the Flash HUD first, and the
 * rest follows once a level loads. */
int mc1_data_files_present(const char *dir) {
  static const char *const need[] = {"data_common.pak", "data_characters.pak", "HUD.swf"};
  char path[DCR_PATH_MAX];
  for (unsigned i = 0; i < sizeof need / sizeof need[0]; i++) {
    snprintf(path, sizeof path, "%s/%s/%s", dcr_game_root(), dir, need[i]);
    if (!exists(path))
      return 0;
  }
  return 1;
}

/* The runtime's callback (dcr_path.h). */
const char *port_path_fixup(const char *real, char *out, size_t cap) {
  return mc1_fix_data_path(real, out, cap);
}
