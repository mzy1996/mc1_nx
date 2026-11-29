/* test_apkfind.c -- host test for the port's '|' alternatives in an APK
 * role's need list (runtime/source/rt_apkfind.c, the mc1_nx patch).
 *
 *   python3 tools/test_apkfind.py      # creates test_apkfind/ with fake APKs
 *   gcc -o test_apkfind tools/test_apkfind.c runtime/source/rt_apkfind.c \
 *       -Iruntime/source
 *   ./test_apkfind test_apkfind
 *
 * Prints one line per APK and exits 0 when both matched the game role.
 */
#include <stdio.h>
#include <string.h>

#include "rt_apkfind.h"

static const RtApkRole k_roles[] = {
    {.what = "the game",
     .name = "game.apk",
     .need = (const char *const[]){"lib/armeabi-v7a/libsandstorm.so|lib/armeabi/libsandstorm.so",
                                   NULL},
     .package = "com.gameloft.",
     .flags = RT_APK_PACKAGE_PREFIX},
};

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s <folder with a.apk b.apk>\n", argv[0]);
    return 2;
  }
  RtApkFound found;
  memset(&found, 0, sizeof found);
  int r = rt_apk_find(argv[1], k_roles, 1, NULL, &found);
  printf("rt_apk_find -> %d, summary: %s\n", r, found.summary);
  int ok = r == 0 && found.count[0] == 2;
  printf("%s\n", ok ? "ok: both ABI layouts matched the game role" : "FAIL");
  return ok ? 0 : 1;
}
