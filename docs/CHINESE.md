# 中文支持情况与“汉化版”数据的使用

## 1. 原版：没有中文

引擎（`libsandstorm.so`）自带 7 种语言，`LANGUAGE_NAMES` 表就是
English / French / German / Spanish / Italian / Japanese / Russian；
数据里对应 `text.{EN,FR,DE,SP,IT,JP,RU}.lang` 以及每种语言 48 个
`.glyph`（每关 briefing/dialog/objective 等文本用到的字符集合）。
没有 `text.ZH.lang`，Java 层也没有中文区域映射。

## 2. B 站“阳光的酥皮”修复版：**替换的是日文槽位**

拿 `现代战争1沙漠风暴.apk`（167 MB，内含完整数据）与原始数据逐文件对比，
结论是：**汉化补丁把日文（JP）换成了中文**，其它语言没动。

证据：

| 项 | 原版数据 | 修复版 APK |
|---|---|---|
| `data_common.pak` | 20,823,526 B | 20,843,296 B（+19.7 KB） |
| `text.JP.lang` | 87,955 B，日文（`手榴弾経験者`…） | 62,732 B，**中文**（`1. 你: %i`、`其他: %i`…，947 个不同汉字） |
| `text.EN/FR/DE/SP/IT/RU.lang` | 各自语言 | 中文汉字数 **0**（未动） |
| `komatunap.ttf`（日文字体） | 2,734,096 B | **4,413,824 B**（换成覆盖中文的字体） |
| `.glyph` 字形集合 | 日文用字 | **与原版逐字节相同**（仍是日文用字） |
| 其它 | — | `Constants.bin`、`ATROX.ttf`、`HUD.swf`、`mainmenu.swf`、若干贴图/键盘资源也不同（作者的“修复”部分） |

所以在游戏语言菜单里选 **Japanese（日本語）**，显示的就是中文。

## 3. 在 Switch 移植里用这套中文数据

1. 从修复版 APK 里把数据解出来（APK 的
   `assets/sdcard/gameloft/games/sandstorm/` 就是完整数据）：

   ```sh
   python3 tools/extract_apk_data.py 现代战争1沙漠风暴.apk gameloft_zh
   python3 tools/check_data.py gameloft_zh/gameloft/games/sandstorm
   ```

2. 把 `gameloft_zh/gameloft` 整个拷到 SD 卡：

   ```
   sdmc:/switch/mc1_nx/gameloft/games/sandstorm/{data_*.pak, komatunap.ttf, ...}
   ```

   （这份数据是“扁平”布局，正是引擎原生的层级；原来的
   `gameloft/games/sandstorm/sandstorm/` 建议先移走，避免两份数据混在一起。）

3. `config.ini` 里把语言设成日文槽位：

   ```ini
   [display]
   language = jp
   ```

4. APK 仍然可以用 `Modern-Combat-Sandstorm-HD.apk`（引擎库相同尺寸的
   原版构建）或修复版 APK 本身，两者引擎数据格式一致。

## 4. 关于 `.glyph` 缺字：风险比看上去低

修复版只改了 `text.JP.lang` 和字体，**没有重新生成 `.glyph`**。统计：

* 中文文本用到 **898** 个不同汉字；
* 原版 48 个 `*.JP.glyph` 覆盖 **525** 个不同汉字，交集只有 **28.4%**。

乍看会缺很多字，但引擎里的字体栈说明 `.glyph` 只是**预热列表**：

* `libsandstorm.so` 静态链接了 **FreeType**（241 个 `FT_*`、142 个 `TT_*`
  符号）和 gameswf 的 `glyph_provider`——字形是从 TTF 现场光栅化的；
* 相关函数是 `MenuBase::CacheLevelSpecificGlyphs(character*, const char*,
  const char*)`、`MenuBase::PreloadGlyphs`、`Hud::PreloadGameplayGlyphs`、
  `RenderFX::PreloadGlyphs`——名字都是“缓存/预热”，不是“允许列表”。

所以大概率是：**没列进 `.glyph` 的汉字在第一次出现时现场光栅化**（可能有一次
卡顿），之后进缓存。仍需实机确认（进任务简报/对话看中文是否完整、是否有
明显卡顿）。

万一真缺字，修复办法也不难：`.glyph` 就是 **UTF-8 的字符列表**
（`Mission1_briefing.EN.glyph` 仅 60 B，正是那段英文用到的 60 个字符），
把对应中文文本的去重字符按同样方式写回 `Mission*_briefing|dialog|objective.JP.glyph`
即可，不需要官方工具。

## 5. 一句话

* 想要官方语言：7 选 1，`[display] language = en|fr|de|es|it|jp|ru`。
* 想要中文：用修复版数据 + `language = jp`（它已被替换成中文），并做好
  “部分汉字可能不显示、需要补 `.glyph`”的准备。

## 6. 本工作区已经做过的替换

已经用 `tools/apply_zh_files.py` 把修复版里与中文有关的两个文件替换进来了：

| 位置 | 文件 | 现在 |
|---|---|---|
| `gameloft/games/sandstorm/sandstorm/` | `data_common.pak` | 修复版（`text.JP.lang` 是中文，`Constants.bin` 也随包替换） |
| 同上 | `komatunap.ttf` | 修复版 4.4 MB 中文字体 |
| `Modern-Combat-Sandstorm-HD.apk` | `assets/sdcard/gameloft/games/sandstorm/` 下新增上面两个文件 | APK 从 5.2 MB 变成约 28 MB；`lib/armeabi/libsandstorm.so`、`classes.dex`、`AndroidManifest.xml` 都是原来的 |

原文件都备份在 `backup_mc1/`：

```
backup_mc1/data_common.pak.orig
backup_mc1/komatunap.ttf.orig
backup_mc1/Modern-Combat-Sandstorm-HD.apk.orig
```

注意：

* APK 里只放了“与中文有关”的两个文件，不是完整数据；完整的中文数据在
  `gameloft_zh/`（`tools/extract_apk_data.py` 从修复版解出来的 526 个文件）。
* 修复版里其余有差异的文件（`ATROX.ttf`、`HUD.swf`、`mainmenu.swf` 和几个
  `data_*.pak` 的微小差异）经检查**不含中文内容**（SWF 里扫不到成句汉字、
  ATROX 一个 CJK 字形都没有），属于作者的“修复”，本次没有替换。
* 上机时 `config.ini` 仍需 `[display] language = jp`（修复版占用的是日文槽位）。
