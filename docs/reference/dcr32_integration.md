# dcr32 / android32 AArch32 运行时接入契约

> **用途**：为一个新游戏（*Modern Combat 2: Black Pegasus*，下文 `MC2BP`）编写 32 位 Switch 移植层时，本文是唯一需要照着抄的规格。字段名、函数名、路径、宏名全部取自运行时代码本体，不是概述。
>
> **参考实现**：`mc3_nx`（Modern Combat 3，同为 Gameloft GLF 引擎，最贴近的范例），`nova3-nx`（N.O.V.A. 3，同运行时另一个 Gameloft 家族 port，风格较老）。
>
> **本文所有事实的出处**（只读，未修改）：
>
> | 内容 | 路径 |
> | --- | --- |
> | 官方设计文档 | `repo/mc3_nx/runtime/docs/DESIGN.md`、`docs/notes/{A_loader,B_bionic,C_jni,D_gfx,E_system,F_files,G_setup}.md`、`docs/MIGRATING.md` |
> | 构建 | `repo/mc3_nx/runtime/runtime.mk`、`runtime/dcr32.ld`、`runtime/dcr32.specs`、`runtime/npdm.json.in`、`runtime/launcher/launcher.mk`、`runtime/launcher/build.sh`、`runtime/tools/docker_build.sh` |
> | 契约头文件 | `runtime/source/{dcr_setup.h,rt_cfg.h,imports.h,rt_boot.h,rt_pad.h,rt_audout.h,gl_layer.h,rt_applet.h,dcr_path.h,dcr_boost.h,watchdog.h,util.h,error.h,jni.h,so_util.h,emu_fixups.h,codespace.h,code_flush.h,dcr_exefs.h,dcr_formats.h,rt_window.h,rt_settings.h,rt_apkfind.h,rt_migrate.h,dcr_apkcache.h,nx_init.h,dcr_sched.h,selfproc.h}` |
> | 实现 | `runtime/source/{main.c,dcr_setup.c,rt_boot.c,watchdog.c,imports_lookup.c,dcr_path.c,nx_init.c,crt0_reloc.c,nx32_virtmem.c,dcr_boost.c,gl_mesa.c}`、`runtime/launcher/source/{main.c,launcher.h}` |
> | 移植层范例 | `repo/mc3_nx/source/*`、`repo/mc3_nx/Makefile`、`build.sh`、`launcher/*`、`tools/*` |
>
> 绝对路径前缀：`J:\6209e33a1e2f044f985e059d72c07f8d\MC2BP_NX\`（下文一律写相对 `repo/mc3_nx/...`）。

---

## 0. 一句话模型

一个 port = **一个 64 位 launcher NRO**（把 32 位程序装成 Atmosphère ExeFS override）+ **一个 32 位 `.nsp`**（`main` NSO + `main.npdm`，链接 `libnx32`，跑 `runtime/source/main.c`）+ **一个 `source/` 目录**（`port_config.h`、`port_load()`、`port_run()`、JNI 表、setup plan、`config.ini` 选项表、生成的 `imports.c`）。

运行时负责：`.so` 加载/重定位/导入绑定、bionic libc/pthread/io、JNI VM、NDK/OpenSL ES、EGL/GLES（Mesa 或 null）、第一启动解包、`config.ini`、HOME/睡眠、CPU boost、看门狗、崩溃处理、日志、音频输出、手柄辅助、升级与 ExeFS override。port 只写"这个游戏特有"的部分。

---

# 1. 工程布局

## 1.1 目录树（`<port>` = 移植工程根，本工程建议 `mc2bp_nx/`）

```text
<port>/
├── Makefile                 # 必需：TARGET + PORT_NPDM_PROGRAM_ID + include runtime/runtime.mk
├── build.sh                 # 必需：exec runtime/tools/docker_build.sh "$@"
├── source/                  # 必需：port 自己的 C/S 文件（runtime.mk 只 glob 这一层）
│   ├── port_config.h        # 必需：PORT_*/RT_* 宏（汇编器也读它）
│   ├── <port>_main.c        # 必需：port_load() / port_run()
│   ├── <port>_config.c      # 必需（用运行时 main.c 时）：dcr_config_load()
│   ├── imports.c            # 必需：gen_imports.py 生成物，勿手改
│   ├── <port>_jni.c         # 建议：port_jni_invoke() + jni_*_defs[]
│   ├── <port>_setup.c       # 可选：RtSetupStep 的 run()
│   ├── <port>_audio.c       # 可选：AudioTrack→rt_audout
│   ├── <port>_input.c       # 可选：rt_pad + Android key code
│   ├── <port>_gl.c          # 可选：EGL 上下文（引擎不自己建时）
│   ├── <port>_swp.c         # 可选：SWP→LDREX/STREX 补丁
│   └── …                    # 与 runtime/source 同名 = 覆盖该运行时文件
├── runtime/                 # 必需：android32 运行时（submodule 或符号链接；构建期只读）
├── portlibs32/              # 可选：mesa32 的 lib/ + include/（缺 libEGL.a 则自动 GL=0）
│   ├── lib/libEGL.a …
│   └── include/EGL/… GLES2/…
├── launcher/                # 必需（要能在真机 HOME 菜单启动）
│   ├── Makefile             # APP_TITLE/APP_AUTHOR/APP_VERSION/TARGET/PORT_PAYLOAD + include
│   ├── build.sh             # 3 行
│   ├── icon.jpg             # 256×256 JPG
│   └── romfs_extras.sh      # 可选：往 NRO romfs 塞额外文件
├── tools/
│   ├── imports.cfg          # 必需：MODULES / PASSTHROUGH / WEAK_NULL / DATA / EXCLUDE
│   ├── imports_needed.txt   # 必需（缓存，由 gen_imports.py --libs 或 needed_from_so.py 产出）
│   ├── needed_from_so.py    # 可选：无 pyelftools 时刷新缓存
│   ├── setup_deps.sh        # 可选：拉 libnx32/Mesa/FFmpeg
│   └── make_release.sh      # 可选
└── docs/releases/           # 可选：release notes（export_github.sh 用）
```

`runtime/` 的挂载语义（`runtime/tools/docker_build.sh`）：

* 正常情况（git submodule）整棵 `<port>` 挂到容器 `/work`，`runtime/` 就是普通目录；
* `<port>/runtime` 是**符号链接**时，脚本 `cd -P` 解析出真实目录，只读挂到 `/work/runtime`（这样开发运行时不用复制）；
* `portlibs32/` 同理（`-L` 挂载）。
* 因此：**构建期间不得往 `runtime/` 写任何东西**（容器里它是只读的）。

## 1.2 `runtime.mk` 读取的全部变量

`runtime.mk` 在 `<port>/Makefile` 里以 `include runtime/runtime.mk` 引入。**必须在 include 之前设**（标 "后" 的除外）。

| 变量 | 默认值 | 作用 | 备注 |
| --- | --- | --- | --- |
| `TARGET` | 无（必填，否则 `$(error)`） | 32 位程序名；`-DPORT_PAYLOAD_NAME=\"$(TARGET)\"`；NPDM 名；`$(TARGET).nsp` / `.elf` / `.build` / `.map` | **永不改名**：launcher romfs 契约 + 自更新 |
| `PORT_NPDM_PROGRAM_ID` | 无 | NPDM `program_id`（ACI0 + range min/max） | 必填：未设且未用 `PORT_NPDM_JSON` 时，除 `clean`/`rt-files` 目标外 `$(error)` |
| `BUILD` | `build` | 目标文件目录；runtime 目标在 `$(BUILD)/rt/` | |
| `SOURCES` | `source` | port 源码目录（只取一层 `*.c` `*.S`） | |
| `PORT_NPDM_VERSION` | `0.0.3` | NPDM `version` | |
| `PORT_NPDM_MAIN_STACK` | `0x800000`（8 MB） | NPDM `main_thread_stack_size` | mc3 `0xA00000`（10 MB） |
| `PORT_NPDM_ADDRSPACE` | `0` | NPDM `address_space_type` | 32 位必须 `0` |
| `PORT_NPDM_NAME` | `$(TARGET)` | NPDM `name` | |
| `PORT_NPDM_JSON` | 空 | 用整份自制 NPDM json 取代 `runtime/npdm.json.in` 的 sed 生成 | 极少用 |
| `RT_EXCLUDE` | 空 | 不编译的运行时文件，写 `opensles.c` 或 `opensles` 都行（按 basename 比较） | 端口若要自己提供同名文件则**不需要**写这里 |
| `PORT_CFLAGS` | 空 | 追加进 `CFLAGS` | include 之后 `CFLAGS +=` 亦可 |
| `PORT_ASFLAGS` | 空 | 追加进 `ASFLAGS` | 如 `-DRT_OWN_EXC_ENTRY=0` |
| `PORT_LDFLAGS` | 空 | 追加进 `LDFLAGS` | |
| `PORT_LIBS` | 空 | 放在 `GL_LIBS` **之前**的链接库 | FFmpeg 等 |
| `PORT_BUILD_H_USERS` | 空 | 额外依赖 `$(BUILD)/dcr_build.h` 的 port 目标文件（basename，无 `.o`） | |
| `PORT_STAMP` | 空 | 渲染器戳记附加串；变化即全量重编 | sonic `-$(DCR_VIDEO)` |
| `PORT_CLEAN` | 空 | `make clean` 额外删除 | |
| `PORTLIBS` | `$(CURDIR)/portlibs32` | Mesa 的 `lib/`+`include/` | |
| `DCR_GL_MESA` | 有 `$(PORTLIBS)/lib/libEGL.a` → `1`，否则 `0` | 渲染器：1=Mesa/nouveau（`gl_mesa.c`），0=null（`gl_null.c`） | 同时传 `-DDCR_GL_MESA=`（CFLAGS 与 ASFLAGS） |
| `PORT_MESA` | 有 `$(PORTLIBS)/lib/libnouveau_horizon.a` → `26`，否则 `20` | 26=Mesa 26.2（`-lGLESv1_CM -lglapi -lmesa_util* -lblake3 -lexpat -lz`），20=Mesa 20.1（`-lglapi -ldrm_nouveau`） | 传 `-DRT_MESA=` |
| `CRT0_EXTRA` | 空 | 只给 `crt0_reloc.o` 的额外宏（如 `-DDCR_TEST_ALIAS_RELOC`，须先删旧 .o） | |
| `RT_SPECS` | `$(abspath $(RT_DIR)/dcr32.specs)` | 链接 specs | 覆盖用 `?=`，可命令行改 |
| `RT_LDSCRIPT` | `$(abspath $(RT_DIR)/dcr32.ld)` | 链接脚本 | 同上 |

**环境变量**：

| 变量 | 谁读 | 说明 |
| --- | --- | --- |
| `DEVKITPRO` | `runtime.mk`（空则 `$(error)`）、`launcher.mk` | devkitPro 根；`NX := $(DEVKITPRO)/libnx32` |
| `DEVKITARM` | `$(DEVKITPRO)/devkitARM/base_rules` | `$(CC)` = `arm-none-eabi-gcc` |
| `DCR_LIBNX32` | `docker_build.sh`/`setup_deps.sh` | 指定 libnx32 的 `prefix/`（设了就只用它） |
| `PORT_DIR` | `docker_build.sh` | 非 `runtime/` 布局时指定 port 目录 |
| `DCR_TOOLCHAIN_IMAGE` | `docker_build.sh` | 缺省 `ghcr.io/vita2hos/devcontainer/vita2hos:latest` |
| `DCR_LAUNCHER_IMAGE` | `launcher/build.sh` | 缺省 `devkitpro/devkita64:latest` |
| `EXPORT_OUT`、`RT_GITHUB_URL` | `export_github.sh` | 导出 `github_repo/`、submodule URL |

**派生（只读，不要覆盖）**：`RT_DIR`（`runtime/`）、`RT_SRC`（`runtime/source`）、`NX`、`ARCH`、`CFLAGS/ASFLAGS/LDFLAGS`、`GL_LIBS`、`LIBS`、`PORT_FILES`、`RT_ALL`、`RT_FILES`、`RT_REPLACED`、`OFILES`、`DEPS`、`BUILD_NUMBER`、`RENDERER_STAMP`、`NPDM_JSON`、`BUILD_H_USERS`、`RT_BUILD_H_USERS`。

`ARCH`（写死在 runtime.mk，**不要改**）：

```make
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mfloat-abi=softfp \
        -mfpu=neon-fp-armv8 -mtp=soft -fPIE -ftls-model=local-exec
```

`-mfloat-abi=softfp` 不是偏好而是 **ABI**：armeabi-v7a、libnx32、newlib 都是 softfp，只有这样 shim/回调/引擎入口的浮点参数才在整数寄存器里一致。
`-ftls-model=local-exec`：`libnx32` 只有单进程、`dcr32.ld` 预留 `.main.tls`，TLS 走 local-exec。

## 1.3 文件选择规则（同名覆盖）

* `PORT_FILES = $(notdir $(wildcard $(SOURCES)/*.c $(SOURCES)/*.S))`
* `RT_FILES` = `runtime/source/*.{c,S}` 中，**basename** 不在 `PORT_FILES` 且不在 `RT_EXCLUDE` 里的文件。
* 于是 `source/util.c` 会整份替换 `runtime/source/util.c`；`source/gl_mesa.c` 同理。`make rt-files` 会打印三类清单。
* **头文件不能覆盖**：runtime 的 `.c` 里 `#include "x.h"` 先找它自己所在目录（`runtime/source`），所以拿到的是运行时的头。要改行为只能改 `.c` 或写 `port_*` 弱函数。
* 目标文件：port 的进 `$(BUILD)/`，runtime 的进 `$(BUILD)/rt/`。

## 1.4 `source/port_config.h`（宏，汇编器也读）

只放宏。运行时通过 `runtime/source/rt_settings.h` 引入它（`-I$(SOURCES)` 在 `-I$(RT_SRC)` 之前，所以 `#include "port_config.h"` 命中的是 port 的）。

**必填**（缺一个 `rt_settings.h` 就 `#error`）：

| 宏 | 例（mc3_nx） | 含义 |
| --- | --- | --- |
| `PORT_TITLE` | `"Modern Combat 3"` | 进度屏标题、控制台横幅、崩溃 applet 标题 |
| `PORT_NAME` | `"mc3_nx"` | NRO 名 + SD 文件夹名（`/switch/<PORT_NAME>`） |
| `PORT_PACKAGE` | `"com.gameloft.android.ANMP.GloftM3HM"` | Android 包名；APK 校验、`/data/data/<pkg>` 映射 |
| `PORT_PAYLOAD_NAME` | 由 runtime.mk 的 `TARGET` 自动 `-D` | 32 位程序名；**不要自己定义** |

**可选（默认值在 `rt_settings.h`，除非表中注明"文件内"）**：

| 宏 | 默认 | 作用 |
| --- | --- | --- |
| `PORT_ROOT_PATH` | `"/switch/" PORT_NAME` | 游戏文件夹（不含 `sdmc:`）；`crash.log`、`config.ini`、`debug.log` 都在这 |
| `PORT_OLD_ROOT_PATHS` | 无 | 旧文件夹列表（字符串列表），首启动迁入新文件夹（`rt_migrate.c`） |
| `PORT_BANNER` | `PORT_NAME ": " PORT_TITLE` | `debug.log` 第一行 |
| `PORT_SETUP_NOTE` | `"Getting the game ready (after an install or an update)"` | 进度屏第二行 |
| `PORT_NSP_NAME` | `PORT_PAYLOAD_NAME ".nsp"` | launcher romfs 里 32 位程序的条目名（契约） |
| `PORT_ABI_DIR` | `"lib/armeabi-v7a/"` | APK 里原生库目录（armeabi 游戏改成 `"lib/armeabi/"`） |
| `PORT_APK_DEFAULT_NAME` | `"game.apk"` | 默认 APK 角色名 / 回退名 |
| `PORT_SO_REGION_BYTES` | `32u*1024*1024` | 模块映射区大小（各模块最高 `p_vaddr+p_memsz` 之和，向上取整） |
| `RT_OPENSLES` | `0` | 1=`opensles.c` 在 audout 上实现 OpenSL ES；0=`slCreateEngine` 拒绝，游戏回退其 Java AudioTrack 路径 |
| `RT_GFX_RESERVE_MB` | `16u` | 堆外留给内核/驱动的内存 |
| `RT_SCREEN_W` / `RT_SCREEN_H` | `1280` / `720` | 初始渲染尺寸；`config.ini [display] resolution` 可改 |
| `DCR_GL_MESA` | 由 runtime.mk 传 | 1=Mesa，0=null 渲染器（可用 `DCR_GL_MESA ?=` 检测，勿硬写） |
| `PORT_APK_ROLES` | `RT_APK_ROLE_DEFAULT` | APK 角色表（`rt_apkfind.h` 的 `RtApkRole[]` 初始化列表） |
| `PORT_APK_DESC` | `PORT_TITLE " (" PORT_PACKAGE ")"` | 错误屏/launcher 里对 APK 的描述 |
| `PORT_LAUNCHER_START_NOTE` | `"(the first start unpacks the game from the APK)"` | launcher 启动提示 |
| `PORT_LAUNCHER_BYLINE` | 无 | launcher 标题下的一行 |
| `RT_LAUNCHER_BAR` | `0` | 1=launcher 显示绿色进度画面 |

**只在某一运行时文件里读、因而默认值写在那个文件里的设置**（全部可在 `port_config.h` 里覆盖）：见第 4、6、7 章的分节表（`RT_PATH_*`、`RT_GL_*`、`RT_AUDOUT_FRAMES`、`RT_PAD_MAX_PLAYERS`、`RT_TIME_*`、`RT_IO_*`、`RT_STDIO_READ_BUF`、`RT_NULL_SAFE_PRINTF`、`RT_WATCHDOG_*`、`RT_BOOST_*`、`RT_JNI_*`、`RT_LOOPER_MAIN_IMPLICIT`、`RT_ACONFIG_*`、`RT_SETUP_UPDATE_PERMILLE`、`RT_MIGRATE_*`、`RT_APKCACHE_*`、`RT_DIRCACHE`、`RT_EMU_FIXUPS`、`RT_BOOST_AT_BOOT`、`RT_APK_CACHE`、`RT_PACKAGE_MISMATCH_FATAL`、`RT_LOG_FSYNC`、`RT_SCHED_SELFTEST`、`RT_OWN_VIRTMEM`、`RT_OWN_WINDOW`、`RT_OWN_EXC_ENTRY`）。

## 1.5 目标文件与名字契约

| 产物 | 谁产生 | 用途 |
| --- | --- | --- |
| `$(TARGET).elf` | 链接 | 符号化（crash.log 里的 `PORT_PAYLOAD_NAME` 就是拿它 symbolize） |
| `$(BUILD)/$(TARGET).nso` | `elf2nso` | ExeFS `main` |
| `$(BUILD)/$(TARGET).npdm` | `npdmtool` ← `npdm.json.in` | ExeFS `main.npdm`（`is_64_bit:false`, `address_space_type:@ADDRSPACE@`） |
| `$(TARGET).nsp` | `build_pfs0 $(BUILD)/exefs` | 32 位程序包（PFS0：`main` + `main.npdm`） |
| `$(TARGET).build` | 从 `$(BUILD)/dcr_build.h` 抽出 `DCR_BUILD` | 供 launcher 放进 romfs；升级比较用 |
| `launcher/<PORT_NAME>.nro` | `launcher.mk`（devkitA64 + libnx） | 玩家下载的那一个文件；romfs 内含 `$(PORT_PAYLOAD).nsp` + `.build` |

`DCR_BUILD` = `date -u +%Y%m%d%H%M`（UTC 分钟）。**这个数字是升级协议**：launcher 把 `.build` 塞进 romfs，32 位程序启动时比较自己和 NRO 里的 build，决定是否重写 override。

---

# 2. 配置表 / setup plan

有两套独立的"表"，别混：

* **`RtSetupPlan`（`dcr_setup.h`）**：首次启动从 APK 解包哪些库、进度条怎么分段、端口自己的步骤。数据在 port 的 `source/`，由运行时的 `dcr_setup.c` 执行。
* **`CfgTable`（`rt_cfg.h`）**：`config.ini` 的选项表 + 运行时自己读的 `RtConfig`。port 提供表，运行时提供 INI 引擎。

## 2.1 `RtSetupPlan`（逐字段）

```c
typedef struct RtSetupCtx {          /* 每个 step 收到的东西 */
  mz_zip_archive *apk;   /* APK，已打开；RT_STEP_AFTER_ZIP 阶段为 NULL */
  const char *apk_path;  /* 玩家 APK 的完整路径 */
  int p0, p1;            /* 本 step 的进度条区间，千分比（来自 step 行） */
} RtSetupCtx;

enum { RT_STEP_BEFORE_LIBS, RT_STEP_WITH_ZIP, RT_STEP_AFTER_ZIP };

typedef struct RtSetupStep {
  const char *name;      /* 只用于日志 */
  int when;              /* RT_STEP_* */
  int p0, p1;            /* 进度条千分比 */
  void (*run)(RtSetupCtx *ctx);
} RtSetupStep;

typedef struct RtSetupPlan {
  const char *const *libs;      /* APK 里 PORT_ABI_DIR 下要解包到游戏文件夹的库名 */
  unsigned nlibs;               /* <= RT_SETUP_MAX_LIBS（8），超了 fatal_error */
  const char *libs_what;        /* 解包时进度条文字；NULL=按数量自动 "Unpacking the game's library/ies" */
  const char *apk_requirement;  /* 缺库时的致命提示；NULL=RT_SETUP_APK_REQUIREMENT */
  int libs_p0, libs_p1;         /* 解包库的进度区间（按字节） */
  int classes_p0, classes_p1;   /* 生成 classes.txt 的区间（按 dex 文件数） */
  const char *store_apk_prefix; /* 非 NULL：把 APK 中以该前缀开头的条目全部改存（stored、4 字节对齐、
                                   同名同 CRC），因为引擎每次读都要 inflate。0=不改写 */
  int store_p0, store_p1;       /* 改写区间（按写入字节），p1 处做读回校验 */
  const RtSetupStep *steps;
  unsigned nsteps;
  int finish_in_port;           /* 1=port 自己调 rt_setup_finish()（port 还有后续工作接着推进度条） */
} RtSetupPlan;

extern const RtSetupPlan port_setup_plan;   /* dcr_setup.c 里是 weak 引用 */
```

**执行顺序**（`dcr_setup_from_apk(apk)`，即 `port_load()` 里第一件事）：

```text
打开 APK、读 .setup 时间戳表
[store_apk_prefix] 改写 APK 为 stored（rt_setup_store_apk，会重新打开 zip）
RT_STEP_BEFORE_LIBS 的 steps
ensure_libs()            ← libs[]，按 PORT_ABI_DIR 解包到 <root>/<lib>
ensure_classes()         ← classes.dex/classes2.dex… → <root>/classes.txt（JNI 的 FindClass 依据）
RT_STEP_WITH_ZIP 的 steps（此时 ctx->apk 有效）
关闭 APK
RT_STEP_AFTER_ZIP 的 steps（ctx->apk == NULL）
写 .setup
[!finish_in_port] rt_setup_finish()   ← "Starting the game"，1000‰
```

**`libs` 的增量语义**（照抄即可，不必再写自己的）：每个库以 `<lib 名>` 为 `.setup` 键，记录 `crc size`；`APK 内条目 size` 与 `.setup` 的 `crc` 都相同就跳过；否则比较磁盘文件的 CRC，相同则只补印记；不同才解包。**库名即 `.setup` 键，一旦发布就永不改**，否则所有玩家重下一次。

`.setup` 文件格式（`<game root>/.setup`）：每行 `<key> <crc32> <size>`；`MAX_STAMP = 16`，键长 ≤ 31 字符。端口自己的步骤要用 `rt_setup_stamp_get/set/save`，**不要**自己另开一份。

**端口自己的步骤可用的工具**（都在 `dcr_setup.h`）：

| 函数 | 作用 |
| --- | --- |
| `void rt_root_path(char *out, size_t cap, const char *name)` | `<game root>/<name>` |
| `long rt_file_size(const char *path)` | 非普通文件返回 -1 |
| `uint8_t *rt_read_whole(const char *path, size_t *len)` | 整文件，尾部补 NUL；失败 NULL |
| `int rt_write_atomic(const char *dst, const void *buf, size_t len)` | 经 `<dst>.part`，自动建目录 |
| `int rt_write_if_changed(...)` | 内容相同则不写 |
| `void rt_mkdirs/rt_mkdirs_for(...)` | |
| `unsigned long rt_crc_of_file(const char *path)` | |
| `int rt_setup_extract_entry(mz_zip_archive *zip, int idx, const char *dst, const char *what, int p0, int p1)` | 带进度条的单项解包（内部走 `.part`） |
| `int rt_setup_store_apk(mz_zip_archive *zip, const char *apk, const char *prefix, int p0, int p1)` | |
| `int rt_apk_has_package(const char *apk, const char *package)` | 二进制 AXML 解析包名 |
| `uint64_t rt_find_nro(char *path, size_t cap)` | 游戏文件夹里 build 最新的 NRO |
| `int rt_setup_copy_from_nro(const char *romfs_name, const char *dst, const char *stamp_key, const char *what, int p0, int p1)` | 从 NRO romfs 拷文件（返回 2 拷了/1 已是最新/0 没有/-1 失败）；`stamp_key`：NULL→`<dst>.from`，`""`→每次都拷，其他→`.setup` 键（crc=build） |
| `void dcr_setup_progress(const char *what, int permille)` | 直接设进度 |
| `void rt_setup_progress_in(const char *what, int p0, int p1, uint64_t done, uint64_t total)` | 按比例 |
| `int dcr_setup_did_work(void)` | 是否显示过进度（用于决定是否 `rt_setup_finish()`） |
| `void rt_setup_finish(void)` | 1000‰ "Starting the game" |
| `int rt_setup_restart_into_launcher(const char *what)` | 删掉本 title 的 override 并重启，让 launcher 再干一次活（端口有"只能 launcher 做"的工作时用） |

**必须填的字段**：`libs`/`nlibs`（没有原生库也要给 `nlibs=0` 并保留 `classes_*`）、`libs_p0/p1`、`classes_p0/p1`。其余可省。
**完全不给 plan 的后果**：`dcr_setup_from_apk` 只生成 `classes.txt`，区间 750–950（`k_no_plan`）。

### 真实用例（`repo/mc3_nx/source/mc3_main.c`，可直接照抄结构）

```c
static const char *const k_libs[] = {MC3_LIB};                   /* {"libModernCombat3.so"} */

static const RtSetupStep k_steps[] = {
    {"briefing videos", RT_STEP_AFTER_ZIP, 150, 1000, mc3_setup_obb},
};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 1,
    .apk_requirement = "Modern Combat 3 " MC3_VERSION " (" PORT_PACKAGE ") for armeabi-v7a",
    .libs_p0 = 0,
    .libs_p1 = 150,
    .steps = k_steps,
    .nsteps = 1,
};
```

配套的步骤实现（`mc3_setup.c`）要点：先 `rt_file_size()` 检查 OBB 是否存在（不存在就 `fatal_error(... port_apk_help())`），再 `rt_setup_stamp_get("briefing", &crc, &count)` 与 OBB 大小比较，相等且首个文件存在就直接返回；否则 `mz_zip_reader_init_file()` + 遍历 + `rt_setup_extract_entry()` + `rt_setup_stamp_set()`。

## 2.2 `RtConfig` / `CfgTable`（`rt_cfg.h`）

运行时**只读这 6 个字段**：

```c
typedef struct RtConfig {
  int res_w, res_h;   /* 来自 [display] resolution：720 / 1080 / auto(按底座状态) */
  int boost;          /* [performance] boost_cpu_when_loading */
  int gl_selftest;    /* [debug] gl_selftest */
  int boot_log;       /* [debug] boot_log_on_screen */
  int log_jni;        /* [debug] log_java_calls */
} RtConfig;
const RtConfig *rt_config(void);
```

引擎按 **section+key** 从 port 的表里取这 5 行（表里没有 → 用默认：1280×720、boost=1、其余 0）。运行时提供的行宏：

```c
#define CFG_ROW_RESOLUTION(def, help)  {"display","resolution",def,help,CFG_CHOICE,"720,1080,auto",NULL,0,0,0,0}
#define CFG_ROW_BOOST(help, dst)       {"performance","boost_cpu_when_loading","true",help,CFG_BOOL,NULL,dst,0,0,0,0}
#define CFG_ROW_GL_SELFTEST(dst)       {"debug","gl_selftest","false","Graphics self-test picture at start-up.",CFG_BOOL,NULL,dst,0,0,0,0}
#define CFG_ROW_BOOT_LOG(help, dst)    {"debug","boot_log_on_screen","false",help,CFG_BOOL,NULL,dst,0,0,0,0}
#define CFG_ROW_LOG_JNI(help, dst)     {"debug","log_java_calls","false",help,CFG_BOOL,NULL,dst,0,0,0,0}
#define CFG_ROW_SWAP_AB(help, dst)     {"controls","swap_a_b","false",help,CFG_BOOL,NULL,dst,0,0,0,0}  /* 运行时不用 */
```

表结构：

```c
typedef enum { CFG_BOOL, CFG_CHOICE, CFG_INT, CFG_FLOAT, CFG_TEXT } CfgKind;

typedef struct CfgOpt {
  const char *section, *key, *def;  /* def 是文件里写的字符串（"true"/"auto"/"1.0"） */
  const char *help;                 /* "# " + 这行；多行用 "\n# ..." */
  CfgKind kind;
  const char *choices;              /* CHOICE：逗号分隔；INT：允许的取值（"system,1020,1224"） */
  void *dst;                        /* BOOL/CHOICE/INT→int*，FLOAT→float*，TEXT→char*；NULL=不落地 */
  float lo, hi;                     /* FLOAT，或 INT 无 choices 时的 lo..hi */
  unsigned dst_cap;                 /* TEXT */
  int tag;                          /* 端口自用（功能 id、索引） */
} CfgOpt;

typedef struct CfgMigrate { const char *section, *key, *from, *to; int below_version; } CfgMigrate;
typedef struct CfgSection { const char *section, *intro; } CfgSection;

typedef struct CfgTable {
  const CfgOpt *opts; unsigned nopts;
  const CfgSection *sections; unsigned nsections;
  const CfgMigrate *migrate; unsigned nmigrate;
  int version;               /* 写到文件末尾 [config] version = N；0=不写 */
  const char *header;        /* 文件开头几行；NULL=默认 "# <PORT_TITLE> for Switch -- settings." */
  const char *save_header;   /* rt_config_save()/格式升级时改用这一段（NULL=header） */
  void (*apply)(void);       /* 每次 load/save 之后、dst 与 rt_config() 已填好时调用：
                                端口派生字段 + "[config] …" 汇总日志 */
} CfgTable;

void rt_config_load(const CfgTable *t);
const char *rt_config_get(const char *section, const char *key);     /* "" = 表里没有 */
const char *rt_config_choices(const char *section, const char *key);
int   rt_config_bool(const char *section, const char *key);
int   rt_config_int(const char *section, const char *key);
float rt_config_float(const char *section, const char *key);
int   rt_config_value(const char *section_dot_key, int dflt);        /* "debug.gl_selftest" */
int   rt_config_set(const char *section, const char *key, const char *value);  /* 0=接受 */
int   rt_config_save(void);                                          /* 0=成功 */
/* 旧名字的弱包装（Asphalt 8 的入口用）：dcr_config_get/choices/set/save/value */
void port_config_new_file(void);   /* 弱回调：第一次写 config.ini 之前，把旧 flag 文件搬进来 */
```

**迁移语义**：文件里 `[config] version` 缺失按 1 处理；`below_version` 为 0 表示"低于表的 version"；`from=NULL` 表示"不管当前值"。匹配**大小写不敏感**。v1→新格式会整份重写（用户注释会丢一次）。

**`config.ini` 的位置**：`<game root>/config.ini`（`dcr_game_root()`）；写入经 `config.ini.part`。

**必须实现**：`void dcr_config_load(void)`（运行时的 `main.c` 里是 `extern` 声明并直接调用，见 `runtime/source/main.c:32`）。最小实现就是一行 `rt_config_load(&k_table);`。

### 真实用例（`repo/mc3_nx/source/mc3_config.c`）

```c
static const CfgOpt k_opts[] = {
    CFG_ROW_RESOLUTION("auto", "Rendering resolution: auto (1080 if docked ...), 1080 or 720."),
    {"display", "frame_rate", "60", "60 or 30 frames a second. ...", CFG_CHOICE, "60,30", &g_fps_choice, 0,0,0,0},
    {"controls", "look_speed", "1.0", "Right stick camera speed (0.3 - 3.0).", CFG_FLOAT, NULL,
     &g_mc3_cfg.look_speed, 0.3f, 3.0f, 0, 0},
    {"controls", "sprint_toggle", "true", "...", CFG_BOOL, NULL, &g_mc3_cfg.sprint_toggle, 0,0,0,0},
    CFG_ROW_BOOST("CPU at 1785 MHz while the game loads (frames over 50 ms), normal otherwise.", &g_boost),
    CFG_ROW_GL_SELFTEST(NULL),
    CFG_ROW_BOOT_LOG("Show the start-up log on screen.", NULL),
    {"debug", "trace_files", "false", "Write every file the game opens to debug.log ...",
     CFG_BOOL, NULL, &g_mc3_trace_files, 0,0,0,0},
    CFG_ROW_LOG_JNI("Write every Java call the game makes to debug.log ...", NULL),
};
static void apply(void) { g_mc3_cfg.fps60 = g_fps_choice == 0; debugPrintf("[config] resolution %s, ...\n", …); }
static const CfgMigrate k_migrate[] = {
    {"debug", "trace_files", NULL, "false", 2},
    {"debug", "log_java_calls", NULL, "false", 2},
};
static const CfgTable k_table = { .opts = k_opts, .nopts = CFG_COUNT(k_opts),
                                  .migrate = k_migrate, .nmigrate = CFG_COUNT(k_migrate),
                                  .version = 2, .apply = apply };
void dcr_config_load(void) { rt_config_load(&k_table); }
```

**弱引用实现细节**：`port_setup_plan` 与 `port_imports[]`/`port_imports_count` 都是**弱数据引用**。链接方式 `-pie --no-dynamic-linker --spare-dynamic-tags=0`（binutils 2.46 验证）下 GOT 槽保持 0、不产生重定位，所以 port 不定义时 `&port_setup_plan == NULL` 成立（`dcr_setup.c:55` 的 weak extern + `:677` 的三元判断）。`port_config_new_file`、`port_setup_progress_draw`、`port_setup_lib_override` 是弱函数，可覆盖。

---

# 3. imports 机制

## 3.1 三个文件的关系

| 文件 | 谁写 | 内容 |
| --- | --- | --- |
| `runtime/source/imports.h` | 运行时 | 类型 `DynLibFunction`（`{char symbol[128]; uintptr_t func;}`，来自 `so_util.h`）、`extern DynLibFunction dcr_imports[]` / `dcr_imports_count`、弱 `port_imports[]` / `port_imports_count`、回调 `port_module_imports()`、`dcr_import_lookup()`、`rt_import_find()` |
| `runtime/source/imports_lookup.c` | 运行时 | 唯一实现：`port_module_imports` 的弱默认、`rt_import_find()`、`dcr_import_lookup()` |
| `<port>/source/imports.c` | `runtime/tools/gen_imports.py` 生成 | **纯数据**：`DynLibFunction dcr_imports[] = {{"memcpy", (uintptr_t)sym_b_memcpy}, … {"",0}};` + `int dcr_imports_count;` |

```c
/* imports_lookup.c 的搜索： */
const DynLibFunction *rt_import_find(const char *module, const char *name) {
  /* 1. port_module_imports(module)   每个模块专属表（无端口使用） */
  /* 2. port_imports[] + port_imports_count   端口全局覆盖表（弱，缺省 NULL/0） */
  /* 3. dcr_imports[] + dcr_imports_count     生成的表 */
}
uintptr_t dcr_import_lookup(const char *name) { ... }   /* 只查 2+3，不查系统/兜底 */
```

**关键约束**：`dcr_import_lookup` **只**回答 `port_imports` + `dcr_imports`。故意留 NULL 的弱导入必须保持 NULL —— dcr 的 `__data_start`/`data_start` 决定 Boehm GC 静态根的取法。

## 3.2 导入解析发生在哪、顺序如何

`so_resolve(so_module *mod, const DynLibFunction *funcs, int num_funcs, int taint_missing_imports)`（`so_util.h`）：

```text
1. funcs[]            —— 只有"port 自己的表"（非 NULL 且 != dcr_imports）才被搜索
2. dcr_import_lookup  —— port_imports，然后 dcr_imports
3. 其他已加载模块的导出，经 port_import_interpose(sym, real)（弱回调，默认原样返回）
4. gl[A-Z]*          —— dcr_gl_lookup()（GL 层：gl_mesa.c 或 gl_null.c）
```

返回值 = 仍未解析的个数。`weak` 未解析 → 绑 NULL，不计入；强导入未解析且 `taint_missing_imports=1` → 该 GOT 槽填自己的 `r_offset`（调用时在"指着调用点"的地址上 fault，便于定位）。

用法（mc3_nx `port_load`）：

```c
if (so_load(&g_mc3_mod, path, NULL, PORT_SO_REGION_BYTES) != 0) fatal_error(...);
so_relocate(&g_mc3_mod);
so_resolve(&g_mc3_mod, NULL, 0, 1);        /* NULL/0 + taint=1：用默认表 + 标记缺失 */
so_fix_kuser_helpers(&g_mc3_mod);          /* 0xffff0fc0/0fa0 内核 helper 字面量 → kuser.S */
/* ... 端口自己的 so_map_writable / SWP 补丁 ... */
so_finalize(&g_mc3_mod);                   /* RX/RW 映射，封存 */
```

## 3.3 `tools/gen_imports.py` 的规则

`python3 runtime/tools/gen_imports.py [--libs DIR] [--check] [--port DIR] [--cfg F] [--needed F] [--source D] [--out F]`

判定顺序（每个未定义符号）：

| # | 规则 | 结果 |
| --- | --- | --- |
| 1 | 存在 `b_<symbol>` 定义（扫描 port 的 `source/` + runtime 中未被同名替换/未被 EXCLUDE 的 `*.c`/`*.S`） | `{symbol, b_symbol}` |
| 2 | 内置 `DATA` 表（`__sF`→`b___sF`、`__stack_chk_guard`、`__page_size`、`_ctype_`、`_tolower_tab_`、`_toupper_tab_`、`environ`）+ `imports.cfg` 的 `DATA` | `{symbol, host_object}` |
| 3 | `PASSTHROUGH`（内置并集 + cfg 追加）：bionic/newlib ABI 一致的函数 | `{symbol, symbol}`（直接 newlib） |
| 4 | `WEAK_NULL` 表 + cfg：故意留 NULL 的弱导入 | 不出行，写进头部注释 |
| 5 | 其余弱导入 | 不出行，stderr 打 `note: weak import … left NULL` |
| 6 | 其余强导入 | **`MISSING:` 列表 → 非零退出，不生成文件** |
| — | `gl[A-Z]*` | 全部剔除，交给 GL 层（`dcr_gl_lookup`） |

内置 `WEAK_NULL`：`__data_start`、`data_start`（Boehm GC）、`__cxa_begin_cleanup`、`__cxa_type_match`、`__cxa_call_unexpected`（EHABI 钩子）。

`imports.cfg` 指令（一行一条，`#` 注释，可重复）：

```text
MODULES      libsandstorm2.so libStormGLOFT.so
PASSTHROUGH  isprint ldexpf sinhf
WEAK_NULL    some_hook why it stays NULL
DATA         bionic_object b_host_object
EXCLUDE      opensles.c        # 必须与 Makefile 的 RT_EXCLUDE 保持一致
```

**扫描器是文本级的**：`#if` 里的 shim 也算"已定义"（例如 `b_slCreateEngine` 在 `android_ndk.c` 与 `opensles.c` 都有）。因此 EXCLUDE 必须与 `RT_EXCLUDE` 同步，否则链接期才会暴露缺口。

## 3.4 `tools/needed_from_so.py`

`python3 tools/needed_from_so.py <含 .so 的目录>` —— 不依赖 pyelftools，直接读 ELF32 `.dynsym`，从 `tools/imports.cfg` 取 `MODULES`，把"未定义且没有任何模块导出"的符号写进 `tools/imports_needed.txt`（格式 `name 0|1`，第二列是 weak 标志）。**只写符号名，不含游戏代码**。等价于 `gen_imports.py --libs`，用于没有 pyelftools 的机器。

## 3.5 给一个新 .so 生成 import 列表的完整命令序列

在 **port 根目录**执行（运行时在 `runtime/`）：

```sh
# 0) 一次性：把 APK 里的原生库解出来（不要提交游戏文件）
mkdir -p /tmp/mc2bp-libs
unzip -j "Modern Combat 2 - Black Pegasus v1.0.5.apk" 'lib/armeabi-v7a/*' -d /tmp/mc2bp-libs
ls /tmp/mc2bp-libs
#   → libStormGLOFT.so  libsandstorm2.so

# 1) 写 tools/imports.cfg（模块名必须与 .so 的文件名一致）
cat > tools/imports.cfg <<'EOF'
# Modern Combat 2: Black Pegasus — one engine, one GLF wrapper
MODULES libsandstorm2.so libStormGLOFT.so
PASSTHROUGH isprint ldexpf sinhf
EOF

# 2) 刷新符号缓存（需要 pyelftools）
python3 runtime/tools/gen_imports.py --libs /tmp/mc2bp-libs
#    没有 pyelftools 时改用：
# python3 tools/needed_from_so.py /tmp/mc2bp-libs

# 3) 生成 source/imports.c
python3 runtime/tools/gen_imports.py

# 4) 只校验（CI 用）
python3 runtime/tools/gen_imports.py --check
```

期望的 stderr 输出形状：

```text
0 gl* imports left to the GL layer
330 imports: 3xx bound (2xx shims, 3x passthrough), 2 weak->NULL, 0 MISSING
wrote source/imports.c
```

出现 `MISSING: …` 就**不要**继续：要么给这些符号补 `b_` shim（新文件写 `b_<name>()`，文本扫描器就会认），要么在 `imports.cfg` 里加 `PASSTHROUGH`（确认 ABI 一致），要么在 `WEAK_NULL` 里写明理由。
反过来，`imports.cfg` 里写了但本作没导入的 `PASSTHROUGH` 项会打印 `note: … not imported by this build`（只是提示，不影响生成）——照抄别的 port 的名单时按提示删减即可。

增量维护：只改了 `source/` 里的 shim 或 runtime 升级了，重跑第 3 步即可（`--check` 可以确认没有漂移）。**不要手改 `source/imports.c`**：旧版 `imports.c` 自己定义 `dcr_import_lookup`，和 `imports_lookup.c` 会重复定义。

## 3.6 某个符号缺失会发生什么

| 情况 | 发生时机 | 表现 |
| --- | --- | --- |
| 生成期 `MISSING`（强导入无实现） | `gen_imports.py` | 非零退出、不写文件；表不完整 |
| 生成期弱导入无实现 | 同上 | 不出行 → 运行时绑 NULL；模块自己判空（这是 bionic 的语义） |
| 运行时强导入未绑（taint=1） | 首次调用 | 在 `r_offset` 上加一层的地址 fault：crash.log 的 `pc` 落在调用点附近，`where()` 能给出模块名 |
| 运行时弱导入未绑 | 首次使用 | 读到 NULL；若模块不判空 → 空指针 fault |
| `gl[A-Z]*` 未在 GL 层 | 查表时 | `dcr_gl_lookup` 返回 0；`gl_mesa.c` 的 `RT_GL_CHECK` 会记日志 |
| `port_imports` 里的项 | 优先于 `dcr_imports` | 可以给单个函数换实现（例如包一层计时） |

---

# 4. 移植层 hook 点

## 4.1 总览：必需 / 可选 / 可覆盖

**必需（运行时的 `main.c` 直接引用，缺了链接失败）**

| 符号 | 头文件 | 签名 |
| --- | --- | --- |
| `port_load` | `rt_boot.h` | `int port_load(const char *apk)` |
| `port_run` | `rt_boot.h` | `void port_run(void)` |
| `dcr_config_load` | （`main.c` 里 extern 声明） | `void dcr_config_load(void)` |
| `jni_method_defs[]`、`jni_field_defs[]`、`jni_class_supers[][2]`、`jni_missing_classes[]` | `jni.h` | 四张表，`{}` 结尾哨兵 |
| `dcr_imports[]`、`dcr_imports_count` | `imports.h` | 生成物 |
| `port_setup_plan` | `dcr_setup.h` | `const RtSetupPlan`（弱引用；不给则只做 classes.txt） |

**按功能启用时才必需**

| 符号 | 何时必需 |
| --- | --- |
| `uint64_t dcr_boot_frames(void)` | 一旦有人调用 `dcr_watchdog_start()`（`watchdog.h`，**无弱默认**）。注：现有 port 都没调，`--gc-sections` 把 `watchdog.o` 整段丢掉所以能链过；一旦启用看门狗必须实现，最简 `{ return dcr_gl_frames(); }` |
| `port_jni_invoke` | 想自己接管 Java 调用（推荐） |
| `port_focus_lost/gaining/gained`、`port_process_frozen`、`port_watchdog_hold` | HOME/睡眠处理（弱默认空/0） |

**可覆盖的运行时弱函数（写强定义即可，不必拷文件）**：`port_gl_wrap`、`port_gl_before_swap`、`port_gl_after_swap`、`port_cpu_boost_set`、`port_perf_clocks`、`port_boost_snapshot`、`port_boost_format`、`port_audio_selftest`、`port_import_interpose`、`port_exception_hook`、`port_code_region`、`port_code_flush`、`cs_mmap/cs_munmap/cs_mprotect/cs_write/cs_rw_alias/g_cs_armed`、`port_net_*`、`port_thread_tag_*`、`port_gc_signal`、`port_on_fatal_signal`、`port_prof_begin/end`、`port_path_fixup`、`dcr_path_traced`、`port_report_boot`、`port_before_update`、`port_after_apk_find`、`port_apk_help`、`port_apk_roles`、`port_setup_progress_draw`、`port_setup_lib_override`、`port_config_new_file`、`port_watchdog_emulator_report`、`port_launcher_*`（launcher 侧）、`dcr_cwd`。

## 4.2 JNI 应答

**运行时提供**（`jni_core.c` + `jni.h`）：完整对象模型（JClass/JObj/JMethod/JField、引用计数、字符串、数组、字段存储、类层次 `jni_class_supers`、未处理方法的一次性日志）。**没有 Java**。API：

```c
void jni_init(void);
extern void *g_jni_env;  extern void *g_jni_vm;   extern int g_jni_log;  /* jni_init 从 rt_config()->log_jni 设 */
JClass *jni_class(const char *name);       /* "com/foo/Bar$Baz"，interned，永不 NULL */
JObj   *jni_new(const char *cls);          /* refs=1 */
JObj   *jni_singleton(const char *cls);    /* immortal，每类一个 */
JObj   *jni_str(const char *utf);          JObj *jni_str_fmt(const char *fmt, ...);
JObj   *jni_array(char elem, jsize len);   /* 'L' 或 ZBCSIJFD */
const char *jni_utf(const void *jstring);  int jni_is(const void *obj, const char *cls);
JObj   *jni_retain(JObj*); void jni_release(JObj*); void jni_throw(const char *cls, const char *msg);
JMethod *jni_method(JClass*, const char *name, const char *sig, int is_static);
JMethod *jni_method_best(...);             /* 同名同参数个数即可（C# 的查询方式） */
JField  *jni_field(JClass*, const char *name, const char *sig, int is_static);
jvalue jni_call(JObj *self, JMethod *m, const jvalue *args);
void jni_set_field(JObj *o, const char *name, jvalue val, int is_object);
jvalue jni_get_field(JObj *o, const char *name);
void *jni_native(const char *cls, const char *name);   /* RegisterNatives 捕获的原函数 */
int jni_live_objects(void);                 /* 泄漏会增长 */
void jni_exception_report(const char *where);
/* 常量 handler：jni_h_void/false/true/zero/minus1/null/empty_string/self，宏 JNI_H_DECL(fn) */
/* jvalue 辅助：jv_i/jv_z/jv_j/jv_f/jv_d/jv_l/jv_none */
```

**port 的表**：

```c
typedef jvalue (*JMethodFn)(JObj *self, const jvalue *args, const JMethod *m);
typedef jvalue (*JFieldFn)(JObj *self, const JField *f);
typedef struct { const char *cls, *name, *sig; JMethodFn fn; } JMethodDef;   /* name==NULL: 该类所有方法；sig==NULL: 任意签名 */
typedef struct { const char *cls, *name; JFieldFn get; jint ival; const char *sval; } JFieldDef;
extern const JMethodDef jni_method_defs[];
extern const JFieldDef  jni_field_defs[];
extern const char *const jni_class_supers[][2];    /* {sub, super}, 以 {NULL,NULL} 结尾 */
extern const char *const jni_missing_classes[];    /* 没有 classes.txt 时的回退 */
```

**port 的钩子**（推荐做法，mc3_nx 就是这条路）：

```c
int port_jni_invoke(JObj *self, JMethod *m, const jvalue *args, jvalue *out);
/* 每次经 method id 的调用都会先进来；返回 1 表示已处理并写好 *out；0 继续走表。*/
```

`m` 里可读：`m->cls->name`、`m->name`、`m->sig`、`m->ret`（`V Z B C S I J F D L [`）、`m->is_static`、`m->warned`、`m->def`。

**mc3_nx 的真实用法**（`source/mc3_jni.c`，name-only 表 + 按返回类型兜底）：

```c
typedef struct { const char *name; const char *cls; JMethodFn fn; } Mc3Method;
#define AT "android/media/AudioTrack"
static const Mc3Method k_methods[] = {
    {"getSDFolder", NULL, h_sd_folder},                       /* 字符串 */
    {"isXperiaPlay", NULL, jni_h_true}, {"mustSwapButtons", NULL, jni_h_false},
    {"<init>", AT, h_audiotrack_init}, {"write", AT, h_audiotrack_write},
    {"play", AT, h_audio_play}, {"pause", AT, h_audio_pause},
    {"Exit", NULL, h_exit}, …
};
int port_jni_invoke(JObj *self, JMethod *m, const jvalue *args, jvalue *out) {
  for (unsigned i = 0; i < NMETHODS; i++) { /* strcmp(e->name, m->name) + 可选类检查 */
    if (... ) { *out = k_methods[i].fn(self, args, m); return 1; }
  }
  /* 未处理的 String getter：返回 immortal ""（引擎 DeleteLocalRef 会释放普通串，见下） */
  const char *r = strchr(m->sig, ')');
  if (r && !strcmp(r + 1, "Ljava/lang/String;")) { *out = ret_str(""); return 1; }
  return 0;
}
const JMethodDef jni_method_defs[] = {{NULL, NULL, NULL, NULL}};
const JFieldDef jni_field_defs[] = { {"android/os/Build$VERSION","SDK_INT",NULL,19,NULL}, {NULL,NULL,NULL,0,NULL} };
const char *const jni_class_supers[][2] = {{NULL, NULL}};
const char *const jni_missing_classes[] = {NULL};
```

**坑（务必照做）**：引擎的写法是 `chars = GetStringUTFChars(s); DeleteLocalRef(s); …用 chars…`。运行时的 `GetStringUTFChars` 返回字符串自己的缓冲区，`DeleteLocalRef` 立即释放 → 必须在自己的 handler 里返回**永生字符串**（`o->immortal = 1` + 一张 `strdup` 缓存表，即上面的 `ret_str()`）。

**字段**：`SetXxxField`/`SetStaticXxxField` 现在会被存下来（`JFieldVal`），`GetXxxField` 在没有 `JFieldDef` 时读回存的值；`jni_set_field()` 让 port 自己造对象（Intent、MotionRange）。

## 4.3 EGL / GL

**选择**：`DCR_GL_MESA`（runtime.mk 按 `portlibs32/lib/libEGL.a` 自动定，也可 `./build.sh DCR_GL_MESA=0` 强制）。1 → `gl_mesa.c`（Mesa/nouveau，真渲染）；0 → `gl_null.c`（正确语义的 null 驱动，不画东西，用来在模拟器里跑通引擎）。

**统一接口（`gl_layer.h`）**：

```c
uintptr_t dcr_gl_lookup(const char *name);     /* gl*/egl* 名字 → 地址，0=没有 */
uint32_t  dcr_gl_frames(void);                 /* 已呈现帧数 */
extern void (*dcr_frame_hook)(void);           /* 每帧呈现后（两种渲染器都调） */
extern void (*dcr_present_hook)(void);         /* 呈现前（仅 mesa） */
int  dcr_gl_selftest(void);                    /* EGL+GLSL+读回，1=通过 */
void dcr_gl_request_capture(void);             /* <root>/capture-NNN.bmp */
void dcr_gl_request_capture_named(const char *name);  /* <root>/test/<name>.bmp */
void dcr_gl_capture_now(void);                 /* 当前后台缓冲，立刻 */
int  rt_egl_start_glthread(void *display, void *context);   /* Mesa glthread；旧名 b_egl_start_glthread */

/* 弱回调（仅 mesa） */
uintptr_t port_gl_wrap(const char *name, uintptr_t real);  /* 包一层；返回 0 用 real */
void port_gl_before_swap(void);                           /* 交给驱动前 */
void port_gl_after_swap(uint32_t frame);                  /* 返回后，早于 boost 的帧结束 */
```

**引擎要的 `b_egl*` 入口**（`gl_mesa.c`/`gl_null.c` 同名提供，两条渲染器都有，所以 port 代码在两种构建下都能编）：`b_eglGetDisplay`、`b_eglInitialize`、`b_eglGetError`、`b_eglChooseConfig`、`b_eglCreateWindowSurface`、`b_eglCreateContext`、`b_eglMakeCurrent`、`b_eglSwapInterval`、`b_eglSwapBuffers`，以及 `dcr_window_size/set_size/prepare`（`rt_window.h`）和 `nwindowGetDefault()`。

**谁建上下文**：看引擎的 `DT_NEEDED`。
* 依赖 `libEGL.so` 的引擎自己建 —— port 什么都不用做；
* 只依赖 `libGLESv2.so`/`libGLESv1_CM.so`（Java 的 GLSurfaceView 建上下文）→ **port 必须建**，做法见 `repo/mc3_nx/source/mc3_gl.c`：

```c
int mc3_gl_init(void) {
  s_dpy = b_eglGetDisplay(NULL);
  if (!s_dpy || !b_eglInitialize(s_dpy, NULL, NULL)) return -1;
  static const EGLint cfg_attrs[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
      EGL_RED_SIZE,8, EGL_GREEN_SIZE,8, EGL_BLUE_SIZE,8, EGL_ALPHA_SIZE,8, EGL_DEPTH_SIZE,24, EGL_STENCIL_SIZE,8, EGL_NONE };
  if (!b_eglChooseConfig(s_dpy, cfg_attrs, &cfg, 1, &n) || n < 1) return -1;
  s_surf = b_eglCreateWindowSurface(s_dpy, cfg, nwindowGetDefault(), NULL);
  static const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  s_ctx = b_eglCreateContext(s_dpy, cfg, NULL, ctx_attrs);
  if (!s_ctx || !b_eglMakeCurrent(s_dpy, s_surf, s_surf, s_ctx)) return -1;
  mc3_gl_set_interval(g_mc3_cfg.fps60 ? 1 : 2);
  return 0;
}
```

**相关设置**（默认值在 `gl_mesa.c` / `dcr_boost.c` / `gl_blit.c`）：

| 设置 | 默认 | 含义 |
| --- | --- | --- |
| `RT_GL_SWAP_ENDS_FRAME` | `1` | 1：`eglSwapBuffers` 内部 `dcr_boost_frame_end(g_frames)` + `dcr_boost_frame_begin()`；0：port 自己在帧循环里 bracket |
| `RT_CAPTURE_TRIES` | `30` | 模拟器下跳过全黑回读的帧数上限，最后一帧仍保存 |
| `RT_GL_CHECK` | `0` | 包 `glTexImage2D/glCompressedTexImage2D/glRenderbufferStorage/glFramebufferTexture2D/glFramebufferRenderbuffer/glCheckFramebufferStatus`，记录 GL 错误与不完整 FBO（前 64 次）；`.dump_textures` 在游戏文件夹 dump ≥1024×1024 的压缩上传 |
| `RT_GL_BLIT` | `0` | 编译 `gl_blit.c`（GLES1 叠加绘制） |
| `RT_MAIN_THREAD_NAME` | `"main"` | `[frame]`/`[cpu]` 行里的主线程名 |

**帧循环里的 boost**（`dcr_boost.h`）：`dcr_boost_frame_begin()` / `dcr_boost_frame_end(frame)` / `dcr_boost_poll()` / `dcr_boost_idle()`；启动期 `dcr_boost_launch_begin()`（`main.c` 已调，除非 `RT_BOOST_AT_BOOT=0`）/ `dcr_boost_first_picture()` / `dcr_launch_ready()` / `dcr_boost_launch_tick()`；`dcr_boost_hold(1/0)`。
**注意**：长帧 boost 由 `dcr_boost_poll()` 触发，而它只被 `RT_BOOST_WATCH_THREAD=1` 的看护线程或 port 自己调用 —— 想让"超 50ms 的帧"提速，必须设 `RT_BOOST_WATCH_THREAD 1` 或在循环里调 `dcr_boost_poll()`。若 `RT_GL_SWAP_ENDS_FRAME=1`（默认），**不要**再在循环里 begin/end（mc3_nx 两处都调；第二次 `frame_end` 因 `s_frame_start==0` 直接空转，无害但无意义）。

## 4.4 音频

**接口（`rt_audout.h`）**：设备固定 48 kHz、立体声、s16；缓冲 `RT_AUDOUT_FRAMES` 帧（4 B/帧），三重缓冲。

```c
int      rt_audout_open(void);                  /* 0 / -1（已开则直接 0） */
unsigned rt_audout_rate(void);                  /* 48000（未开时也是） */
int      rt_audout_submit(const int16_t *frames);/* 队列满时阻塞：0=入队，-1=丢弃 */
void     rt_audout_cancel(int on);               /* 1: 等待中的 submit 立刻返回 -1（退出/暂停时用） */
void     rt_audout_close(void);                  /* 停止并释放，可再 open */
void     rt_audout_selftest(void);               /* 启动时两缓冲静音回环，失败会记日志 */
typedef struct { unsigned long submits, underruns, append_fails, dropped; } RtAudoutStats;
void rt_audout_stats(RtAudoutStats *out);

typedef void (*rt_audout_fill_fn)(int16_t *out, int frames, void *ud);
int  rt_audout_pump_start(rt_audout_fill_fn fill, void *ud, int prio, int core); /* 0/-1 */
void rt_audout_pause(int paused);
void rt_audout_pump_stop(void);
unsigned long rt_audout_pump_blocks(void);

void port_audio_selftest(void);   /* 弱；默认 rt_audout_selftest；main() 在 port_run 前调用 */
```

* `RT_AUDOUT_FRAMES`（默认 `1024`，= 约 64 ms 前瞻；flappy 用 512）。
* 一个线程 submit（内部不是线程安全的）；`rt_audout_submit` 的阻塞**就是**节拍器。
* `RT_OPENSLES`（默认 0）：1 → `opensles.c` 在 rt_audout 上实现 OpenSL ES（`slCreateEngine` 等 5 个 `SL_IID_*`）；0 → `slCreateEngine` 拒绝，引擎回退到 Java `AudioTrack` 路径（**Gameloft GLF 引擎就是这条路，MC2BP 保持 0**）。

**`opensles.c` 的对外面**（`RT_OPENSLES=1` 时才有实现；整文件在 `#if RT_OPENSLES` 内）：

```c
SLresult b_slCreateEngine(const void **out, SLuint32 nopts, const void *opts, SLuint32 n,
                          const void *ids, const void *req, void *itf);   /* 引擎入口 */
/* SL_IID_* 导入的真身（指针指向 GUID）：b_SL_IID_ENGINE / _PLAY / _BUFFERQUEUE /
   _ANDROIDSIMPLEBUFFERQUEUE / _RECORD / _ANDROIDCONFIGURATION */
/* 手写音频路径时可直接用的包装： */
int      dcr_audio_out_open(void);                 /* = rt_audout_open() */
unsigned dcr_audio_out_rate(void);                 /* = rt_audout_rate() */
void     dcr_audio_out_submit(const int16_t *frames); /* = rt_audout_submit() */
void     dcr_audio_selftest(void);                 /* = rt_audout_selftest() */
uint32_t dcr_audio_writes(void);                   /* 已提交次数（可直接当看门狗计数器） */
void     dcr_audio_pause(int paused);              /* rt_audout_cancel(1/0) 语义的暂停 */
void     dcr_audio_close(void);                    /* 关闭时 rt_audout_cancel(1)，唤醒等待中的音频线程 */
```

若本作走 OpenSL ES：`RT_OPENSLES 1` + `RT_AUDOUT_FRAMES` 按引擎的缓冲需求调；`dcr_audio_writes` 建议注册进看门狗：`rt_watchdog_add_counter("audio writes", dcr_audio_writes);`（在 `dcr_watchdog_start()` 之后）。

**AudioTrack 参数怎么设**（JNI 侧，照 `mc3_jni.c`）：在 `AudioTrack` 的 `<init>` handler 里把参数存进 `self->v[]`，`write` 时再取出来交给 port 的重采样器：

```c
/* AudioTrack(int streamType, int sampleRateInHz, int channelConfig, int audioFormat,
              int bufferSizeInBytes, int mode) —— 常量：CHANNEL_OUT_MONO=4, STEREO=12, ENCODING_PCM_16BIT=2 */
static JNI_H_DECL(h_audiotrack_init) {
  int rate = a ? a[1].i : 44100, chcfg = a ? a[2].i : 12, fmt = a ? a[3].i : 2;
  if (self) { self->v[0] = rate; self->v[1] = chcfg == 4 ? 1 : 2; self->v[2] = fmt; }
  return jv_none();
}
static JNI_H_DECL(h_audiotrack_write) {          /* write(short[] audioData, int off, int size) */
  JObj *arr = a[0].l; jint off = a[1].i, len = a[2].i;
  if (!arr || arr->kind != JK_ARRAY || len <= 0 || off + len > arr->a.len) return jv_i(0);
  int rate = self ? (int)self->v[0] : 44100, chans = self && self->v[1] ? (int)self->v[1] : 2;
  const int16_t *s = (const int16_t *)arr->a.data + off;      /* arr->a.elem=='S' 时；'B' 则按字节 */
  mc3_audio_write(s, len / chans, chans, rate);               /* 线性重采样 → rt_audout_submit */
  return jv_i(len);                                            /* 必须返回 len，引擎靠返回值推进 */
}
{"getMinBufferSize", AT, h_audio_min_buffer},   /* 4096 */
{"getNativeOutputSampleRate", AT, h_audio_rate},/* 44100 */
{"play", AT, h_audio_play}, {"pause", AT, h_audio_pause}, {"stop", AT, h_audio_pause},
```

port 侧写法（`mc3_audio.c` 的核心）：维护 `int16_t g_block[RT_AUDOUT_FRAMES*2]`、16.16 定点相位 `g_pos` 与上一块的最后一帧 `g_prev[2]`，写满一块就 `rt_audout_submit(g_block)`；暂停/被视频占用时用 `svcSleepThread(frames*1e9/rate)` **照样耗掉时间**（否则引擎的 mixer 线程会空转）。退出前 `rt_audout_cancel(1)`。

## 4.5 输入

**运行时接口（`rt_pad.h`）**：

```c
#define RT_PAD_HANDHELD 8
#define RT_PAD_SLOTS    9
#ifndef RT_PAD_MAX_PLAYERS
#define RT_PAD_MAX_PLAYERS 8      /* 建议每个 port 显式设 */
#endif

Result rt_pad_setup(int max_players, int handheld);  /* padConfigureInput + hid 命令 102（u32 列表） */
void   rt_pad_slot(PadState *pad, int slot);         /* 一个槽单独读（padInitializeWithMask） */
HidNpadIdType rt_pad_slot_id(int slot);
int    rt_pad_is_single(u64 style);                  /* 单只 Joy-Con，横握 */
u64    rt_pad_single_buttons(u64 style, u64 buttons);/* 横握时把按键按横握语义重映射 */
void   rt_pad_sideways(u64 style, float *x, float *y);
u64    rt_pad_read(PadState *pad, float sticks[4]);  /* 返回按键；sticks = 左x,左y,右x,右y，-1..1，y 向上 */
const char *rt_pad_style_name(u64 style);            /* "Pro Controller" / "Joy-Cons, attached" / "none"(0) … */
```

`rt_pad_setup(n, handheld)` = `padConfigureInput(n, HidNpadStyleSet_NpadStandard)`（`handheld==0` 时去掉 Handheld 风格）+ hid 命令 102 的 `{0,1,…,n-1,0x20}` 列表，结果会记日志。`RT_PAD_MAX_PLAYERS` 影响 `rt_pad_setup(0, …)`。

**按键常量**：libnx 的 `HidNpadButton_*`（`A/B/X/Y/L/R/ZL/ZR/Plus/Minus/StickL/StickR/Up/Down/Left/Right/LeftSL/LeftSR/RightSL/RightSR`）。port 把它映射成**游戏自己的按键码**（Gameloft GLF 用 Android key code，见 `mc3_input.c` 的 `enum`）：

| Android key code | 值 | | Android key code | 值 |
| --- | --- | --- | --- | --- |
| `AK_BACK` | 4 | | `AK_BUTTON_L1` | 102 |
| `AK_DPAD_UP` | 19 | | `AK_BUTTON_R1` | 103 |
| `AK_DPAD_DOWN` | 20 | | `AK_BUTTON_START` | 108 |
| `AK_DPAD_LEFT` | 21 | | `AK_BUTTON_SELECT` | 109 |
| `AK_DPAD_RIGHT` | 22 | | `AK_MOVE_END` | 123 |
| `AK_DPAD_CENTER` | 23 | | `AK_BUTTON_X` / `AK_BUTTON_Y` | 99 / 100 |

**注入方式**：引擎导出 `Java_..._GL2JNILib_keyboardEvent(env, cls, key, down)`、`..._touchEvent(env, cls, action, x, y, id)`、`..._nativeSetTouchPadDTLeft/nativeSetTouchPadDT(env, cls, float x, float y, int pointer)`。用 `so_try_find_addr_rx(&mod, "…")` 取地址后直接调用（`mc3_input.c:111-115`）。摇杆要"按住时每帧喂一次值，松开后连喂两帧 (0,0)"（引擎靠这个停）。

**触摸**：`hidInitializeTouchScreen()`，读 `HidTouchScreenState`，转成引擎的 touch 坐标（`mc3_input.c` 的后半段）。

## 4.6 文件系统

**路径约定（`dcr_path.c`，顺序即语义）**：

| Android 路径 | 映射到 |
| --- | --- |
| `file://…`、`jar:file://…base.apk!/assets/…` | 先剥前缀；`!/` 之后当 `/assets/…` |
| `<root>/…`（含或不含 `sdmc:`） | 已经是我们自己的路径 |
| `/assets/…`、`assets/…`、`./assets/…` | `<root>/assets/…` |
| 相对路径 | 相对 `dcr_cwd()`（游戏 chdir 的目录，起始 `/data/data/<pkg>/files`）再走一遍规则（`RT_PATH_CWD_RELATIVE`，默认 1） |
| `/data/data/<pkg>/…`、`/data/user/0/<pkg>/…` | `<root>/data/…` |
| `<shared>/Android/data/<pkg>/…` | `<root>/external/…` |
| `<shared>/Android/obb/<pkg>/…` | `<root>/obb/…` |
| `<shared>/<name>/…`（`RT_PATH_SD_SUBDIRS` 里的 name） | `<root>/<name>/…` |
| `<shared>/…`（其他） | `<root>/sdcard/…`（`RT_PATH_SDCARD_DIR`；**绝不**落到 SD 根） |
| `/data/app/<pkg>-1/lib/arm/libfoo.so` | `<root>/libfoo.so` |
| `/data/app/<pkg>-1/base.apk` | `dcr_apk_path()`（玩家自己的 APK，任意文件名） |
| 其余 | 原样返回，最后经 `port_path_fixup()` |

`<shared>` = `/storage/emulated/0`、`/storage/emulated/legacy`、`/storage/sdcard0`、`/sdcard`、`/mnt/sdcard`、`/mnt/extSdCard`。

**API（`dcr_path.h`）**：

```c
#define DCR_PATH_MAX 768
const char *dcr_translate_path(const char *path, char *out, size_t cap); /* 无规则时返回 path 本身 */
void        dcr_path_prepare_dirs(void);      /* mkdir -p: data, data/files, data/cache, data/shared_prefs,
                                                 external, external/files, external/cache + RT_PATH_EXTRA_DIRS */
const char *dcr_game_root(void);   void dcr_set_game_root(const char *);
const char *dcr_data_dir(void);    /* <root>/data */
const char *dcr_apk_path(void);    void dcr_set_apk_path(const char *);
const char *dcr_cwd(void);         /* 游戏 chdir 的目录（bionic_io.c 强定义） */
int         dcr_path_traced(const char *p);   /* 弱：值得记日志的路径（默认 .apk 或 RT_PATH_TRACE_EXTRA） */
const char *port_path_fixup(const char *real, char *out, size_t cap);  /* 弱回调，最后一道 */
#define DCR_PKG_NAME        PORT_PACKAGE
#define DCR_ANDROID_FILES   "/data/data/" DCR_PKG_NAME "/files"
#define DCR_ANDROID_CACHE   "/data/data/" DCR_PKG_NAME "/cache"
#define DCR_ANDROID_EXT_FILES "/storage/emulated/0/Android/data/" DCR_PKG_NAME "/files"
#define DCR_ANDROID_APK     "/data/app/" DCR_PKG_NAME "-1/base.apk"
```

**APK 的 RAM 缓存（`dcr_apkcache.h`）**：`dcr_apkcache_set_path(apk)`（`main.c` 在 `RT_APK_CACHE=1` 时调用）、`dcr_apkcache_is_apk/read/size/report`；只读 `fopen` 走它。上限 `RT_APKCACHE_MAX_BLOCKS`(1024) / `RT_APKCACHE_KEEP_FREE`(256 MB)。

**目录缓存**：`dcr_dircache.c`，`RT_DIRCACHE`（默认 1）控制是否回答 miss；作用域在第一次调用时按 `dcr_data_dir()` 固定 → **`dcr_set_game_root()` 必须在任何文件操作之前**。

**游戏文件夹布局（照 mc3_nx README）**：

```text
sdmc:/switch/<PORT_NAME>/
├── <PORT_NAME>.nro          launcher（含 32 位程序）
├── game.apk (任意名)         玩家的 APK
├── obb/                     扩展文件（引擎按 zip 原地读）
├── <lib>.so                 setup 从 APK 解出来的原生库
├── classes.txt              setup 生成的 Java 类名单
├── config.ini               rt_cfg
├── debug.log / debug.prev.log / crash.log
├── data/                    /data/data/<pkg>
├── external/                /sdcard/Android/data/<pkg>
└── sdcard/                  其他共享存储
```

## 4.7 applet 生命周期

**接口（`rt_applet.h`）**：

```c
void rt_applet_start(void);   /* 打开 SuspendHomeSleepNotify + appletHook；main() 已调，重复调用是 no-op */
void rt_applet_poll(void);    /* 每帧一次，在跑 appletMainLoop() 的线程上；第一次调用同时告诉看门狗"帧循环已开始" */
void rt_applet_stop(void);    /* 解 hook；若上次告知过游戏"失焦"则恢复时钟；此后不再报挂起 */
int  rt_focused(void);        /* 上次告诉游戏的焦点 */
int  rt_exit_requested(void); /* 系统要求关闭（HOME→Close、关机）或端口调了 rt_request_exit() */
void rt_request_exit(void);
void dcr_applet_busy(int on); /* 系统界面（软键盘、手柄 applet、选人）占着线程：1 前 0 后 */
int  dcr_applet_is_busy(void);
int  dcr_boot_in_focus(void); /* 看门狗用：帧循环在跑 && 聚焦 && !exit && !busy && !port_watchdog_hold() */

/* 弱回调 */
void port_focus_lost(void);                 /* 先调它，然后运行时 flush 日志环 + dcr_time_suspend() */
void port_focus_gaining(void);              /* 在 dcr_time_resume() 之前 */
void port_focus_gained(void);               /* 在之后：恢复游戏与声音 */
void port_process_frozen(unsigned count);   /* dcr_time_freezes() 变了（冻结次数） */
int  port_watchdog_hold(void);              /* 1=故意不出帧（在 applet 上暂停）；看门狗线程调用 */
```

**帧循环模板（必须照这个形状）**：

```c
while (!rt_exit_requested() && appletMainLoop()) {
  rt_applet_poll();
  if (!rt_focused()) { svcSleepThread(50000000LL); continue; }
  /* …一帧：输入 → 引擎 step → 交换… */
}
rt_applet_stop();
```

相关设置：`RT_WATCHDOG_BOOT`（默认 0；1=帧循环开始前也允许报挂起）、`RT_WATCHDOG_PRIO`（0x2B）、`RT_WATCHDOG_CORE`（-2）。看门狗用 `dcr_boot_frames()` 作为"帧在推进"的证据。

## 4.8 其它回调一览（签名 + 出处）

| 回调 | 声明处 | 默认 | 用途 |
| --- | --- | --- | --- |
| `void port_report_boot(void)` | `rt_boot.h` | 空 | 启动日志里多加几行（mc3 无，dcr 打印重定位诊断） |
| `void port_before_update(void)` | `rt_boot.h` | 空 | NRO 自更新之前（a8r：新 zip → 先回 launcher） |
| `int port_after_apk_find(void)` | `rt_boot.h` | 0 | APK 搜索后返回 1 = 有新文件，再搜一次（pvz：从 NRO 取英文包） |
| `const char *port_apk_help(void)` | `rt_boot.h` | 通用文案 | 各种"没 APK/OBB"错误屏里的说明（mc3 覆盖它给出两个 OBB 的文件名） |
| `const RtApkRole *port_apk_roles(int *count)` | `rt_boot.h` | `PORT_APK_ROLES` | APK 角色表（launcher 与 32 位程序共用同一张） |
| `const char *port_path_fixup(const char *, char *, size_t)` | `dcr_path.h` | 原样 | 路径最后一道改写 |
| `int dcr_path_traced(const char *)` | `dcr_path.h` | `.apk`/`RT_PATH_TRACE_EXTRA` | 哪些路径记日志（mc3：`[debug] trace_files` 打开时全记） |
| `void dcr_config_load(void)` | `main.c` extern | **必需** | 见 2.2 |
| `void port_audio_selftest(void)` | `rt_audout.h` | `rt_audout_selftest()` | 启动自检 |
| `void port_setup_progress_draw(const char *, int)` | `dcr_setup.h` | 控制台进度 | 自己画进度条 |
| `int port_setup_lib_override(const char *lib, unsigned long apk_crc, RtSetupCtx *ctx)` | `dcr_setup.h` | 0 | 这个库由 port 自己提供（pvz 内置 mod） |
| `void port_config_new_file(void)` | `rt_cfg.h` | 空 | 首次写 config.ini 前搬旧 flag 文件 |
| `void port_watchdog_emulator_report(unsigned secs)` | `watchdog.h` | 空 | 模拟器下每次挂起报告前 dump |
| `void *port_import_interpose(const char *sym, void *real)` | `so_util.h` | `real` | 模块间导入/dlsym 结果拦截（dcr 的 icall hook） |
| `int port_exception_hook(uint32_t type, ThreadExceptionInfo32 *, ThreadExceptionFrame32 *)` | `exc_handler.h` | 0 | 崩溃前先跑：1=已处理并恢复 |
| `const char *port_code_region(uint32_t addr)` | `exc_handler.h` | NULL | 给"运行期生成的代码"起名（mc3 的 SWP stub 池就靠它） |
| `int port_code_flush(void *code, size_t size)` | `code_flush.h` | 0 | 1=port 自己完成了 cache flush |
| `void *cs_mmap(size_t, int prot, const void *caller)`、`int cs_munmap(void*,size_t)`、`int cs_mprotect(void*,size_t,int,const void*)`、`int cs_write(void*,const void*,size_t,int c,int kind)`、`void *cs_rw_alias(void *addr, size_t len)`、`volatile int g_cs_armed` | `codespace.h` | 见头文件 | 运行期写代码（JIT/trampoline）的总闸 |
| `int port_net_owns(int fd)`、`port_net_close`、`port_net_fcntl(int,int,long)`、`port_net_ioctl(int,unsigned long,void*)`、`short port_net_ready(int fd, short events)`、`int port_net_socket(int domain,int type,int proto)`、`int port_net_bind(int,const void*,unsigned)`、`ssize_t port_net_sendto(int,const void*,size_t,int,const void*,unsigned)`、`ssize_t port_net_recvfrom(int,void*,size_t,int,void*,unsigned*)` | `dcr_net.h` | 不持有任何 fd / 运行时构造离线 socket | 真实 socket（运行时 socket 默认离线：能建、能关、连不上） |
| `uintptr_t port_thread_tag_for_new(void)`、`void port_thread_tag_enter(uintptr_t)` | `bionic_pthread.h` | 0/空 | 新线程继承"引擎上下文" |
| `int port_gc_signal(BThread*, int)`、`void port_on_fatal_signal(int, BThread*)` | `bionic_pthread.h` | 0/空 | GC/致命信号 |
| `uint64_t port_prof_begin(void)`、`void port_prof_end(int, uint64_t, uint64_t)` | `bionic.h` | 0/空 | 性能统计 |
| `int port_cpu_boost_set(int on)`、`void port_perf_clocks(void)`、`void port_boost_snapshot(void)`、`int port_boost_format(char*,size_t,int)` | `dcr_boost.h` | -1/空 | 自己管 CPU 频率 |
| `uint64_t dcr_boot_frames(void)` | `watchdog.h` | **无默认** | 看门狗要的帧数 |
| `port_launcher_prepare/check/apk_note/apk_help/instructions` | `launcher/source/launcher.h` | 空 | 64 位 launcher 侧的钩子 |

---

# 5. 启动流程

## 5.1 三个二进制

```text
<PORT_NAME>.nro (64 位, devkitA64+libnx)        玩家下载/放进 /switch/<PORT_NAME>/
   romfs: /<PORT_PAYLOAD>.nsp  /<PORT_PAYLOAD>.build  [romfs_extras.sh 加的其它文件]
        │  ① 玩家用 sphaira 为这个 NRO 做 forwarder（title id 0x05xx…），从 HOME 图标启动
        ▼
launcher 运行在 forwarder title 里
        │  ② 迁移旧文件夹、按角色表找 APK、跑 port_launcher_* 钩子
        │  ③ 读 romfs 的 .nsp → exefs_build_override(tid) → 写
        │      sdmc:/atmosphere/contents/<tid>/exefs.nsp
        │  ④ appletRestartProgram(NULL, 0)
        ▼
Atmosphère 用这个 exefs.nsp 启动该图标
        │
<PORT_PAYLOAD>.nsp = PFS0{ main (32 位 NSO), main.npdm(is_64_bit:false, address_space_type:0) }
        │  ⑤ 32 位程序启动：crt0 → __nx_dynamic(crt0_reloc) → libnx 堆/服务/窗口 → main()
        ▼
runtime/source/main.c 的 17 步 → port_load() → port_run()（构造器 + 游戏帧循环）
```

## 5.2 launcher（64 位）逐步（`runtime/launcher/source/main.c`）

1. `consoleInit`、`padConfigureInput(8, HidNpadStyleSet_NpadStandard)`、`padInitializeAny`、`romfsInit()`；
2. `launcher_header()`；读 `romfs:/<PORT_PAYLOAD>.build` → `build`（没有则 "missing"）；
3. `tid = svcGetInfo(InfoType_ProgramId, CUR_PROCESS_HANDLE)`；`in_05 = appletGetAppletType()==Application && exefs_is_forwarder_tid(tid)`；`forwarder = in_05 && fwd_is_mine(argv[0])`；
4. `rt_migrate_port("sdmc:" PORT_ROOT_PATH, build, argv[0], &mig)`（旧文件夹迁入；跑着的 NRO 不动）；`mkdir(GAME_DIR)`；
5. `port_launcher_prepare()`（弱，0=继续）；
6. `port_apk_roles()` + `rt_apk_find(GAME_DIR, roles, n, {NULL,NULL,adopt=1}, &apks)`（launcher 里 `env.manifest==NULL`：不查包名，因此"只按包名"的角色永远不会被 adopt）；
7. `port_launcher_check(status, help)`（弱，0=齐了）；
8. 不是本 NRO 的 forwarder → 打印说明，等 `+` 退出；
9. 缺 APK/缺文件 → 打印 `port_launcher_apk_help()` / `help`，等 `+`；
10. `install(tid)`：`read_file("romfs:/" PORT_NSP_NAME)` → `exefs_build_override(nsp, len, tid, &out, &out_len)`；若 `sdmc:/atmosphere/contents/<tid>/exefs.nsp` 已字节相同 → 报"装好了但 Atmosphere 还是起了 launcher，请升级 Atmosphere"；否则 `mkdir` 链 + 写 `.part` → `rename`；
11. `printf("Starting …")` / 进度屏 → `svcSleepThread(1.5 s)` → `romfsExit()` → `appletRestartProgram(NULL, 0)`（失败则 `fatal_error`）。

## 5.3 `dcr_exefs.h`（override 的构造，header-only，32 位与 64 位共用）

| 函数 | 作用 |
| --- | --- |
| `int exefs_count(const uint8_t *pfs, size_t len)` | 校验 `PFS0`，文件数 ≤ 64 |
| `int exefs_file(pfs,len,i,&name,&data,&size)` | 第 i 个条目 |
| `int exefs_find(pfs,len,want,&data,&size)` | 按名字找 |
| `int npdm_info(npdm,len,&pid,&is64)` | 读 `META`，`ACI0` 在 `+0x70`、`ACID` 在 `+0x78`；`*pid = ACI0+0x10`；`*is64 = npdm[0xC] & 1` |
| `int exefs_build_override(nsp,len,tid,&out,&out_len)` | 重建 PFS0（名字表 0x20 对齐），把 `main.npdm` 的 **`ACI0+0x10`** 改成 `tid`、**`ACID+0x210`** 与 **`ACID+0x218`** 改成 `tid`；要求原 NPDM 是 32 位 |
| `int exefs_is_forwarder_tid(uint64_t tid)` | `(tid >> 56) == 0x05`（sphaira forwarder；**永远不给真游戏/系统 title 写 override**） |

## 5.4 32 位程序的启动序列（`main.c` 的 17 步）

```text
 [crt0 / __nx_dynamic]  crt0_reloc.c：页 0 只有 .crt0 + .crt0.dcr；
                        .text/.rodata 里的 R_ARM_RELATIVE 通过"可写别名"打补丁
                        （MapProcessMemory 每块一次），绝不把代码页改成可写；
                        __dcr_reloc_path = 0/1/2 记录路径，boot 日志会打印
 [libnx]                __libnx_initheap（nx_init.c：夹到 heap region，留 RT_GFX_RESERVE_MB）
                        __appInit（sm/applet/hid/time/fs/sdmc + 默认窗口；失败记录不 abort）
 main():
  1 rt_boot_migrate()                 旧文件夹迁入（在写任何东西之前）
  2 mkdir(root, 0777)
  3 log_init(root)                    <root>/debug.log（上一份变 debug.prev.log）
  4 [RT_EMU_FIXUPS] dcr_emu_fix_self() 仅模拟器：本程序自身的 VCVT 等
  5 log_console_open()                开机控制台（空白，除非要求）
  6 dcr_report_boot()                 PORT_BANNER / 重定位路径 / 堆 / 各服务 rc
  7 rt_boot_migrate_report()
  8 rt_boot_check_title()             图标不属于本 NRO → 删 override 并重启
  9 chdir(root)
 10 dcr_config_load()                 ← port 的表（config.ini）
 11 [RT_BOOST_AT_BOOT] dcr_boost_launch_begin()
 12 [rt_config()->boot_log] log_console_show_text()
 13 dcr_time_init()
 14 dcr_path_prepare_dirs()
 15 rt_applet_start()
 16 port_before_update(); dcr_setup_update_from_nro()
 17 find_apks(root) → rt_boot_find_apks()（失败 fatal，文案用 port_apk_help()）
    port_after_apk_find() （1 → 再搜一次）
    apk = dcr_apk_path()
    [RT_APK_CACHE] dcr_apkcache_set_path(apk)
    dcr_manifest_load(apk)（读不到 → fatal）
    包名比较（[RT_PACKAGE_MISMATCH_FATAL] 致命 / 否则警告）
    日志 "[boot] the APK: …"
    dcr_self_process()（INVALID_HANDLE → fatal；加载器要用它映射代码）
    port_load(apk)  ← 非 0 = 安静退出
    dcr_sched_init()（主线程变成 guest：prio 59、核 0-2）
    port_audio_selftest(); dcr_pthread_selftest(); dcr_io_selftest()
    [DCR_GL_MESA && (模拟器 || gl_selftest)] dcr_gl_selftest()
    port_run()      ← 构造器 + 游戏循环
```

**`port_load(apk)` 应该做什么**（mc3_nx 顺序，直接照抄）：

```c
int port_load(const char *apk) {
  dcr_setup_from_apk(apk);                      /* 2.1 的 driver：解库 + classes.txt + 端口步骤 */
  /* 版本校验：用 .setup 里的 CRC（不必再读一遍 APK 条目） */
  unsigned long crc = 0, size = 0;
  if (rt_setup_stamp_get(MC3_LIB, &crc, &size) && (crc != MC3_LIB_CRC32 || size != MC3_LIB_SIZE))
    fatal_error("This APK's %s is not the one from …", MC3_LIB);
  char path[DCR_PATH_MAX];
  rt_root_path(path, sizeof path, MC3_LIB);
  if (so_load(&g_mc3_mod, path, NULL, PORT_SO_REGION_BYTES) != 0) fatal_error("Could not load %s.", path);
  so_relocate(&g_mc3_mod);
  so_resolve(&g_mc3_mod, NULL, 0, 1);
  so_fix_kuser_helpers(&g_mc3_mod);
  if (mc3_swp_fix(&g_mc3_mod) != 0) fatal_error("Could not rewrite %s's SWP instructions …", MC3_LIB);
  so_finalize(&g_mc3_mod);
  return 0;
}
```

**`port_run(void)` 应该做什么**：`jni_init()` → 每个模块 `so_execute_init_array()` → 用 `so_try_find_addr_rx()`/`need()` 取到 `JNI_OnLoad` 与引擎的 Java_* 入口（**按 Java activity 的真实顺序**调用：init → resize → 每帧 step）→ 建 EGL 上下文（必要时）→ 输入初始化 → 帧循环（4.7 模板 + 4.3 的 boost）→ 循环结束后 `rt_applet_stop()`、关音频、`log_flush_ring()`。

## 5.5 首次启动 vs 后续启动

| | 首次启动（or 新 APK/新 NRO） | 后续启动 |
| --- | --- | --- |
| launcher | 从 HOME 图标起，找 APK，`exefs_build_override` 写 `sdmc:/atmosphere/contents/<tid>/exefs.nsp`，`appletRestartProgram` | **不再运行**（Atmosphère 直接起 override 里的 32 位程序） |
| 32 位程序 | `dcr_setup_update_from_nro()` 发现图标指的 NRO build 更新 → 重写 override → `appletRestartProgram`（再来一次） | build 相同 → 直接返回 |
| setup | `dcr_setup_from_apk()`：解库、生成 `classes.txt`、跑 steps，进度屏可见 | `.setup` 的 crc/size 全对 → 什么都不做，不显示进度 |
| `config.ini` | 不存在 → 按表写一份（`port_config_new_file` 先跑） | 存在 → 读 + 迁移（`CfgMigrate`），缺的选项追加 |
| 迁移 | `rt_migrate_port()` 搬旧文件夹 | marker/空 → 直接返回 |
| watch | `rt_boot_check_title()` 检查图标属于本 NRO（首次写 `title_id.txt`） | 同 |

**自更新的判定**（`dcr_setup.c:826` `dcr_setup_update_from_nro`）：

1. `svcGetInfo` 取 tid；不是 forwarder（`0x05`）→ 返回；没有 override 文件 → 返回（不是从 override 跑，没什么可更新）；
2. 读 `<root>/.update` 里上次尝试的 build；等于本次 `DCR_BUILD` → 删标记（说明那次更新生效了）；
3. 优先用图标 romfs 的 `/nextNroPath`（`rt_boot_icon_nro()`）指向的 NRO：其 build **不等于** 本进程的 build 就安装（**新的或旧的都装**，所以"回退 = 把旧 NRO 拷回来"）；图标没 NRO 时退回"文件夹里最新的 NRO，只有更新才装"；
4. 防回环：`.update` 记录的 build 与将安装的相同 → 放弃并提示删 `.update`；
5. 校验现有 override 是"自己的"：`main.npdm` 的 `pid == tid` 且 `is64 == 0`；
6. 从 NRO romfs 取 `<PORT_NSP_NAME>` → `exefs_build_override` → 写 `.part` → `rename` → 写 `.update` → `log_flush_ring()` → `appletRestartProgram`。

## 5.6 安装 / 卸载 / 调试

* **安装**：`sdmc:/switch/<PORT_NAME>/` 放 `<PORT_NAME>.nro` + APK（+ 本作需要的 OBB/数据）；sphaira → Homebrew → 本作 → Install Forwarder → 从新图标启动。
* **卸载**：删 forwarder 图标、删 `sdmc:/atmosphere/contents/<tid>/`、删 `sdmc:/switch/<PORT_NAME>/`。程序自己会把这几条写进 `<root>/title_id.txt`。
* **模拟器**（Ryujinx 等）：32 位程序不能当 NRO 跑，直接跑 `<TARGET>.nsp`；也能用 hbl override：
  ```ini
  ; sdmc:/atmosphere/config/override_config.ini
  [hbl_config]
  override_any_app=true
  override_any_app_key=R
  override_any_app_address_space=32_bit
  path=<TARGET>.nsp
  ```

---

# 6. 构建

## 6.1 `runtime.mk` 的编译/链接命令（逐条）

```make
# 编译（port 文件；省略 `@echo $(notdir $<)` 进度行）
$(BUILD)/%.o: $(SOURCES)/%.c $(RENDERER_STAMP) | $(BUILD) $(BUILD)/dcr_build.h
	$(CC) -MMD -MP $(CFLAGS) -c $< -o $@
# 编译（runtime 文件）
$(BUILD)/rt/%.o: $(RT_SRC)/%.c $(RENDERER_STAMP) | $(BUILD)/rt $(BUILD)/dcr_build.h
	$(CC) -MMD -MP $(CFLAGS) -c $< -o $@
# 汇编同理，用 $(ASFLAGS)（gcc 驱动 as）
# 链接
$(TARGET).elf: $(OFILES)
	$(CC) $(LDFLAGS) $(OFILES) $(LIBS) -o $@
# NSO / NPDM / NSP / build
$(BUILD)/$(TARGET).nso: $(TARGET).elf ; elf2nso $< $@ >/dev/null
$(BUILD)/$(TARGET).npdm: $(NPDM_JSON)   ; npdmtool $< $@ 2>&1 | grep -v "Failed to get" || true
$(TARGET).nsp: $(BUILD)/$(TARGET).nso $(BUILD)/$(TARGET).npdm
	rm -rf $(BUILD)/exefs && mkdir -p $(BUILD)/exefs
	cp $(BUILD)/$(TARGET).nso  $(BUILD)/exefs/main
	cp $(BUILD)/$(TARGET).npdm $(BUILD)/exefs/main.npdm
	build_pfs0 $(BUILD)/exefs $@ >/dev/null
$(TARGET).build: $(TARGET).nsp
	sed -n 's/.*DCR_BUILD \([0-9]*\)ULL.*/\1/p' $(BUILD)/dcr_build.h > $@
	echo build number `cat $@`
```

`CFLAGS`（原样）：

```make
-g -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
-ffunction-sections -fdata-sections $(ARCH) -D__SWITCH__ \
-I$(NX)/include -I$(SOURCES) -I$(RT_SRC) -I$(BUILD) -I$(PORTLIBS)/include \
-DDCR_GL_MESA=$(DCR_GL_MESA) -DRT_MESA=$(PORT_MESA) -DPORT_PAYLOAD_NAME=\"$(TARGET)\" \
-Werror=implicit-function-declaration -Werror=implicit-int -Werror=int-conversion \
-Werror=incompatible-pointer-types -Werror=return-type $(PORT_CFLAGS)
```

`LDFLAGS`：

```make
-specs=$(RT_SPECS) -T $(RT_LDSCRIPT) $(ARCH) -g \
-Wl,-Map,$(BUILD)/$(TARGET).map -Wl,--no-enum-size-warning \
-Wl,--wrap=svcSetThreadCoreMask -Wl,--wrap=_svfprintf_r -Wl,--wrap=_vfprintf_r
# DCR_GL_MESA=1 追加：
-Wl,--wrap=nouveau_bo_new
```

`LIBS`：`$(PORT_LIBS) $(GL_LIBS) -L$(NX)/lib -lminiz -lnx -lm`，其中 `GL_LIBS`：
* Mesa 26：`-L$(PORTLIBS)/lib -lEGL -lGLESv2 -lGLESv1_CM -lglapi -lmesa_util_c11 -lblake3 -lmesa_util -lmesa_util_simd -lexpat -lz -lstdc++`
* Mesa 20：`-L$(PORTLIBS)/lib -lEGL -lGLESv2 -lglapi -ldrm_nouveau -lstdc++`

**每个 `--wrap` 都必须有对应的 `__wrap_` 符号**（在运行时里）：`dcr_sched.c` 的 `__wrap_svcSetThreadCoreMask`、`bionic_printf.c` 的 `__wrap__svfprintf_r`/`__wrap__vfprintf_r`、`gl_mesa.c` 的 `__wrap_nouveau_bo_new`。只加 flag 不实现符号 → 链接失败。
**规则**：`$(BUILD)/crt0_reloc.o`（和 `$(BUILD)/rt/crt0_reloc.o`）额外加 `-fno-builtin -fno-tree-loop-distribute-patterns $(CRT0_EXTRA)` —— 它在 BSS/TLS 和自己的重定位之前运行，任何循环被折成 `memset/memcpy` 都会炸。

## 6.2 `dcr32.ld` / `dcr32.specs`

`dcr32.specs`：

```text
%include <sync-dmb.specs>

*link:
+ -pie --no-dynamic-linker --spare-dynamic-tags=0 --gc-sections -z notext -z now --build-id=sha1

*startfile:
crti%O%s crtbegin%O%s --require-defined=main
```

`dcr32.ld` 相对 libnx32 的 `switch32.ld` 只有两处改动：
1. **页 0** 只放 `*(.crt0)`（libnx32 的 crt0，必须第一，NSO 从 text 偏移 0 开始执行）和 `*(.crt0.dcr)`（`crt0_reloc.c` 的 `__nx_dynamic`），然后 `ALIGN(0x1000)` 并给出 `__dcr_page0_end`；`.text` 全程 RX。
2. **`.rel.dyn`（ARM 用 SHT_REL 而非 RELA）显式放进 rodata**（上游只列 `.rela.*`，`.rel.dyn` 会被孤儿放置）。
其它要点：`__relro_start`（重定位要打补丁的上界）、`__got_start__`/`__got_end__`、`.tdata/.tbss` + `.main.tls`（主线程 TLS，`-ftls-model=local-exec`）、`__argdata__`。

## 6.3 容器构建（现在的标准路径）

* 32 位程序：镜像 `ghcr.io/vita2hos/devcontainer/vita2hos:latest`（`DCR_TOOLCHAIN_IMAGE` 可换），内含 **devkitARM**、**switch-tools**（`runtime.mk` 用到 `elf2nso`、`npdmtool`、`build_pfs0`；`nacptool`/`elf2nro`/`build_romfs`/`bin2s` 供 launcher）以及 **`/opt/devkitpro/libnx32`**（stock libnx32 + `libminiz.a`，见 `docker_build.sh` 与 `libnx32/README.md` 的说明）。`docker_build.sh` 把你自己构建的 libnx32 的 `include/switch`、`include/switch.h`、`lib/libnx.a`、`lib/libnxd.a` 覆盖挂到 `/opt/devkitpro/libnx32`，其余（miniz…）保留。
* launcher：镜像 `devkitpro/devkita64:latest`（`DCR_LAUNCHER_IMAGE` 可换），运行时挂到 `/runtime` 只读，`make A32=/runtime`。
* 仓库里的 `build.sh` 只有一行 `exec runtime/tools/docker_build.sh "$@"`；`launcher/build.sh` 三行（`LAUNCHER_DIR`、`PAYLOAD`、`exec`）。

## 6.4 不用 Docker：Windows + MSYS2 + devkitARM 手工复现

**目标**：在 Windows 上跑通 `make`（`runtime.mk` 与 `launcher.mk` 两条），不依赖 Docker。先决条件（本机实测状态）：

| 需要 | 本机 | 说明 |
| --- | --- | --- |
| devkitARM（`arm-none-eabi-gcc`） | `C:\devkitPro\devkitARM`（GCC 16.1.0） | 容器里是镜像自带版本；新 GCC 可能多几个 warning |
| devkitA64（`aarch64-none-elf-gcc`） | `C:\devkitPro\devkitA64` | 只 launcher 用 |
| 64 位 libnx | `C:\devkitPro\libnx`（有 `libnx.a`、`switch_rules`、`switch.specs`） | launcher 用 |
| switch-tools | `C:\devkitPro\tools\bin`：`elf2nso.exe`、`npdmtool.exe`、`build_pfs0.exe`、`nacptool.exe`、`elf2nro.exe`、`build_romfs.exe`、`bin2s.exe` | **都有**，加进 PATH 即可 |
| MSYS2 工具链 | `C:\devkitPro\msys2\usr\bin`（`make.exe`、`date.exe`、`sed`、`cmp`…）；PATH 里已有该目录 | `C:\msys64` 也存在但**没有** `make.exe` |
| **`$(DEVKITPRO)/libnx32`** | **缺** | 必须自己构建 aks796/libnx32 → `prefix/`；`runtime.mk` 写死 `NX := $(DEVKITPRO)/libnx32` |
| **`libminiz.a` + `include/miniz/miniz.h`** | **缺**（`C:\devkitPro` 全盘没有 `miniz.h`） | 运行时 `dcr_setup.h`/`dcr_manifest.c`/`bionic_zlib.c` `#include <miniz/miniz.h>`，链接 `-lminiz` |
| Mesa（`portlibs32/lib/libEGL.a`…） | 需自己构建（或从 docker 镜像里取） | 没有就 `DCR_GL_MESA=0`（null 渲染器，只能验证能跑起来） |
| `elf2nso` 等需要 `-lminiz` 的库路径 | `$(NX)/lib` | |

**逐步**（在 MSYS2 shell 里，`J:` 盘映射到 `/j`）：

```sh
# 0) 环境（每次开新 shell）
export DEVKITPRO=C:/devkitPro            # 注意：本机当前是 /opt/devkitpro，必须改
export DEVKITARM=$DEVKITPRO/devkitARM
export PATH="$DEVKITPRO/devkitARM/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
which arm-none-eabi-gcc elf2nso npdmtool build_pfs0 make date sed

# 1) 构建 libnx32（一次，~几分钟）
git clone https://github.com/aks796/libnx32 && cd libnx32
git checkout 35c0b5aeb84a5456ea1419d98fd833631bda4279      # 与 mc3_nx/setup_deps.sh 同一提交
./build.sh                       # 或 build_libnx32.sh；产出 prefix/{include,lib}
# 2) 安装到 runtime.mk 期望的位置；miniz 也放进同一个 prefix
mkdir -p "$DEVKITPRO/libnx32"
cp -R prefix/include prefix/lib "$DEVKITPRO/libnx32"/
#    libminiz.a / include/miniz/miniz.h：从 ghcr.io/vita2hos/devcontainer/vita2hos 镜像里取出：
#      docker create --name t ghcr.io/vita2hos/devcontainer/vita2hos:latest
#      docker cp t:/opt/devkitpro/libnx32/lib/libminiz.a      "$DEVKITPRO/libnx32/lib/"
#      docker cp t:/opt/devkitpro/libnx32/include/miniz       "$DEVKITPRO/libnx32/include/"
#      docker rm t
#    或自己用 arm-none-eabi-gcc 编 miniz 的 amalgamation（miniz.c/miniz.h + miniz_zip 等）
#    放到 include/miniz/miniz.h 与 lib/libminiz.a

# 3) 32 位程序（在 port 根目录）
make -j8 TARGET=... # 不必要；正常就是：
make -j8
# 产物：<TARGET>.elf / <TARGET>.nsp / <TARGET>.build

# 4) launcher（64 位）
cd launcher && make -j8 A32=.. && cd ..

# 5) 只想要 null 渲染器（没有 Mesa 时）
make -j8 DCR_GL_MESA=0
```

**与容器环境的具体差异 / 坑（逐条）**：

1. **`DEVKITPRO` 必须是 Windows 风格路径。** 本机现在 `DEVKITPRO=/opt/devkitpro`（Linux 值），`NX := $(DEVKITPRO)/libnx32` 会变成 `/opt/devkitpro/libnx32`，MSYS 会把它当 `C:\Program Files\Git\opt\...` 之类解析而找不到头文件。设成 `C:/devkitPro`。
2. **`libnx32` 不在 devkitPro 安装里**：`C:\devkitPro` 只有 64 位 `libnx`。必须按上面第 1 步构建 aks796/libnx32，并放到 `$(DEVKITPRO)/libnx32`（`include/switch/`、`include/switch.h`、`lib/libnx.a`、`lib/libnxd.a`）。替代做法：`make NX=<你的 prefix>`（`NX` 是 `:=` 赋值，命令行变量优先）。
3. **`miniz` 缺失**（本机确认没有 `miniz.h`，也没有 `libminiz.a`）：`dcr_setup.h` 里是 `#include <miniz/miniz.h>`，`runtime.mk` 里是 `-lminiz`。不补 → 先编译失败（找不到头），补头不补库 → 链接失败。补法：从镜像 `docker cp`（最快、版本一致），或从 miniz 官方 amalgamation 用 `arm-none-eabi-gcc -march=armv8-a+crc+crypto -mfloat-abi=softfp -mfpu=neon-fp-armv8 -mthumb` 编成 `libminiz.a` 并放 `include/miniz/miniz.h`。
4. **switch-tools 已就绪**（`elf2nso/npdmtool/build_pfs0/nacptool/elf2nro/build_romfs/bin2s`），只要 PATH 里有 `C:\devkitPro\tools\bin`。容器里它们来自镜像，Windows 上来自 devkitPro 安装，行为一致。
5. **GNU coreutils**：`runtime.mk` 用 `$(shell date -u +%Y%m%d%H%M)`、`sed`、`cmp`、`cp`、`rm -rf`、`mkdir -p`、`grep`、`cat`、`touch`。必须在 MSYS2 的 `/usr/bin` 里（`C:\devkitPro\msys2\usr\bin` 满足）；**不要**在 `cmd.exe`/PowerShell 里直接跑 `make`，否则 `date`/`cmp` 会是 Windows 的（不存在或语义不同）。
6. **路径分隔符与 MSYS 参数转换**：`RT_SPECS`/`RT_LDSCRIPT` 默认用 `$(abspath ...)`，在 MSYS2 下得到 `/j/...`。给原生 `arm-none-eabi-gcc.exe` 传 `-specs=/j/...` 时 MSYS 的自动转换不可靠。稳妥做法：
   ```sh
   make RT_SPECS='J:/6209e33a1e2f044f985e059d72c07f8d/MC2BP_NX/repo/mc3_nx/runtime/dcr32.specs' \
        RT_LDSCRIPT='J:/6209e33a1e2f044f985e059d72c07f8d/MC2BP_NX/repo/mc3_nx/runtime/dcr32.ld'
   ```
   或 `export MSYS2_ARG_CONV_EXCL='*'` 并把所有路径都写成 Windows 形式。
7. **binutils 能力**：`dcr32.specs` 用了 `--spare-dynamic-tags=0`、`-z notext`、`--gc-sections`、`--build-id=sha1`。先自检 `arm-none-eabi-ld --help | grep spare-dynamic-tags`；本机 binutils 若不支持就去掉该选项（`--spare-dynamic-tags` 只影响 DT 表预留，不影响 32 位 PIE 的运行）。
8. **devkitARM 版本差**：镜像里的 GCC 与本机 16.1.0 不同，`-Wall -Wextra` 下可能多出 warning；`-Wno-*` 已在 `CFLAGS` 里给了常用的几条，其余按需在 port Makefile 里对**单个目标文件**加（`$(BUILD)/x.o: CFLAGS += -Wno-...`），不要动 `runtime.mk`。
9. **`-fshort-enums`**：devkitARM 默认开，libnx32 与 Mesa 都按短枚举编。**只有包含 FFmpeg 头文件的那个文件**需要 `-fno-short-enums`（mc3 的 `mc3_video_ff.o` 就是这么做的）。
10. **`runtime/` 只读**：`runtime.mk` 与头文件不允许改；`make` 只写 `$(BUILD)/`、`$(TARGET).*`、`launcher/romfs`、`launcher/build`。
11. **launcher**：需要 `DEVKITPRO/libnx`（64 位，本机有）+ devkitA64 + `switch_rules`；`launcher.mk` 用 `$(bin2o)`（`bin2s.exe`）。它先要 `../$(PORT_PAYLOAD).nsp` 与 `.build` 存在，否则 `launcher/build.sh` 会拒绝（手工 `make` 时同样会因 romfs 规则找不到文件而失败）。
12. **校验产物**：
    ```sh
    arm-none-eabi-readelf -h build/<TARGET>.elf      # Machine: ARM, Type: DYN, Flags: EABI5
    arm-none-eabi-readelf -l build/<TARGET>.elf      # 第一个 LOAD 是 R E，.text 从 0 开始
    file build/<TARGET>.nso build/<TARGET>.npdm
    arm-none-eabi-nm -u build/<TARGET>.elf | head    # 不应有未定义（除刻意弱符号）
    ```
    真机/模拟器冒烟：`<TARGET>.nsp` 直接丢给 Ryujinx，日志在 `<root>/debug.log`。

---

# 7. 已知约束

## 7.1 对游戏 `.so` 的要求

| 项 | 要求 | 违反时 |
| --- | --- | --- |
| 格式 | ELF32，小端，`EM_ARM`(0x28)，`ET_DYN`，EABI5 | `so_load` 失败（`fatal_error`） |
| 段 | `PT_LOAD` 段可映射、`p_align` 页对齐；≤ `SO_MAX_SEGMENTS*2` 条 phdr | 加载失败 |
| 重定位 | ARM 的 `SHT_REL`（`R_ARM_RELATIVE`、`R_ARM_ABS32`、`R_ARM_GLOB_DAT`、`R_ARM_JUMP_SLOT`…）；**不支持** RELA 风格或 TLS 动态重定位 | `so_relocate` 失败 |
| 依赖 | 必须来自 `armeabi-v7a`（softfp）而不是 `armeabi-v7a-hard`/x86；`DT_NEEDED` 里的 `libc.so/libm.so/libstdc++.so/liblog.so/libdl.so/libz.so/libEGL.so/libGLESv*.so/libandroid.so` 由运行时 shim 满足 | 导入全 MISSING |
| 体积 | 各模块 `max(p_vaddr + p_memsz)` 之和 ≤ `PORT_SO_REGION_BYTES` | `so_load` 失败（加大该宏） |
| 符号 | `port_load` 里要用的入口必须**导出**（dynsym）——`so_try_find_addr_rx()` 只查导出表 | 取不到 → `fatal_error` |
| 构造器 | `.init_array` 由 port 自己 `so_execute_init_array()` 调（运行时**不**代劳） | 引擎初始化不全 |
| TLS | 模块自身的 TLS 不被支持（`-ftls-model=local-exec` 只保证**我们**的 TLS；游戏 `.so` 一般无 TLS） | 访问 TLS 会 fault |
| SWP | ARMv8 AArch32 **没有** `SWP`（Cortex-A57 上是未定义指令，Horizon 不像 Linux 内核那样模拟） | 第一个自旋锁就死（见 7.6） |

## 7.2 SWP 与 `emu_fixups.c`

**判断方法**：`arm-none-eabi-objdump -d libX.so | grep -w swp`（或按字掩码扫 `.text`：`(w & 0xFFF00FF0) == 0xE1000090`，即 SWP、cond=AL）。**MC2BP 的两个 `.so` 实测 0 处**（`libsandstorm2.so` 2.72 MB `.text`、`libStormGLOFT.so` 0.51 MB，各 0 个 SWP；`LDREX` 各 1/0 处），所以**大概率不需要 SWP 补丁**——但第一次上真机前仍要用同样的扫描确认（引擎可能有 ARM/Thumb 混合或运行时生成的代码）。

**如果确实需要**（`repo/mc3_nx/source/mc3_swp.c` 是完整范式）：

* 时机：`so_resolve()` **之后**、`so_finalize()` **之前**，模块处于 `SO_STAGED`；
* 办法：把每个 `SWP Rd,Rm,[Rn]` 改成 `B <stub>`，stub 用 `LDREX/STREX` 实现（11 个字：`push {Rs,Rf}` / `mrs Rf,APSR` / `dmb ish` / `ldrex` / `strex` / `cmp` / `bne` / `dmb ish` / `msr APSR_nzcvq,Rf` / `pop` / `b next`）；
* **stub 放哪**：`.rel.dyn` —— 它在模块自己的 RX 段里、`so_relocate`/`so_resolve` 之后即死、且离 `.text` 只有几 MB（在 `B` 的 ±32 MB 内）；
* 过滤：条件是 AL、寄存器互不相同、不用 SP/PC、且该字不是 `pc` 相对 `LDR` 的目标（字面量池里的假 SWP）；
* 崩溃报告里用 `port_code_region(addr)` 给这段起名（mc3 返回 `"mc3 SWP stub"`）；
* 提示：`kuser` helper（`__kuser_cmpxchg` 0xffff0fc0 / `__kuser_memory_barrier` 0xffff0fa0）由 `so_fix_kuser_helpers()` 改指向 `kuser.S`，和 SWP 是两件事，**两个都要做**。

**`emu_fixups.c`（只对模拟器，真机 no-op）**：

```c
int dcr_emu_fix_self(void);                                            /* 本程序自己的 VCVT；main() 在日志打开后调 */
int dcr_emu_fix_vcvt(so_module *m, uint32_t *pool, size_t pool_words); /* 有函数符号的模块：定点 VCVT，按函数大小限定 */
int dcr_emu_fix_module(so_module *m, uint32_t *pool, size_t pool_words);/* 去符号的引擎：VCVT、VSWP、解码器缺的 NEON 形式 */
```

三者都要求 **在 `so_finalize()` 之前**（此时模块还在 staging 缓冲里），`pool` 至少 8–10 字/点、离代码 32 MB 内、且永不释放。`RT_EMU_FIXUPS`（默认 1）控制 `main.c` 是否在启动时调 `dcr_emu_fix_self()`。

## 7.3 TLS

* 运行时用 `-ftls-model=local-exec`，`dcr32.ld` 里有 `.tdata/.tbss`（模板）与 `.main.tls`（主线程实例），`__tls_start/__tls_end/__tls_align/__tdata_lma*` 供 libnx32 的线程初始化用。
* port 可以正常用 `__thread`（`dcr_io_tagged_thread` 就是），但**线程必须用 libnx/bionic 的 `threadCreate`/`pthread_create`** 才会拿到 TLS 块。
* 游戏的 `.so` 里的 TLS 变量不会被初始化（见 7.1）。

## 7.4 栈

| 栈 | 大小 | 位置 |
| --- | --- | --- |
| 主线程 | NPDM `main_thread_stack_size`：`PORT_NPDM_MAIN_STACK`，默认 `0x800000`（8 MB） | 程序入口的线程；**引擎跑在这里**时按需加大（mc3 = `0xA00000`，Vita 版是 9 MB） |
| 异常入口 | 64 KB（`exc32.S` 自带）；`RT_OWN_EXC_ENTRY=0` 时用 fork 的 32 KB | |
| 音频泵 | `0x10000`（`rt_audout_pump_start`） | |
| 看门狗 | 自带（`RT_WATCHDOG_CORE`/`PRIO`） | |
| boost 看护 | `0x4000`、prio `0x2C`、core -2 | 仅 `RT_BOOST_WATCH_THREAD=1` |
| 时间看护 | `RT_TIME_WATCH_STACK`（`0x4000`）、prio `RT_TIME_WATCH_PRIO`（`0x2C`） | |

32 位地址空间里**线程栈走堆**（`threadCreate`），所以 `main_thread_stack_size` 之外还要留出引擎自己线程的栈；`RT_GFX_RESERVE_MB`（16 MB）是留给内核/驱动、不在堆里的部分。

## 7.5 内存布局（`nx32_virtmem.c`）

32 位进程的地址空间（Mesosphere，实测 Ryujinx 1.1.1098，32 位 app）：

```text
alias 区  0x40000000 + 1 GB
heap 区   0x80000000 + 1 GB        ← svcSetHeapSize 只能在这个区间；nx_init.c 把堆夹到这里
aslr 区   0x00200000 + 0xFFE00000
stack(=code) 区 0x00200000 + 0x3FE00000   ← 32 位进程只有这里能放 Shared/Code/AliasCode/… 映射
总内存 1 GiB
```

两个必须知道的 32 位坑（`nx32_virtmem.c` 已修）：

1. 上游用 `uintptr_t` 算区段末尾，`0x1_0000_0000` 回绕成 0，导致顶部区间的包含/重叠判断全错 → 这里区段边界用 `u64`。
2. `virtmemFindAslr/FindCodeMemory` 在上游搜整个 ASLR 区；32 位进程只允许在**代码区**（= stack 区，`stack_region_size==0`）里做 Shared/Code/AliasCode/SharedCode/GeneratedCode/Transfered/ThreadLocal 映射 → 这里 `g_MapRegion = &g_StackRegion`。症状（若不修）：`hidInitialize` 里 `MapSharedMemory` = `InvalidCurrentMemory`。

`RT_OWN_VIRTMEM`（默认 1）=1 用本文件替换 libnx32 的 `virtmem.o`（定义全部符号，避免链接器只拉一半）；=0 用 libnx32 ≥4.12.0 fork 里已修好的版本。
`RT_OWN_WINDOW`（默认 1）=1 时 `nx_init.c` 自己实现 `nwindowGetDefault/__nx_win_init/__nx_win_exit` 并额外导出 `dcr_vi_display()`（vi 的 display handle 每进程只能开一次，得留给我们拿 vsync）。

**游戏模块映射**：`so_load(mod, path, NULL, PORT_SO_REGION_BYTES)` —— `base=NULL` 时由 virtmem 在代码区预留 `PORT_SO_REGION_BYTES`，`so_load` 把文件读进页对齐的 staging 缓冲（`load_base`）；`so_finalize` 用 Atmosphere 的 code-memory 系统调用（`svcMapProcessCodeMemory` 0x77 / `svcSetProcessMemoryPermission` 0x73）把同一批页映射成 RX/RW（`load_virtbase`）；staging 页被"捐献"给映射，**永不 free**。所以 `PORT_SO_REGION_BYTES` 要按所有模块的实际尺寸留足，且**构建期不要**把它设成刚好等于文件大小。

## 7.6 代码写保护、codespace、code_flush

* Atmosphère 里一个 Code 页被改成可写就变成 CodeData，**再也变不回可执行**（实测 `svcBreak 0xDC03`）。因此：
  * 运行时自身：`crt0_reloc.c` 通过**可写别名**打 `.text/.rodata` 的重定位，代码页权限全程不变；
  * port 要运行期改代码：走 `so_patch_code(dst, src, len)` / `hook_arm(addr, dst)`（`so_util.h`，内部用临时 RW 别名），或实现 `codespace.h` 的 `cs_mmap/cs_munmap/cs_mprotect/cs_write/cs_rw_alias/g_cs_armed`（JIT/trampoline 池那种）；
  * 新写的代码要刷 cache：`dcr_code_flush(code, size)`（`code_flush.c`；AArch32 EL0 没有 cache 维护指令，它走 `svcFlushProcessDataCache` 0x5F + `dcr_icache_invalidate()`）。port 若有自己的视图（例如 JIT 的 RW 别名），实现 `port_code_flush()` 并返回 1。
* `so_map_writable(mod)` 是"在最终地址上以 RW 非执行"的中间态（给 hook 别的模块用），之后 `so_finalize` 再封成 RX/RW。

## 7.7 其他必须知道的坑

| 坑 | 现象 | 处理 |
| --- | --- | --- |
| `-fshort-enums` | 头文件里 `enum` 大小不一致 → 结构体错位 | 与 FFmpeg 头文件同编的文件加 `-fno-short-enums`（mc3 的 `mc3_video_ff.o`） |
| softfp ABI | 浮点参数错位/返回垃圾 | 不要改 `ARCH`；不要给 port 文件单独加 `-mfloat-abi=hard` |
| `GetStringUTFChars` + `DeleteLocalRef` | 字符串变成 free-list 指针（`"@?)@?)Android/..."`） | handler 返回 immortal 字符串（4.2 的 `ret_str`） |
| `RT_NULL_SAFE_PRINTF` | 引擎用 NULL 格式化 | 默认 1：`b_*` printf 走 `--wrap=_svfprintf_r/_vfprintf_r`，NULL `%s` 打印 `(null)`；这些 `--wrap` 必须留在 `LDFLAGS` |
| 未处理 JNI 方法 | 只记一次日志、返回默认值 | 用 `[jni] unhandled …` 当 to-do 清单；`[debug] log_java_calls` 打开全部记录 |
| APK 包名不符 | 警告或致命 | `RT_PACKAGE_MISMATCH_FATAL`（默认 0=警告；flappy 用 1） |
| 名字契约 | 升级/安装链路断 | `TARGET`/`PORT_PAYLOAD`/`PORT_NSP_NAME`/`PORT_PAYLOAD_NAME` 一旦发布永不改 |
| `.setup` 键 | 所有玩家重下一次 | 库名、`classes.txt`、端口自定义键（`dcr0..dcr4`、`briefing`…）永不改 |
| `--gc-sections` 掩盖未定义符号 | 忘写 `dcr_boot_frames()` 也能链过（只要没人调 `dcr_watchdog_start()`） | 启用看门狗时先补实现 |
| 模拟器差异 | 时间服务共享内存、当前进程伪句柄 | `crt0_reloc.c` 有 emulator 分支（`__dcr_reloc_path==2`）；`nx_init.c` 记录服务失败不 abort |

---

# 8. MC2BP 落地清单（可直接开工的第一版）

从 APK 实测得到的事实：

| 项 | 值 |
| --- | --- |
| 包名 | `com.gameloft.android.GAND.GloftBPHP.ML` |
| 原生库（`lib/armeabi-v7a/`） | `libsandstorm2.so`（7,931,887 B，引擎，`DT_NEEDED`: libc/libstdc++/libm/libGLESv1_CM/libGLESv2/libdl/liblog，**无 libEGL**，330 个未定义符号，无 `JNI_OnLoad`）<br>`libStormGLOFT.so`（900,732 B，GLF 封装，**有 libEGL/libandroid/libz**，129 个未定义符号，**有 `JNI_OnLoad`**） |
| SWP | 两个库均 0 处 → 大概率不需要 `mc2bp_swp.c`（上真机前再扫一次） |
| SD 数据目录 | `gameloft/games/GloftBPHP/`（`data/2d.pak`、`3d.pak`、`audio/`、`menus/`、`intro/`、`*.header`、`Constants.bin`、`Res.array`…） |
| Java 侧（由导出的 JNI 符号推出） | `com.gameloft.android.GAND.GloftBPHP.ML.Game`、`.GameRenderer`、`.GameGLSurfaceView`、`.GLMediaPlayer` |
| 关键 native 入口 | `Java_com_gameloft_android_GAND_GloftBPHP_ML_GameRenderer_nativeInit/nativeRender/nativeResize/nativeDone`、`..._Game_nativeInit/nativeOnKeyDown/nativeOnKeyUp/nativeGetInfo/nativeAccelerator/nativeOrientation/nativeCanInterrupt`、`..._GameGLSurfaceView_nativeOnTouch/nativePause/nativeResume`、`..._GLMediaPlayer_nativeInit/…` |

`source/port_config.h` 起点：

```c
#define PORT_TITLE   "Modern Combat 2: Black Pegasus"
#define PORT_NAME    "mc2bp_nx"
#define PORT_PACKAGE "com.gameloft.android.GAND.GloftBPHP.ML"
/* 扩展数据在 <shared>/gameloft/games/GloftBPHP：让该路径映射到 <root>/gameloft/...
 * （等价做法：不加这两行，把数据放在 <root>/sdcard/gameloft/games/GloftBPHP/，
 *   走 "其他共享存储 → <root>/sdcard/…" 那条规则） */
#define RT_PATH_SD_SUBDIRS   "gameloft"
#define RT_PATH_EXTRA_DIRS   "gameloft", "gameloft/games", "gameloft/games/GloftBPHP"
#define RT_OPENSLES 0            /* 先按 Java AudioTrack 处理；若 debug.log 里 slCreateEngine 被拒绝，
                                    且引擎需要它，再改 1 */
/* #define PORT_SO_REGION_BYTES (48u*1024*1024)   两个库合计约 9 MB，32 MB 默认够用 */
```

`Makefile` 起点（对齐 mc3_nx）：

```make
TARGET               := mc2bp_nx
PORT_NPDM_PROGRAM_ID := 0x01000000000010C4          # 取一个未占用的
PORT_NPDM_VERSION    := 1.0.0
PORT_NPDM_MAIN_STACK := 0xA00000                    # 引擎在 Vita 上要 9 MB；先给 10 MB
PORT_CFLAGS          += -DRT_STDIO_READ_BUF=65536   # 引擎对 .pak 做大量小 fread
include runtime/runtime.mk
```

`tools/imports.cfg`：`MODULES libsandstorm2.so libStormGLOFT.so`（见 3.5 的完整命令序列）。

**建议的实现顺序**（每步都有可验证的输出）：

1. `port_config.h` + `Makefile` + `build.sh` + `source/<port>_main.c`（`port_load` 只做 `dcr_setup_from_apk` + `so_load/relocate/resolve/finalize`，`port_run` 只打印）→ 先跑通"能加载、能进 main、debug.log 正常"。
2. `tools/imports.cfg` + `gen_imports.py` → 0 MISSING；`<port>_config.c` → `config.ini` 生成正确。
3. `port_jni_invoke` 最小集：包名/路径/AudioTrack/设备信息（把 `[jni] unhandled` 当日志驱动）。
4. EGL：因 `libsandstorm2.so` 不依赖 libEGL，先试 `libStormGLOFT.so` 的 `JNI_OnLoad` 是否自己建上下文；否则照 `mc3_gl.c` 建 GLES2 上下文。
5. 帧循环（4.7 模板 + boost）→ 第一张画面。
6. 音频（AudioTrack→rt_audout，44.1→48 kHz 线性重采样）。
7. 输入（key code + 触摸/摇杆注入点）、`PORT_APK_ROLES`（按 `need` 列表区分 APK）、OBB/数据的 setup 步骤。
8. 真机：SWP 扫描确认、HOME/睡眠、看门狗（`dcr_boot_frames()`）、`crash.log`。

---

# 附录 A：头文件 → 主要符号速查

| 头文件 | 主要符号 |
| --- | --- |
| `rt_settings.h` | `PORT_*`、`RT_OPENSLES`、`RT_GFX_RESERVE_MB`、`RT_SCREEN_W/H`、`DCR_GL_MESA` |
| `rt_boot.h` | `dcr_report_boot`、`rt_boot_migrate(_report/_result)`、`rt_boot_find_apks`、`rt_boot_check_title`、`rt_boot_icon_nro`、`dcr_apk_role_path`、`dcr_apk_summary`、`port_load`、`port_run`、`port_report_boot`、`port_before_update`、`port_after_apk_find`、`port_apk_help`、`port_apk_roles` |
| `rt_apkfind.h` | `RtZipEntry`、`rt_zip_walk(_path)`、`rt_zip_has`、`rt_apk_find`、`RtApkRole`、`RT_APK_*`、`RtApkEnv`、`RtApkFound`、`RT_APK_ROLE_DEFAULT` |
| `rt_migrate.h` | `RtMigratePolicy`、`RtMigrateResult`、`RT_MIGRATE_*`、`rt_migrate_policy/folder/port`、`dcr_migrate_folder` |
| `dcr_setup.h` | `RtSetupCtx/Step/Plan`、`dcr_setup_from_apk`、`dcr_setup_update_from_nro`、`rt_setup_restart_into_launcher`、`dcr_setup_progress`、`rt_setup_progress_in`、`dcr_setup_did_work`、`rt_setup_finish`、`rt_setup_stamp_*`、`rt_root_path`、`rt_file_size`、`rt_read_whole`、`rt_write_atomic/if_changed`、`rt_mkdirs*`、`rt_crc_of_file`、`rt_setup_extract_entry`、`rt_setup_store_apk`、`rt_apk_has_package`、`rt_find_nro`、`rt_setup_copy_from_nro`、`port_setup_progress_draw`、`port_setup_lib_override` |
| `rt_cfg.h` | `RtConfig`、`rt_config`、`CfgKind`、`CfgOpt`、`CfgMigrate`、`CfgSection`、`CfgTable`、`CFG_COUNT`、`rt_config_load/get/choices/bool/int/float/value/set/save`、`dcr_config_*`、`port_config_new_file`、`CFG_ROW_*`、`CFG_HELP_*` |
| `imports.h` | `dcr_imports`、`dcr_imports_count`、`port_imports`、`port_imports_count`、`port_module_imports`、`dcr_import_lookup`、`rt_import_find` |
| `so_util.h` | `DynLibFunction`、`so_module`、`SO_STAGED/WRITABLE/SEALED`、`so_load/relocate/resolve/map_writable/finalize/flush_caches/execute_init_array/unload`、`so_fix_kuser_helpers`、`so_first`、`so_find_module_by_name`、`so_find_addr_rx`、`so_try_find_addr_rx`、`so_resolve_external`、`so_segment_of`、`so_patch_code`、`hook_arm`、`so_alias_map/unmap`、`g_so_trace_ctors`、`port_import_interpose` |
| `jni.h` | 见 4.2 |
| `gl_layer.h` | 见 4.3 |
| `rt_window.h` | `dcr_window_size/set_size/prepare`、`rt_window_set_geom` |
| `rt_audout.h` | 见 4.4 |
| `rt_pad.h` | 见 4.5 |
| `rt_applet.h` | 见 4.7 |
| `dcr_path.h` | 见 4.6 |
| `dcr_apkcache.h` | `dcr_apkcache_set_path/is_apk/read/size/report` |
| `dcr_manifest.h` | `dcr_manifest_load/probe/loaded`、`dcr_manifest_package/version_name/version_code`、`dcr_manifest_meta*` |
| `dcr_boost.h` | 见 4.3 末 |
| `watchdog.h` | `dcr_watchdog_start`、`rt_watchdog_add_counter`、`dcr_boot_frames`、`port_watchdog_emulator_report` |
| `util.h` | `debugPrintf`、`log_init/set_quiet/flush_ring/ring_tail/lock_word`、`dcr_log_tap`、`log_console_*`、`log_console_progress`、`rt_progress_fn`、`log_progress_set_renderer`、`dcr_is_emulator` |
| `error.h` | `fatal_error(fmt, …)`（noreturn） |
| `code_flush.h` | `dcr_icache_invalidate`、`dcr_code_flush`、`port_code_flush` |
| `codespace.h` | `cs_*`、`g_cs_armed` |
| `emu_fixups.h` | `dcr_emu_fix_self/vcvt/module` |
| `dcr_exefs.h` | 见 5.3 |
| `dcr_formats.h` | `dex_names`、`nro_romfs_file`、`nro_build`、`nro_build_named` |
| `nx_init.h` | `NxInitInfo`、`g_nxinit`、`dcr_vi_display` |
| `dcr_sched.h` | `DCR_GUEST_PRIO`(59)、`DCR_GUEST_CORES`(0x7)、`dcr_thread_set/get_cores`、`dcr_sched_next_core`、`dcr_sched_guest`、`dcr_sched_init` |
| `selfproc.h` | `dcr_self_process()` |
| `dcr_time.h` | `dcr_time_init/suspend/resume`、`dcr_monotonic_ns`、`dcr_run_ns`、`dcr_time_freezes`、`RT_TIME_SHIFT_*` |
| `dcr_net.h` | `port_net_*` |
| `bionic.h` | `b_*` shim 的一大批声明、`RT_PROF_*`（`RT_PROF_INFLATE/TEX/CTEX/COMPILE/LINK/DRAW/MIPMAP`…）、`port_prof_begin/end`、`b_safe_format`、`b_vsnprintf` |

# 附录 B：与本工程参考 port 的对应关系

| 主题 | mc3_nx（照抄） | nova3-nx（对照） |
| --- | --- | --- |
| 引擎 | Gameloft GLF（`libModernCombat3.so`，单库，GLES2，softfp） | Gameloft（`libNOVA3_neon.so`，单库） |
| 上下文 | 无 `libEGL` → port 建（`mc3_gl.c`） | `source/egl_helper.c` |
| 音频 | AudioTrack→`rt_audout` 线性重采样（`mc3_audio.c`） | `RT_OPENSLES=1`（OpenSL ES→audout） |
| JNI | name-only 表 + `port_jni_invoke`（`mc3_jni.c`） | `port_jni.c` |
| ARMv8 补丁 | `mc3_swp.c`（119 处 SWP→LDREX/STREX，放 `.rel.dyn`） | `nx_mutex_fix.c`（同类思路） |
| 设置 | `PORT_NPDM_VERSION 1.0.1`、`PORT_NPDM_MAIN_STACK 0xA00000`、`RT_STDIO_READ_BUF=65536` | `PORT_CFLAGS += -DRT_OPENSLES=1 -DRT_STDIO_READ_BUF=65536 -DRT_IO_READAHEAD=1 -DRT_IO_PATTERN_STATS=0` |
| setup | `RtSetupPlan`（1 库 + `RT_STEP_AFTER_ZIP` 解 OBB） | 自带 `patch_game.c` 风格的 port（较老） |
