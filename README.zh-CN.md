# 现代战争：沙漠风暴 HD — Nintendo Switch 移植（1.0.0）

**[English](README.md) | [中文](README.zh-CN.md)**

Gameloft《现代战争：沙漠风暴 HD》（Android **armeabi**，Xperia Play 版，
versionName 3.4.2）的 Switch 非官方移植。游戏自带的 32 位引擎以
**AArch32 原生**方式运行，不使用模拟器、不运行 Java 虚拟机。

```
64 位 launcher NRO  ──安装──▶  32 位游戏程序（ExeFS override）
      (libnx)                     libnx32 + Mesa 32 位（nouveau）
```

引擎 `libsandstorm.so`（Irrlicht + gameswf 构建）跑在主机自身的 32 位执行
支持上，下面是 libnx32，图形走 Mesa 20.1 的 nouveau 驱动。引擎期望的 Java
层由移植层用 C 逐方法应答（按名字匹配的 JNI），音频、资源加载、设备查询
都靠它工作。

## 状态

**已经第一次上机**：游戏启动到引擎自己的 init，ES 1.1 上下文建立成功
（记录见 [docs/PORT_STATUS.md](docs/PORT_STATUS.md#实机记录2026-11-28第一次上机)）。
渲染与游戏内容尚未验证。

| 项目 | 状态 |
|---|---|
| 构建（32 位 NSO + NPDM + NSP、64 位 NRO） | 通过，可复现 |
| NSO 段/哈希、NSP 结构、转发器重定向 | `tools/check_nso.py`、`tools/check_npdm.py` 通过 |
| 导入符号（182 个非 GL + 97 个 GL 入口） | 182/182 有落点，0 缺失 |
| 启动顺序 | 按 `classes.dex` 字节码逐条还原 |
| 输入坐标 | 取自游戏自己的 HUD 数据（`data/menus/HUD1.array`） |
| 实机图形（Mesa GLES 1.1 / nouveau） | **ES 1.1 上下文 + `gl*` 入口已验证**；还没画到第一帧 |
| ATC 贴图、音频、游戏逻辑 | **未验证** |

引擎只用 OpenGL ES 1.1 固定管线：它一个 ES 2 着色器入口都不导入。因此移植层
创建的 EGL 上下文是 **ES 1.1**（Android 上 `SandstormRenderer` 拿到的是
`GL10`），由引擎自带的 Irrlicht GL 驱动直接画进去。这在 Mesa 的 nouveau 上
意味着什么、上机先看哪里，都写在 [docs/PORT_STATUS.md](docs/PORT_STATUS.md)。

## 你需要准备

* 游戏 APK：`lib/armeabi/libsandstorm.so` 或 `lib/armeabi-v7a/libsandstorm.so` 必须是 **6965992 字节**
  （versionName 3.4.2，Xperia Play / FWVGA 版），外加与之配套的解包数据。
* 已破解的 Switch（Atmosphère，支持 32 位自制程序）与 sphaira（或其他能
  安装 NRO 转发器的工具）。

本仓库不含任何游戏代码或资源：APK 与数据都需你自己提供。

## 构建

需要 devkitPro（devkitA64 + devkitARM）与 MSYS2。

```sh
./build.sh                # 32 位游戏程序（build/mc1_nx.nsp）
./launcher/build.sh       # 64 位 launcher NRO（launcher/mc1_nx.nro）
./package.sh              # 两者 + dist/ 里的发布 zip
```

`build.sh` 末尾会自动跑 `tools/check_nso.py` 与 `tools/check_npdm.py`，
坏的 NSO/NPDM 在 PC 上就失败，不会带到主机上。改过 `source/` 里的文件或
`tools/imports.cfg` 后重新生成导入表：

```sh
python3 runtime/tools/gen_imports.py --port .
```

## SD 卡布局

```
sdmc:/switch/mc1_nx/
├── mc1_nx.nro
├── <任意文件名>.apk                     ← 必须含 libsandstorm.so（lib/armeabi-v7a/ 或 lib/armeabi/）
└── gameloft/games/sandstorm/
    ├── data_*.pak（8 个，ZIP 格式）
    ├── gll_font.pak  gll_res.pak  gll_str.pak
    ├── HUD.swf  HUD_Multi.swf  mainmenu.swf  LOGO.mp4  oconf.bar
    └── sfx/（.ogg 文件）以及 .ttf 字体
```

下载的数据包解压后可能多一层（`gameloft/games/sandstorm/sandstorm/`），
两种层级都支持（移植层的路径修正 `mc1_path.c` 会兜底）。拷贝完可以用
`python3 tools/check_data.py` 在 PC 上验一遍完整性。

## 分辨率与 HUD

引擎的布局是按 **854×480**（FWVGA）写的，并不完全分辨率无关：在 1280×720 的
表面上，它把 HUD 的 Y 按 720/480 缩放、X 却仍用设计单位，结果过场黑条只有
854px 宽而不是 1280（实机量出来的）。所以移植层干脆把 **854×480** 这个设计
分辨率交给引擎（`SandstormRenderer.nativeInit(..., 854, 480)`），让它画在窗口
左下角 854×480 的区域里，再由移植层放大到 720p/1080p（`source/mc1_scale.c`，
每帧一次纹理拷贝 + 一个全屏四边形）。这样引擎内部所有坐标都在它自己的设计
空间里，触摸坐标也回到设计坐标。

## 开场视频

引擎没有视频解码器：Android 上 `LOGO.mp4` 是 Java 的 `MediaPlayer` 放的。
和 MC2BP_NX 一样，移植层自带一个小的 MJPEG 播放器（`source/mc1_intro.c`），
播放由玩家自己的视频转换出来的文件：

```sh
python3 tools/make_intro.py LOGO.mp4 logo.mjpeg     # 需要 ffmpeg
# 把 logo.mjpeg 放到 sdmc:/switch/mc1_nx/
```

任意按键可跳过；没有这个文件就直接进游戏（不放 logo）。

## 语言

引擎自带 7 种语言：**英语、法语、德语、西班牙语、意大利语、日语、俄语**
（引擎自己的 `LANGUAGE_NAMES` 表；数据里每种语言都有 `text.<LANG>.lang` 和
48 个字形覆盖文件）。**没有中文**：没有 `text.ZH.lang`、没有对应 `.glyph`，
Java 层也没有把中文区域映射到任何语言槽。移植层默认英文启动，可在
`config.ini` 里选这 7 种之一：

```ini
[display]
language = en      ; en, fr, de, es, it, jp, ru
```

（这是启动时传给 `SandstormRenderer.nativeInit()` 的语言；游戏自己的设置
菜单在运行中仍然可以改。）

**关于网上流传的“汉化版”**：B 站“阳光的酥皮”的修复版 APK 把**日文槽位**
换成了中文（`text.JP.lang` 是中文、日文字体 `komatunap.ttf` 也换成了中文
字体），其它 6 种语言未动。想玩中文：用 `python3 tools/extract_apk_data.py
<修复版.apk> gameloft_zh` 解出它自带的数据，拷到 SD 卡，然后设
`language = jp`。注意它没有重新生成 `.glyph` 字形集合，可能有缺字，详见
[docs/CHINESE.md](docs/CHINESE.md)。

## 操作

| Switch | 动作 |
|---|---|
| **ZR** | 开火（按住） |
| **ZL** | 开镜（单击切换，和游戏内按钮一致） |
| **B** | 蹲下（按住） |
| **A** | 近战 |
| **X** | 互动（自动找屏幕上的橙色提示图标再点它） |
| **Y** | 换弹（点武器图标） |
| **L** | 切换武器（在武器图标上横划） |
| **R** | 投掷手雷 |
| **+** | 暂停（HUD 的暂停键 + Android BACK） |
| **−** | Android MENU 键 |
| **十字键** | Android 方向键码 |
| **左摇杆** | 移动（在 `Thumbstick_move` 上合成触摸，中心 145,360，行程 125） |
| **右摇杆** | 视角（整屏 `Thumbstick_camera` 上合成拖动） |
| **触摸屏** | 菜单与屏幕按钮，原样透传 |
| **R + L + −** | 存一张 `capture-NNN.bmp` |

所有触摸坐标都按 HUD 自己的 854×480 设计空间给出，再按屏幕缩放；数据出处
与解码过程见 [docs/analysis/mc1_data_report.md](docs/analysis/mc1_data_report.md)。

上表是默认值。首次启动会在游戏目录生成 `buttons.txt`（整份都是注释），把某行
取消注释并写成 `NAME x y`（854×480 设计坐标，`x = -1` 表示关闭该键）就能移动
对应按键，例如某个 HUD 图标在你的游戏版本里位置略有不同时：

```ini
#ZR 725 352      fire
#ZL 814 440      aim
#B  40 440      crouch
#A 427 397      melee
#X 418 133      interaction (fallback)
#R 795 135      grenade
#Y 740  39      reload
#PLUS 40 40     pause
```

## 目录

| 路径 | 内容 |
|---|---|
| `source/` | 移植层：启动序列、JNI 应答、GL、音频、输入、路径 |
| `launcher/` | 安装并启动 32 位程序的 64 位 NRO |
| `runtime/` | 所基于的 android32/dcr32 运行时（随仓库） |
| `tools/` | 构建、打包、校验与资源分析脚本 |
| `docs/` | 状态报告、首次上机指南、数据/Java 分析 |

## 致谢

* [android32 / dcr32](https://github.com/aks796/android32) — 本移植所基于的
  32 位运行时。
* [MC2BP_NX](../MC2BP_NX) — 《现代战争 2》移植，本移植沿用其运行时集成、
  JNI 模型与 launcher 约定；两者是同一代 Gameloft “sandstorm” 引擎。
* [MC2BPegasus-Vita](https://github.com/WolffsRoom/MC2BPegasus-Vita) — PS Vita
  移植，其 JNI 应答表与输入模型是重要参考。
* [mcsandstorm_nx](https://github.com/iqbalriz/mcsandstorm_nx) — 另一个
  《现代战争：沙漠风暴》Switch 移植（MIT）。它的说明指出了本移植随后按同样
  思路修掉的两个渲染问题：引擎给的光照颜色远超手机驱动范围（这里做了 clamp），
  以及引擎自带的 PVRTC 解码器有错（这里改为自己解码压缩层）。
* Mesa（nouveau）、libnx、devkitPro。
* `stb_vorbis`、`stb_image`（public domain）。

《现代战争：沙漠风暴》及其全部资源版权归 Gameloft 所有。本仓库不含任何
游戏内容；移植层自身代码为 MIT，见 [LICENSE](LICENSE)。

