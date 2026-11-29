# 本机构建步骤（Windows + MSYS2 + devkitPro，不用 Docker）

上游 ports 的构建在容器里跑（`ghcr.io/vita2hos/devcontainer/vita2hos`）。
这台机器没有 Docker，但 devkitPro 自带的 MSYS2 里有同等工具链。
下面是**本机已实测通过**的路径（2026-11-28，mc1_nx 1.0.0）。

## 0. 目录与前置

```
mc1_nx/
├── runtime/              android32/dcr32 运行时（取自 MC2BP_NX，未改）
├── source/               移植层
├── launcher/             64 位 NRO（把 .nsp 装成 ExeFS override）
├── portlibs32/           mesa32 的 lib/ + include/（Mesa 20.1 + libdrm_nouveau）
├── tools/                imports.cfg / imports_needed.txt / elf2nso32.py ...
├── build.sh              32 位程序（make 包装）
└── launcher/build.sh     64 位 launcher
```

已安装（一次性，来自 MC2BP_NX 的环境，本移植复用）：

* `C:\devkitPro`（devkitARM / devkitA64 / switch-tools / MSYS2）
* `C:\devkitPro\libnx32`（libnx32 + miniz，`$(DEVKITPRO)/libnx32`）
* `portlibs32/`（mesa32 的 `libEGL.a`、`libGLESv2.a`、`libglapi.a`、
  `libGLESv1_CM.a`、`libdrm_nouveau.a` 与头文件）

## 1. 32 位程序

```sh
# 在 devkitPro 的 MSYS2 里（不是 cmd）：
cd /j/6209e33a1e2f044f985e059d72c07f8d/mc1_nx
./build.sh                      # -> build/mc1_nx.nsp，末尾自动跑 check_nso/check_npdm
./build.sh clean                # 清理
```

`build.sh` 里已经设好：

```sh
DEVKITPRO=/opt/devkitpro          # MSYS2 里指向 C:\devkitPro
DEVKITARM=$DEVKITPRO/devkitARM
PATH=$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH
```

## 2. launcher（64 位 NRO）

```sh
./launcher/build.sh             # 先要有 mc1_nx.nsp 与 mc1_nx.build
```

`launcher/romfs/` 会放入 `mc1_nx.nsp` + `mc1_nx.build`，NRO 用 `icon.png`
（取自 APK 的 `res/drawable-hdpi/icon.png`）。

## 3. 发布包

```sh
./package.sh                    # -> dist/mc1_nx_sd_v1.0.0.zip
```

## 4. 导入表（改过 source/ 或 imports.cfg 后）

```sh
# 从游戏 .so 重新统计（不需要 pyelftools）
python3 tools/needed_from_so.py .

# 生成 source/imports.c；MISSING 必须为 0
python3 runtime/tools/gen_imports.py --port .
```

注意：本机的 `python` 是 MSYS2 里的 cygwin Python，**脚本路径请用正斜杠**
（`python3 tools/needed_from_so.py .`），反斜杠会被当成文件名的一部分。

## 5. 已知的“噪音”

`make` 会报两条无害告警：

```
Makefile:26: 警告：覆盖关于目标“build/mc1_nx.nso”的配方
runtime/runtime.mk:198: 警告：忽略关于目标“build/mc1_nx.nso”的旧配方
```

这是 32 位 NSO 由 `tools/elf2nso32.py` 生成、覆盖 runtime.mk 默认规则导致的，
不是错误；`build.sh` 末尾的 `check_nso.py` 会验证产物。
