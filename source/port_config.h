/* port_config.h -- Modern Combat: Sandstorm for Switch (android32).
 *
 * MACROS ONLY: the runtime's exc32.S includes this header through
 * rt_settings.h, so nothing here may be C code (rt_boot.c's comment on
 * PORT_APK_ROLES notes that compound literals in the macro are fine -- they
 * only expand where a .c file uses it).
 *
 * The build this port runs is the Xperia Play / 2010 Android release:
 *
 *   com.gameloft.android.GAND.GloftMCHP   lib/armeabi/libsandstorm.so
 *                                        (6965992 bytes, ELF32 AArch32, EABI4)
 *
 * The engine is Gameloft's "sandstorm" engine (the same family as Modern
 * Combat 2: Black Pegasus), statically linked with Irrlicht and gameswf, and
 * it renders through OpenGL ES 1.1 fixed function -- not ES 2.
 *
 * MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

#define PORT_TITLE   "Modern Combat Sandstorm"
#define PORT_NAME    "mc1_nx"

/* The package the supported build declares. The runtime's Android path
 * translation (/data/data/<pkg>/files, /data/app/<pkg>-1/base.apk) is built
 * around it. */
#define PORT_PACKAGE "com.gameloft.android.GAND.GloftMCHP"

/* Where the game's native libraries are inside the APK. Two releases of the
 * same engine are in the wild: the Xperia Play / FWVGA build ships it under
 * lib/armeabi/ and the later full APKs under lib/armeabi-v7a/ (same file
 * name, same 6965992-byte build). The port accepts either: the setup looks in
 * the first directory and falls back to the second, and the APK role below
 * matches both. */
#ifndef PORT_ABI_DIR
#define PORT_ABI_DIR "lib/armeabi-v7a/"
#endif
#define PORT_ABI_DIR_ALT "lib/armeabi/"

/* The engine library, as the APK entry is named. */
#define MC1_LIB          "libsandstorm.so"
#define MC1_VERSION      "3.4.2"
#define MC1_LIB_SIZE_103 6965992UL

/* The engine keeps its data in <shared storage>/gameloft/games/sandstorm/;
 * the runtime maps that prefix into the game folder (dcr_path.c). */
#define RT_PATH_SD_SUBDIRS "gameloft"

/* The Java namespace the engine exports its entry points under (checked by
 * mc1_main.c before anything is called). */
#define MC1_PFX "Java_com_gameloft_android_GAND_GloftMCHP_"

/* The shared-storage folder the engine's Java side is handed (getPath /
 * getAbsolutePath); the data folder hangs under it. */
#define MC1_SD_PATH "/sdcard/gameloft/games/sandstorm/"

/* Any APK that carries the engine library is the game's, whatever it is
 * called (the runtime does not read its manifest for this port). The two ABI
 * paths are alternatives in one need entry: rt_apkfind.c's port patch reads
 * '|' as "either of these". */
#define PORT_APK_ROLES                                                                 \
  {.what = "the game",                                                                 \
   .name = "Modern Combat Sandstorm.apk",                                              \
   .need = (const char *const[]){"lib/armeabi-v7a/libsandstorm.so|lib/armeabi/libsandstorm.so", \
                                 NULL},                                                \
   .package = "com.gameloft.android.",                                                 \
   .flags = RT_APK_PACKAGE_PREFIX | RT_APK_PACKAGE_BONUS}

/* Audio is answered through the engine's own Java calls (GLMediaPlayer), not
 * through OpenSL ES, so the runtime's OpenSL layer is left out. */
#define RT_OPENSLES 0

/* The engine's own frame buffer setup expects 24-bit depth and 8-bit stencil
 * (the Adreno 205 it was built for had them); the GL layer falls back. */

#endif /* PORT_CONFIG_H */

