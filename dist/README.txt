现代战争：沙漠风暴 HD — Nintendo Switch 移植（1.0.0）
====================================================================

非官方移植：把 Android armeabi 版《现代战争：沙漠风暴 HD》的引擎库
libsandstorm.so 以 32 位（AArch32）原生方式跑在 Switch 上，图形走
Mesa/Nouveau 的 OpenGL ES 1.1，Java 层由移植层用 C 应答
（无 Java 虚拟机、非模拟器）。

本包不含任何游戏代码或资源：APK 与数据都需你自己提供。

支持的游戏版本：
  包名 com.gameloft.android.GAND.GloftMCHP，versionName 3.4.2
  libsandstorm.so（lib/armeabi-v7a/ 或 lib/armeabi/）= 6965992 字节（Xperia Play / FWVGA 版）

重要：这是测试版。构建与产物结构已校验，但**还没有实机跑过**；
第一次启动请按 docs/FIRST_TEST.txt 回传日志。

--------------------------------------------------------------------
一、你需要准备
--------------------------------------------------------------------
1. 已破解的 Switch（Atmosphère，支持 32 位自制程序）。
2. sphaira（生成 HOME 菜单转发器）：https://github.com/ITotalJustice/sphaira
   32 位程序不能从 hbmenu 启动，必须从 HOME 图标启动。
3. 你自己的游戏文件：
   - 含 libsandstorm.so（lib/armeabi-v7a/ 或 lib/armeabi/，6965992 字节）的 APK
   - 对应的游戏数据（data_*.pak、gll_*.pak、HUD.swf、sfx/ 等）

--------------------------------------------------------------------
二、SD 卡布局
--------------------------------------------------------------------
sdmc:/switch/mc1_nx/
├── mc1_nx.nro
├── <任意文件名>.apk                      ← 必须含 libsandstorm.so（lib/armeabi-v7a/ 或 lib/armeabi/）
└── gameloft/
    └── games/
        └── sandstorm/
            ├── data_common.pak  data_characters.pak  data_effects.pak
            ├── data_objects.pak data_scenes.pak      data_skybox.pak
            ├── data_vehicles.pak data_weapons.pak
            ├── gll_font.pak  gll_res.pak  gll_str.pak  oconf.bar
            ├── HUD.swf  HUD_Multi.swf  mainmenu.swf  LOGO.mp4
            ├── ATROX.ttf  CODE2000.ttf  komatunap.ttf  ad.png
            └── sfx/            ← 所有 .ogg

  数据包解压后如果多一层（.../sandstorm/sandstorm/），也可以直接用，
  两种层级程序都认。

  data_*.pak 是 ZIP，不要解压；gll_*.pak 是引擎自己的哈希索引格式，
  也不要解压。

首次启动后程序会自建：config.ini（设置）、debug.log（日志）、
mesa_cache/（Mesa 缓存）。

--------------------------------------------------------------------
三、拷贝命令（Windows PowerShell，假设 SD 卡是 X:）
--------------------------------------------------------------------
$dst = 'X:\switch\mc1_nx'
New-Item -ItemType Directory -Force "$dst" | Out-Null
Copy-Item 'dist\mc1_nx.nro' "$dst\" -Force
Copy-Item '<你的>.apk' "$dst\" -Force
robocopy 'gameloft' "$dst\gameloft" /E /NFL /NDL /NJH /NJS

拷贝完先在 PC 上验数据（.pak 是 ZIP，会验 CRC 与 gll 的 zlib 记录）：

  python3 tools/check_data.py gameloft/games/sandstorm/sandstorm

最后一行是 "...: ok" 就说明拷贝没问题。

注意：
* SD 卡用 FAT32 或 exFAT；数据约 200 MB。
* 不要改目录名（gameloft/games/sandstorm 层级是引擎写死的）。

--------------------------------------------------------------------
四、安装与首次启动
--------------------------------------------------------------------
1. 按上面布局拷文件到 SD 卡。
2. sphaira：Homebrew → mc1_nx → Install Forwarder（默认设置）。
3. 回 HOME 点新图标。

点图标后先进的是 launcher（64 位），它的控制台会报告 APK、引擎版本、
数据目录，然后切到游戏程序；游戏程序的日志先画在屏幕上，画到第一帧
自动退场，同时写进 sdmc:/switch/mc1_nx/debug.log。

怎么判断成功：屏幕出现画面；日志里能看到
  [egl] config: ES1 ...
  [egl] GLES 1 context
  [mc1] resumed, frame loop
  [mc1] N frames, xx.x fps

--------------------------------------------------------------------
五、开场视频（可选）
--------------------------------------------------------------------
游戏引擎自身不带视频解码器，移植层用一个小 MJPEG 播放器放开场 logo。
用 PC 上自己的 LOGO.mp4 转一个文件（需要 ffmpeg）：

  python tools/make_intro.py LOGO.mp4 logo.mjpeg
  把 logo.mjpeg 放到 sdmc:/switch/mc1_nx/

任意按键可跳过；没有这个文件也能正常进游戏。

--------------------------------------------------------------------
六、语言
--------------------------------------------------------------------
游戏自带 7 种语言：英、法、德、西、意、日、俄，没有中文。

网上的“汉化修复版”APK 是把日文槽位换成了中文（它自带完整数据）：
  python tools/extract_apk_data.py <修复版.apk> gameloft_zh
  python tools/check_data.py gameloft_zh/gameloft/games/sandstorm
把 gameloft_zh/gameloft 拷到 SD 卡，再设 language = jp 即可显示中文
（缺字风险见 docs/CHINESE.md）。
config.ini 里可设启动语言（游戏内设置菜单也能改）：

  [display]
  language = en        ; en, fr, de, es, it, jp, ru

--------------------------------------------------------------------
六、操作
--------------------------------------------------------------------
  ZR        开火（按住）
  ZL        开镜（单击切换，和游戏内按钮一致）
  B         蹲下（按住）
  A         近战
  X         互动（自动找屏幕上的橙色提示图标再点它）
  Y         换弹（点武器图标）
  L         切换武器（武器图标上横划）
  R         投掷手雷
  +         暂停（HUD 暂停键 + Android BACK）
  -         Android MENU 键
  十字键    Android 方向键
  左摇杆    移动
  右摇杆    视角
  触摸屏    菜单与屏幕按钮（手持模式）
  R+L+-     截一张 capture-NNN.bmp 到游戏目录

  以上是默认值。首次启动会在游戏目录生成 buttons.txt（整份都是注释），
  把某行取消注释并改成 NAME x y（854×480 设计坐标，x 为 -1 表示关闭该键）
  就能调整对应按键的位置，改完重启游戏生效。

--------------------------------------------------------------------
八、出问题先看这里
--------------------------------------------------------------------
* 数据缺失：launcher 会写 "game data: MISSING" 并打印应该放哪里。
* 黑屏但有帧：按 R+L+- 截图，把 capture 文件和 debug.log 一起回传。
* 崩溃：sdmc:/atmosphere/crash_reports/ 最新一份。
* 详细排查流程见发布包里 docs/FIRST_TEST.txt。

本移植不含游戏内容；《现代战争：沙漠风暴》及其资源版权归 Gameloft 所有。
移植层代码 MIT。


