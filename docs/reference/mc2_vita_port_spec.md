# 《现代战争2：黑色飞马》PS Vita 移植层实现规格（面向 Nintendo Switch AArch32 / android32-dcr32 重写）

本文是对只读源码树 `MC2BP_NX/repo/MC2BPegasus-Vita/` 的完整逆读结果，目的是让没有 Vita 源码的工程师能在
Nintendo Switch 的 AArch32（`android32` / `dcr32`）运行时上把这套"Android `.so` 载入 + 假 JNI + 平台层替换"的逻辑重写一遍。

- 目标二进制：`libsandstorm2.so`（ELF32 ARM EABI5，`e_flags=0x5000002` = **softfp**，SONAME `libsandstorm2.so`，入口 0x208468，19481 条 dynsym，`.rel.dyn` 39790 条 + `.rel.plt` 320 条）
- 目标 Java 包名：`com.gameloft.android.GAND.GloftBPHP.ML`
- 目标数据 profile：Xperia Play / `GloftBPHP`，版本 **1.0.0**（README 只支持该版本）
- 屏幕：**960×544**，帧预算 **16667 µs**（60 FPS）

> 说明：本文所有"`文件:行`"均指 `repo/MC2BPegasus-Vita/` 下的源码位置，行号取自当前快照。

---

## 0. 关键常量速查

| 名称 | 值 | 定义位置 |
|---|---|---|
| `DATA_PATH` | `"ux0:data/moderncombat2/"`（含尾斜杠） | `CMakeLists.txt:25` → `-DDATA_PATH=...` |
| `GAME_SO_PATH` | `DATA_PATH "libsandstorm2.so"` | `CMakeLists.txt:26` |
| `MC2_TEXTURE_PROFILE` | `4`（Sony/Xperia 分支的 `getManufacture()` 返回值） | `CMakeLists.txt:30` |
| `GAME_LOAD_ADDRESS` | `0x98000000` | `source/utils/init.c:19` |
| 画面尺寸 | `960 × 544` | `main.c:242,253`；`egl.c:79-82` |
| 帧预算 | `target_frame_us = 16667` | `main.c:287` |
| 性能统计窗口 | `stats_interval = 600` 帧 | `main.c:288` |
| 用户堆 | `_newlib_heap_size_user = 256 * 1024 * 1024` | `main.c:22` |
| `USE_SCELIBC_IO` | 默认 **ON**（走 `SceLibcBridge` + FIOS） | `CMakeLists.txt:33-36` |
| `SHADER_FORMAT` | 默认 `GLSL`（运行时由 vitaGL 翻译成 GXP） | `CMakeLists.txt:38-47` |
| 浮点 ABI | `-mfloat-abi=softfp` | `CMakeLists.txt:71-72` |
| `.so` 段修补竞技场 | `PATCH_SZ = 0x10000`（64 KB，位于装载地址正下方） | `lib/so_util/so_util.c:60,141-147` |
| 日志文件 | `DATA_PATH "port.log"`（追加），启动标记 `ux0:data/mc2_boot.log` | `patch.c:46-47`，`main.c:89` |
| 保存数据 | `DATA_PATH "GloftBPHP/SaveGame.bin"`、`CheckPoint.bin`；可写目录 `DATA_PATH "files/"` | README:64-82，`main.c:267` |

---

## 1. 启动序列

### 1.1 `main()` 逐步执行（`source/main.c:264-343`）

| # | 调用 | 关键参数 | 作用 / 出处 |
|---|---|---|---|
| 1 | `sceAppUtilInit(&init, &boot)` | 全零结构 | Vita 应用工具初始化（保存数据/系统参数），`main.c:265` |
| 2 | `write_raw_boot_marker()` | 文本 `"Modern Combat 2 Vita diagnostic v24 reached main()\n"` | 用 `sceIoOpen/Write/Close` 写 `ux0:data/mc2_boot.log`，`main.c:86-95,266` |
| 3 | `sceIoMkdir(DATA_PATH "files", 0777)` | — | 创建可写目录（游戏用它存 `files/` 下的数据），`main.c:267` |
| 4 | `sceIoRemove(DATA_PATH "port.log")` | — | 清空日志，`main.c:268` |
| 5 | `port_trace(...)` | 版本串 `v24` | 打开 16 KB 行缓冲 + 互斥锁的日志通道，`patch.c:72-93` |
| 6 | `trace_data_preflight()` | 5 条路径（见 §8） | `sceIoGetstat` 逐条打印存在性与大小，失败不致命，`main.c:97-114,272` |
| 7 | **`soloader_init_all()`** | — | 见 §1.2，`main.c:274` |
| 8 | `resolve_game_entrypoints()` | 11 个必需函数 + 7 个可选数据指针 | 见 §1.3，`main.c:116-149,277` |
| 9 | **`gl_init()`** | `vglInitExtended(0, 960, 544, 6*1024*1024, SCE_GXM_MULTISAMPLE_NONE)` | vitaGL 初始化 + `sceKernelDelayThread(4000*1000)` 串行化启动，`glutil.c:728-737`；`main.c:280` |
| 10 | **`mc2_play_intro_video()`** | `DATA_PATH "GloftBPHP/data/intro/logo-vita.mp4"` | 见 §9.1，`main.c:283` |
| 11 | **`bootstrap_game()`** | 见 §1.4 | 复刻 Java 侧初始化顺序，`main.c:215-262,284` |
| 12 | 主循环 | `target_frame_us=16667` | 见 §1.5，`main.c:296-337` |
| 13 | （不可达）`surface_native_pause` → `renderer_native_done` → `sceKernelExitProcess(0)` | — | `main.c:339-342`，循环是 `while(1)`，永不退出 |

### 1.2 `soloader_init_all()`（`source/utils/init.c:52-102`）

顺序固定，任何一步失败都调用 `fatal_error()`（`dialog.c:126-145`：`vglInit(0)` + `SceMsgDialog` 阻塞消息框 + `sceKernelExitProcess`）：

| # | 动作 | 参数 / 细节 | 行 |
|---|---|---|---|
| 1 | 锁频 | ARM 444 MHz / BUS 222 / GPU 222 / GPU-XBAR 166 | 55-58 |
| 2 | （可选）FIOS | `USE_SCELIBC_IO` 编译时才执行 `fios_init(DATA_PATH)` | 60-65 |
| 3 | 检查 `kubridge` | `module_loaded("kubridge")`，缺失则致命 | 67-70 |
| 4 | 检查 `.so` | `file_exists(GAME_SO_PATH)` | 72-75 |
| 5 | 校验 13 个数据文件 | `verify_campaign_data()`：`Constants.bin`、`Res.array`、`Story.array`、`2d.header/.pak`、`3d.header/.pak`、`automat.header/.pak`、`structs.header/.pak`、`texts.header/.pak`（全部在 `DATA_PATH GloftBPHP/data/`） | 24-50,75 |
| 6 | **装载 ELF** | `so_file_load(&so_mod, GAME_SO_PATH, 0x98000000)` | 77-80 |
| 7 | 读配置 | `settings_load()` → `DATA_PATH "config.txt"`（键 `setting_sampleSetting`、`setting_sampleSetting2`，当前代码未使用其值） | 82；`settings.c:23-38` |
| 8 | **重定位** | `so_relocate(&so_mod)`：只处理 `R_ARM_ABS32 / R_ARM_RELATIVE / R_ARM_GLOB_DAT / R_ARM_JUMP_SLOT` | 85；`so_util.c:325-360` |
| 9 | **解析导入** | `resolve_imports(&so_mod)`：`__sF_fake[0..2] = *stdin/*stdout/*stderr`，然后 `so_resolve(mod, default_dynlib, sizeof(default_dynlib), 0)` | 87；`dynlib.c:1758-1764` |
| 10 | **打补丁** | `so_patch()`（见 §4） | 89 |
| 11 | 刷 icache/dcache | `so_flush_caches()` → `kuKernelFlushCaches(text_base, text_size)` | 91；`so_util.c:114-116` |
| 12 | **跑构造函数** | `so_initialize()`：遍历 `.init_array`（`INIT_ARRAYSZ = 1360` 字节 = 340 个指针） | 93；`so_util.c:526-531` |
| 13 | 着色器自检 | `gl_preload()`：检查 `ur0:/data/libshacccg.suprx` 或 `ur0:/data/external/libshacccg.suprx`，然后 `vglSetSemanticBindingMode(VGL_MODE_POSTPONED)` | 96；`glutil.c:716-726` |
| 14 | **JNI 初始化** | `jni_init()`（注意：**晚于** `.so` 构造函数） | 98；`FalsoJNI.c:1842-2083` |
| 15 | 输入初始化 | `controls_init()`：`sceCtrlSetSamplingModeExt(SCE_CTRL_MODE_ANALOG_WIDE)`、`sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,1)`、`sceMotionStartSampling()` | 100；`controls.c:57-69` |

> 顺序陷阱（重写时务必保留）：`so_relocate` 必须在 `resolve_imports` 之前；`so_patch` 在 `so_initialize` 之前（否则构造函数可能调用未打补丁的 `Stop`）；`jni_init` 在 `so_initialize` 之后——意味着 `.so` 的静态构造函数里**不能**调用 JNI，本作也确实没有。

### 1.3 真正的游戏入口符号

**没有 `JNI_OnLoad`、没有 `android_main`、没有 `ANativeActivity_onCreate`**（在 `libsandstorm2.so` 的 dynsym 里对这些名字的匹配数均为 0）。入口是导出为 **JNI native** 的一组 `Java_*` 函数，由移植层按 Java 侧调用顺序**手工按序调用**。

`resolve_game_entrypoints()`（`main.c:116-149`）共解析 18 个符号，分两类：
前 **11 个函数指针**走 `required_symbol()`（`main.c:78-84`，解析失败即 `fatal_error` 中止）；
后 **7 个数据指针**走裸 `so_symbol()`（`main.c:139-145`），允许为 NULL，代码全部做了判空。

| 变量 | 符号 | 类型 | .so 内地址/大小 | 用途 |
|---|---|---|---|---|
| `game_native_init` | `Java_com_gameloft_android_GAND_GloftBPHP_ML_Game_nativeInit` | `void(JNIEnv*,jobject)` | 0x208aa5 / 700B（Thumb） | **引擎主初始化** |
| `renderer_native_render` | `Java_..._GameRenderer_nativeRender` | 同上 | 0x209d39 / 8B | 每帧渲染+逻辑 |
| `renderer_native_done` | `Java_..._GameRenderer_nativeDone` | 同上 | 0x209d41 / 8B | 收尾（不可达） |
| `surface_native_pause` | `Java_..._GameGLSurfaceView_nativePause` | 同上 | 0x209d49 / 8B | 暂停（不可达） |
| `surface_native_resume` | `Java_..._GameGLSurfaceView_nativeResume` | 同上 | 0x209d51 / 8B | 恢复 |
| `game_native_key_down` | `Java_..._Game_nativeOnKeyDown` | `void(...,jint)` | 0x208dfd / 10B | 按键按下 |
| `game_native_key_up` | `Java_..._Game_nativeOnKeyUp` | `void(...,jint)` | 0x208e09 / 10B | 按键抬起 |
| `application_on_event` | `_ZN11Application7onEventERKN6glitch6SEventE` | `int(void*,const void*)` | 0x2228b5 / 44B | **引擎事件入口（触摸走这里）** |
| `touchscreen_touch_began` | `_ZN15TouchScreenBase10touchBeganERKN6glitch4core8vector2dIfEEl` | `void(void*,const Mc2TouchPoint*,long)` | 0x22920d / 72B | 镜头触摸按下 |
| `touchscreen_touch_moved` | `_ZN15TouchScreenBase10touchMovedE...` | 同上 | 0x229255 / 72B | 镜头触摸移动 |
| `touchscreen_touch_ended` | `_ZN15TouchScreenBase10touchEndedE...` | 同上 | 0x22929d / 72B | 镜头触摸抬起 |
| `engine_touch_enabled` | `isEnableTouch` | `volatile int*` | 0x53b3f8（DATA, 4B） | 触摸开关 |
| `engine_slide_up` | `m_isSlideUp` | `volatile int*` | **本 .so 中不存在 → NULL** | Xperia Play 滑盖状态 |
| `engine_initialized` | `initialized` | `volatile int*` | 0x53c948 | 引擎就绪 |
| `engine_resume_timer` | `m_timerForResume` | `volatile int*` | 0x53c964 | 恢复倒计时 |
| `engine_texture_count` | `countTexture` | `volatile int*` | 0x53c9a0 | 纹理计数 |
| `engine_device` | `device` | `void**` | 0x53c98c | 引擎 device 指针 |
| `engine_application` | `app` | `void**` | 0x53c988 | 引擎 Application 指针 |

> `so_symbol()` 只在 **`.dynsym`** 里查找（`so_util.c:544-567`），所以局部/静态符号（如 `m_isSlideUp`）永远解析不到。代码对这 7 个可选指针全部做了 NULL 保护（例如 `force_physical_input_mode()`、`trace_engine_input_state()` 都先判空），重写时必须保留这种保护，否则换版本立刻崩。

**未被移植层调用的 8 个 JNI native（存在于 .so 中）**：
`Game_nativeOrientation`(0x208d61)、`Game_nativeAccelerator`(0x208d71)、`Game_nativeCanInterrupt`(0x208d81)、`GameGLSurfaceView_nativeOnTouch`(0x209d59)、
`GLMediaPlayer_nativeGetTotalSounds`(0x209601)、`GLMediaPlayer_nativeGetTotalMusics`(0x209609)、`GLMediaPlayer_nativeSetStopOnMusic`(0x20961d)、`GLMediaPlayer_nativeSetStopOnSound`(0x209611)。

### 1.4 `bootstrap_game()`（`main.c:215-262`）——复刻 Java 侧调用顺序

```
native_get_info  = Java_..._Game_nativeGetInfo          (0x208d99, 100B)
renderer_init    = Java_..._GameRenderer_nativeInit     (0x209c7d, 144B)
renderer_resize  = Java_..._GameRenderer_nativeResize   (0x209d0d, 44B)
media_init       = Java_..._GLMediaPlayer_nativeInit    (0x2092c5, 828B, Thumb)
```

| 顺序 | 调用 | 实际参数 | 行 |
|---|---|---|---|
| 1 | `jni->NewStringUTF("US")` 等 5 个串 | `country="US"`, `build="GL_00"`, `device="sony ericsson_R800i"`, `android_release="2.3.4"`, `version="1.0.0"` | 226-230 |
| 2 | `Game.nativeGetInfo` | `(&jni, game_object, country, build, device, android_release)` | 233 |
| 3 | `GameRenderer.nativeInit` | `(&jni, game_object, MC2_TEXTURE_PROFILE=4, 960, 544, version)` | 242 |
| 4 | `GLMediaPlayer.nativeInit` | `(&jni, game_object, 0)` | 246 |
| 5 | `Game.nativeInit` | `(&jni, game_object)` | 250 |
| 6 | `GameRenderer.nativeResize` | `(&jni, game_object, 960, 544)` | 253 |
| 7 | `GameGLSurfaceView.nativeResume` | `(&jni, game_object)` | 255 |
| 8 | `force_physical_input_mode()` | `*isEnableTouch=1`；`*m_isSlideUp=0`（若已存在且无待处理触摸） | 257；`main.c:167-172` |
| 9 | `trace_engine_input_state("bootstrap")` | 读 `*app`，再取 `*(void**)((char*)app + 0x50)` 作为 `TouchScreenBase*` | 261；`main.c:151-165` |

`game_object` 是 `&dummy_game_object`（一个 `static int`，`main.c:56-57`）——任何非空指针都能被引擎当作 Java 对象句柄。

### 1.5 主循环（`main.c:296-337`）

```c
while (1) {
    start = sceKernelGetProcessTimeWide();      // µs
    controls_poll();                            // 触摸 + 按键 + 双摇杆
    int rendered_touch = prepare_input_mode_for_render();   // 若有待处理触摸：isEnableTouch=1, m_isSlideUp=2
    renderer_native_render(&jni, game_object);  // 唯一渲染/逻辑调用
    finish_input_mode_after_render(rendered_touch);         // m_isSlideUp=0, 清除 pending
    gl_swap();                                  // vglSwapBuffers(GL_FALSE)
    render_elapsed = sceKernelGetProcessTimeWide() - start;
    if (render_elapsed < 16667) sceKernelDelayThread(16667 - render_elapsed);
    // 每 600 帧打印 PERF + AUDIOSTATS；每 120 帧 flush 日志
}
```

- 输入模式状态机：`begin_touch_render_mode()`（`main.c:174-183`）在触摸事件里把 `isEnableTouch=1, m_isSlideUp=2`；`finish_input_mode_after_render()`（`main.c:200-213`）在被触摸消费的那一帧之后把 `m_isSlideUp` 复位为 0（物理按键路径只在滑盖关闭时有效）。
- 统计输出：`PERF: fps=… render_avg_us=… render_max_us=… missed=…/600`、`AUDIOSTATS: max_voices=… capacity=… peak=… min_gain_q15=… protected_chunks=… late=… growth_failures=…`。

### 1.6 线程模型

| 线程 | 创建点 | 栈 | 优先级/亲和性 | 何时创建 |
|---|---|---|---|---|
| 主/渲染线程 | Vita 进程入口 | 默认 | — | 启动即存在 |
| vitaGL 内部线程（GXM/着色器编译） | `vglInitExtended` | 库内 | 库内 | `gl_init()` |
| 音频输出线程 | `audio.c:789-815` `start_audio_thread()` → `pthread_create(audio_output_thread)` | 128 KB | `sceKernelChangeThreadPriority(id, 32)`，CPU 亲和 `0x40000` | 首次 `playMusic`/`playSound` |
| 音乐解码线程 ×1 | `audio.c:531-568` `start_decode_thread(1)` | 256 KB | 优先级 160，亲和 `0x20000` | 首次 `playMusic` |
| 音效解码线程 ×2 | `audio.c:531-568` `start_decode_thread(0)`（`MC2_SOUND_DECODE_WORKERS=2`） | 256 KB | 同上 | 首次 `playSound` |
| FMOD PCM 线程 | `dynlib.c:425-446`（128 KB） | 128 KB | — | 仅在 `slCreateEngine` 路径被触发时（**本作不触发**） |
| 游戏自建线程 | 游戏调 `pthread_create` → `pthread_create_soloader`（`pthr.c:211-229`） | 强制 512 KB | 游戏指定 | 游戏内部（如流式加载/音频线程） |

要点：移植层自己**不在启动阶段**创建任何 pthread；音频线程是惰性创建的。FalsoJNI 没有线程局部 `JNIEnv`——`AttachCurrentThread`/`GetEnv` 都返回同一个全局 `&jni`（`FalsoJNI.c:48-70`），因此任意游戏线程调用 JNI 都是安全的（没有真正的 VM）。

### 1.7 退出

主循环 `while(1)` 永不退出；`patch.c`、`main.c` 中所有"退出"路径都是 `fatal_error()`（消息框 + `sceKernelExitProcess(0)`）或 `exit_soloader`/`abort_soloader`（`sys.c:104-116`）。

---

## 2. 符号解析

### 2.1 机制

1. `so_resolve()`（`so_util.c:431-489`）遍历 `.rel.dyn + .rel.plt`，只处理 `SHN_UNDEF` 符号，处理类型 `R_ARM_ABS32 / R_ARM_GLOB_DAT / R_ARM_JUMP_SLOT`。
2. 解析顺序：先 `so_resolve_link()`（按 `DT_NEEDED` 在已装载模块链表里找同名 `soname`；本作只装载一个模块，**永远失败**），再在 `default_dynlib[]` 里线性 `strcmp` 查找（`dynlib.c:765-1740`，**874 条**，其中 **840 个唯一名**；34 个名字各出现两次，是 `USE_SCELIBC_IO` 的 `#ifdef/#else` 两分支残留，`so_resolve` 取先匹配项，无副作用）。
3. 仍未解析时：`R_ARM_JUMP_SLOT` 把 GOT 槽写成 `&plt0_stub`（`so_util.c:425-429`，naked 函数，把 r12 当 GOT[0] 传给 `reloc_err` → `fatal_error("Unknown symbol ...")`）；其它类型只打印 `Unresolved import: xxx` 并保持原值。
4. `dlsym_soloader()`（`dynlib.c:1742-1756`）复用同一张表，供游戏 `dlopen/dlsym` 使用（`dlopen→ret1`、`dlclose/dlerror→ret0`）。
5. `dlopen` 返回常量 1，所以游戏一旦 `dlsym(handle,"foo")`，查表失败会返回 NULL 并 `l_error`。

### 2.2 ELF 事实（本 `.so` 实测）

| 项 | 数值 |
|---|---|
| dynsym 条目 | 19481 |
| `R_ARM_RELATIVE` | 36810 |
| `R_ARM_ABS32` | 2969 |
| `R_ARM_JUMP_SLOT` | 320 |
| `R_ARM_GLOB_DAT` | 11 |
| `DT_NEEDED` | `libc.so, libstdc++.so, libm.so, libGLESv1_CM.so, libGLESv2.so, libdl.so, liblog.so`（**注意：没有 libEGL.so、没有 libandroid.so**） |
| 未定义符号（dynsym 中 `UND` 且被重定位引用） | **330 个唯一名** |
| `default_dynlib[]` 覆盖其中 | **327 个** |

**GL 相关导入共 152 个**：其中 20 个走 `glutil.c` 包装，10 个映射到空桩 `ret0`，其余 122 个直通 vitaGL。
**`egl*` 导入 0 个、`sl*`/`SL_IID_*` 导入 0 个、`AAsset*/ANativeActivity*/ASensor*/ALooper*/AInput*` 导入 0 个**。

> 这是本文最重要的一条结论：**本作不经过 EGL、不经过 OpenSLES、不经过 Android NDK（AssetManager/NativeActivity），也不含 FMOD**（dynsym 中 `FMOD` 匹配数 0，Ogg/Vorbis 匹配数 0）。这些都是从同一套 boilerplate 继承来、对本 title 属于死代码。真正必须实现的是：**bionic libc/libm/pthread + GLES1/GLES2 + 假 JNI + Java 音频应答**。

### 2.3 表 A —— C++ 运行时 / 编译器辅助（**必须**，否则 `.so` 构造函数即崩）

| 符号名 | 提供的实现 | 备注 |
|---|---|---|
| `__aeabi_atexit` | 同名 newlib 符号（`dynlib.c:789`） | C++ 静态析构注册 |
| `__aeabi_idiv` / `__aeabi_idivmod` / `__aeabi_uidiv` / `__aeabi_uidivmod` / `__aeabi_ldivmod` / `__aeabi_uldivmod` | 同名（`dynlib.c:799-822`） | 软除法辅助 |
| `__aeabi_ul2d` | 同名（`dynlib.c:821`） | 无符号长整→double |
| `__aeabi_unwind_cpp_pr0` / `pr1` | 同名（`dynlib.c:823-824`） | 异常展开人格 |
| `__cxa_guard_acquire` / `__cxa_guard_release` | 同名（`dynlib.c:837-838`） | 函数内静态对象保护 |
| `__cxa_pure_virtual` | 同名（`dynlib.c:839`） | 纯虚调用 |
| `_ZSt7nothrow` | `static const unsigned char mc2_nothrow_object`（`dynlib.c:69,774`） | `nothrow_t` 占位对象 |
| `_ZnajRKSt9nothrow_t` | `mc2_new_array_nothrow(size, tag)` → `malloc`（`dynlib.c:71-74,775`） | `new(nothrow)[]` |
| `__dso_handle` | `static uintptr_t mc2_dso_handle`（`dynlib.c:68,773`） | atexit 作用域标记 |

### 2.4 表 B —— bionic libc 数据对象与转换层

| 符号名 | 提供的实现 | 备注 |
|---|---|---|
| `__sF` | `static FILE __sF_fake[3]`，在 `resolve_imports` 里 `= *stdin/*stdout/*stderr`（`dynlib.c:153,1759-1761`） | bionic 的 `stdout/stderr` 实际是 `&__sF[1..2]`；必须是我们 libc 的真实 FILE |
| `__errno` | `__errno_soloader()`（`reimpl/errno.c`） | 返回 bionic 布局的 errno 槽；配 `bits/_errno_bionic.h` 做错误码翻译 |
| `__stack_chk_guard` | newlib 的 `__stack_chk_guard`（`dynlib.c:854`） | canary |
| `__stack_chk_fail` | `__stack_chk_fail_soloader()`（`sys.c:104-106`，`l_fatal` + 打印返回地址） | 不能真崩，先落盘日志 |
| `_ctype_` / `_tolower_tab_` / `_toupper_tab_` | `BIONIC_ctype_` / `BIONIC_tolower_tab_` / `BIONIC_toupper_tab_`（`reimpl/bits/_ctype.c`，`dynlib.c:862-864`） | bionic 的 ctype 表布局与 newlib 不同，**必须**用移植层自带表 |
| `__page_size` | `const unsigned int __page_size = PAGE_SIZE`（`dynlib.c:65,850`） | 4 KB |
| `__assert2` | `ret0`（`dynlib.c:857`） | TODO 桩 |
| `stat` / `fstat` / `lstat` | `stat_soloader` / `fstat_soloader` / `lstat_soloader`（`io.c:203-251`） | 输出 **bionic `stat64`** 布局，经 `reimpl/bits/_struct_converters.c` 转换 |
| `opendir` / `readdir` / `readdir_r` / `closedir` | `*_soloader`（`io.c:298-356`） | 输出 **bionic `dirent64`** |
| `open` / `__open_2` | `open_soloader`（`io.c:173-201`） | `O_*` 标志经 `oflags_bionic_to_newlib()` 翻译，含 `O_CREAT/O_TMPFILE` 的 varargs mode |
| `fopen` / `fclose` / `clearerr` | `fopen_soloader` / `fclose_soloader` / `mc2_clearerr`（`io.c:132-171,281-290`；`dynlib.c:76-80`） | `fopen` 是**路径重定向的入口**（§8）；`clearerr` 故意空实现（不能碰 SceLibcBridge 的私有 FILE 布局） |
| `access` / `chdir` / `mkdir` / `remove` / `rename` | `*_soloader`（`io.c:253-279,306-316`） | 同样先做路径重定向 |
| `fcntl` / `ioctl` | `fcntl_soloader` / `ioctl_soloader`（`io.c:358-366`） | **直接返回 0**，不做事 |
| `fsync` | `fsync_soloader`（`io.c:368-371`） | 直通 |
| `mmap` / `munmap` | `mmap`（`mem.c:21-34`，等价 `malloc`+清零）/ `munmap`（`free`） | 无文件映射语义 |
| `getpagesize` | `sys.c:149-151` → `PAGE_SIZE` | |
| `lseek64` | `ret0`（`dynlib.c:1135`） | 本作只导入 `lseek`，未触发 |
| `sbrk` / `syscall` / `fork` / `system` / `prctl` / `sysconf` / `waitpid` / `pthread_sigmask` / `sigaction` | `sys.c` 或 `ret0` | 全部桩 |
| `setjmp` / `longjmp` | 同名 newlib（`dynlib.c:1702-1703`，注释自认 "May have different struct size?"） | **风险项**：bionic `jmp_buf` 尺寸与 newlib 不同 |
| `strerror` / `strerror_r` / `perror` | `strerror_soloader` / `strerror_r_soloader` / `perror`（`errno.c`） | 需 errno 值域翻译 |
| `getenv` / `setenv` | `getenv_soloader`（返回 NULL + 警告）/ `setenv_soloader`（返回 0）（`sys.c:139-147`） | 环境变量无意义 |
| `__system_property_get` | `__system_property_get_soloader`（`sys.c:90-94`） | 恒返回 `"psvita"`，长度 7（重写时应改成目标机型号） |

### 2.5 表 C —— 同名直通 newlib/VitaSDK 的普通 libc（无包装）

这些符号在表里就是 `(uintptr_t)&同名函数`，行为等同宿主的 C 库。
下面按类别列出**表内全部同名直通条目**（含本 `.so` 未引用、仅为完整性保留的；标注"(表内)"者属于后者）：

- **字符串/内存（19 个 `str*` + mem 系）**：`memchr, memcmp, memcpy(→sceClibMemcpy), memmove, memset, memrchr(表内), strcasecmp, strcat, strchr, strcmp, strcoll, strcpy, strcspn, strdup, strlcat, strlcpy, strlen, strncasecmp, strncat, strncmp, strncpy, strnlen, strpbrk, strrchr, strspn, strstr, strtok, strtok_r, strxfrm, basename, memmem, strtoimax, strtoumax`
- **stdio**：`snprintf, sprintf, vasprintf, vprintf, vsnprintf, vsprintf, vsscanf, vswprintf, swprintf, printf(→sceClibPrintf), puts, putchar, putc, getc, ungetc, fgetc, fgetpos, fsetpos, fgets, fputs, fread, fwrite, fseek, ftell, fseeko, ftello, fflush, feof, ferror, fileno, fdopen, freopen, setvbuf, rewind, tmpfile, tmpnam, mkstemp, mktemp`
  - `USE_SCELIBC_IO=ON` 时其中 `fread/fwrite/fseek/…` 全部换成 `sceLibcBridge_*`（`dynlib.c:1069-1095`、`1162-1172`、`1685-1693`）。
- **数学（34 个）**：`sin, sinf, cos, cosf, tan, tanf, asin, asinf, acos, acosf, atan, atan2, atanf, atan2f, sqrt, sqrtf, pow, powf, exp, expf, log, log10, logf, ceil, ceilf, floor, floorf, fmod, fmodf, sinh, sinhf, ldexp, frexp, frexpf, modf, rint, rintf, round, roundf, lrint, lrintf, lround, lroundf, trunc, truncf, scalbn, scalbnf, fmax, fmaxf, fmin, fminf, sincos, sincosf`
- **stdlib**：`atoi, atol, atof, atoll, strtod, strtof, strtold, strtol, strtoll, strtoul, strtoull, bsearch, qsort(→sceLibcBridge_qsort), rand/srand(→sceLibcBridge), lrand48, srand48, usleep, sleep`
- **时间**：`time, difftime, mktime, mktime64, gmtime, gmtime64, gmtime_r, localtime, localtime64, localtime_r, strftime, tzset, gettimeofday, nanosleep`；`clock/clock_gettime/clock_getres` 走 `sys.c:40-83` 的 **bionic clockid 翻译**
- **wchar/wctype**：`btowc, iswalpha…iswxdigit, iswctype, wctype, mbrlen, mbrtowc, mbsrtowcs, mbsnrtowcs, mbtowc, wcrtomb, wcscasecmp, wcscmp, wcscoll, wcscpy, wcsftime, wcslcat, wcslcpy, wcslen, wcsncasecmp, wcsncmp, wcsncpy, wcsnlen, wcsnrtombs, wcsstr, wcstod, wcstof, wcstol, wcstoll, wcstombs, wcstoul, wcstoull, wcsxfrm, wctob, towlower, towupper, wmemchr, wmemcmp, wmemcpy, wmemmove, wmemset`
- **socket**：`accept, bind, connect, listen, send, sendto, sendmsg, recv, recvfrom, recvmsg, select, poll, setsockopt, getsockopt, getsockname, getpeername, socket, shutdown, getaddrinfo, freeaddrinfo, gethostbyname, gethostbyaddr, gethostname, getservbyname, inet_aton, inet_addr(→`mc2_inet_addr`), inet_pton, inet_ntoa, inet_ntop, gai_strerror(→ret0), setpriority(→`bbr_setpriority` 返回 0)`
- **zlib**：`adler32, compress, compressBound, crc32, deflate, deflateEnd, deflateInit_, deflateInit2_, deflateReset, inflate, inflateEnd, inflateInit_, inflateInit2_, inflateReset, inflateReset2, uncompress, gzclose, gzgets, gzopen`
- **locale**：`freelocale, localeconv, newlocale, setlocale, uselocale`
- **signal**：`bsd_signal(→signal), raise, sigaction(→`sys.c:85-88` 桩)`
- **Android log（见 §2.9）**

### 2.6 表 D —— pthread / sem / sched（**关键**：bionic 结构尺寸与 newlib 不同）

bionic 的 `pthread_mutex_t`、`pthread_cond_t`、`pthread_attr_t` 都只有 **4 字节**（`int`），而 newlib 的是几十字节。`reimpl/pthr.c` 用"影子对象"方案：

| 符号名 | 提供的实现 | 机制 |
|---|---|---|
| `pthread_mutex_init` | `pthread_mutex_init_soloader`（`pthr.c:251-255`） | 分配真实 `pthread_mutex_t*` 存到 `((pthread_mutex_t_bionic*)p)->real_ptr`，并把指针登记进 `initialized_objects[]` |
| `pthread_mutex_lock` / `trylock` / `unlock` / `destroy` | `*_soloader`（`pthr.c:273-294,257-271`） | 懒初始化（`PTHREAD_MUTEX_INITIALIZER` 即 0）后转发；`unlock` 对未初始化对象返回 `EINVAL` |
| `pthread_cond_init/signal/broadcast/wait/timedwait/destroy` | `*_soloader`（`pthr.c:313-380`） | 同上，`cond->real_ptr` |
| `pthread_attr_init/destroy/setstacksize/setdetachstate` | `*_soloader`（`pthr.c:382-421`） | 用 `magic == 0x42424242` 标记已初始化；**`setdetachstate` 取反**（`pthr.c:412`，pthread-embedded 语义与 bionic 相反） |
| `pthread_create` | `pthread_create_soloader`（`pthr.c:211-229`） | **强制 512 KB 栈**，忽略游戏请求的其它 attr |
| `pthread_join` / `detach` / `equal` / `self` / `exit` / `kill` / `once` / `setname_np` | `*_soloader`（`pthr.c:296-299,435-486`） | `pthread_once` 用 `__atomic` 实现三态（0→1→2） |
| `pthread_key_create/delete`、`pthread_getspecific/setspecific` | 直接转发 newlib | |
| `sem_init/post/wait/trywait/timedwait/getvalue/destroy` | `*_soloader`（`pthr.c:488-542`） | **用 `sceKernelCreateSema` 实现**，`int*` 里存 SceUID |
| `sched_get_priority_max/min`、`sched_yield` | 直通 | |
| `pthread_mutexattr_*` | `*_soloader`（`pthr.c:231-244`） | 直通 |

### 2.7 表 E —— GLES1（固定管线）导入

**直通 vitaGL（122 个中的固定管线子集）**：`glActiveTexture, glAlphaFunc, glBindBuffer, glBindFramebuffer, glBindFramebufferOES, glBindRenderbuffer, glBindRenderbufferOES, glBindTexture, glBlendEquation, glBlendEquationOES, glBufferData, glBufferSubData, glClear, glClearColor, glClearDepthf, glClearStencil, glClientActiveTexture, glClipPlanef, glColor4f, glColor4ub, glColorMask, glColorPointer, glCopyTexImage2D, glCopyTexSubImage2D, glCullFace, glDeleteBuffers, glDeleteFramebuffers, glDeleteFramebuffersOES, glDeleteRenderbuffers, glDeleteRenderbuffersOES, glDeleteTextures, glDepthFunc, glDepthMask, glDepthRangef, glDisable, glDisableClientState, glDisableVertexAttribArray, glDrawArrays, glDrawElements, glEnable, glEnableClientState, glEnableVertexAttribArray, glFogf, glFogfv, glFramebufferRenderbuffer, glFramebufferRenderbufferOES, glFramebufferTexture2D, glFramebufferTexture2DOES, glFrontFace, glFrustumf, glGenBuffers, glGenFramebuffers, glGenFramebuffersOES, glGenRenderbuffers, glGenRenderbuffersOES, glGenTextures, glGetFloatv, glGetIntegerv, glGetTexEnviv, glHint, glIsEnabled, glLightfv, glLightModelfv, glLineWidth, glLoadIdentity, glLoadMatrixf, glMapBuffer, glMapBufferOES, glMaterialf, glMaterialfv, glMatrixMode, glMultMatrixf, glNormal3f, glNormalPointer, glOrthox, glPixelStorei, glPointSize, glPolygonOffset, glPolygonOffsetx, glPopMatrix, glPushMatrix, glReadPixels, glRenderbufferStorage, glRenderbufferStorageOES, glRotatef, glScalef, glScissor, glShadeModel, glStencilFunc, glStencilFuncSeparate(表内), glStencilMask, glStencilOp, glStencilOpSeparate(表内), glTexCoordPointer, glTexEnvf, glTexEnvfv, glTexEnvi, glTexImage2D, glTexSubImage2D, glTranslatef, glVertexAttrib4f, glVertexPointer, glViewport, glGenerateMipmap, glGenerateMipmapOES, glUnmapBuffer, glUnmapBufferOES, glBlendEquationSeparate(表内), glBlendFuncSeparate(表内)`

**走 `glutil.c` 包装**：`glBlendColor(空实现+日志)`、`glBlendFunc`、`glCheckFramebufferStatus(OES)`、`glGetError`、`glTexParameterf/i/x`、`glCompressedTexImage2D`、`glCompressedTexSubImage2D`（ATC 软解，见 §5.7）。

**映射为 `ret0` / 不做事（但 `.so` 真的导入了）**：
`glCompressedTexImage3DOES`、`glCompressedTexSubImage3DOES`、`glTexImage3DOES`、`glTexSubImage3DOES`、`glMultiTexCoord4f`、`glPointParameterf`、`glPointParameterfv`、`glSampleCoverage`、`glLightf`、`glLightModelf`。

> 结论：引擎是 **GLES1 固定管线 + GLES2 着色器混用**（glitch 引擎的可编程管线）。`glLightf`/`glLightModelf` 被静默丢弃意味着"单参数光照设置"在 Vita 上不生效；这是原移植的已知降级，重写时应决定是否补上。

### 2.8 表 F —— GLES2（可编程管线）导入

| 符号名 | 实现 | 备注 |
|---|---|---|
| `glCreateProgram` / `glDeleteProgram` / `glCreateShader` / `glDeleteShader` | `*_soloader`（`glutil.c:504-560`） | 维护最多 512 shader / 256 program 的追踪表（源码副本、类型、是否被第二个 program 复用） |
| `glAttachShader` | `glAttachShader_soloader`（`glutil.c:562-631`） | **同一 shader 被第二个 program 复用时克隆并重新编译**（绕开 vitaGL 的 GLSL 翻译器状态） |
| `glBindAttribLocation` | `glBindAttribLocation_soloader`（`glutil.c:633-655`） | 只入队（最多 256 条），不立即调用；**注意：本 `.so` 未导入此符号**，实现仅为完整性保留 |
| `glLinkProgram` | `glLinkProgram_soloader`（`glutil.c:657-700`） | 在真正 link 之前：① 回放排队的 attrib 绑定；② 若顶点着色器源码里没有该标识符则跳过（vitaGL 会因未使用的 attrib 出错） |
| `glShaderSource` | `glShaderSource_soloader`（`glutil.c:788-902`） | 合并源码 + 3 处**文本改写**（见 §5.6）后交给 `load_shader()` |
| `glCompileShader` | `glCompileShader_soloader`（`glutil.c:904-927`） | `skip_next_compile` 机制（GXP 缓存命中时跳过编译） |
| `glGetProgramiv` | `glGetProgramiv_soloader`（`glutil.c:702-714`） | 0 句柄返回 `GL_FALSE` |
| `glGetString` | `glGetString_soloader`（`glutil.c:747-786`） | 返回写死的 ES2 字符串（§5.3） |
| `glGetAttribLocation` / `glGetUniformLocation` / `glGetActiveAttrib` / `glGetActiveUniform` / `glGetProgramInfoLog` / `glGetShaderInfoLog` / `glGetShaderiv` | 直通 vitaGL | |
| `glUniform1f/1fv/1i/1iv/2fv/2iv/3fv/3iv/4fv/4iv/Matrix4fv` | 直通 | |
| `glVertexAttribPointer` / `glUseProgram` | 直通 | |

### 2.9 表 G —— 被 `.so` 实际引用的其它类别

| 符号名 | 实现 | 备注 |
|---|---|---|
| `__android_log_print` / `__android_log_write` | `reimpl/log.c:55-71` | 优先级 < `ANDROID_LOG_WARN` 时前 64 条打印、之后每 8192 条采样一次（否则关卡加载会被同步写盘拖死） |
| `__android_log_vprint` / `__android_log_assert` | `log.c:73-102` | assert 走 `l_fatal` + `abort()` |
| `__errno` | `errno.c` | |
| `open/close/read/write/lseek/remove/rename/chdir/chmod/dup/pipe/truncate/ftruncate/realpath/getcwd/lstat/mkdir/rmdir/unlink/stat/fstat/access/utime` | `io.c` 包装或直通 | 见 §8 |

### 2.10 表 H —— 已实现但 **`.so` 未引用**（可从 NX 版删除，除非别的 payload 需要）

| 组 | 符号（全部在 `dynlib.c`） | 实现位置 |
|---|---|---|
| **EGL（20 条）** | `eglBindAPI, eglChooseConfig, eglCreateContext, eglCreatePbufferSurface, eglCreateWindowSurface, eglDestroyContext, eglDestroySurface, eglGetConfigAttrib, eglGetConfigs, eglGetCurrentContext, eglGetDisplay, eglGetError, eglGetProcAddress, eglInitialize, eglMakeCurrent, eglQueryContext, eglQueryString, eglQuerySurface, eglSwapBuffers, eglTerminate` | `reimpl/egl.c` + vitaGL 自带入口（§5） |
| **OpenSLES（11 条）** | `SL_IID_ENGINE, SL_IID_ANDROIDCONFIGURATION, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, SL_IID_BUFFERQUEUE, SL_IID_METADATAEXTRACTION, SL_IID_PLAY, SL_IID_PREFETCHSTATUS, SL_IID_RECORD, SL_IID_SEEK, SL_IID_VOLUME, slCreateEngine` | `dynlib.c:749-763` 与 vtable 拦截层 `dynlib.c:205-747` |
| **Android NDK（34 条）** | `AConfiguration_{new,delete,fromAssetManager,getCountry,getLanguage}`、`AInputEvent_getType/getSource/getDeviceId`、`AInputQueue_{attachLooper,detachLooper,getEvent,preDispatchEvent,finishEvent}`、`AKeyEvent_getAction/getKeyCode`、`ALooper_{addFd,pollAll,prepare}`、`AMotionEvent_getAction/getAxisValue/getPointerCount/getPointerId/getX/getY`、`ANativeActivity_{finish,setWindowFlags}`、`ANativeWindow_setBuffersGeometry`、`ASensorEventQueue_{enableSensor,disableSensor,getEvents,setEventRate}`、`ASensorManager_{createEventQueue,getDefaultSensor,getInstance}` | `reimpl/native_activity.c` |
| **AssetManager（11 条）** | `AAsset_{close,getLength,getRemainingLength,read,seek,openFileDescriptor}`、`AAssetDir_{close,getNextFileName}`、`AAssetManager_{fromJava,open,openDir}` | `reimpl/asset_manager.cpp` |
| **FMOD 绕过（4 条）** | `_ZN4FMOD8Reverb3D{15set3DAttributes,13setProperties,9setActiveEb,7releaseEv}` | `dynlib.c:177-203,767-770`（**本 .so 无 FMOD 符号**） |

### 2.11 覆盖缺口（重写时**必须补**）

`.so` 导入了 330 个符号，`default_dynlib[]` 缺 **3 个**：

| 缺失符号 | 现状 | 后果 | 建议 |
|---|---|---|---|
| `cosh` | 未注册 → `R_ARM_JUMP_SLOT` 槽写 `&plt0_stub` | 一旦被调用即 `fatal_error("Unknown symbol")` | 在 NX 版补齐（`libm` 本就有） |
| `coshf` | 同上 | 同上 | 同上 |
| `hypot` | 同上 | 同上 | 同上 |

（能跑起来说明这三条路径在当前数据下未被执行；补上是零成本的保险。）

---

## 3. JNI 应答表

### 3.1 FalsoJNI 的匹配语义（重写时必须照抄）

- `jni_init()`（`FalsoJNI.c:1842-2083`）把约 230 个函数指针填进一张 `JNINativeInterface`，`jni` 是**全局单例**；`JavaVM` 只是它的包装。
- `FindClass(env, name)`（`FalsoJNI.c:97-108`）**返回 `strdup(name)`** —— 类"句柄"就是类名字符串指针，不校验是否存在。
- `GetMethodID(env, clazz, name, sig)`（`FalsoJNI.c:274-300`）：**只看 `name`，忽略 `clazz` 与 `sig`**；特例：`name == "<init>"` 时查表键变成 `"<类名>/<init>"`，而 `nameToMethodId[]` 里没有任何 `<init>` 条目 → **构造函数永远查不到**（返回 NULL）。
- 查表失败：`getMethodIdByName` 返回 NULL 并 `fjni_logv_err`；后续 `CallXxxMethod(NULL, …)` 在 handler 数组里匹配不到任何 id（因为 handler 表里没有 0），只打印 `method ID 0 not found!`，返回类型的默认值（void 无返回，int 返回 `-1`，long 返回 `-1`，object 返回 `NULL`，boolean 返回 `JNI_FALSE`）。
- 因此：**"Java 类名"在运行时完全不被使用**；下表"类（推断）"列只是语义归属，便于设计 NX 版时理解，不参与匹配。
- `GetStaticMethodID` 与 `GetMethodID` 共用同一张表（`FalsoJNI.c:831-857`）。
- `NewStringUTF`（`FalsoJNI.c:1276-1313`）分配 `JavaString{ utf8(JavaDynArray), utf16 }`；`GetStringUTFChars` **另 malloc 一份拷贝**并置 `isCopy=JNI_TRUE`，`ReleaseStringUTFChars` 负责 `free`。重写时若改用真实 JVM 或自定义实现，必须保持"调用者会 `Release`"的契约。

### 3.2 方法应答表（`source/java.c:305-397` 注册，共 **87** 条；handler 表 `java.c:399-456`）

`MID_*` 是内部枚举（`java.c:258-303`）。"返回值/行为"列是运行时真实动作。

| # | 方法名 | 注册类型 | 返回值 / 行为 | 代码位置 |
|---|---|---|---|---|
| 1 | `getContext` | Object | 返回全局哑对象 `&dummy_java_object` | `java.c:306, 424; 189-193` |
| 2 | `getResources` | Object | 同上 | `java.c:307` |
| 3 | `getDefault` | Object | 同上 | `java.c:308` |
| 4 | `getByName` | Object | 同上 | `java.c:309` |
| 5 | `getParent` | Object | 同上 | `java.c:310` |
| 6 | `getSource` | Object | 同上 | `java.c:311` |
| 7 | `getInstance` | Object | 同上 | `java.c:312` |
| 8 | `getPath` | Object | `NewStringUTF("/sdcard/gameloft/games/GloftBPHP/")` | `java.c:313, 426; 200-204` |
| 9 | `getAbsolutePath` | Object | 同上 | `java.c:314, 427` |
| 10 | `getPackageName` | Object | `"com.gameloft.android.GAND.GloftBPHP.ML"` | `java.c:315, 428; 206-210` |
| 11 | `getCountry` | Object | `"US"` | `java.c:316, 429; 212-215` |
| 12 | `UserName` | Object | `""` | `java.c:317, 430` |
| 13 | `Password` | Object | `""` | `java.c:318` |
| 14 | `getMessage` | Object | `""` | `java.c:319` |
| 15 | `getName` | Object | `""` | `java.c:320` |
| 16 | `getString` | Object | `""` | `java.c:321` |
| 17 | `getText` | Object | `""` | `java.c:322` |
| 18 | `getValue` | Object | `""` | `java.c:323` |
| 19 | `toString` | Object | `""` | `java.c:324` |
| 20 | `ReadFile` | Object | `""`（**不读文件**） | `java.c:325, 431` |
| 21 | `GetPlayListName` | Object | `""` | `java.c:326, 432` |
| 22 | `WriteFile` | Boolean | **`JNI_TRUE`**（不落盘） | `java.c:328, 402` |
| 23 | `IsWifiEnable` | Boolean | `false` | `java.c:329, 400` |
| 24 | `exists` | Boolean | `false` | `java.c:330` |
| 25 | `isConnected` | Boolean | `false` | `java.c:331` |
| 26 | `isDirectory` | Boolean | `false` | `java.c:332` |
| 27 | `isEmpty` | Boolean | `false` | `java.c:333` |
| 28 | `ready` | Boolean | `true` | `java.c:334, 401` |
| 29 | `isSoundLoaded` | Int | `mc2_audio_is_sound_loaded(id)` | `java.c:336, 409; 157-160` |
| 30 | `isMediaPlaying` | Int | `music_playing(id) \|\| sound_playing(id)` | `java.c:337, 410; 167-172` |
| 31 | `isMusicPlaying` | Int | `mc2_audio_is_music_playing(id)` | `java.c:338, 411` |
| 32 | `getMusicDuration` | Int | `mc2_audio_get_music_duration(id)`（毫秒，`frames*1000/48000`） | `java.c:339, 412; 1104-1113` |
| 33 | `getSoundDuration` | Int | `mc2_audio_get_sound_duration(id)` | `java.c:340, 413` |
| 34 | `getSoundStatus` | Int | `mc2_audio_is_sound_playing(id)` | `java.c:341, 414` |
| 35 | `GetPhoneLanguage` | Int | `0` | `java.c:342, 415` |
| 36 | `GetNumPlaylists` | Int | `0` | `java.c:343` |
| 37 | `DisablePlaylist` | Int | `0` | `java.c:344` |
| 38 | `isWifiEnabled` | Int | `0` | `java.c:345` |
| 39 | `available` | Int | `0` | `java.c:346` |
| 40 | `getCount` | Int | `0` | `java.c:347` |
| 41 | `getId` | Int | `0` | `java.c:348` |
| 42 | `length` | Int | `0` | `java.c:349` |
| 43 | `getWidth` | Int | **`960`** | `java.c:350, 416; 237-240` |
| 44 | `getHeight` | Int | **`544`** | `java.c:351, 417; 242-245` |
| 45 | `getManufacture` | Int | **`4`**（Sony 分支 profile） | `java.c:352, 418; 247-251` |
| 46 | `GetCurrentTime` | Long | `sceKernelGetProcessTimeWide()/1000`（**进程运行毫秒，非 wall clock**） | `java.c:354, 421; 253-256` |
| 47 | `Exit` | Void | 仅打日志 `"game requested Exit/sendAppToBackground"`，**不退出** | `java.c:356, 437; 33-37` |
| 48 | `sendAppToBackground` | Void | 同上 | `java.c:357` |
| 49 | `ChangeMusic` | Void | 空桩 | `java.c:358, 436` |
| 50 | `Pause` | Void | `mc2_audio_pause_all()` | `java.c:359, 452` |
| 51 | `PauseMusicBG` | Void | `mc2_audio_pause_all()` | `java.c:360` |
| 52 | `PlayBGMusic` | Void | `mc2_audio_resume_all()` | `java.c:361, 453` |
| 53 | `ResumeMusicBG` | Void | `mc2_audio_resume_all()` | `java.c:362` |
| 54 | `SetPlaylist` | Void | 空桩 | `java.c:363` |
| 55 | `StopMusicBG` | Void | `mc2_audio_stop_all()` | `java.c:364, 454` |
| 56 | `launchGLLive` | Void | 空桩 | `java.c:365` |
| 57 | `launchIGP` | Void | 空桩 | `java.c:366` |
| 58 | `notifyTrophy` | Void | 空桩 | `java.c:367` |
| 59 | `openBrowser` | Void | 空桩 | `java.c:368` |
| 60 | `loadMusic` | Void | `(int id, String name)` → `mc2_audio_load_music(id,name)` | `java.c:369, 438; 48-55` |
| 61 | `loadSound` | Void | `(int id, String name)` → `mc2_audio_load_sound` | `java.c:370, 439; 57-64` |
| 62 | `loadSoundPool` | Void | 同 `loadSound` | `java.c:371` |
| 63 | `pauseAllMusic` | Void | `mc2_audio_pause_all()` | `java.c:372` |
| 64 | `pauseAllSound` | Void | 同上 | `java.c:373` |
| 65 | `pauseAllSounds` | Void | 同上 | `java.c:374` |
| 66 | `pauseMusic` | Void | `mc2_audio_pause_music(id)` | `java.c:375, 442` |
| 67 | `pauseSound` | Void | `mc2_audio_pause_sound(id)` | `java.c:376, 445` |
| 68 | `playMusic` | Void | `(int id, int loop)` → `mc2_audio_play_music` | `java.c:377, 440; 66-71` |
| 69 | `playSound` | Void | `(int id, int loop, String name, double volume)` → `mc2_audio_play_sound(id, loop, name, (float)volume)` | `java.c:378, 441; 73-82` |
| 70 | `resetSound` | Void | `mc2_audio_reset_sound(id)`（= `stop_sound`） | `java.c:379, 448` |
| 71 | `resumeAllSound` | Void | `mc2_audio_resume_all()` | `java.c:380, 453` |
| 72 | `resumeMusic` | Void | `mc2_audio_resume_music(id)` | `java.c:381, 443` |
| 73 | `resumeSound` | Void | `mc2_audio_resume_sound(id)` | `java.c:382, 446` |
| 74 | `setVolume` | Void | `(int id, double volume)` → `mc2_audio_set_volume(id,(float)v)` | `java.c:383, 449; 119-124` |
| 75 | `stopAllMusic` | Void | `mc2_audio_stop_all()` | `java.c:384, 454` |
| 76 | `stopAllSounds` | Void | 丢弃参数，`mc2_audio_stop_sound(-1)`（全部） | `java.c:385, 455; 151-155` |
| 77 | `stopMusic` | Void | `mc2_audio_stop_music(id)` | `java.c:386, 444` |
| 78 | `stopSound` | Void | `mc2_audio_stop_sound(id)` | `java.c:387, 447` |
| 79 | `unloadMusic` | Void | `mc2_audio_unload_music(id)` | `java.c:388, 450` |
| 80 | `unloadSound` | Void | `mc2_audio_unload_sound(id)` | `java.c:389, 451` |
| 81 | `close` | Void | 空桩 | `java.c:390, 436` |
| 82 | `connect` | Void | 空桩 | `java.c:391` |
| 83 | `disconnect` | Void | 空桩 | `java.c:392` |
| 84 | `flush` | Void | 空桩 | `java.c:393` |
| 85 | `release` | Void | 空桩 | `java.c:394` |
| 86 | `start` | Void | 空桩 | `java.c:395` |
| 87 | `stop` | Void | 空桩 | `java.c:396` |

**语义归属推断**（仅供参考，不参与匹配）：设备/SDK 类 → `getManufacture/getWidth/getHeight/GetPhoneLanguage/IsWifiEnable/isWifiEnabled`；
文件类 → `getPath/getAbsolutePath/getPackageName/exists/isDirectory/ReadFile/WriteFile/length`；资源/Context 类 → `getContext/getResources/getDefault/getInstance`；
媒体类 → `ready/isMediaPlaying/isMusicPlaying/getMusicDuration/getSoundDuration/getSoundStatus` 与全部 `*Sound/*Music/*BG*`；
Activity 生命周期 → `Exit/sendAppToBackground`；Gameloft 自有类 → `launchGLLive/launchIGP/notifyTrophy/openBrowser/GetNumPlaylists/SetPlaylist/GetPlayListName/DisablePlaylist/ChangeMusic`。

### 3.2b 参数栈约定（= 从 varargs 读取顺序反推出的真实签名）

运行时**不需要签名**，但重写时这些签名是硬事实：`java.c` 的 handler 用 `va_arg` 逐个读取引擎压栈的实参，
读几个、什么类型完全由引擎决定。下表是**从 handler 代码直接推导**的（不是猜测），可作为对接真实 JVM / 自研 JNI 层的依据。

| 方法 | 参数读取顺序（`java.c` 行） | 等价 JNI 签名 | 返回 |
|---|---|---|---|
| `loadMusic` / `loadSound` / `loadSoundPool` | `jint id, jstring name`（50-51, 59-60） | `(ILjava/lang/String;)V` | void |
| `playMusic` | `jint id, jint loop`（68-69） | `(II)V` | void |
| `playSound` | `jint id, jint loop, jstring name, double volume`（75-78） | `(IILjava/lang/String;D)V` | void |
| `setVolume` | `jint id, double volume`（121-122） | `(ID)V` | void |
| `pauseMusic`/`resumeMusic`/`stopMusic`/`pauseSound`/`resumeSound`/`stopSound`/`resetSound`/`unloadMusic`/`unloadSound` | `jint id`（86-91, 96-97, 101-102, 106-107, 111-112, 116-117, 128, 133） | `(I)V` | void |
| `isSoundLoaded`/`isMusicPlaying`/`getMusicDuration`/`getSoundDuration`/`getSoundStatus` | `jint id`（159, 164, 176, 181, 186） | `(I)I` | int |
| `isMediaPlaying` | `jint id`（169-170：同时查 music 与 sound） | `(I)I` | int |
| `stopAllSounds` | `jint ignored`，然后停**全部**（153-154） | `(I)V` | void |
| `Exit`/`sendAppToBackground`/`Pause`/`PlayBGMusic`/`ResumeMusicBG`/`StopMusicBG`/`pauseAllMusic`/`pauseAllSound(s)`/`resumeAllSound`/`stopAllMusic`/`launchGLLive`/`launchIGP`/`notifyTrophy`/`openBrowser`/`ChangeMusic`/`SetPlaylist`/`close`/`connect`/`disconnect`/`flush`/`release`/`start`/`stop` | **不读参数** | `()V` | void |
| `getContext`/`getResources`/`getDefault`/`getByName`/`getParent`/`getSource`/`getInstance`/`getPath`/`getAbsolutePath`/`getPackageName`/`getCountry`/`UserName`/`Password`/`getMessage`/`getName`/`getString`/`getText`/`getValue`/`toString`/`ReadFile`/`GetPlayListName` | **不读参数** | `()Ljava/lang/Object;`（返回 String 或哑对象） | object |
| `WriteFile`/`IsWifiEnable`/`exists`/`isConnected`/`isDirectory`/`isEmpty`/`ready` | **不读参数** | `()Z` | boolean |
| `getWidth`/`getHeight`/`getManufacture`/`GetPhoneLanguage`/`GetNumPlaylists`/`DisablePlaylist`/`isWifiEnabled`/`available`/`getCount`/`getId`/`length` | **不读参数** | `()I` | int |
| `GetCurrentTime` | **不读参数** | `()J` | long |

> 重写提示：`WriteFile` 不读参数却返回 `true` —— 说明引擎期望的可能是 `(Ljava/lang/String;[B)Z` 之类，
> 但原移植选择"永远成功且不落盘"。在 NX 上若要真正支持存档，需要**先改 handler 去读参数**，
> 并确认引擎压栈顺序（用日志打印 `va_arg` 前几个值即可验证）。

### 3.3 字段（`java.c:458-478`）

| id | 名称 | 类型 | 值 | 说明 |
|---|---|---|---|---|
| 1 | `SDK_INT` | `FIELD_TYPE_INT` | `10`（`const int SDK_INT = 10`，`java.c:458`） | 冒充 Android 2.3.3 (API 10) |
| 2 | `WINDOW_SERVICE` | `FIELD_TYPE_OBJECT` | `(jobject)"window"`（`char WINDOW_SERVICE[] = "window"`，`java.c:459`） | 直接把 C 字符串地址当 jobject 用 |

`getFieldIdByName()` 未命中会 `fjni_logv_warn` 并返回 NULL；`getXxxFieldValueById` 未定义值时返回默认值（object `0x42424242`、int/boolean/byte/char/short/long 为 `1`/`JNI_FALSE`/`'a'`/`'b'`、float `1.0`）。

### 3.4 特别注意的"重点项"核对结果

| 需求提到 | 实现情况 |
|---|---|
| 设备型号 / IMEI / SDK 版本 | 设备串在 `bootstrap_game()` 里作为 `nativeGetInfo` 参数传入：**`"sony ericsson_R800i"`**、Android 版本 **`"2.3.4"`**、build **`"GL_00"`**、国家 **`"US"`**；`SDK_INT=10`。**没有任何 IMEI/IMSI/MAC/AndroidID 应答**（若引擎查询，`GetMethodID` 返回 NULL，调用被静默忽略）。 |
| AssetManager / 文件路径 | JNI 侧只给 `getPath/getAbsolutePath = "/sdcard/gameloft/games/GloftBPHP/"`；**`AAssetManager_*` 存在但本 `.so` 未导入**。真实文件访问走 POSIX + `translate_bundle_path`（§8）。 |
| AudioTrack / AudioRecord | **完全未实现**（`android.media.AudioTrack` 相关方法名不在表内）。音频走 `GLMediaPlayer`/`SoundManager` 的 `load/play*` 方法 → `audio.c`。 |
| Surface / EGL | JNI 侧无 `Surface`/`EGL` 相关方法；GL 由移植层直接初始化（§5）。`GLMediaPlayer_nativeInit(0)` 只传 0。 |
| SharedPreferences | **未实现**（无 `getSharedPreferences/getBoolean/getInt/putXxx/commit` 等）。`exists`/`isEmpty`/`WriteFile` 是仅有的"存储类"应答，且都不落盘。 |
| Activity 生命周期 | 只有 `Exit` / `sendAppToBackground`（仅日志）。真正的生命周期是 `GameGLSurfaceView.nativePause/nativeResume`（§1.4）。 |
| Gameloft 自有 Java 类（installer/DRM 校验） | **没有任何专门的 installer/DRM/授权应答**。`launchGLLive`、`launchIGP`、`notifyTrophy`、`openBrowser`、`GetNumPlaylists`、`SetPlaylist`、`DisablePlaylist`、`ChangeMusic` 都是空桩/常量；`getInstance`/`getByName` 返回同一个哑对象。这依赖 1.0.0 版本的 `libsandstorm2.so` 在 `libStormGLOFT.so`（DRM/安装器，本移植**从不加载**）缺失时不阻塞启动。 |

> **`libStormGLOFT.so` 未被加载**：APK 里存在（SONAME `libStormGLOFT.so`，2091 条 dynsym，导入全部带 `@LIBC` 版本后缀，含 `dlopen/dlsym/mprotect`），移植层只装 `libsandstorm2.so`（`init.c:72-80`）。

---

## 4. 二进制补丁

### 4.1 唯一的代码补丁：`SoundManagerVox::Stop` 参数保护

`source/patch.c:95-109`：

```c
void so_patch(void) {
    uintptr_t sound_stop = so_symbol(&so_mod, "_ZN15SoundManagerVox4StopEii");
    if (sound_stop) {
        sound_manager_stop_hook = hook_addr(sound_stop, (uintptr_t)&sound_manager_stop_safe);
    } else {
        port_trace("patch: WARNING SoundManagerVox::Stop symbol not found");
    }
}
```

- **目标符号**：`_ZN15SoundManagerVox4StopEii`（`void SoundManagerVox::Stop(int file_id, int instance_id)`），在 1.0.0 中地址 `0x00220ac5`、大小 136 B（`.text`）。
- **偏移/特征码**：**没有硬编码偏移，也没有字节特征码扫描**——纯符号名解析（`so_symbol` → `text_base + st_value`）。
- **原始字节**：不检查。`hook_arm`/`hook_thumb` 直接把前 8 字节读进 `orig_instr` 后覆盖（`so_util.c:80-81,96-97`）。
- **替换字节**：
  - `0x00220ac5` 是**奇数 → Thumb**。`hook_thumb`（`so_util.c:63-84`）写入 `0xF000F8DF`（`ldr.w pc, [pc]`）+ 32 位目标地址，共 8 字节；若地址 `& 2`（非 4 字节对齐）先写 `0xBF00`（`nop`）再前进 2 字节。
  - 若目标是 ARM 函数，则用 `0xE51FF004`（`ldr pc, [pc, #-4]`）+ 地址（`so_util.c:94-95`）。
- **目的**（`patch.c:23-30` 注释）：第二关过场音效替换时引擎会用 `file_id = -1` 调 `Stop`，原函数把 `FileManager::_GetName(-1)` 的整数哨兵当指针传给 `strncmp` 而崩溃。补丁只拦截 `file_id < 0`：

```c
static int sound_manager_stop_safe(void *self, int file_id, int instance_id) {
    if (file_id < 0) { /* 最多打印 16 次 */ return 0; }
    return SO_CONTINUE(int, sound_manager_stop_hook, self, file_id, instance_id);
}
```

`SO_CONTINUE` 跳到保存的原始 8 字节（`so_util.c` 的 `hook` 结构：`patch_instr[2]` / `orig_instr[2]`）。

### 4.2 是否与版本相关

| 维度 | 结论 |
|---|---|
| 是否依赖 v1.0.0 固定偏移 | **否**。全部通过符号名解析；找不到符号只警告不崩溃。 |
| 是否依赖具体机器码 | 不校验原字节，**假设目标函数开头是可安全覆盖的指令**（Thumb 第一条指令不能是被跳入的分支目标，且 8 字节覆盖窗口内不能有别的函数）。换版本/换编译选项后必须重新确认。 |
| 是否依赖符号可见性 | **是**。符号必须在 `.dynsym` 里（`so_symbol` 只查 dynsym）。若新版本 strip 掉该导出，补丁静默失效 → 崩溃回来。 |
| 其它与版本强相关的隐式假设 | ① `Application` 里 `TouchScreenBase*` 在 **+0x50**（`main.c:154,390`）；② `glitch::SEvent` 触摸结构 **24 字节**（`main.c:39-54` 有 `_Static_assert(sizeof(Mc2TouchEvent)==24)`）；③ JNI 方法名集合；④ `m_isSlideUp` 不存在（NULL）。换版本这四点全部要重测。 |

### 4.3 其它"软补丁"（不是二进制改写，但等价于修引擎行为）

| 位置 | 内容 | 目的 |
|---|---|---|
| `glutil.c:841-884` | `glShaderSource` 里做 3 处源码字符串替换（见 §5.6） | 绕过 vitaGL/ShaccCg 的 GLSL 解析器缺陷 |
| `glutil.c:337-386` | 纹理过滤升级：`GL_NEAREST→GL_LINEAR`，`*_MIPMAP_NEAREST→GL_LINEAR_MIPMAP_LINEAR` | 规避 GXM 上 mipmap/nearest 的视觉问题（**会改变画面**，NX 版建议关闭） |
| `glutil.c:220-289` | ATC 纹理软解成 RGBA8 | VitaGL 不支持 ATC |
| `io.c:215-226` | `stat("/system/lib/libOpenSLES.so")` 伪造成 `S_IFREG\|0555`、size 1 | 让 FMOD 的 OpenSL 探测通过（本作无用） |
| `dynlib.c:1024` | `setpriority` → 返回 0 | 避免 FMOD 线程优先级调用失败 |
| `main.c:167-213` | `isEnableTouch`/`m_isSlideUp` 的帧级状态机 | 让"触摸 HUD"和"物理按键"两条路径共存 |

---

## 5. EGL / GL 配置

### 5.1 谁真正初始化 GL

**不是 EGL，而是 `gl_init()`**：

```c
void gl_init() {
    vglInitExtended(0, 960, 544, 6 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE);  // glutil.c:732
    sceKernelDelayThread(4000 * 1000);   // 4 秒，等 vitaGL 的启动 worker 退出 ShaccCg
}
```

`bbr_eglInitialize()`（`egl.c:24-39`）里也调了一次 `gl_init()`（幂等，由 `egl_runtime_initialized` 保护），但**本 `.so` 从不调用 EGL**，所以实际只有 `main.c:280` 这一次。

### 5.2 EGL 桩的全部返回值（`egl.c`）

| 函数 | 行为 |
|---|---|
| `bbr_eglInitialize` | 首次调用 `gl_init()`；`*major=2, *minor=2`；返回 `EGL_TRUE` |
| `bbr_eglChooseConfig` | `num_config==NULL` 返回 `EGL_BAD_PARAMETER`(0x300C，**类型错误地当 EGLBoolean 用**)；`configs==NULL \|\| size<=0` → `*num_config=1`；否则 `*configs = strdup("conf")`，`*num_config=1` |
| `bbr_eglGetConfigs` | 同上（`*configs=strdup("conf")`，`*num_config=1`） |
| `bbr_eglCreateContext` | `return strdup("ctx")`（不解析 attrib_list，**不区分 ES1/ES2**） |
| `bbr_eglCreateWindowSurface` | `return strdup("surface")`（忽略 `win` 与 attribs） |
| `bbr_eglCreatePbufferSurface` | `return strdup("pbuffer")` |
| `bbr_eglMakeCurrent` | 只记录 `display/draw/read/context` 四个静态变量，返回 `EGL_TRUE` |
| `bbr_eglDestroyContext` / `DestroySurface` | 清当前指针 + `free()`，返回 `EGL_TRUE` |
| `bbr_eglTerminate` | 清空四个静态变量，返回 `EGL_TRUE` |
| `bbr_eglGetCurrentContext` | 返回记录的 context |
| `bbr_eglQueryContext` | `EGL_CONFIG_ID=0`、`EGL_CONTEXT_CLIENT_TYPE=EGL_OPENGL_ES_API`、`EGL_CONTEXT_CLIENT_VERSION=2`、`EGL_RENDER_BUFFER=EGL_BACK_BUFFER`，其它 → `EGL_FALSE` + `l_error` |
| `bbr_eglQuerySurface` | `WIDTH=960`、`HEIGHT=544`、`CONFIG_ID=0`、`TEXTURE_FORMAT=EGL_TEXTURE_RGBA`、`TEXTURE_TARGET=EGL_TEXTURE_2D`、`SWAP_BEHAVIOR=EGL_BUFFER_PRESERVED`、`LARGEST_PBUFFER/MIPMAP_TEXTURE=EGL_FALSE`、`MIPMAP_LEVEL=0`、`MULTISAMPLE_RESOLVE=…_DEFAULT`、`HORIZONTAL/VERTICAL_RESOLUTION=220*EGL_DISPLAY_SCALING`(=2 200 000)、`PIXEL_ASPECT_RATIO=(960/544)*EGL_DISPLAY_SCALING`、`RENDER_BUFFER=EGL_BACK_BUFFER`、`VG_COLORSPACE=…_sRGB`、`VG_ALPHA_FORMAT=…_NONPRE`、`TIMESTAMPS_ANDROID=EGL_FALSE` |
| `bbr_eglGetConfigAttrib` | 见下表 |
| `bbr_eglQueryString` | 见 §5.3 |

`bbr_eglGetConfigAttrib`（`egl.c:136-272`）逐属性返回值：

| 属性 | 值 | 属性 | 值 |
|---|---|---|---|
| `EGL_ALPHA_SIZE` | 8 | `EGL_RED_SIZE` | 8 |
| `EGL_ALPHA_MASK_SIZE` | 8 | `EGL_GREEN_SIZE` | 8 |
| `EGL_BIND_TO_TEXTURE_RGB` | `EGL_TRUE` | `EGL_BLUE_SIZE` | 8 |
| `EGL_BIND_TO_TEXTURE_RGBA` | `EGL_TRUE` | `EGL_BUFFER_SIZE` | 32 |
| `EGL_COLOR_BUFFER_TYPE` | `EGL_RGB_BUFFER` | `EGL_DEPTH_SIZE` | **24** |
| `EGL_CONFIG_CAVEAT` | `EGL_NONE` | `EGL_STENCIL_SIZE` | 8 |
| `EGL_CONFIG_ID` | 0 | `EGL_CONFORMANT` | `EGL_OPENGL_ES2_BIT` |
| `EGL_LEVEL` | 0 | `EGL_RENDERABLE_TYPE` | `EGL_OPENGL_ES_BIT \| EGL_OPENGL_ES2_BIT \| EGL_OPENGL_BIT` (0x000D) |
| `EGL_LUMINANCE_SIZE` | 0 | `EGL_SURFACE_TYPE` | `EGL_WINDOW_BIT \| EGL_PBUFFER_BIT` (0x0005) |
| `EGL_MAX_PBUFFER_WIDTH` | 960 | `EGL_SAMPLE_BUFFERS` | 0 |
| `EGL_MAX_PBUFFER_HEIGHT` | 544 | `EGL_SAMPLES` | 0 |
| `EGL_MAX_PBUFFER_PIXELS` | `960*544` = 522240 | `EGL_MAX_SWAP_INTERVAL` | 1 |
| `EGL_NATIVE_RENDERABLE` | 0 | `EGL_MIN_SWAP_INTERVAL` | 0 |
| `EGL_NATIVE_VISUAL_ID` / `_TYPE` | 0 | 其它 | `EGL_FALSE` + `l_error` |

### 5.3 伪造的版本/扩展字符串

`bbr_eglQueryString`（`egl.c:364-385`）：

| name | 返回 |
|---|---|
| `EGL_CLIENT_APIS` | `"OpenGL OpenGL_ES"` |
| `EGL_VENDOR` | `"Rinnegatamante"` |
| `EGL_VERSION` | `"2.2 VitaGL"` |
| `EGL_EXTENSIONS` | `"EGL_KHR_image EGL_KHR_image_base EGL_KHR_image_pixmap EGL_KHR_gl_texture_2D_image EGL_KHR_gl_texture_cubemap_image EGL_KHR_gl_renderbuffer_image EGL_KHR_fence_sync EGL_NV_system_time EGL_ANDROID_image_native_buffer "` |

`glGetString_soloader`（`glutil.c:747-786`）：

| name | 返回 |
|---|---|
| `GL_VENDOR` | `"VitaGL"` |
| `GL_RENDERER` | `"PowerVR SGX 543MP4+ (VitaGL)"` |
| `GL_VERSION` | `"OpenGL ES 2.0 VitaGL"` |
| `GL_SHADING_LANGUAGE_VERSION` | `"OpenGL ES GLSL ES 1.00"` |
| `GL_EXTENSIONS` | `"GL_AMD_compressed_ATC_texture GL_OES_compressed_ETC1_RGB8_texture GL_IMG_texture_compression_pvrtc GL_OES_depth24 GL_OES_depth_texture GL_OES_element_index_uint GL_OES_framebuffer_object GL_OES_mapbuffer GL_OES_packed_depth_stencil GL_OES_rgb8_rgba8 GL_OES_standard_derivatives GL_EXT_blend_minmax GL_EXT_blend_subtract GL_EXT_discard_framebuffer GL_EXT_texture_filter_anisotropic"` |
| 其它 | `""` |

> 注意：`GL_AMD_compressed_ATC_texture` 被**主动宣告**，因此引擎会上传 ATC 纹理 —— 必须同时保留 §5.7 的软解，否则换到不支持 ATC 的驱动（Mesa/Switch）会直接黑纹理或 GL 错误。

### 5.4 是否创建 GLES1 与 GLES2 两个上下文

**没有。** 只有一个 GL 上下文（vitaGL 的 GXM 上下文），`eglCreateContext` 返回的是 `strdup("ctx")` 假句柄，`EGL_CONTEXT_CLIENT_VERSION` 查询恒回 `2`。
引擎同时使用固定管线（`glMatrixMode/glLoadIdentity/glColor4f/…`）与 GLES2（`glCreateShader/glUniform*/…`），vitaGL 在同一上下文里同时提供两套 API。重写时：**在 Switch 上应创建一个 GLES2 上下文，并把 GLES1 固定管线调用转成内部状态机 + 生成默认着色器**（Mesa 不提供 GLES1 于 GLES2 上下文中的固定管线；若用 `EGL_OPENGL_ES_BIT` 单独建 GLES1 上下文则无法与 GLES2 资源共享）。

### 5.5 `eglSwapBuffers` / `eglMakeCurrent` / `eglGetProcAddress`

| 函数 | 绑定 | 实际行为 |
|---|---|---|
| `eglSwapBuffers` | 映射到 **vitaGL 自带的 `eglSwapBuffers`**（`dynlib.c:1194`，不是 `bbr_` 包装） | 本作从不通过它换帧；换帧由主循环 `gl_swap()` → `vglSwapBuffers(GL_FALSE)`（`glutil.c:739-741`）完成 |
| `eglMakeCurrent` | `bbr_eglMakeCurrent`（`egl.c:321-330`） | 仅记录 4 个句柄，返回 `EGL_TRUE`；不做任何 GXM/GL 状态切换 |
| `eglGetProcAddress` | **vitaGL 自带**（`dynlib.c:1188`） | 返回 vitaGL 的 GL 入口；本作未使用 |

### 5.6 `glutil.c` 的着色器流水线（重写时的核心难点）

1. **`glShaderSource_soloader`**（`glutil.c:788-902`）：
   - 合并 `count` 段源码到新 buffer，容量 `total+256+1`（预留改写空间）。
   - 三处**文本替换**（`replace_source_fragment`，`glutil.c:443-465`）：
     | 原始片段 | 替换为 | 原因 |
     |---|---|---|
     | `lowp vec4 color=texture2D(tex0,vUv);color*=vCol;gl_FragColor=color;` | `gl_FragColor=texture2D(tex0,vUv)*vCol;` | vitaGL 的 GLSL 翻译器在解析该局部变量时崩溃 |
     | `attribute vec4 aColor;varying lowp vec4 vCol;` | `attribute lowp vec4 aColor;varying lowp vec4 vCol;` | 精度不匹配生成非法 GXM 程序 |
     | `gl_Position=gModelViewProjMatrix*aPosition;vCol=aColor;` | `gl_Position=gModelViewProjMatrix*aPosition;gl_Position*=vec4(1,1,1,1);gl_Position+=vec4(0,0,0,0);vCol=aColor;` | 翻译器在紧凑语句序列上越界 |
   - 保存源码副本到 `tracked_shader_sources[shader]`（上限 512），再 `load_shader()`。
2. **`glAttachShader_soloader`**（`glutil.c:562-631`）：若同一个 shader 被**第二个** program attach（`tracked_shader_first_program[shader] != program`），则 `glCreateShader` + 重新 `glShaderSource` + `glCompileShader` + attach 克隆体，并记录 `tracked_vertex_clones[program]`/`tracked_fragment_clones[program]` 以便删 program 时一并删克隆。
3. **`glBindAttribLocation_soloader`**（`glutil.c:633-655`）：只入队（最多 256 条，名字最长 127 字符）。
4. **`glLinkProgram_soloader`**（`glutil.c:657-700`）：link 前回放队列；若顶点着色器源码里**不包含**该标识符（`shader_source_has_identifier` 做词边界匹配），跳过该绑定（否则 vitaGL 报错）。
5. `glCompileShader_soloader`（`glutil.c:904-927`）：`skip_next_compile` 为真时跳过真实编译（GXP 缓存路径）。
6. `load_shader()` 四种编译分支（`glutil.c:929-1066`）：默认 `USE_GLSL_SHADERS` → 直接 `glShaderSource`（`glutil.c:954-956`）；带 `DUMP_COMPILED_SHADERS` 时按 `sha1(source)` 缓存 `DATA_PATH "gxp/%s.gxp"`，命中则 `glShaderBinary`。

### 5.7 纹理兼容层

- **ATC 软解**（`glutil.c:34-289`）：识别 `GL_ATC_RGB_AMD (0x8C92)`、`GL_ATC_RGBA_EXPLICIT_ALPHA_AMD (0x8C93)`、`GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD (0x87EE)`，4×4 块解码为 RGBA8 后走 `glTexImage2D(GL_RGBA, GL_UNSIGNED_BYTE)`；块字节数 8（RGB）/16（RGBA），索引 2 bit/像素，alpha 4 bit（explicit）或 3 bit + 调色板（interpolated）。数据被截断时打印 `GL: ATC payload truncated` 并放弃。
- **过滤升级**（`glutil.c:337-386`）：`GL_TEXTURE_MAG_FILTER: NEAREST→LINEAR`；`GL_TEXTURE_MIN_FILTER: NEAREST→LINEAR`，`NEAREST_MIPMAP_NEAREST/LINEAR_MIPMAP_NEAREST/NEAREST_MIPMAP_LINEAR→LINEAR_MIPMAP_LINEAR`。**这会改变原始画面观感**，且 `glTexParameteriv/x/f` 都被收敛到同一函数。

---

## 6. 音频

### 6.1 两条路径，实际只有一条

| 路径 | 是否用 | 说明 |
|---|---|---|
| Java 层音频（`GLMediaPlayer`/`SoundManager` → JNI） | **是** | `java.c` 的 20 个 audio 方法 → `reimpl/audio.c` 的 `mc2_audio_*`。引擎侧的音效按名字（`.ogg`）请求，由移植层自己用 **libvorbisfile** 解码、混音、送 Vita 音频口。 |
| OpenSLES（`slCreateEngine` + BufferQueue） | **否** | `.so` 无任何 `sl*`/`SL_IID_*` 导入；`dynlib.c:205-763` 的整套 vtable 拦截 + FMOD PCM 环形缓冲（`FMOD_PCM_RING_CAPACITY=8`、`MAX_FRAMES=2048`、源 24 kHz 线性插值到 48 kHz）是 boilerplate 遗留。 |

### 6.2 参数常量（`audio.c:22-33`）

| 常量 | 值 | 含义 |
|---|---|---|
| `MC2_AUDIO_ASSETS` | **2048** | 音乐、音效各自一张 id 表大小（`id ∈ [0,2047]`，越界 `valid_id()` 直接丢） |
| `MC2_AUDIO_INITIAL_VOICES` | 64 | 音效声部初始数量，用尽后**倍增** |
| `MC2_AUDIO_FRAMES` | **2048** | 每次 `sceAudioOutOutput` 的帧数（@48 kHz ≈ 42.7 ms） |
| `MC2_AUDIO_RATE` | **48000** | 输出采样率（**无协商**，所有素材重采样到此） |
| `MC2_LIMITER_CHUNK_FRAMES` | 32 | 限幅器窗口（0.67 ms） |
| `MC2_LIMITER_TARGET_PEAK` | 32000 | 限幅目标峰值（≈ -0.6 dBFS） |
| `MC2_LIMITER_RELEASE_SHIFT` | 10 | 释放速率的移位量（`release = ((32768-gain)*frames + 1023) >> 10`） |
| `MC2_SOUND_DECODE_WORKERS` | 2 | 音效解码线程数 |
| `MC2_AUDIO_CACHE_LIMIT` | 56 MB | 解码后 PCM 总缓存上限（LRU 淘汰，绝不淘汰正在播放的） |
| `MC2_AUDIO_ASSET_LIMIT` | 48 MB | 单个素材解码后上限（超过即放弃该素材） |
| 声道 | 恒 **2**（单声道源复制到左右） | `audio.c:273-280` |
| 采样格式 | **S16 交错** | `int16_t` |
| 音量 | float 0..1 → Q15（`volume*32768+0.5`） | `clamp_volume`，`audio.c:96-102` |

### 6.3 "协商"逻辑（其实是单方面的规范化）

1. `loadMusic/loadSound(id, name)` → `load_asset()`（`audio.c:817-849`）：只登记 `path`，**不解码**；同名重复登记直接返回；若该 id 正在播放则先停声部；`generation++` 使在途解码结果作废。
2. 路径规范化 `make_audio_path()`（`audio.c:104-125`）：若以 `DATA_PATH` 或 `app0:` 开头则原样使用；否则取**basename** 拼成 `DATA_PATH "GloftBPHP/data/audio/<basename>"`（因为引擎传来的可能是 `ux0:data/mc2//data/audio/xxx.ogg` 之类历史路径）。
3. `playMusic(id, loop)` / `playSound(id, loop, name, volume)` → 惰性起线程 → 若 PCM 未就绪则置 `pending_*`，解码完成后**自动起播**（音效的重复请求会被合并，避免解码完成瞬间爆发）。
4. 解码（`decode_ogg_48k`，`audio.c:157-288`）：`ov_open_callbacks` + `sceIoOpen`；容量按 `ov_pcm_total` 预估，按 16 KB 步进扩容到 48 MB 上限；`ov_read(..., bigendian=0, word=2, signed=1)`；然后**线性插值重采样**到 48 kHz（`frame*src_rate/48000` 的定点运算），单声道复制到双声道。
5. 引擎侧**无法**指定采样率/声道/缓冲；它只能拿到 `isSoundLoaded`/`isMusicPlaying`/`getSoundStatus`/`get*Duration` 这些状态查询。

### 6.4 混音与限幅

- 混音在 `audio_output_thread`（`audio.c:697-764`）：`int64_t mix[4096]` 清零后，音乐 1 声部 + N 个音效声部按 `(voice.volume * asset.volume) >> 15` 与组增益 `32768` 累加（`mix_voice_locked`，`audio.c:581-605`）。
- 输出整形 `write_limited_output`（`audio.c:627-695`）：每 32 帧统计峰值，`chunk_peak > 32000` 时立即降增益（有前置 lookahead），否则按 `(32768-gain)*frames>>10` 缓慢恢复；最后 `(mix * gain) >> 15` 并硬限幅到 `[-32768, 32767]`。
- 迟滞统计：两次 `sceAudioOutOutput` 间隔 > **55000 µs** 记为 `late`。

### 6.5 Vita 音频口参数

```
sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, 2048, 48000, SCE_AUDIO_OUT_MODE_STEREO)   // audio.c:703-705
```
双缓冲 `audio_output[2][2048*2]`（64 字节对齐），每轮 `buffer ^= 1`。线程优先级 32、CPU 亲和 `0x40000`；解码线程优先级 160、亲和 `0x20000`。

### 6.6 声部抢占策略（`start_sound_voice_locked`，`audio.c:368-428`）

1. 找空闲声部；没有就**倍增**池（`realloc`，失败则进入抢占）。
2. 抢占优先：`loops == 0`（一次性）且**剩余帧数最少**的声部。
3. 全是循环音时：抢占**有效增益最小**（`volume*asset.volume>>15`）的声部。

### 6.7 状态查询语义（引擎可能依赖）

| 函数 | 返回 |
|---|---|
| `mc2_audio_is_music_playing(id)` | 声部 active 且未 pause 且属于该 id；否则看该 id（或任意 id）的 `pending_music` |
| `mc2_audio_is_sound_playing(id)` | 任一音效声部 active 且未 pause 且属于该 id；否则看 `pending_sound` |
| `mc2_audio_get_music_duration(id)` | `frames*1000/48000`；**未解码时返回 0**（不是文件时长） |
| `mc2_audio_is_sound_loaded(id)` | 仅 `asset->valid`（登记过就算） |

---

## 7. 输入

### 7.1 采集（`controls.c`）

- `controls_poll()`（`controls.c:77-81`）= `poll_touch()` + `poll_pad()`（`poll_accel()` 被注释掉）。
- **触摸**：`sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1)`，坐标缩放 `x*960/1920`、`y*544/1088`（Vita 面板原生 1920×1088）。用 `touch_old` 对比前后帧判定 DOWN/MOVE/UP；硬件 `id` 通过 `touch_slot_for_hardware_id()` 映射到 0..5 的稳定槽位（最多 6 指）。
- **按键**：`sceCtrlPeekBufferPositiveExt2(0,&pad,1)`，失败回退 `sceCtrlPeekBufferPositive`；采样模式 `SCE_CTRL_MODE_ANALOG_WIDE`。
- **摇杆**：`lx/ly/rx/ry` 各 0..255，`(raw-128)/128` 归一化后 `coord_normalize()` 做**圆形死区 0.16** 与幅值重标定；保留 3 帧历史，用"前两帧为 0、当前非 0"→DOWN、"当前为 0、前两帧非 0"→UP、其余→MOVE。

### 7.2 触摸注入：两条完全不同的路径

#### 路径 A —— 引擎事件队列（`Application::onEvent`），**主路径**

`dispatch_application_touch()`（`main.c:360-379`）直接构造 24 字节结构并调用 `Application::onEvent(app, &event)`：

```c
typedef struct Mc2TouchEvent { int event_type; int pointer_id; int x; int y; int reserved; int touch_type; } Mc2TouchEvent;
// event_type = 1
// touch_type: DOWN=0, MOVE=6, UP=3
```

- 结构尺寸有编译期断言：`main.c:53-54` `sizeof(Mc2TouchEvent) == 24`。
- 这是**绕过 IDevice 用户接收器跳转**的捷径（注释 `main.c:365-368`），等价于引擎内部 `appOnTouch` 写出的 `glitch::SEvent`。
- 每次触摸还会走 `begin_touch_render_mode()`：`isEnableTouch=1`、`m_isSlideUp=2`，并在消费该事件的 `nativeRender` 之后复位 `m_isSlideUp=0`。

#### 路径 B —— 直接调 `TouchScreenBase`（右摇杆模拟镜头拖动）

`dispatch_camera_touch()`（`main.c:381-402`）：

```c
void *touchscreen = *(void**)((char*)*engine_application + 0x50);   // Application::m_touchScreen 偏移 0x50
Mc2TouchPoint point = { x, y };                                     // 两个 float
touchscreen_touch_began / touchMoved / touchEnded(touchscreen, &point, id);
```

### 7.3 按键注入与键码映射

`controls_handler_key()`（`main.c:345-358`）→ `Java_..._Game_nativeOnKeyDown/nativeOnKeyUp(env, obj, keycode)`。
映射表 `controls.c:147-161`（Vita 按键 → Android keycode）：

| Vita | Android | 键码值 |
|---|---|---|
| `SCE_CTRL_UP` | `AKEYCODE_DPAD_UP` | 19 |
| `SCE_CTRL_DOWN` | `AKEYCODE_DPAD_DOWN` | 20 |
| `SCE_CTRL_LEFT` | `AKEYCODE_DPAD_LEFT` | 21 |
| `SCE_CTRL_RIGHT` | `AKEYCODE_DPAD_RIGHT` | 22 |
| `SCE_CTRL_CROSS` | `AKEYCODE_DPAD_CENTER` | 23（**Xperia Play 时代"确认"用 DPAD_CENTER**） |
| `SCE_CTRL_CIRCLE` | `AKEYCODE_BACK` | 4 |
| `SCE_CTRL_SQUARE` | `AKEYCODE_BUTTON_X` | 99 |
| `SCE_CTRL_TRIANGLE` | `AKEYCODE_BUTTON_Y` | 100 |
| `SCE_CTRL_L1` | `AKEYCODE_BUTTON_L1` | 102 |
| `SCE_CTRL_R1` | `AKEYCODE_BUTTON_R1` | 103 |
| `SCE_CTRL_START` | `AKEYCODE_BUTTON_START` | 108 |
| `SCE_CTRL_SELECT` | `AKEYCODE_BUTTON_SELECT` | 109 |

键码枚举定义在 `controls.h:36-53`（还含 `AKEYCODE_A=29`、`AKEYCODE_B=30`、`AKEYCODE_BUTTON_A=96`、`AKEYCODE_BUTTON_B=97`，未在映射表中使用）。

### 7.4 摇杆映射

**左摇杆 → 方向键**（`main.c:446-454`）：阈值 **±0.35**，`update_analog_key()` 做"抬起旧键→按下新键"的差分；水平/垂直各一个当前键。

**右摇杆 → 合成触摸（镜头拖动）**（`main.c:455-526`）：

| 项目 | 值 |
|---|---|
| 指针 id | `1`（固定） |
| 按下时的起始坐标 | `(720, 272)`（屏幕中心） |
| 每帧位移 | `dx = x*7.0`，`dy = y*6.0`（注释：输入 60 Hz，为保持 30 Hz 时调好的手感**减半**） |
| 重定位边界 | `x ∈ [500, 940]`，`y ∈ [24, 520]` 之外 → 先 UP 再 DOWN 回中心，然后继续累加 |
| 空闲过滤 | MOVE/UP 在 `right_touch_active==0` 时**直接返回**（否则 `TouchScreenBase` 会解引用不存在的触点） |
| 抬起 | 在当前 `(right_touch_x, right_touch_y)` 发 UP |

### 7.5 触摸/滑盖状态机（`main.c:167-213`）

- `isEnableTouch`（0x53b3f8）：引擎是否接受触摸。渲染器**每帧可能清零**，所以两条路径每次都用 `force_physical_input_mode()` 重新置 1。
- `m_isSlideUp`：**本 `.so` 中不存在（NULL）**，所有相关代码是死代码。原始意图：滑盖打开(=2)时走虚拟摇杆 HUD，关闭(=0)时走物理按键。
- 触摸模式 `touch_render_pending` 的生命周期是"从事件产生到**消费它的那一帧 nativeRender 结束**"。

### 7.6 坐标系与分辨率

- 逻辑分辨率 **960×544**，与 GL viewport、`eglQuerySurface`、JNI `getWidth/getHeight`、`ANativeWindow{960,544,1}`、`contentRect{0,0,960,544}` 全部一致。
- 触摸输入坐标是 **960×544 空间的整数**（`(jint)x/(jint)y`）；右摇杆触摸是浮点（`vector2d<float>`）。
- ABI 里的输入事件（未使用）坐标同样是 960×544：`BbrInputEvent.x/y` 直接透传。

---

## 8. 文件与路径

### 8.1 数据目录布局（README:58-99）

```
<DATA_PATH>/                        # Vita: ux0:data/moderncombat2/
├── libsandstorm2.so                # 必须与数据同一版本
├── config.txt                      # settings.c 用，可选
├── files/                          # 可写目录（main() 启动时创建）
└── GloftBPHP/
    ├── CheckPoint.bin
    ├── SaveGame.bin                # 存档（引擎直接 fopen 写入）
    └── data/
        ├── Constants.bin, Res.array, Story.array
        ├── 2d.header/.pak, 3d.header/.pak, automat.header/.pak,
        │   structs.header/.pak, texts.header/.pak
        ├── audio/                  # .ogg（由 audio.c 解码）
        └── intro/logo.mp4          # 原始 mp4v；移植版额外要求 logo-vita.mp4（H.264/AAC）
```

### 8.2 `translate_bundle_path()` 映射规则（`io.c:38-130`）

按顺序匹配（前 4 条是 Android 真实绝对路径，**大小写不敏感**）：

| 输入前缀 | 输出 | 行 |
|---|---|---|
| `/sdcard/gameloft/games/GloftBPHP` | `DATA_PATH "GloftBPHP/" + 余下部分` | 55-61 |
| `/mnt/sdcard/gameloft/games/GloftBPHP` | 同上 | 62-68 |
| `/data/data/com.gameloft.android.GAND.GloftBPHP.ML` | `DATA_PATH "files/" + 余下部分`（会先剥掉 `files/`） | 69-76 |
| `ux0:data/mc2` | `DATA_PATH "GloftBPHP/" + 余下部分`，并把重复的 `ux0:data/mc2` 前缀折叠掉 | 77-95 |
| `bundle://` | 剥前缀继续 | 98-100 |
| `./`、`/` | 逐层剥掉 | 101-102 |
| `GloftBPHP/...` | `DATA_PATH + 原样` | 104-107 |
| `data/...` | `DATA_PATH "GloftBPHP/" + 原样` | 108-112 |
| 其它（**不以 `res/` 开头**） | **原样返回，不改写** | 115-116 |
| `bundle://res/...` 或 `res/...` | `DATA_PATH "assets/" + 余下部分` | 119-129 |

> 关键点：**只有以 `data/`、`GloftBPHP/`、`bundle://`、`res/` 或上述 Android 绝对路径开头的路径才会被改写**；其它相对/绝对路径（如 `/proc/...`、`ux0:data/...`）原样交给宿主 libc。

### 8.3 特殊路径硬编码

| 游戏请求 | 实际打开 | 位置 |
|---|---|---|
| `/proc/cpuinfo` | `app0:/cpuinfo`（VPK 内置文件，`extras/cpuinfo`） | `io.c:133-134,174-175` |
| `/proc/meminfo` | `app0:/meminfo`（`extras/meminfo`） | `io.c:135-137,176-177` |
| `/dev/urandom` | `app0:/urandom`（`extras/urandom`，1 KB 固定内容） | `io.c:178-180` |
| `stat("/system/lib/libOpenSLES.so")` | 伪造成普通文件 `S_IFREG\|0555`，`st_size=1`，`st_nlink=1`，返回 0 | `io.c:215-226` |
| 以 `/glsl_config` 结尾且读取模式 | 首次失败后**永久返回 NULL**（缓存"文件不存在"） | `io.c:144-151` |

### 8.4 读写的文件

| 文件 | 模式 | 何时 |
|---|---|---|
| `DATA_PATH "GloftBPHP/…"`（全部游戏数据） | 读 | 引擎按需 |
| `DATA_PATH "GloftBPHP/SaveGame.bin"`、`CheckPoint.bin` | 读写 | 存档（引擎自己 `fopen`） |
| `DATA_PATH "files/…"` | 读写 | 引擎内部数据（Android 的 `getFilesDir()` 映射） |
| `DATA_PATH "port.log"` | 追加 | `port_trace`（16 KB 缓冲，互斥锁，`patch.c:42-93`），启动时先 `sceIoRemove` |
| `ux0:data/mc2_boot.log` | 覆盖 | `main.c:86-95`（唯一在 `port.log` 之前就能落盘的证据） |
| `DATA_PATH "config.txt"` | 读/写 | `settings.c` |
| `DATA_PATH "gxp/*.gxp"`、`cg/*.cg`、`glsl/*.glsl` | 读/写 | 仅当编译时开 `DUMP_COMPILED_SHADERS`/`USE_CG_SHADERS`（默认关） |

### 8.5 AssetManager 路径映射（本作未使用，但若复用需知道）

`AAssetManager_open(mgr, filename, mode)`（`asset_manager.cpp:48-85`）→ `DATA_PATH "assets/" + filename`；`AAsset_seek/read/getLength/getRemainingLength/openFileDescriptor` 都是对 `FILE*` 的薄封装；`AAssetManager_openDir`/`AAssetDir_getNextFileName` **未实现**（返回 `strdup("dummy")` / `""` 并 `l_error`）。

### 8.6 bionic ↔ 宿主 libc 的结构转换

`reimpl/bits/_struct_converters.c` 提供：
- `oflags_bionic_to_newlib(int)`：`O_*` 位翻译（含 bionic 的 `O_TMPFILE` 等）；
- `stat_newlib_to_bionic(struct stat*, stat64_bionic*)`：`stat/fstat/lstat` 的输出必须按 **bionic `stat64`** 排布（引擎按 bionic 布局读字段）；
- `dirent_newlib_to_bionic(struct dirent*)`：`readdir/readdir_r` 必须返回 **bionic `dirent64`**。

---

## 9. 视频 / 其他

### 9.1 `intro_video.c`（18430 字节，`mc2_play_intro_video()`）

| 项目 | 内容 |
|---|---|
| 解码库 | **没有链接任何解码库**。使用 Vita 系统模块 **`SCE_SYSMODULE_AVPLAYER`**（`sceSysmoduleLoadModule`，`intro_video.c:308`），硬件解码 H.264/AAC。 |
| 输入文件 | `DATA_PATH "GloftBPHP/data/intro/logo-vita.mp4"`（注意：**不是**原始 `logo.mp4`） |
| 前置校验 | `intro_is_safe_avc_aac_mp4()`（`intro_video.c:63-104`）：扫描前 **4 MB**（64 KB 分块，保留 3 字节重叠），要求含 `ftyp`、`avc1`、`mp4a` 标签且**不得**含 `mp4v`。否则直接跳过（不打开文件）。原因见 `intro_video.c:59-62`：原始 MPEG-4 Visual 流会让 `SceAvPlayer` 的控制器线程把进程带崩，无法用返回值/看门狗恢复。 |
| 初始化参数 | `SceAvPlayerInitData{ memoryReplacement.allocate=memalign(≥16), deallocate=free, allocateTexture=跟踪表(8 项), basePriority=0xA0, numOutputVideoFrameBuffers=3, autoStart=SCE_TRUE, defaultLanguage="eng" }`（`intro_video.c:319-327`） |
| 句柄判定 | `intro_is_valid_player_handle()`：句柄必须落在 `[0x81000000, 0xA0000000)` 且 4 字节对齐——因为 `SceAvPlayerHandle` 是 `int`，普通 `<0` 判错会误杀合法指针（`intro_video.c:39-46`） |
| 视频呈现 | `sceAvPlayerGetVideoData` → NV12（YUV420SP）；`nv12_to_rgba()`（`intro_video.c:176-210`）用 `allocation_size` 反推 pitch（`size*2/(align16(h)*3)`，限制在 `[w, w+256]`），BT.601 定点系数 `298/409/100/208/516`；再用**固定管线**画一个覆盖 960×544 的纹理四边形（`draw_intro_frame`，`intro_video.c:212-263`，注意顶点 y 是 `2.0f` 与 `542.0f`，即上下各留 1 像素黑边），最后 `gl_swap()` |
| 音频 | 第一次拿到音频帧时按流参数开 `sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, samples_per_channel, rate, SCE_AUDIO_OUT_MODE_STEREO)`，仅接受 **2 声道 / 48000 Hz / 帧数 64..65472 且 64 的倍数**；否则永久静音（`intro_video.c:428-466`） |
| 循环节拍 | `sceKernelDelayThread(1000)`（~1 ms） |
| 退出条件 | 用户跳过（Cross/Circle/Start 或触摸按下，`intro_video.c:265-288`）；总超时 **95 s**；**8 s** 无进展；播放器不再 active 且（曾 active 或已过 3 s） |
| 收尾 | `sceAvPlayerStop` + `sceAvPlayerClose` + `glDeleteTextures` + `free(rgba)`；**AVPlayer 模块故意不卸载**（`intro_video.c:339-342`：卸载会让残留控制器线程跳到已解除映射的代码上 → Prefetch Abort） |
| 与游戏交互 | **无**。在 `bootstrap_game()` 之前同步阻塞执行；游戏完全不知道播过视频。 |

### 9.2 `native_activity.c` 提供了什么（**本作未引用**）

- `android_app` 的完整 ABI 复刻（`native_activity.h:58-86`），并有三条静态断言：`offsetof(android_app, window)==36`、`offsetof(android_app, cmdPollSource)==84`、`sizeof(android_app)==148`（`native_activity.c:69-74`）。
- `native_activity_create()`（`native_activity.c:103-145`）：`ANativeActivity{sdkVersion=19, internalDataPath=data_path, externalDataPath/obbPath=同上, assetManager, clazz=(jobject)activity}`；`ANativeWindow{960,544,format=1}`；`contentRect{0,0,960,544}`；`running=1`。
- **启动命令序列**（`native_activity.c:63-66`）：`APP_CMD_START(10) → APP_CMD_RESUME(11) → APP_CMD_INIT_WINDOW(1) → APP_CMD_GAINED_FOCUS(6)`，由 `ALooper_pollAll()` 每次返回一条（`native_activity.c:232-255`），`INIT_WINDOW` 时把 `pendingWindow` 发布到 `app->window`；4 条发完后 `ALooper_pollAll` 改调 `controls_poll()` 并 `sceKernelDelayThread(min(timeout*1000, 10000))`，返回 `ALOOPER_POLL_TIMEOUT(-3)`。
- 输入分发（未被调用）：`native_activity_send_key/touch/analog` 构造 `BbrInputEvent{type,source,device_id,action,keycode,pointer_id,x,y,axes[32]}` 并调 `app->onInputEvent`；触摸源 `AINPUT_SOURCE_TOUCHSCREEN=0x1002`、手柄 `0x401`、摇杆 `0x01000010`；摇杆轴写在 `AXIS_X/Y`（左）与 `AXIS_Z(11)/AXIS_RZ(14)`（右）。
- 传感器全部假成功（`ASensorManager_getInstance` 返回静态对象，`getEvents` 恒返回 0）。
- 结论：**NX 版可以整文件删除**，除非你要复用同一套 boilerplate 去跑别的 Gameloft title。

### 9.3 `dialog.c` / IME

- `fatal_error()`（`dialog.c:126-145`）：`vglInit(0)` → `sceMsgDialogInit`（`SCE_MSG_DIALOG_BUTTON_TYPE_OK`）→ 阻塞 `vglSwapBuffers(GL_TRUE)` 直到用户确认 → `sceKernelExitProcess(0)`。**NX 上没有 CommonDialog，必须替换**（写日志 + 屏显文字 + 退出）。
- `init_ime_dialog()` / `get_ime_dialog_result()`（`dialog.c:65-102`）用 **SceIme**，`supportedLanguages=0x1FFFF`、`SCE_IME_TYPE_BASIC_LATIN`、`languagesForced=SCE_TRUE`；并附带一个坑：IME 之后模拟摇杆失效，需要重新 `sceCtrlSetSamplingModeExt`（`dialog.c:98-99`）。本作**未使用** IME（无相关导入）。

### 9.4 日志

- `port_trace()`（`patch.c:72-93`）：`pthread_mutex` + 16 KB 行缓冲 + `vsnprintf`（单行 ≤ 766 字节），写 `DATA_PATH "port.log"`，写不下就 flush；`port_trace_flush()` 显式刷盘（在崩溃敏感点被调用）。
- `logger.c`：`l_debug/l_info/l_warn/l_error/l_fatal` → `sceClibPrintf`；`l_fatal` 后跟 `abort()`。
- `reimpl/log.c`：Android log 优先级到上面几档的映射，并做**限流**（见 §2.9）。

---

## 10. 移植到 Switch（AArch32 / android32-dcr32）的坑与替代方案

### 10.1 Vita 专有机制清单（逐条）

| # | Vita 机制 | 代码位置 | 为什么在 NX 上不成立 | 替代方案 | 风险 |
|---|---|---|---|---|---|
| 1 | **kubridge**：`kuKernelAllocMemBlock`（`opt.field_C` 指定固定物理地址）、`kuKernelCpuUnrestrictedMemcpy`（写 RX 段）、`kuKernelFlushCaches`、`module_loaded("kubridge")` | `so_util.c:72,96,115,141-213`；`init.c:67-70` | Switch 无 taiHEN/kubridge；homebrew 不能申请"内核固定地址"块 | 用 `svcMapMemory`/普通匿名内存装载 ELF；对 `.text` 用 `svcSetMemoryPermission`（RW→RX）或保持 RWX 的堆；写补丁前用 `svcFlushProcessDataCache`/`armDCacheFlush` 同步 cache。**固定地址装载（0x98000000）需要自己实现地址预留**（`svcMapMemory` + `VirtualArena` 或 `memalign`+相对重定位） | 高：`so_util` 的 `load_addr`、patch 竞技场、code cave 三处都依赖"能拿到指定地址附近的 RX 内存" |
| 2 | **vitaGL**：`vglInitExtended/vglSwapBuffers/vglSetSemanticBindingMode/vglMalloc/vglGetShaderBinary/glShaderBinary` | `glutil.c:716-741,912-927` | Switch 上无 vitaGL；需换 Mesa（`deps/mesa32.tar.gz` 存在） | 改用 EGL + GLES2/GLES3；`gl_swap()` → `eglSwapBuffers(dpy,surf)`；`VGL_MODE_POSTPONED` 与 GXP/`glShaderBinary` 路径整段删除 | 中：GLSL 改写、deferred attrib、shader clone 三套 hack 都是为 vitaGL 翻译器写的，必须在 Mesa 上重新验证，建议加开关默认关闭 |
| 3 | **libshacccg.suprx** + ShaccCg 运行时 GLSL→GXP | `glutil.c:716-721`；`CMakeLists.txt:151-153` | 不存在 | 删除；Mesa 直接编译 GLSL | 低 |
| 4 | **SceAvPlayer**（硬件 H.264/AAC，NV12 输出） | `intro_video.c` 全文 | libnx 无公开的 NVDEC/硬件 H.264 API | ①直接跳过片头（只影响观感，最省事）；②用软件解码（ffmpeg/openh264 + 自绘）复刻 NV12→RGBA 与音画同步；③把片头预转成外部位图序列 | 中：若坚持要视频，工作量大 |
| 5 | **sceAudioOut**（MAIN 端口，同步 `sceAudioOutOutput` 阻塞） | `audio.c:703-705,747`；`intro_video.c:440-455` | libnx 用 `audout`（异步 append + `audoutWaitPlayFinish`/释放事件线程）或 `audren` | 保持 48 kHz/S16/立体声与 2048 帧切分；写一个"两个 buffer 轮转 + 释放事件线程"的封装模拟阻塞语义；intro 的音频同样处理 | 中：延迟/欠载模型不同，`late` 统计阈值需重调 |
| 6 | **sceCtrl / sceTouch / sceMotion** | `controls.c:57-69,86-202` | libnx：`padGetStates`/`padGetTouchScreenStates`（原生 **1280×720**）、`hidGetSixAxisSensor` | 触摸坐标改为 `x*960/1280`、`y*544/720`；6 指槽位映射保留；按键枚举换成 `HidNpadButton_*`；`SCE_CTRL_MODE_ANALOG_WIDE` 概念不存在（Switch 摇杆是 ±1.0 浮点/有符号整型，需重标定到 0..255 或直改 `poll_stick` 的 `(raw-128)/128`） | 中：摇杆量纲变化会影响 ±0.35 阈值与右摇杆的 7.0/6.0 系数 |
| 7 | **sceAppUtilInit / ScePower 锁频** | `main.c:265`；`init.c:55-58` | Switch 无对应（`pcvSetClockRate` 受限且不推荐） | 删除；靠 `appletSetCpuBoostMode`/默认频率 | 低 |
| 8 | **sceIo + ux0:/app0: + FIOS + SceLibcBridge** | `init.c:60-65`；`io.c`；`audio.c:133-155`；`main.c:89,267-268` | Switch 是 BSD 风格路径（`sdmc:/`、romfs），无 `ux0:`/`app0:` 盘符，无 FIOS，无 SceLibcBridge | 把 `DATA_PATH` 改成 `"sdmc:/switch/mc2/"`；`translate_bundle_path` 全部保留（它输出的是 `DATA_PATH` 前缀）；`fopen/open/stat` 直接走 newlib；**关掉 `USE_SCELIBC_IO`**（`#else` 分支就是干净的 newlib 直通）；`sceIoOpen` 调用点（`audio.c` 的 ogg 回调、`intro_video.c` 的探测）改成 `open/read/lseek/close` | 中：`USE_SCELIBC_IO=OFF` 分支存在但没被这套代码验证过（注释里多处 TODO） |
| 9 | **bionic `struct stat`/`dirent`/`O_*` 布局** | `reimpl/bits/_struct_converters.c`；`io.c` | 仍需保留（游戏 `.so` 是 bionic），但目标 libc 是 newlib（libnx） | 保留转换层；逐字段核对 newlib `struct stat`（例如 `st_atim` 是否存在、`st_size` 宽度）与 bionic `stat64` 的字段偏移 | 高：错一个字段就是随机崩溃/存档损坏 |
| 10 | **bionic pthread 类型只有 4 字节** | `pthr.c` 全文（`magic=0x42424242`、`real_ptr`、`initialized_objects[]`） | 仍需保留（游戏写入的 `pthread_mutex_t` 是 bionic 大小）；但 newlib 的 pthread 实现不同 | 沿用"影子对象 + 登记表"模式；**重点复核 `pthread_attr_setdetachstate` 的取反**（`pthr.c:412` 是 pthread-embedded 特有语义，libnx/newlib 可能要取消取反）；`sem_*` 用 `sceKernelCreateSema` 的地方改成 libnx 的 `Semaphore`/`svcCreateSemaphore` | 高：属性结构体尺寸/语义都不一样 |
| 11 | `sceKernelCreateSema` 等内核原语 | `pthr.c:488-542` | 换成 `svcCreateSemaphore`/`Semaphore`（libnx） | 注意 `SceKernelSemaInfo.currentCount` 与 libnx 计数语义差异 | 低 |
| 12 | **`__sF` 假 FILE 数组** | `dynlib.c:153,1759-1761` | newlib 的 `FILE` 布局与 bionic 完全不同（尺寸也不同） | 游戏只把 `&__sF[1..2]` 当 `stdout/stderr` 传给 `fprintf/fwrite`，而这些函数是我们的实现 → 仍然可以 `__sF_fake[i] = *stdout/stdout/stderr`，但**必须确保游戏不会自己 `malloc(FILE)` 或读 `FILE` 内部字段**；更稳的做法是把 `__sF` 指向 newlib 的真实 `__sf` 数组 | 中 |
| 13 | `sceKernelGetProcessTimeWide`（µs）/`sceRtcGetCurrentTick` | `main.c:293,297,304`；`sys.c:40-73`；`java.c:255` | 换成 `armGetSystemTick()`（`svcGetSystemTick`，19.2 MHz → ns）或 `clock_gettime(CLOCK_MONOTONIC/REALTIME)` | **注意 `__epoch = 62135587294000000` 是 Vita 的 RTC tick 基准**（`sys.c:38`），NX 上必须换成 Unix epoch 换算；`GetCurrentTime` 原本就是"进程运行毫秒" | 中：时间基准错了会导致动画/超时/存档时间戳异常 |
| 14 | `sceKernelDelayThread` 做 60 FPS 节拍 | `main.c:314-315`；`glutil.c:735` | Switch 有 vsync 阻塞式 swap | 用 `svcSleepThread` 或直接依赖 `eglSwapBuffers` 的 vsync（更稳）；4 s 的 ShaccCg 串行化延时（`glutil.c:735`）必须删除 | 低 |
| 15 | `SceMsgDialog`（fatal_error） | `dialog.c:104-145` | 无 | 写 `fatal.log` + 用 framebuffer 画文字 + 退出 | 低 |
| 16 | `SceIme`（输入法） | `dialog.c:65-102` | libnx 有 `swkbdCreate`（软件键盘） | 若将来需要改名/输入，用 `swkbd`；本作不需要 | 低 |
| 17 | `SO_CONTINUE`/`hook_addr` 写 RX 段 + 代码洞 | `so_util.c:63-112,595-637`；`patch.c:102-103` | 同上（需可写可执行内存 + cache 刷新） | 若 `.text` 装载在自己分配的堆里，可直接 `memcpy` 后 `svcFlushProcessDataCache`/`armICacheFlush`；Thumb/ARM 两种 hook 编码可原样复用（都是 ARM 指令集） | 中 |
| 18 | `-mfloat-abi=softfp` + EABI v5 | `CMakeLists.txt:71-72` | Switch 的 32 位运行时通常是 **hard-float (VFP)** ABI，与 softfp 的 `.so` 不兼容：跨边界传 float/double 会错寄存器 | 把整个包装层编译成 **`-mfloat-abi=softfp`**（libnx 32 位可软浮点构建），或写汇编 trampoline 转换参数 | **高**：这是最容易"看起来能跑但画面/音频全乱"的坑 |
| 19 | 32 位地址空间 + 5.5 MB `.text` + 318 KB 重定位 + 56 MB 音频缓存 + 370 MB 流式数据 | `_so_load`；`audio.c` 常量 | AArch32 进程地址空间有限（尤其 3 GB 限制） | 音频缓存上限下调；`MC2_AUDIO_ASSETS=2048` 的 `Mc2AudioAsset` 表本身就有 ~2×2048×320B ≈ 1.3 MB（可保留） | 中 |
| 20 | 缺失的 3 个 libm 符号（`cosh/coshf/hypot`） | `dynlib.c` 表 | 与 Vita 无关，属表遗漏 | 直接补上 | 低（但必须补） |
| 21 | `setjmp/longjmp` 跨 ABI | `dynlib.c:1702-1703` | bionic `jmp_buf` 与 newlib 不同尺寸 | 若引擎确实用 `setjmp`（已导入），需要按 bionic 尺寸分配缓冲并在我们这边实现（或用汇编保存/恢复 callee-saved 寄存器 + sp + lr） | 中 |
| 22 | `mmap`→`malloc`、`mprotect` 缺失、`sbrk/syscall/fork` 桩 | `mem.c`；`dynlib.c` | NX 上 `mmap` 可真实实现（`svcMapMemory`），但引擎可能只把它当"分配器"用 | 保持 `malloc` 语义最安全 | 低 |
| 23 | `AAssetManager`/`ANativeActivity`/`ASensor` 整套 | `asset_manager.cpp`；`native_activity.c` | 本作不引用 | 删除（减小体积与维护面） | 低 |
| 24 | OpenSLES/FMOD 层 | `dynlib.c:205-763` | 本作不引用（无 `sl*` 导入、无 FMOD 符号） | 删除；只保留音频的 Java 路径 | 低 |
| 25 | EGL 层 | `egl.c` | 本作不引用 | NX 上必须**真正实现**一份 EGL 初始化（用自己的 EGL，而非桩），但应放在"平台初始化"里直接调用，不要依赖游戏调用 EGL | 低 |

### 10.2 ABI / 数值细节（容易漏）

1. **指针宽度**：全部是 32 位，`uintptr_t` 用 32 位；`so_hook.patch_instr[1] = (uint32_t)dst` 直接截断，NX 上若函数地址 >4 GB（不可能）才需担心。
2. **`Mc2TouchEvent` 必须 24 字节**（`main.c:53-54` 已有断言，重写时保留断言）。
3. **`Application` 里 `TouchScreenBase*` 在 +0x50**——这是 C++ 成员偏移，换编译器/换版本即失效；建议改成先用 `Application::onEvent` 路径，仅当 MOVE 无效时才 fallback。
4. **`glitch::SEvent` 的 type 值**：触摸 = `1`；`touch_type` 0/6/3 = DOWN/MOVE/UP（`main.c:369-377`）。
5. **`pthread_attr_t` 的 `magic` 0x42424242** 与 `getObjectFieldValueById` 的默认对象 `0x42424242` 是同一个彩蛋值，别混淆。
6. **`eglChooseConfig` 返回 `strdup` 的指针**：内存泄漏但无害；NX 版若用真 EGL 就换成真实 `EGLConfig`。
7. **`__system_property_get` 返回 `"psvita"`**：某些 SDK 会用它判断 `ro.product.model`；NX 上建议返回 `"Switch"` 并保留长度语义。

### 10.3 建议的重写顺序（经验）

1. ELF 装载 + 重定位 + 缺符号补齐（先让 `.init_array` 跑完）。
2. bionic libc 桥（`stat/dirent/open flags/__sF/__errno/ctype`）。
3. FalsoJNI（照抄 87 条表 + 2 个字段）。
4. GL：先只做 GLES2 + 固定管线状态机；把 `glutil.c` 的三处 shader 改写**默认关闭**跑一遍，出错再逐条打开。
5. 入口序列（`nativeGetInfo → rendererInit → mediaInit → nativeInit → resize → resume`），先跑空帧。
6. 输入（按键最容易验证，再触摸，最后右摇杆合成触摸）。
7. 音频（先 `playMusic`，再 `playSound` 高频路径，最后限幅）。
8. 片头（可最后做，或直接跳过）。
9. 存档路径（务必早测，避免污染用户数据）。

---

## 附录 A —— 关键符号地址表（1.0.0 `libsandstorm2.so`）

| 符号 | st_value | 大小 | ARM/Thumb |
|---|---|---|---|
| `Java_..._Game_nativeInit` | 0x00208aa5 | 700 | Thumb |
| `Java_..._Game_nativeGetInfo` | 0x00208d99 | 100 | Thumb |
| `Java_..._Game_nativeOrientation` | 0x00208d61 | 14 | Thumb |
| `Java_..._Game_nativeAccelerator` | 0x00208d71 | 14 | Thumb |
| `Java_..._Game_nativeCanInterrupt` | 0x00208d81 | 24 | Thumb |
| `Java_..._Game_nativeOnKeyDown` | 0x00208dfd | 10 | Thumb |
| `Java_..._Game_nativeOnKeyUp` | 0x00208e09 | 10 | Thumb |
| `Java_..._GameRenderer_nativeInit` | 0x00209c7d | 144 | Thumb |
| `Java_..._GameRenderer_nativeResize` | 0x00209d0d | 44 | Thumb |
| `Java_..._GameRenderer_nativeRender` | 0x00209d39 | 8 | Thumb |
| `Java_..._GameRenderer_nativeDone` | 0x00209d41 | 8 | Thumb |
| `Java_..._GameGLSurfaceView_nativePause` | 0x00209d49 | 8 | Thumb |
| `Java_..._GameGLSurfaceView_nativeResume` | 0x00209d51 | 8 | Thumb |
| `Java_..._GameGLSurfaceView_nativeOnTouch` | 0x00209d59 | 16 | Thumb |
| `Java_..._GLMediaPlayer_nativeInit` | 0x002092c5 | 828 | Thumb |
| `Java_..._GLMediaPlayer_nativeGetTotalSounds` | 0x00209601 | 8 | Thumb |
| `Java_..._GLMediaPlayer_nativeGetTotalMusics` | 0x00209609 | 8 | Thumb |
| `Java_..._GLMediaPlayer_nativeSetStopOnSound` | 0x00209611 | 10 | Thumb |
| `Java_..._GLMediaPlayer_nativeSetStopOnMusic` | 0x0020961d | 10 | Thumb |
| `_ZN11Application7onEventERKN6glitch6SEventE` | 0x002228b5 | 44 | Thumb |
| `_ZN15TouchScreenBase10touchBeganE…` | 0x0022920d | 72 | Thumb |
| `_ZN15TouchScreenBase10touchMovedE…` | 0x00229255 | 72 | Thumb |
| `_ZN15TouchScreenBase10touchEndedE…` | 0x0022929d | 72 | Thumb |
| `_ZN15TouchScreenBase17ProcessTouchEventENS_11_TouchEventE` | 0x00229415 | 716 | Thumb |
| `_ZN15SoundManagerVox4StopEii` | 0x00220ac5 | 136 | **Thumb（补丁目标）** |
| `isEnableTouch` | 0x0053b3f8 | 4 | DATA |
| `initialized` | 0x0053c948 | 4 | DATA |
| `m_timerForResume` | 0x0053c964 | 4 | DATA |
| `countTexture` | 0x0053c9a0 | 4 | DATA |
| `device` | 0x0053c98c | 4 | DATA |
| `app` | 0x0053c988 | 4 | DATA |
| `m_isSlideUp` | —（不存在） | — | — |

## 附录 B —— 重写自查清单

- [ ] `.init_array` 340 个构造函数全部执行完毕（说明 C++ ABI 符号齐了）
- [ ] 330 个 `UND` 符号全部有实现（尤其 `cosh/coshf/hypot`）
- [ ] `__sF[1..2]` 指向真实 `stdout/stderr`；`printf/fprintf/fwrite` 不崩
- [ ] `stat/fstat/lstat/readdir` 返回 **bionic 布局**
- [ ] `pthread_mutex_lock` 在 `PTHREAD_MUTEX_INITIALIZER`（全 0）上可用
- [ ] `nativeGetInfo` 收到 `"sony ericsson_R800i"/"2.3.4"/"GL_00"/"US"`
- [ ] `rendererInit(4, 960, 544, "1.0.0")` 不返回错误
- [ ] `nativeInit` 之后 `*app != NULL` 且 `*(app+0x50) != NULL`
- [ ] 首帧 `nativeRender` 之后 `glGetError()==0`（`glGetError_soloader` 会打印）
- [ ] 触摸 DOWN/MOVE/UP 三态都能进 `Application::onEvent`（handled 非 0）
- [ ] 物理按键能触发 `Game_nativeOnKeyDown/Up` 且不把 `m_isSlideUp` 留在 2
- [ ] `playMusic` 后能听到声音（`AUDIOSTATS peak>0`，`late` 不增长）
- [ ] 存档能写入 `GloftBPHP/SaveGame.bin` 且重启后可读
- [ ] 片头不崩（无论是否播放）
- [ ] 退出路径能落盘日志（没有 Vita 消息框）
