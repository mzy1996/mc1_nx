# Modern Combat: Sandstorm HD — Nintendo Switch
# 现代战争：沙漠风暴 HD — Nintendo Switch 移植（1.0.0）

**[English](README.md) | [中文](README.zh-CN.md)**

An unofficial port of Gameloft's *Modern Combat: Sandstorm HD* (Android
**armeabi**, Xperia Play build, versionName 3.4.2) to the Nintendo Switch,
running the game's own 32-bit engine — no emulator and no Java VM.

```
64-bit launcher NRO  ──installs──▶  32-bit game program (ExeFS override)
      (libnx)                          libnx32 + Mesa 32-bit (nouveau)
```

The engine (`libsandstorm.so`, an Irrlicht + gameswf build) runs as an
AArch32 process on the console's own 32-bit execution support, with libnx32
underneath and Mesa 20.1's nouveau driver for graphics. The Java layer the
engine expects is answered in C (`JNI` by name), which is what makes the
engine's audio, resource loading and device queries work.

## Status

**First hardware run done:** the game boots to the engine's own init with
an OpenGL ES 1.1 context (see
[docs/PORT_STATUS.md](docs/PORT_STATUS.md#实机记录2026-11-28第一次上机)).
Rendering and gameplay are not verified yet.

| | |
|---|---|
| Build (32-bit NSO + NPDM + NSP, 64-bit NRO) | working, reproducible |
| NSO segments/hashes, NSP structure, forwarder retargeting | `tools/check_nso.py`, `tools/check_npdm.py` pass |
| Import binding (182 non-GL imports, 97 GL entry points) | 182/182 bound, 0 missing |
| Boot sequence | reconstructed instruction-by-instruction from `classes.dex` |
| Input geometry | from the game's own HUD data (`data/menus/HUD1.array`) |
| Graphics on hardware (Mesa GLES 1.1 on nouveau) | **ES 1.1 context + `gl*` entry points confirmed**; drawing not reached yet |
| ATC textures, audio, game logic | **unverified** |

The engine is OpenGL ES 1.1 fixed-function only: it imports no ES 2 shader
entry point. The port therefore makes an **ES 1.1** EGL context (the game's
`SandstormRenderer` receives a `GL10` on Android) and lets the engine's own
Irrlicht GL driver draw into it. See [docs/PORT_STATUS.md](docs/PORT_STATUS.md)
for what that means on Mesa's nouveau driver and what to look at first.

## What you need

* The game's APK: a build whose engine library — `libsandstorm.so` under
  `lib/armeabi-v7a/` or `lib/armeabi/` — is **6965992 bytes** (versionName
  3.4.2, the Xperia Play / FWVGA release), plus the matching extracted data.
* A Switch with Atmosphère (32-bit homebrew support) and sphaira (or any
  launcher that can install a forwarder for an NRO).

Nothing of the game is in this repository: no APK, no data, no textures. The
APK and its data are yours to supply.

## Building

Requires devkitPro with devkitA64 and devkitARM, and MSYS2.

```sh
./build.sh                # the 32-bit game program (build/mc1_nx.nsp)
./launcher/build.sh       # the 64-bit launcher NRO (launcher/mc1_nx.nro)
./package.sh              # both, plus a release zip in dist/
```

`build.sh` ends with the port's own artifact checks (`tools/check_nso.py`,
`tools/check_npdm.py`), so a broken NSO or NPDM fails the build instead of the
console. Rebuilding `source/imports.c` (after adding a source file or changing
`tools/imports.cfg`):

```sh
python3 runtime/tools/gen_imports.py --port .          # needs imports_needed.txt
```

## SD card layout

```
sdmc:/switch/mc1_nx/
├── mc1_nx.nro
├── <any name>.apk                       ← must contain libsandstorm.so (v7a or armeabi)
└── gameloft/games/sandstorm/
    ├── data_*.pak  (8 files, ZIP)
    ├── gll_font.pak  gll_res.pak  gll_str.pak
    ├── HUD.swf  HUD_Multi.swf  mainmenu.swf  LOGO.mp4  oconf.bar
    └── sfx/  (the .ogg files)  and the .ttf fonts
```

The data pack as downloaded unpacks one level deeper
(`gameloft/games/sandstorm/sandstorm/`); both layouts are accepted (the port's
path fixup serves the deeper one, `mc1_path.c`). Verify a copied folder with
`python3 tools/check_data.py`.

## Resolution and the HUD

The engine's layout is written for **854x480** (FWVGA) and is not fully
resolution independent: on a 1280x720 surface it scales HUD Y by 720/480 but
leaves X in design units, which put the cutscene bars at 854 instead of 1280 px
wide (measured on hardware). So the port gives the engine exactly its design
surface — `SandstormRenderer.nativeInit(..., 854, 480)` — renders into the
bottom-left 854x480 of the window, and lifts that to 720p/1080p itself
(`source/mc1_scale.c`, one texture copy + one quad per frame). Every engine
coordinate is then in the space the game was written for, and touch coordinates
are design coordinates again.

## Intro video

The engine has no video decoder: on Android the intro (`LOGO.mp4`) was played by
the Java `MediaPlayer`. Same solution as MC2BP_NX: the port carries a small
MJPEG player (`source/mc1_intro.c`) and reads a file built from the player's own
video:

```sh
python3 tools/make_intro.py LOGO.mp4 logo.mjpeg     # needs ffmpeg
# copy logo.mjpeg to sdmc:/switch/mc1_nx/
```

Any button skips it. Without the file the game simply starts without the logo.

## Language

The engine ships seven languages: **English, French, German, Spanish,
Italian, Japanese, Russian** — its own `LANGUAGE_NAMES` table, and the data
has `text.<LANG>.lang` plus 48 glyph-coverage files for each. **There is no
Chinese**: no `text.ZH.lang`, no `.glyph`, and nothing in the Java layer maps
a Chinese locale. The port starts the game in English by default; pick one of
the seven with `config.ini`:

```ini
[display]
language = en      ; en, fr, de, es, it, jp, ru
```

(That is the language `SandstormRenderer.nativeInit()` is given at start; the
game's own settings menu can still change it at run time.)

**The Chinese "fixed" APK** (Bilibili, 阳光的酥皮) **replaces the Japanese
slot**: its `text.JP.lang` is Chinese and its Japanese font `komatunap.ttf` is
a CJK one; the other six languages are untouched. To play it on the Switch,
extract the data that APK carries (`python3 tools/extract_apk_data.py
<that.apk> gameloft_zh`), copy it to the SD card and set `language = jp`.
Its `.glyph` character sets were not regenerated, so some characters may be
missing — see [docs/CHINESE.md](docs/CHINESE.md).

## Controls

| Switch | Action |
|---|---|
| **ZR** | fire (hold) |
| **ZL** | aim down the sights (a click; the HUD button toggles) |
| **B** | crouch (hold) |
| **A** | melee |
| **X** | context action: the port finds the orange interaction prompt in the last frame and taps it |
| **Y** | reload (tap on the weapon widget) |
| **L** | switch weapon (swipe on the weapon widget) |
| **R** | throw grenade |
| **+** | pause (the HUD's pause button, and Android BACK) |
| **−** | Android MENU key |
| **D-pad** | Android D-pad key codes |
| **Left stick** | move (synthetic finger on `Thumbstick_move`, centre 145,360, travel 125) |
| **Right stick** | look (synthetic finger dragged over `Thumbstick_camera`, the whole screen) |
| **Touch screen** | menus and on-screen buttons, passed straight through |
| **R + L + −** | save a frame as `capture-NNN.bmp` |

All touch coordinates are in the HUD's own 854×480 design space and are
scaled to the surface; the HUD data they come from is decoded in
[docs/analysis/mc1_data_report.md](docs/analysis/mc1_data_report.md).

The buttons above are the defaults. On its first start the port writes
`buttons.txt` into the game folder (every line commented out) — uncomment a
line and set `NAME x y` (854×480 design coordinates, `x = -1` turns the button
off) to move any of them, e.g. when a HUD icon sits elsewhere on your copy:

```ini
#ZR 725 352      fire
#ZL 814 440      aim
#B  40 440      crouch
#A 427 397      melee
#X 418 133      interaction (fallback; the orange icon is found automatically)
#R 795 135      grenade
#Y 740  39      reload
#PLUS 40 40     pause
```


## Layout

| path | |
|---|---|
| `source/` | the port: boot sequence, JNI answers, GL, audio, input, paths |
| `launcher/` | the 64-bit NRO that installs and starts the 32-bit program |
| `runtime/` | the android32/dcr32 runtime this port is built on (vendored) |
| `tools/` | build, packaging, checking and asset-analysis scripts |
| `docs/` | status, first-test guide, and the data/Java analyses |

## Credits

* [android32 / dcr32](https://github.com/aks796/android32) — the 32-bit proper
  runtime this port is built on.
* [MC2BP_NX](../MC2BP_NX) — the Modern Combat 2 port whose runtime integration,
  JNI model and launcher conventions this port follows; the engine is the same
  Gameloft "sandstorm" family.
* [MC2BPegasus-Vita](https://github.com/WolffsRoom/MC2BPegasus-Vita) — the
  PS Vita port; its JNI answer tables and input model were the reference.
* [mcsandstorm_nx](https://github.com/iqbalriz/mcsandstorm_nx) — another
  Modern Combat: Sandstorm Switch port (MIT). Its write-up named the two
  rendering faults this port then fixed the same way: the engine's lights are
  far above the phone drivers' range (clamped here), and the engine's own
  PVRTC decoder is wrong (the compressed levels are decoded here instead).
* Mesa (nouveau), libnx, devkitPro.
* `stb_vorbis` and `stb_image` (public domain).

*Modern Combat: Sandstorm* and all of its assets are (c) Gameloft. This
repository contains none of them; the port's own code is MIT — see
[LICENSE](LICENSE).

