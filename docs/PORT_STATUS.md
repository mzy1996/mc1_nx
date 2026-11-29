# 现代战争：沙漠风暴 HD — Switch 移植状态报告

> 版本 1.0.0 · 2026-11-29 · 对应产物 `dist/mc1_nx_sd_v1.0.0.zip`

## 一、一句话

游戏本体 `libsandstorm.so`（2009–2010 年的 ARM 32 位引擎，Irrlicht + gameswf）
以 **AArch32 原生**运行在大气层上，Java 层由 C 逐方法应答，图形走
**Mesa/Nouveau 的 GLES 1.1 固定管线**，音频走 stb_vorbis + audout。
**构建可复现、产物结构已校验；第一次上机已跑到引擎 init（2026-11-28，
崩溃已定位并修复，见“实机记录”），渲染与游戏内容尚未验证。**

## 二、交付物

| 文件 | 作用 |
|---|---|
| `launcher/mc1_nx.nro` | 64 位 NRO，内含 32 位程序；首次启动通过 sphaira 装成转发器的 ExeFS override |
| `mc1_nx.nsp` | 32 位程序（`main`=NSO + `main.npdm`，`is_64_bit:false`） |
| `dist/mc1_nx_sd_v1.0.0.zip` | 上面两者的 SD 卡打包 + 说明 |

## 三、与 MC2BP_NX 的关系（哪些是新的）

两个游戏是同一代 Gameloft “sandstorm” 引擎，运行时（`runtime/`）、
launcher 框架、构建/校验工具与 `imports.cfg` 的组织方式都直接沿用
MC2BP_NX。移植层是重写的，因为引擎代差体现在这些地方：

| | MC2（BP） | MC1（Sandstorm） | 影响 |
|---|---|---|---|
| Java 命名空间 | `GAND_GloftBPHP_ML` | `GAND_GloftMCHP` | `port_config.h`、JNI 应答 |
| 启动入口 | `Game_nativeInit` + 版本探测 | `Sandstorm/SandstormRenderer` 五个 native，顺序固定 | `mc1_main.c` |
| 启动参数 | `(profile, w, h, "1.0.0")` | `(keyboard, 1, w, h, language)` | 见 §四.2 |
| 图形 | ES 1 + ES 2 混合，走 ES 2 上下文 | **只有 ES 1.1**，无着色器导入 | `mc1_gl.c` 建 **ES 1.1** 上下文 |
| GL 覆盖 | 152 个 gl 入口、18 个 OES 别名 | 97 个 gl 入口、11 个 OES 别名 | `mc1_gl_oes.c` |
| 数据格式 | `.pak` + `.header`（自定义 + ZIP） | `data_*.pak` 是**纯 ZIP**；`gll_*.pak` 是哈希索引 + zlib | 路径/校验工具 |
| HUD 设计空间 | 1024×600 | **854×480** | `mc1_input.c` 全部坐标 |
| 触摸入口 | `Application::onEvent(SEvent)` | `Sandstorm.nativeTouchPressed/Moved/Released` | 直接调 native |
| 音频 | `loadSound(id, name)` 带文件名 | `registerSoundFile(id, path)` 先登记，`loadSound(id)` 只给 id | `mc1_jni.c` 先登记后解码 |
| 帧率 | 60 | Java 侧 40 ms 一帧（25 fps）上限 | 见 §五.4 |

## 四、已验证项（附方法）

### 1. 引擎与二进制

| 项 | 证据 |
|---|---|
| 引擎库 `libsandstorm.so`（`lib/armeabi/` 或 `lib/armeabi-v7a/`），6965992 字节，ELF32 EABI4 | `readelf -h`；APK 中唯一 `.so` |
| 引擎内存跨度 4.92 MB（`0x4b262c`）< 运行时预留 32 MB | 程序头 `PT_LOAD` 求和 |
| 重定位只有 `RELATIVE`/`ABS32`/`JUMP_SLOT`/`GLOB_DAT` | `readelf -r`：38601 / 5140 / 270 / 10 |
| 引擎不链接 EGL、不导入任何 `egl*`/`dlopen` | `nm -D -u`：无 `egl*`、无 `dl*` |
| `.init_array` 运行在无上下文阶段（与 Android `loadLibrary` 一致） | `so_execute_init_array` 在 `mc1_gl_init` 之前 |
| 引擎 23 个 `Java_*` 导出 = dex 里 23 个 `ACC_NATIVE` 方法，一一对应 | `nm -D` 与 `docs/analysis/mc1_java_report.md` §1 |

### 2. 启动序列（逐条来自 `classes.dex`，不是猜的）

`SandstormRenderer.onSurfaceCreated` 的字节码顺序：

```
0x09  SandstormRenderer.nativeGetJNIEnv()
0x0c  GLResLoader.init()        -> GLResLoader.nativeInit(0)
0x0f  GLMediaPlayer.init()      -> nativeGetTotalSounds()
                                   nativeGetTotalSoundsOfSameInstance()
                                   init(w,h) -> GLMediaPlayer.nativeInit()
0x12  Sandstorm.nativeInit()    -> FindClass + 全部 GetStaticMethodID
0x15  while (mDevice_W == -1 || mDevice_H == -1) sleep(50)
0x28  SandstormRenderer.nativeInit(m_bEnableKeyboard, 1, mDevice_W, mDevice_H, mCurrentLang)
```

五个整数的来源也已确认（`onSurfaceCreated` 0x28–0x32 的 `sget`/`const/4`）：
`(硬件键盘, 字面量 1, 宽, 高, 语言 0=EN)`。移植层传
`(0, 1, w, h, 0)`：告诉引擎“没有硬件键盘”，游戏就保留屏幕上的触摸操作，
正是本移植要驱动的。

每帧 `onDrawFrame -> nativeRender()`；`onSurfaceChanged -> nativeResize(w,h)`
（引擎里是空函数）；`surfaceDestroyed -> nativeDestroy()`。

### 3. JNI 覆盖面

引擎在 `.rodata`（文件偏移 `0x40ccf8`）里有 55 条 Java 方法名/签名，
`docs/analysis/mc1_java_report.md` 把每条都落到 dex 里的声明与行为。
`source/mc1_jni.c` 用**按名字匹配**的 `port_jni_invoke` 应答，
`loadSound/playSound/...` 的参数位置按 dex 描述符取（不是按 MC2 的顺序）：

| 引擎调用 | 本移植的回答 |
|---|---|
| `registerSoundFile(id, path)` | 记下 path 并立刻解码（后续 `loadSound(id)` 不再带名字） |
| `loadSound(I)` / `playSound(I F F)` / `playMusic(I F I)` | 按 dex 签名取 id / 音量 / 循环 |
| `isSoundLoaded(II)I` / `isMusicLoaded(I)I` | **-1 = 已加载，0 = 未加载**（Java 侧语义） |
| `useAtc()I` | 0（Mesa 没有 ATC，让引擎走自己的解码路径） |
| `getResourceFull/Bytes/Length` | 从数据目录读真实文件 |
| `getHostName()/IsDemo()/Exit()/...` | 固定字符串 / 0 / 记录后继续运行 |

### 4. 导入符号

`tools/imports.cfg` + `python3 runtime/tools/gen_imports.py --port .`：
**182 个非 GL 导入全部有落点**（87 个 bionic/NDK shim + 95 个 newlib/
libgcc 直通），**0 缺失**。97 个 `gl*` 由 GL 层按名字解析（Mesa 的
`eglGetProcAddress`，OES 别名由 `mc1_gl_oes.c` 兜底，解析不到时给一个记录
日志的 no-op，不会把 NULL 绑进引擎）。

### 5. 产物结构

`./build.sh` 每次自动跑：

* `tools/check_nso.py`：LZ4 块解码长度、SHA-256、与 ELF `PT_LOAD` 的
  offset/vaddr/size 全部一致；
* `tools/check_npdm.py`：PFS0 里 `main`=NSO0、`main.npdm`=META，
  `program_id=0x01000000000010D3`、`is_64_bit=0`、ACID 可改写。

### 6. 输入几何（来自游戏自己的 HUD 数据）

`data/menus/HUD1.array`（在 `data_common.pak` 里）是 **big-endian 记录树**，
`MenuControlPure` 的 `x,y` 在 `+0xe0/+0xe4`、触摸区 `w,h` 在 `+0xd0/+0xd4`。
解码结果（`docs/analysis/mc1_data_report.md` §3.4）：

| 控件 | 设计坐标 (854×480) | 触摸区 |
|---|---|---|
| `Thumbstick_move` | (145, 360) | 行程半径 125（`move_dead_zone`） |
| `Thumbstick_camera`（视角） | (427, 240) | 整个 854×480 |
| `Fire` | (725, 352) | 直径 130 圆 |
| `iron_sight`（机瞄） | (854, 480) 右下角 | 160×160 |
| `crouch` | (0, 480) 左下角 | 160×160 |
| `weapon_selector`（换弹/切枪） | (740, 39) | 200×80 |
| `grenadeThrow` | (569, 360) | 640×480 圆 |
| `PauseButton` | (0, 0) 左上角 | 160×160 |

引擎在 `Application::InitAndroid` 里存了 `screenWidth / 854.0` 作为布局
缩放（`+0x88`），所以设计坐标乘 `屏幕宽/854`、`屏幕高/480` 就是触摸像素。

## 五、未验证 / 风险（按可能性排序）

1. ~~Mesa 的 GLES 1.1 在 nouveau 上能否建上下文~~ —— **已验证能**（2026-11-28：
   `eglCreateContext(GLES 1)` 成功、`glMatrixMode`/`glGenFramebuffersOES` 等
   入口全部解析、`NV120 / OpenGL ES-CM 1.1 Mesa 20.1.0-rc3`）。剩下的未知是
   **固定管线实际画出来的结果对不对**（状态跟踪、纹理格式、FBO），要等第一帧
   日志/截图。
2. **ATC 贴图** —— 这套数据是 Adreno/Xperia Play 的，纹理很可能是 ATC。
   `useAtc()` 回答 0（Mesa 无 ATC），寄希望于引擎自带解码；如果贴图花/
   全白，这是第一个要看的地方。
3. **JNI 应答是否覆盖引擎实际调用的全部方法** —— 55 条已从 dex 与
   `.rodata` 双向核对；缺口会以 `[jni] unhandled ...` 出现在日志里。
4. **帧率模型** —— Java 侧用 `Thread.sleep` 把帧限到 25 fps；本移植默认
   60 fps（配置可改 30）。若游戏计时/动画按帧推进而不是按时间，可能偏快。
   日志心跳里的 fps 可以用来判断。
5. **音频** —— 文件名由引擎的 `registerSoundFile` 给出，路径是
   `/sdcard/gameloft/games/sandstorm/sfx/...`；若引擎从不登记（只有 id 的
   `loadSound`），会静音。看 `[audio]` 行。
6. **pak 内部资源** —— 引擎把 8 个 `data_*.pak` 当虚拟文件系统自己读；
   `getResourceFull("data/Res.array")` 这类调用如果真落到 Java 层，本移植
   只查文件系统、不会去 pak 里翻（引擎自己有 VFS，预期不会来问）。
7. **`oconf.bar`、`gll_*.pak` 的哈希命名** —— 未解析，但引擎自己会读，
   移植层不碰。

### 本工作区验证过的组合

* APK：`Modern-Combat-Sandstorm-HD.apk`（5.2 MB，versionName 3.4.2）。其中只有
  `lib/armeabi/libsandstorm.so`（6965992 字节）；移植层先找 `lib/armeabi-v7a/`，
  未命中后回退到 `lib/armeabi/`（用 miniz 对这份 APK 实测：v7a 缺失、armeabi 命中）。
* 数据：`gameloft/games/sandstorm/sandstorm/`（多一层 sandstorm 的布局）。
  `python3 tools/check_data.py` 全部通过（8 个 data_*.pak 的 ZIP CRC、3 个
  gll_*.pak 的 zlib 记录、HUD/mainmenu/LOGO/oconf、502 个 sfx .ogg）。
* 这条组合正是 `PORT_APK_ROLES` 的 `|` 备选与 `PORT_ABI_DIR_ALT` 回退要覆盖的
  情况；引擎的 `/sdcard/gameloft/games/sandstorm/...` 打开由 `mc1_path.c`
  补上多出的那层目录。
## 语言支持（实测自数据与二进制）

* 引擎自己的语言名表（`.rodata` 0x40deb0）：**English / French / German /
  Spanish / Italian / Japanese / Russian**，共 7 种；`Application::LoadLanguage
  (TypeLanguage)`、`GameSettings::UpdateLanguageSetting`、`FlashMenu::
  OnLanguageChanged` 都按这张表走。
* 数据侧完全对应：`data_common.pak` 里有 `text.{EN,FR,DE,SP,IT,JP,RU}.lang`
  7 个文本表，以及每种语言 **48 个** `.glyph` 文件（10 关 × briefing/dialog/
  objective 等）。**没有 `text.ZH.lang`，也没有任何 ZH/CN 字形文件。**
* Java 侧 `Sandstorm` 有 `LANG_EN/FR/DE/SP/IT/JP/BR/PT` 8 个槽位和
  `ISO3Languages[][]`，但**没有中文**；`getLanguage()` 匹配不到时回落到
  `DEFAULT_LANG`（英文）。那份 167 MB 的“中文名”APK 也查过：dex 里没有
  Chinese/中文/zh_CN，assets 里也是同一套 7 语言数据，只是加了壳。
* 移植层新增 `[display] language`（en/fr/de/es/it/jp/ru），值就是传给
  `SandstormRenderer.nativeInit()` 的第 5 个参数；游戏内设置菜单仍可改。

**网上“汉化版”的真身**：B 站“阳光的酥皮”修复版 APK 的 `text.JP.lang`
就是中文（`1. 你: %i`），日文字体 `komatunap.ttf` 被换成 4.4 MB 的中文字体，
其它 6 种语言的汉字数为 0；它没有重新生成 `.glyph`（中文用字 898 个、原版 JP 集合只覆盖 525 个），
但引擎静态链接了 FreeType（241 个 `FT_*` 符号）+ gameswf 的 `glyph_provider`，
`.glyph` 是“预加载/预热”列表（`MenuBase::CacheLevelSpecificGlyphs`、
`Hud::PreloadGameplayGlyphs`），未预热的汉字应在首次出现时现场光栅化。
用法与风险见 [docs/CHINESE.md](CHINESE.md)。

**能不能汉化？** 技术上有路子，但不是本移植自带的功能：`.glyph` 不是预先
烘焙的字形图，而是**该段文本用到的字符集合**（`Mission1_briefing.EN.glyph`
只有 60 字节，就是那 60 个不同字符；`.JP.glyph` 是 1.1 KB 的日文 UTF-8）。
也就是说引擎是拿 `.glyph` 里的字符去 TTF 里取字形再渲染的，而数据里带的
`CODE2000.ttf` 正好覆盖中日韩。所以理论上可以：把 `text.<LANG>.lang` 译成
中文、按译文生成每个任务的 `.glyph` 字符集，然后要么给引擎加一个 ZH 语言槽
（要改二进制里的语言表与 Java 映射），要么直接顶替一个现有语言槽（比如 RU）。
剩下的坑：`.lang` 的二进制格式要写工具解析；`gll_str.pak` 里的界面字符串是
按哈希索引的（哈希函数未解），部分菜单文字可能仍是英文；文本框宽度按
拉丁/日文排版，中文长句可能溢出。

## 实机记录（2026-11-28，第一次上机）

`debug.log` + `crash.log` 带回来的情况：**启动链路全部走通，直到引擎 init 里
第一次解析音频路径**。

已确认工作：

```
[egl] config: ES1 RGBA8888 D24S8
[egl] eglCreateContext(GLES 1) -> 0x5819ec80 err 0x0
[egl] eglMakeCurrent(...) -> 1 err 0x0
[gl] nouveau | NV120 | OpenGL ES-CM 1.1 Mesa 20.1.0-rc3
[egl] with the context: glMatrixMode 0xd4d0384 ...（全部非 0）
[egl] GLES 1 context, 1280x720
[so] libsandstorm.so writable at 0x212e0000
[mc1] constructors done / globals 全部按名解析 / namespace 正确
[mc1] data: gameloft/games/sandstorm (flat layout)
[mc1] SandstormRenderer.nativeInit(0, 1, 1280, 720, 0) [language en]
[audio] mixer started at 48000 Hz
```

也就是说：**Mesa 的 GLES 1.1 在 nouveau 上能建上下文**（最大的未知项解决了），
引擎库装载、重定位、构造、符号解析、JNI 类、数据目录都正常。

崩溃与修复：

```
[crash] data abort (0x101) ... pc mc1_nx+0x522ba8（strcpy 内）
[crash] far 2e187000
```

调用链是 `sample_load -> resolve -> dcr_translate_path -> port_path_fixup
-> mc1_fix_data_path`。`mc1_path.c` 把补出来的 “sandstorm/” 直接写回 `out`，
而运行时传进来的 `real` 很可能**就是同一个 `out` 缓冲**（dcr_path.h 明说
“real may be `out` itself”）：写进去的 10 个字节覆盖了源串自己的开头，随后
的 `strcpy(out+head+10, rest)` 读到的正是刚写下的 “sandstorm/”，永远遇不到
NUL，于是一路把 “sandstorm/” 往栈上复制，直到撞到上面未映射的页
（`far` 正好是栈上方的页边界）。

修复（`source/mc1_path.c`）：候选路径先在私有 `tmp[]` 里拼好，最后整体拷到
`out`；`cap` 与 `sizeof tmp` 都做边界检查。同时修掉了 `[config] ... 30 fps`
的默认值 bug（CFG_CHOICE 的 dst 存的是索引，却被当成布尔用）。

## UI 缩放与开场视频（2026-11-28 晚）

**UI 缩放/黑边**：实机截图逐像素量过——过场黑条高 57px（=38×1.5，Y 被缩放）
但宽 854px（=设计宽×1.0，X 没缩放），且日志里 `glViewport` 全程只有
`(0,0,1280,720)`、没有 `glScissor`。结论是引擎的 2D 布局按 854×480 写死，
在 1280×720 上 X/Y 缩放不一致。

修法（`source/mc1_scale.c`）：把 **854×480** 作为引擎表面
（`SandstormRenderer.nativeInit(..., 854, 480)`、`getWidth/getHeight` 也答
854×480），引擎画在窗口左下角 854×480；每帧 present 前把这块用
`glCopyTexSubImage2D` 拷进纹理，再用一个全屏四边形放大到 720p/1080p。
固定管线状态在放大前后做保存/恢复，避免污染引擎下一帧。触摸坐标随之回到
设计坐标（`mc1_input.c` 的 854×480 常量直接可用）。

**开场视频**：引擎没有视频解码器（Android 上是 Java `MediaPlayer` 放
LOGO.mp4）。照 MC2BP_NX 的做法移植了 `source/mc1_intro.c`：读
`tools/make_intro.py` 从玩家自己的 LOGO.mp4 转出来的 `logo.mjpeg`，在引擎
启动前播放，可按键跳过；播放时暂停 854→720 的放大。

## 渲染收尾（2026-11-29）

参考 [mcsandstorm_nx](https://github.com/iqbalriz/mcsandstorm_nx)（MIT）的说明，
补上两处根因，实机确认全部正常：

* **光照颜色 clamp**：引擎给 `glLightfv` 的 AMBIENT/DIFFUSE/SPECULAR 是
  `50, 45.49, 40.98` 这类超过 1 的值（颜色×强度），手机 ES1 驱动会截断，Mesa 不会。
  移植层现在截到 0..1 —— 人物、武器、开镜发白都是它。
* **PVRTC 自解码**：引擎自带的软解对 2bpp PVRTC 解错（白模、条纹 alpha）。
  移植层在 `glGetString(GL_EXTENSIONS)` 里声明
  `GL_IMG_texture_compression_pvrtc`，引擎改为把压缩层交给
  `glCompressedTexImage2D`，由 `source/mc1_pvrtc.c` 解码后按 RGBA 上传。
* 另加 `[display] render_size`（854x480 默认 / 1280x720）与 `buttons.txt`
  （首次启动生成模板，玩家可自行调整按键的虚拟手指位置）。

## 六、首次实机步骤

1. SD 卡按 `dist/README.txt` 第二节布局放好（NRO、APK、`gameloft/games/sandstorm/`）。
2. PC 上先跑 `python3 tools/check_data.py`。
3. sphaira → Homebrew → `mc1_nx` → Install Forwarder。
4. HOME 点图标。**启动日志会先显示在屏幕上**（画到第一帧后自动退场）。

需要回传：

- 屏幕照片（任何阶段，哪怕黑屏）
- `sdmc:/switch/mc1_nx/debug.log` 前 120 行
- 若崩溃：`sdmc:/atmosphere/crash_reports/` 最新一份
- 若能进游戏：`R+L+−` 截的 `capture-NNN.bmp`

## 七、按日志定位的路线图

| 最后看到 | 说明 | 下一步 |
|---|---|---|
| 只有 launcher 控制台 | 32 位程序没起来 | 查 forwarder 安装、NPDM、Atmosphère 32 位支持 |
| `[mc1] engine namespace` 之后停 | 数据目录或装载问题 | 看 `[mc1] data:` 与 `[io]` |
| `constructors` 停 | 引擎静态构造卡住 | 反汇编定位，或跳过可疑构造 |
| `[egl] no config` / `no GLES 1 context` | ES1 起不来 | 把 `[egl]` 全部行发回；可试 `[display] frame_rate=30` |
| `[egl] with the context` 里 `glMatrixMode 0` | ES1 入口没解析到 | 看 `[gl] ... OES alias` / `not in the GL backend` 行 |
| `nativeInit` 之前停 | 引擎等待/崩溃在 init | 完整 log 之后 20 行 |
| `[mc1] resumed` 后黑屏但有 frame 行 | 渲染了但画面不对 | `capture-NNN.bmp` + `[gl]` 行 |
| 进游戏但无声 | 音频路径 | `[audio]` 全部行 |
| 卡在 25/60 fps 之外的低帧 | 着色器/资源/驱动 | 连续 3 行心跳 |

## 八、已知缺口（按优先级）

1. **ES1 渲染路径的实机验证**（见 §五.1）—— 这是决定“能不能玩”的唯一一项。
2. 引擎如果只给 id 不给文件名，音频需要补一个 id→文件表（可从
   `registerSoundFile` 的历史日志或引擎反汇编里取）。
3. 菜单（`mainmenu.swf`）与 HUD 的触摸坐标只写了游戏内 HUD；主菜单的
   按钮没有独立坐标表，靠触摸屏透传。
4. 没有实现 `nativeAccelerometer`（不需要）。
5. 25 fps 的原版节奏没有强制复现（默认 60）。

