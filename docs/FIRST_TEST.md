# 首次实机测试排查流程

> 适用 v1.0.0+ · 日志默认显示在屏幕上（画到第一帧自动退场），同时也写进
> `sdmc:/switch/mc1_nx/debug.log`

## 0. 上机前 30 秒检查

```powershell
# 数据完整性（约 3 秒；.pak 是 ZIP，会验 CRC）
python3 tools/check_data.py gameloft/games/sandstorm/sandstorm

# 产物结构（构建时已自动跑，这里可手动复核）
python3 tools/check_npdm.py mc1_nx.nsp 0x01000000000010D3
```

SD 卡上应该是：

```
switch/mc1_nx/mc1_nx.nro
switch/mc1_nx/<任意名>.apk
switch/mc1_nx/gameloft/games/sandstorm/{data_*.pak,gll_*.pak,HUD.swf,sfx/,...}
```

## 1. 正常启动的日志顺序

launcher（64 位，普通文字控制台）先跑：

```
Game program build: 2026…
APK: <你的文件名>
  engine: libsandstorm.so 6965992 bytes -- lib/armeabi/libsandstorm.so, 1.0.3
game data: gameloft/games/sandstorm | installed: none yet
Starting Modern Combat Sandstorm…
```

然后画面切到游戏程序（32 位），按顺序出现：

```
[mc1] libsandstorm.so (6965992 bytes) mapped at …
[mc1] running the engine's constructors
[mc1] constructors done
[mc1] globals: …
[mc1] engine namespace Java_com_gameloft_android_GAND_GloftMCHP_
[mc1] data: gameloft/games/sandstorm (flat layout)
[egl] config: ES1 RGBA8888 D24S8
[egl] vendor: nouveau
[egl] renderer: nouveau
[egl] version: OpenGL ES 1.1 Mesa 20.1.0-rc3
[egl] with the context: … glMatrixMode 0x…（非 0）
[mc1] SandstormRenderer.nativeGetJNIEnv
[mc1] GLResLoader.nativeInit(0)
[mc1] GLMediaPlayer.nativeGetTotalSounds / OfSameInstance
[mc1] GLMediaPlayer.nativeInit
[mc1] Sandstorm.nativeInit (Java callback ids)
[mc1] SandstormRenderer.nativeInit(0, 1, 1280, 720, 0)
[mc1] engine init done
[mc1] SandstormRenderer.nativeResize(1280, 720)
[mc1] SandstormGLSurfaceView.nativeResume
[mc1] resumed, frame loop
[mc1] frame 1: render … us
…
[mc1] N frames, 59.9 fps, app running      （每 10 秒一行心跳）
[audio] mixer started at 48000 Hz
```

**关键判据**：`[egl] GLES 1 context` 出现 + `[egl] with the context` 里
`glMatrixMode` 非 0 + `[mc1] resumed` 之后还有 frame 行 = 至少跑起来了。

## 2. 决策树：停在哪 → 说明什么 → 下一步

| 最后看到的内容 | 含义 | 需要回传 | 可以先试的 |
|---|---|---|---|
| **连 launcher 文字都没有**（黑屏/回 HOME） | 64 位 NRO 没起来，或不是从转发器图标启动 | 屏幕照片；`/atmosphere/crash_reports/` 最新一份 | 确认是点 HOME 图标（不是 hbmenu）；用 sphaira 重装转发器 |
| `Start this from its own HOME-menu icon` | 从 hbmenu 启动了 | — | 按提示做转发器，从 HOME 图标进 |
| `APK: MISSING` | 游戏目录里没有含 `lib/armeabi/libsandstorm.so` 的 APK | 游戏目录 `ls` 结果 | 换 APK；或用 `tools/repack_apk.py` 把裸 .so 包成 APK |
| `game data: MISSING` | 数据目录/文件不对 | `tree /f` 前 30 行 | 按 `dist/README.txt` 摆放，层级务必一致；先跑 `check_data.py` |
| launcher 说 `Starting…` 之后**黑屏且无 `[mc1]` 行** | 32 位程序没起来（NPDM/override/32 位支持） | 屏幕照片 + crash 报告 | 确认 Atmosphère 版本；确认 `check_npdm.py` 通过 |
| 停在 `running the engine's constructors` | 引擎静态构造卡住/崩溃 | 这一行之后 20 行 | — |
| 停在 `constructors done` 与 `engine namespace` 之间 | 符号解析/数据探测问题 | 完整 log | 确认 APK 的 .so 是 6965992 字节那一版 |
| 停在 `[mc1] data:` 之后 | 装载失败（路径/文件） | `[io]` 行 | `check_data.py`；确认 hierachy |
| `[egl] no config for …` / `no GLES 1 context` | **ES1 起不来**（本移植最大风险） | 全部 `[egl]` 行 + `[gl]` 行 | 改 `config.ini` 的 `[display] frame_rate=30` 再试；仍失败属驱动路径问题 |
| `[egl] with the context` 里 `glMatrixMode 0` | ES1 入口没解析到 | 这一行 + 前后的 `[gl]` 行 | — |
| `[gl] … is not in the GL backend: a no-op stands in` | 引擎调了驱动没有的 GL 入口 | 这些行原文 | 名字会告诉我们是哪一类扩展 |
| `[egl] probe … glClear 0x0` | GL 导入在加载时绑成 NULL（严重） | 两行原样 | — |
| 到 `[mc1] resumed` 后黑屏但**有 frame 行** | 渲染了但画面不对（纹理/视口） | `R+L+−` 截的 `capture-NNN.bmp` | 把 `[display] resolution` 改 `720` 再试 |
| 心跳 fps 很低（如 3.0）但一直在打 | 活着但很慢（资源/驱动） | 连续 3 行心跳 | 等；持续 1 分钟仍如此再回传 |
| frame 行里 `render 3000000 us` | 首帧极慢（加载/编译） | 该行 + 之后 10 行 | 等 30 秒看是否继续 |
| 进游戏但**无声** | 音频路径 | `[audio]` 开头的全部行 | — |
| 玩一会儿崩 | 内存/资源 | crash 报告 + log 末尾 50 行 | — |

## 3. 回传什么（照这个来最省事）

1. **屏幕照片**：任何阶段都行，哪怕是黑屏。
2. **`debug.log` 前 120 行**（跑到帧循环就再附最后 50 行）。
3. **崩溃的话**：`/atmosphere/crash_reports/` 里最新那份。
4. **一句话**：卡在第几秒、看到什么、有没有声音。

## 4. 日志前缀

| 前缀 | 来自 | 含义 |
|---|---|---|
| `[boot]` | 运行时 | APK 查找、包名、标题检查 |
| `[mc1]` | 移植层 | 启动序列、帧耗时、引擎状态 |
| `[egl]` | 移植层 | EGL/GLES 上下文与驱动字符串（**ES1 判定看这里**） |
| `[gl]` | 移植层 / 运行时 | OES 别名、缺失入口、截图请求 |
| `[audio]` | 移植层 | 解码、混音泵、欠载统计 |
| `[input]` | 移植层 | 手柄/触摸/合成触摸 |
| `[io]` | 运行时 | 文件打开/失败（含 Android 路径映射结果） |
| `[jni]` | 移植层 / 运行时 | 未应答的 Java 调用（`unhandled`）与字段访问 |
| `[mmap]` / `[svc]` | 运行时 | 内存映射、服务初始化 |
