# Changelog

## 1.0.0 — 2026-11-29

首个发布版。相对 0.0.1 的开发版，实机确认可用的部分：

* 渲染：光照颜色 clamp（人物/武器/开镜不再发白）、PVRTC 由移植层解码
  （贴图不再条纹/白块）、854x480 布局放大到窗口（UI 与过场不再错位）。
* 音频：引擎要 `.wav`、数据是 `.ogg` 的名字解析修好，音乐/音效/语音正常。
* 中文：`text.JP.lang` 与 `komatunap.ttf` 的中文补丁可随数据包使用。
* 开场视频：`logo.mjpeg`（由玩家的 `Intro.mp4` 转成）在引擎启动前播放。
* 按键：ZR 开火、ZL 开镜（单击）、B 蹲、A 近战、X 互动、R 手雷、Y 换弹、
  L 切枪、PLUS 暂停；`buttons.txt` 可让玩家自行调整。
* 输出：`switch/mc1_nx/mc1_nx.nro`（forwarder，SD 卡加载 32 位程序）。

## 0.0.1 — 2026-11-28

First public build of the port.

* **Engine** — `libsandstorm.so` (6965992 bytes, versionName 3.4.2) runs as an
  AArch32 process on the console's 32-bit support, on top of the vendored
  android32/dcr32 runtime (libnx32 + Mesa 20.1 nouveau).
* **Boot** — the Java activity's surface-created sequence, read out of
  `classes.dex` and reproduced call for call: `nativeGetJNIEnv`,
  `GLResLoader.nativeInit(0)`, the two `nativeGetTotalSounds*` queries,
  `GLMediaPlayer.nativeInit`, `Sandstorm.nativeInit`, then
  `SandstormRenderer.nativeInit(keyboard, 1, width, height, language)`.
* **Graphics** — an **OpenGL ES 1.1** context (the engine is fixed-function
  only); 97 `gl*` imports resolved through Mesa, with an OES alias table and a
  logging no-op fallback for anything the driver cannot name.
* **JNI** — the 55 engine→Java callbacks answered in C by name, with the
  argument positions from the dex (the audio API here registers file names
  first and then plays by id, unlike MC2).
* **Input** — pad mapped onto the game's own HUD controls, whose geometry was
  decoded from `data/menus/HUD1.array` (854x480 design space): thumbstick
  (145,360) travel 125, Fire (725,352), iron sight and crouch in the bottom
  corners, weapon widget (740,39), grenade throw, pause.
* **Language** — `[display] language` (`en, fr, de, es, it, jp, ru`) is passed
  to `SandstormRenderer.nativeInit()`; the engine has these seven and no
  Chinese (see `docs/PORT_STATUS.md`).
* **Audio** — stb_vorbis decode + audout mixer behind the GLMediaPlayer
  answers; files resolved under `gameloft/games/sandstorm/` including `sfx/`.
* **Data** — both data layouts accepted (`gameloft/games/sandstorm/` and the
  pack's inner `sandstorm/` folder) through the runtime's path-fixup hook;
  `tools/check_data.py` verifies the ZIP paks' CRCs and the `gll_*.pak`
  structure on the PC.
* **Build** — reproducible `./build.sh` + `./launcher/build.sh`; the NSO and
  NPDM checks run automatically and the NSP installs as a 32-bit forwarder
  payload (program id `0x01000000000010D3`).

### 2026-11-29: the rendering finished

* **The white models / white iron sight fixed**: the engine hands its lights
  colours far above 1 (diffuse 50, 45.49, 40.98); the phones' ES 1 drivers
  clamped them, Mesa does not. `glLightfv` now clamps AMBIENT/DIFFUSE/SPECULAR
  to 0..1. This is what left the characters, the weapon and the ADS view white.
* **PVRTC textures decoded by the port**: the engine's own software PVRTC
  decoder produces wrong 2 bpp images. `glGetString(GL_EXTENSIONS)` now
  advertises `GL_IMG_texture_compression_pvrtc` and `glCompressedTexImage2D`
  decodes the levels with `source/mc1_pvrtc.c` (ported from the
  mcsandstorm_nx port, MIT) and uploads RGBA.
* **`[display] render_size`**: 854x480 (default, the size the engine's HUD
  layout assumes; lifted to the window) or 1280x720 (the HUD laid out at the
  window's own size - the UI is not smaller relative to the screen, and a few
  of the engine's edge-anchored 2D elements mis-scale, so 854x480 stays the
  default).
* **`buttons.txt`**: written into the game folder on the first start (all
  lines commented out) so a player can move any controller button's virtual
  finger; the defaults stay this port's own layout.
* Both faults were named in the mcsandstorm_nx README, which is credited.

### Later on 2026-11-28, from the same hardware session

* **UI scaling / black bars fixed**: the engine's 2D layout assumes an 854x480
  surface (X in design units, Y scaled), which on a 1280x720 window left the
  cutscene bars 854 px wide instead of 1280. The engine is now given its
  design surface and the port lifts the frame to the window itself
  (`source/mc1_scale.c`).
* **Intro video**: `source/mc1_intro.c` (the MC2BP_NX approach) plays
  `logo.mjpeg`, built from the player's own LOGO.mp4 by
  `tools/make_intro.py`, before the engine starts; any button skips it.
* **Sound fixed**: the engine asks for `.wav` names, the data has `.ogg`;
  the resolver now applies the Java player's rule (cut at the first '.',
  append `.ogg`) and caches failures.

### First hardware run (2026-11-28)

* EGL + **OpenGL ES 1.1 on nouveau works**: `eglCreateContext(GLES 1)` succeeded,
  `glMatrixMode`/`glGenFramebuffersOES`/`glLightfv`/`glTexEnvx` all resolved,
  renderer `NV120`, `OpenGL ES-CM 1.1 Mesa 20.1.0-rc3`.
* Engine load, relocation, constructors, symbol lookup, JNI classes, data folder
  and `SandstormRenderer.nativeInit` all reached.
* **Fixed**: a crash in the data-path fixup — the runtime passes the same buffer
  as source and destination, and the inserted `"sandstorm/"` overwrote the
  source, making the following `strcpy` run away until it hit an unmapped page.
  The candidate path is now built in a private buffer first.
* **Fixed**: `[display] frame_rate` default read the choice index as a boolean,
  so the game started at 30 fps instead of 60.

**Not yet verified on hardware**: Mesa's ES 1.1 path on nouveau, ATC texture
decode by the engine, audio output, and the game itself. See
`docs/PORT_STATUS.md` §5.
