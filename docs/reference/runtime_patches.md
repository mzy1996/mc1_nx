# 对本仓库 `runtime/` 的改动

`runtime/` 是 android32/dcr32 运行时的随仓库副本（来自 MC2BP_NX，上游未改）。
本移植只加了两处**向后兼容**的小改动，都是“一个游戏库有两份 ABI 目录”这一件
事上需要的；其他端口不定义对应宏/不用 `|` 时行为与原来完全一致。

## 1. `runtime/source/dcr_setup.c` — 第二个 ABI 目录

**问题**：《沙漠风暴》同一份引擎库（`libsandstorm.so`，6965992 字节）在两个
发行版里分别位于 `lib/armeabi/`（Xperia Play 包）和 `lib/armeabi-v7a/`
（后来的完整 APK）下。`PORT_ABI_DIR` 只能写一个目录，另一个版本的 APK 会在
解包阶段报 “has no lib/armeabi/...”。

**改动**：在 `ensure_libs()` 里，若 `PORT_ABI_DIR` 下找不到，再试
`PORT_ABI_DIR_ALT`（未定义或空串时行为不变）：

```c
#ifndef PORT_ABI_DIR_ALT
#define PORT_ABI_DIR_ALT ""
#endif
...
idx[i] = mz_zip_reader_locate_file(ctx->apk, arc, NULL, 0);
if (idx[i] < 0 && sizeof PORT_ABI_DIR_ALT > 1) {
  snprintf(arc, sizeof arc, PORT_ABI_DIR_ALT "%s", lib);
  idx[i] = mz_zip_reader_locate_file(ctx->apk, arc, NULL, 0);
}
```

移植层在 `source/port_config.h` 里定义：

```c
#define PORT_ABI_DIR     "lib/armeabi-v7a/"
#define PORT_ABI_DIR_ALT "lib/armeabi/"
```

## 2. `runtime/source/rt_apkfind.c` — need 列表里的 `|` 备选

**问题**：APK 角色表用 `need` 精确匹配 zip 条目。两个 ABI 目录是“或”关系，
而 `need` 是“都要有”。

**改动**：`want_cb()` 现在把一个 need/reject 条目按 `|` 拆成多个备选，
命中任一即算命中：

```c
static int entry_matches(const char *entry, size_t len, const char *want) {
  const char *p = want;
  while (p && *p) {
    const char *bar = strchr(p, '|');
    size_t n = bar ? (size_t)(bar - p) : strlen(p);
    if (len == n && !memcmp(entry, p, n)) return 1;
    p = bar ? bar + 1 : NULL;
  }
  return 0;
}
```

移植层在 `source/port_config.h` 里写：

```c
.need = (const char *const[]){"lib/armeabi-v7a/libsandstorm.so|lib/armeabi/libsandstorm.so",
                              NULL},
```

没有 `|` 的条目（其他所有端口）走的是同一段代码的单备选分支，语义不变。

## 验证

`tools/test_apkfind.py` 在 PC 上用 gcc 编译 `rt_apkfind.c` 和一个自造的两个
假 APK（一个 `lib/armeabi/`、一个 `lib/armeabi-v7a/`），确认两个都能被同一个
角色匹配：

```
rt_apk_find -> 0, summary: a.apk (an APK, not checked), b.apk (an APK, not checked)
ok: both ABI layouts matched the game role
```
