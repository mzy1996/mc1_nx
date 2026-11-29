/* mc1_launcher.c -- the launcher's pre-flight check for Modern Combat:
 * Sandstorm, and the build chooser.
 *
 * The launcher (64-bit) runs before the game program is installed, so it is
 * the only place a player can read what is wrong before anything is written
 * to the SD card. It answers these hooks:
 *
 *   port_launcher_prepare  when more than one game APK is present, ask which
 *                          one to run and record the answer (build.txt);
 *   port_launcher_check    the game data is where the engine will look for it;
 *   port_launcher_apk_note which engine build the APK carries, by the size of
 *                          libsandstorm.so (lib/armeabi-v7a/ or lib/armeabi/).
 *
 * Nothing is unpacked here: the game program takes the library out of the APK
 * it is told to use.
 *
 * MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

#include <switch.h>

#include "launcher.h"
#include "port_config.h"
#include "rt_apkfind.h"

/* Both ABIs a Sandstorm APK has been seen with; the first that is there wins. */
static const char *const k_lib_entries[] = {"lib/armeabi/libsandstorm.so",
                                            "lib/armeabi-v7a/libsandstorm.so"};
#define NLIBENTRIES (sizeof k_lib_entries / sizeof k_lib_entries[0])

#define MC1_CHOICE_FILE "/switch/" PORT_NAME "/build.txt"
#define MC1_MAX_APKS 8

static int in_game_dir(const char *rel, unsigned long *size) {
  char path[512];
  snprintf(path, sizeof path, "/switch/" PORT_NAME "/%s", rel);
  struct stat st;
  if (stat(path, &st) != 0 || st.st_size <= 0)
    return 0;
  if (size)
    *size = (unsigned long)st.st_size;
  return 1;
}

/* The layouts this port reads. The engine opens
 * /sdcard/gameloft/games/sandstorm/data_common.pak, which the runtime maps to
 * <game folder>/gameloft/games/sandstorm/data_common.pak; the data packs as
 * shipped by Gameloft unpack one level deeper, so that layout is accepted too
 * (mc1_path.c's fixup serves it at run time). */
static const char *const k_data_dirs[] = {
    "gameloft/games/sandstorm",           /* files straight in the folder */
    "gameloft/games/sandstorm/sandstorm", /* the download's inner folder */
};

/* Any installed override (a forwarder id folder with an exefs.nsp): its
 * presence is the one piece of evidence a failed start cannot fake. */
static int find_override(char *out, size_t cap) {
  DIR *d = opendir("/atmosphere/contents");
  if (!d)
    return 0;
  int n = 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    if (strncmp(e->d_name, "05", 2))
      continue;
    char path[512];
    snprintf(path, sizeof path, "/atmosphere/contents/%s/exefs.nsp", e->d_name);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 0) {
      n++;
      if (out && cap)
        snprintf(out, cap, "%s", e->d_name);
    }
  }
  closedir(d);
  return n;
}

/* =========================================================== build chooser */
typedef struct {
  char name[256];    /* file name, as the game program will see it */
  unsigned long lib; /* size of the engine library inside it */
  const char *build;
} Mc1Apk;

typedef struct {
  unsigned long size;
  const char *what;
} LibProbe;

static int lib_probe(const RtZipEntry *e, void *ctx) {
  LibProbe *p = ctx;
  for (unsigned i = 0; i < NLIBENTRIES; i++)
    if (!strcmp(e->name, k_lib_entries[i])) {
      p->size = e->size;
      p->what = k_lib_entries[i];
      return 1; /* stop */
    }
  return 0;
}

static int probe_apk(const char *path, LibProbe *p, RtZipEntryFn fn) {
  memset(p, 0, sizeof *p);
  return rt_zip_walk_path(path, fn, p);
}

/* Labelled by the library's size: the APKs in the wild carry a few engine
 * builds, and the size is what the port logs. */
static const char *build_of(unsigned long lib) {
  if (lib == MC1_LIB_SIZE_103)
    return "3.4.2";
  return "unknown";
}

static int scan_apks(Mc1Apk *out, int cap) {
  DIR *d = opendir("/switch/" PORT_NAME);
  if (!d)
    return 0;
  int n = 0;
  struct dirent *e;
  while ((e = readdir(d)) && n < cap) {
    size_t len = strlen(e->d_name);
    if (len < 5 || strcasecmp(e->d_name + len - 4, ".apk"))
      continue;
    char path[512];
    snprintf(path, sizeof path, "/switch/" PORT_NAME "/%s", e->d_name);
    LibProbe p;
    if (probe_apk(path, &p, lib_probe) != 0 || !p.size)
      continue;
    snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
    out[n].lib = p.size;
    out[n].build = build_of(p.size);
    n++;
  }
  closedir(d);
  return n;
}

static void save_choice(const char *name) {
  FILE *f = fopen(MC1_CHOICE_FILE, "wb");
  if (!f) {
    printf("  (could not write %s; the first APK found will be used)\n", MC1_CHOICE_FILE);
    return;
  }
  fprintf(f, "%s\n", name);
  fclose(f);
}

/* Draws the list and returns the chosen index, or -1 if the player asked to
 * stop. Plain text on the console, English, one line per build. */
static int choose_apk(const Mc1Apk *apks, int n) {
  PadState pad;
  padConfigureInput(8, HidNpadStyleSet_NpadStandard);
  padInitializeAny(&pad);
  int sel = 0;
  int redraw = 1;
  for (;;) {
    if (redraw) {
      consoleClear();
      printf("\x1b[1;1HModern Combat: Sandstorm -- choose the build to run\n\n");
      for (int i = 0; i < n; i++)
        printf("  %s %-8s  %s\n", i == sel ? ">" : " ", apks[i].build, apks[i].name);
      printf("\n  D-Pad: select    A: run    +: exit\n");
      consoleUpdate(NULL);
      redraw = 0;
    }
    padUpdate(&pad);
    u64 down = padGetButtonsDown(&pad);
    if (down & HidNpadButton_Plus)
      return -1;
    if (down & HidNpadButton_A)
      return sel;
    if (down & HidNpadButton_Down) {
      sel = (sel + 1) % n;
      redraw = 1;
    }
    if (down & HidNpadButton_Up) {
      sel = (sel + n - 1) % n;
      redraw = 1;
    }
    svcSleepThread(16000000ULL); /* 60 Hz */
  }
}

int port_launcher_prepare(void) {
  static Mc1Apk apks[MC1_MAX_APKS];
  int n = scan_apks(apks, MC1_MAX_APKS);
  if (n <= 1) {
    if (n == 1)
      save_choice(apks[0].name); /* keep build.txt honest when one is left */
    return 0;
  }
  int sel = choose_apk(apks, n);
  if (sel < 0)
    return 1; /* the player asked to stop: the launcher exits */
  save_choice(apks[sel].name);
  printf("\n  Starting %s (%s)\n", apks[sel].name, apks[sel].build);
  consoleUpdate(NULL);
  svcSleepThread(400000000ULL);
  consoleClear();
  return 0;
}

/* The files the engine reads before it can draw anything: the two paks its
 * boot opens first, and the Flash HUD. */
static const char *const k_data_files[] = {"data_common.pak", "data_characters.pak", "HUD.swf", NULL};

int port_launcher_check(char *status, size_t scap, char *help, size_t hcap) {
  const char *dir = NULL;
  for (unsigned i = 0; i < sizeof k_data_dirs / sizeof k_data_dirs[0] && !dir; i++) {
    char rel[256];
    int have = 1;
    for (const char *const *f = k_data_files; *f && have; f++) {
      snprintf(rel, sizeof rel, "%s/%s", k_data_dirs[i], *f);
      have = in_game_dir(rel, NULL);
    }
    if (have)
      dir = k_data_dirs[i];
  }
  if (dir) {
    char ov[256] = "";
    int n = find_override(ov, sizeof ov);
    if (n)
      snprintf(status, scap, "game data: %s | installed: %s", dir, ov);
    else
      snprintf(status, scap, "game data: %s | installed: none yet", dir);
    return 0;
  }
  snprintf(status, scap, "game data: MISSING");
  snprintf(help, hcap,
           "Copy the game's data folder to one of:\n"
           "  sdmc:/switch/" PORT_NAME "/gameloft/games/sandstorm/\n"
           "  sdmc:/switch/" PORT_NAME "/gameloft/games/sandstorm/sandstorm/\n"
           "    (data_common.pak, data_characters.pak, data_scenes.pak, ...,\n"
           "     gll_res.pak, HUD.swf, mainmenu.swf, sfx/)");
  return -1;
}

void port_launcher_apk_note(const char *apk_path) {
  if (launcher_bar_on() || !apk_path || !apk_path[0])
    return;
  LibProbe p;
  if (probe_apk(apk_path, &p, lib_probe) != 0 || !p.size) {
    printf("  engine: no libsandstorm.so in this APK\n");
    return;
  }
  printf("  engine: " MC1_LIB " %lu bytes -- %s, " MC1_VERSION "\n", p.size, p.what);
}

void port_launcher_instructions(void) {
  printf("  1. put your Modern Combat: Sandstorm APK in /switch/" PORT_NAME "\n"
         "     (any file name; it has to contain libsandstorm.so under\n"
         "     lib/armeabi-v7a/ or lib/armeabi/; if the screen above shows\n"
         "     an \"engine:\" line, this step is done)\n"
         "     several APKs are fine: the launcher then asks which to run\n");
}

void port_launcher_apk_help(void) {
  printf("\nNo APK with libsandstorm.so (lib/armeabi-v7a/ or lib/armeabi/) in\n"
         "/switch/" PORT_NAME ".\n"
         "Copy your Modern Combat: Sandstorm APK there (any name), or wrap a\n"
         "bare libsandstorm.so into one with tools/repack_apk.py.\n");
}



