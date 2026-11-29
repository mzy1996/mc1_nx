# Modern Combat: Sandstorm HD (Gameloft, 2010, Android) — data & HUD analysis

Scope: the game data in `gameloft/games/sandstorm/sandstorm/` and `libsandstorm.so`
(ELF32 ARM, unstripped). Everything below was verified against the files; items that
are inferred or unfinished are marked **[unverified]**.

Tool: `tools/pak_mc1.py` (list / extract / info / hud). Listings of every pak are in
this folder (`*_listing.txt`, `pak_info.txt`).

---

## 1. Containers

There are **two** container formats in the data folder.

### 1.1 `data_*.pak`, `sfx.pak` — plain ZIP

Verified: the first four bytes are `50 4b 03 04`; the archives carry a normal central
directory and both stored (method 0) and deflate (method 8) entries. `zipfile` reads
them as-is, so the engine links/uses a zip reader with `inflate`. This matches MC2
(`GloftBPHP`), where `<stem>.pak` is a ZIP and `<stem>.header` holds the entry count in
its first `uint32` (see `MC2BP_NX/tools/check_data.py`).

MC1 has **no `.header` files**: the `data_*.pak` are self-contained ZIPs whose entry
names already carry the full path (`data/menus/HUD1.array`, `data/Res.array`, ...).

| pak | entries | stored | uncompressed |
|---|---|---|---|
| data_characters.pak | 469 | 14,070,935 | 28,416,791 |
| data_common.pak | 558 | 20,742,868 | 37,933,190 |
| data_effects.pak | 18 | 131,818 | 337,876 |
| data_objects.pak | 382 | 2,094,805 | 9,273,821 |
| data_scenes.pak | 1059 | 14,750,412 | 37,997,937 |
| data_skybox.pak | 17 | 428,152 | 761,104 |
| data_vehicles.pak | 61 | 2,314,409 | 8,210,575 |
| data_weapons.pak | 146 | 727,034 | 1,965,441 |
| sfx.pak | 502 | 41,984,418 | 42,399,825 |

(Counts exclude the zero-length directory entries that the zips also contain.)

### 1.2 `gll_font.pak`, `gll_res.pak`, `gll_str.pak` — Gameloft resource pak

Not a zip. Little-endian, no magic:

```
u32 recordCount            // includes the terminating sentinel record
u32 version                // always 1 here
recordCount x { u32 hash; u32 offset }   // sorted ascending by hash
payloads...
```

* `offset` of the first payload == `8 + 8*recordCount` (checked on all three paks).
* The last record is `{0xFFFFFFFF, fileSize}`; it terminates the index and gives the
  size of the previous payload (`next.offset - offset`).
* Each payload is `u32 uncompressedSize` followed by a raw **zlib** stream. For every
  entry of all three paks, `zlib.decompress(payload[4:])` produced exactly
  `uncompressedSize` bytes — this is what pins the format down.
* **No names are stored**, only a 32-bit hash, so entries can only be extracted by
  hash (`0x%08x.bin`). Recovering the hash function would let us name them
  **[unverified]** — `gll_str` payloads are per-language `key\0value\0` string tables
  (12 entries = 6 languages x {strings, u16 index table}), `gll_font`/`gll_res`
  payloads are texture atlases (`\x08\x19\x01\x14` header, RGBA).

### 1.3 `oconf.bar`
298 bytes, not parsed. Named in `libsandstorm.so` (`oconf.bar`), so the engine opens
it.

---

## 2. Inventory (data_common.pak)

558 files. Layout inside the zip:

* `data/2d/...` (75) — sprites/atlases, `data/2d/sprites/actions.sprite` etc.
* `data/automat/...` (125) — AI/menu state machines as `.graphml` text
  (`data/automat/menucontrols/sa_thumbstick_*.graphml`, `sa_fire_button.graphml`, ...)
* `data/menus/...` (16) — **the HUD/menu control arrays** (see §3), plus keyboard arrays
* `data/structs/metatypes.gmap` — 715 KB object/metatype map (level objects, not the
  menu struct schema)
* `data/video/...` (3)
* `data/Constants.bin` (111,917), `data/Res.array` (244,731), `data/Story.array` (44),
  `data/TrophyList.array` (612)
* ~348 files at the zip root: `Mission*_briefing|dialog|objective.<LANG>.glyph`
  (localisation glyph caches) and `text.<LANG>.lang` (7 languages)

Full listing: `docs/analysis/data_common_listing.txt`.

**Menus/HUD data lives in `data_common.pak` only** — `data/menus/*.array`. The other
paks hold no menu data; HUD artwork is the loose `HUD.swf` / `HUD_Multi.swf` /
`mainmenu.swf` in the game folder.

---

## 3. HUD / touch-control data

### 3.1 Where it is

`data/menus/` in `data_common.pak`:

| file | bytes | what |
|---|---|---|
| `HUD1.array` | 19,101 | normal HUD |
| `HUD1_lefty.array` | 19,101 | left-handed variant |
| `HUD2.array` | 18,610 | second HUD variant |
| `HUD2_lefty.array` | 18,611 | |
| `HUD3.array` | 20,049 | third HUD variant |
| `HUD3_lefty.array` | 20,049 | |
| `HUDList.array` | 32 | 3 x (id, id+1) pairs — not a control array **[unverified]** |
| `keyboard*.array`, `BG_keyboard.array` | 1.7–12.8 KB | on-screen keyboard (same format, type 0 only) |

This is MC1's equivalent of MC2's `menus/HUDs/HUD1.array`. MC2's `tools/hud_dump.py`
only *guesses* at the record layout (it scans for length-prefixed names and assumes 16
little-endian ints with x,y at index 13/14). MC1's format is different and is decoded
exactly below; the same tool should be re-pointed at MC1 with this layout.

### 3.2 Record format (verified against the engine)

`MenuEngine::CreateAndLoadControl(DataStream&, MenuControl*, int, int)` at `0x24854c`
peeks a `uint32` type and dispatches to `Structs::<T>Pure::Read` + `<T>::Load`:

| type | class | `Structs::*Pure::Read` |
|---|---|---|
| 0,1,2 | `MenuControl` | `MenuControlPure::Read` 0x247f50 |
| 3 | `Digits` | `DigitsPure::Read` 0x2483b4 (base + 4 int) |
| 4 | `Thumbstick` | base only (`ThumbstickPure` has no extra fields) |
| 5 | `TouchPad` | `TouchPadPure::Read` 0x248258 (base + 1 string + 7 int) |
| 6 | `ThumbstickBase` | `ThumbstickBasePure::Read` 0x2482f4 (base + 1 string + **10** int) |
| 7 | `ThumbstickTip` | `ThumbstickTipPure::Read` 0x2482cc (base + 1 string) |
| 8 | `ReticleTargetter` | `ReticleTargetterPure::Read` 0x24838c (base + 1 int) |

Everything is **big-endian**: the loader builds its `DataStream` with endian == 1, and
little-endian reads only yield nonsense. A string is `u32 length` + that many bytes,
**no padding**, so later reads can be unaligned. Each record ends with
`u32 nchildren` + that many child records (recursive).

`MenuControlPure` (232 bytes, then the type-specific fields):

| offset | field |
|---|---|
| 0x000 | i32 type (repeated) |
| 0x004 | i32 n + n strings |
| 0x00c | i32 n + n strings |
| 0x014, 0x01c, 0x024, 0x02c | i32 n + n i32 (four int arrays) |
| 0x034 | string |
| 0x038 | 25 x i32 |
| **0x09c** | **string = control NAME** |
| 0x0a0 | i32 |
| 0x0a4, 0x0ac | i32 n + n i32 |
| **0x0b4** | i32 zone shape: 0 = rectangle, 1 = disc, 3 = disc + angle |
| 0x0b8, 0x0bc | i32 width, height (-1 = take it from the animation) |
| 0x0c0, 0x0c4, 0x0c8 | i32 |
| 0x0cc | i32 text id |
| **0x0d0, 0x0d4** | **i32 hit width, hit height** |
| 0x0d8 | string |
| 0x0dc | i32 |
| **0x0e0, 0x0e4** | **i32 x, y** |

Evidence: `MenuControl::Load` (`0x23dad0`) copies pure+0x9c → control+0xdc (the name),
pure+0xe0/0xe4 → control+0x34/0x38 (the position, converted to float), pure+0xb8/0xbc →
+0xf8/0xfc (size), pure+0xb4 → +0x108 (shape), pure+0xd0/0xd4 → +0x100/0x104 (hit size);
`MenuControl::IsRelativePointInZone` (`0x23e330`) tests `|dx| <= w/2 && |dy| <= h/2` for
shape 0 and `sqrt(dx^2+dy^2) <= w/2` for shapes 1 and 3 — so **x,y is the centre of the
control, and w/h is the touch zone** (not the artwork size).

Sanity check of the decoder: all 8 `keyboard*.array` files parse to exactly their file
size, and all six HUD arrays parse to `fileSize - 242` with a clean tree.

### 3.3 Design space: 854 x 480

* `Thumbstick_camera` (the look area) and its `TouchPad` child are 854 x 480 — the
  whole screen.
* full-screen overlays (`damage_overlay`, `flash_overlay`, `cutscene_bars`) and the
  reticle sit at (427, 240) = the centre.
* buttons sit on the corners/edges: `crouch` (0,480), `iron_sight` (854,480).

So MC1 lays the HUD out in an **854x480 design space** (FWVGA, the 2010 flagship
Android resolution), not MC2's 1024x600. The engine resolves positions at runtime
(`MenuControl::ResolvePosition` 0x23c6a8) and the port must scale design → screen
(`x * screenW/854`, `y * screenH/480`), the same way `MC2BP_NX/source/mc2_input.c`
scales its 1024x600 coordinates.

### 3.4 HUD1 control table (design space 854x480)

`x,y` = record values (centre). `w,h` = artwork size when the record carries one.
`hit` = touch zone (the number that matters for synthesising touches). `abs` = sum of
x/y down the tree (what `ResolvePosition` produces for the un-anchored controls;
anchored ones can differ **[unverified]**).

| name | class | x | y | abs_x | abs_y | w | h | hit_w | hit_h | zone |
|---|---|---|---|---|---|---|---|---|---|---|
| HUD (root) | MenuControl | 0 | 0 | 0 | 0 | -1 | -1 | -1 | -1 | 0 |
| damage_overlay | MenuControl | 427 | 240 | 427 | 240 | -1 | -1 | -1 | -1 | 0 |
| flash_overlay | MenuControl | 427 | 240 | 427 | 240 | -1 | -1 | -1 | -1 | 0 |
| **Thumbstick_camera** | Thumbstick | 427 | 240 | 427 | 240 | **854** | **480** | -1 | -1 | 0 |
| Thumbstick_camera_base | TouchPad | 0 | 0 | 427 | 240 | 854 | 480 | -1 | -1 | 0 |
| Thumbstick_camera2 | Thumbstick | 427 | 240 | 427 | 240 | 854 | 480 | -1 | -1 | 0 |
| Thumbstick_camera_base2 | TouchPad | 0 | 0 | 427 | 240 | 854 | 480 | -1 | -1 | 0 |
| show_mp_stats | MenuControl | 400 | 24 | 400 | 24 | -1 | -1 | -1 | -1 | 0 |
| **iron_sight** (aim) | MenuControl | 854 | 480 | 854 | 480 | -1 | -1 | **160** | **160** | 0 |
| **crouch** | MenuControl | 0 | 480 | 0 | 480 | -1 | -1 | **160** | **160** | 0 |
| **Thumbstick_move** | Thumbstick | **145** | **360** | 145 | 360 | -1 | -1 | -1 | -1 | 1 |
| Thumbstick_move_base | ThumbstickBase | 0 | 0 | 145 | 360 | **175** | **175** | -1 | -1 | 1 |
| Thumbstick_move_tip | ThumbstickTip | 0 | 0 | 145 | 360 | -1 | -1 | -1 | -1 | 1 |
| move_dead_zone | MenuControl | 150 | 340 | 150 | 340 | 250 | 250 | -1 | -1 | 1 |
| **grenadeThrow** | Thumbstick | 569 | 360 | 569 | 360 | 640 | 480 | -1 | -1 | 1 |
| leftRight | MenuControl | 569 | 360 | 569 | 360 | -1 | -1 | -1 | -1 | 0 |
| upDown | MenuControl | 569 | 360 | 569 | 360 | -1 | -1 | -1 | -1 | 0 |
| **weapon_selector** | MenuControl | 740 | 39 | 740 | 39 | -1 | -1 | **200** | **80** | 0 |
| active_ammo | Digits | -36 | 9 | 704 | 48 | -1 | -1 | -1 | -1 | 0 |
| active_gun_ammo | Digits | -80 | 9 | 660 | 48 | -1 | -1 | -1 | -1 | 0 |
| slash | MenuControl | -47 | 9 | 693 | 48 | 50 | 25 | -1 | -1 | 0 |
| weapon_ammo_empty | MenuControl | -30 | 30 | 710 | 69 | -1 | -1 | -1 | -1 | 0 |
| weapon_ammo_full | MenuControl | -30 | 30 | 710 | 69 | -1 | -1 | -1 | -1 | 0 |
| turret_heat / heat2 | MenuControl | 0 | 30 | 740 | 69 | 50 | 25 | -1 | -1 | 0 |
| active_weapon_slot | MenuControl | 68 | 23 | 808 | 62 | -1 | -1 | -1 | -1 | 0 |
| weapon_slot1 / slot2 | MenuControl | 0 | 0 | 808 | 62 | -1 | -1 | -1 | -1 | 0 |
| health_bar_target* | MenuControl | 350/132 | 6/7/20 | | | -1 | -1 | -1 | -1 | 0 |
| **grenade_selector** | MenuControl | 795 | 135 | 795 | 135 | -1 | -1 | -1 | -1 | 0 |
| active_grenade | MenuControl | 0 | 0 | 795 | 135 | -1 | -1 | -1 | -1 | 0 |
| num_grenades | Digits | 0 | 15 | 795 | 150 | 50 | 25 | -1 | -1 | 0 |
| tank_grenade_fire | MenuControl | 795 | 135 | 795 | 135 | -1 | -1 | -1 | -1 | 0 |
| **Fire** | MenuControl | **725** | **352** | 725 | 352 | -1 | -1 | **130** | **130** | 1 |
| Fire2 | MenuControl | 70 | 352 | 70 | 352 | -1 | -1 | 130 | 130 | 0 |
| CoverHud / CoverProgressBar / CoverRed | MenuControl | 427 | 397 | 427 | 397 | -1 | -1 | -1 | -1 | 0 |
| **PauseButton** | MenuControl | 0 | 0 | 0 | 0 | -1 | -1 | **160** | **160** | 0 |
| Action0..3 | MenuControl | 427 | 352 | 427 | 352 | -1 | -1 | -1 | -1 | 0 |
| ActionMeterBG / ActionMeter | MenuControl | 427 | 365 | 427 | 365 | -1 | -1 | -1 | -1 | 0 |
| **GrenadeThrowback** | MenuControl | 427 | 397 | 427 | 397 | -1 | -1 | -1 | -1 | 0 |
| **MeleeBack** | MenuControl | 427 | 397 | 427 | 397 | -1 | -1 | -1 | -1 | 0 |
| Debug | MenuControl | 80 | 17 | 80 | 17 | -1 | -1 | -1 | -1 | 0 |
| FPS | Digits | -4 | 0 | 76 | 17 | 30 | 30 | -1 | -1 | 0 |
| Timer | MenuControl | 427 | 40 | 427 | 40 | -1 | -1 | -1 | -1 | 0 |
| TimerMin / TimerSec | Digits | -16 / 8 | 0 | 411/435 | 40 | 30 | 30 | -1 | -1 | 0 |
| Reticle | Thumbstick | 427 | 240 | 427 | 240 | -1 | -1 | -1 | -1 | 1 |
| ReticleBase | ThumbstickBase | 0 | 0 | 427 | 240 | -1 | -1 | -1 | -1 | 1 |
| ReticleBaseIronSightTransition | ThumbstickBase | 0 | 0 | 427 | 240 | 320 | 320 | -1 | -1 | 1 |
| ReticleBaseMeleeTransition | ThumbstickBase | 0 | 0 | 427 | 240 | 320 | 320 | -1 | -1 | 1 |
| ReticleTarget | ThumbstickTip | 0 | 0 | 427 | 240 | -1 | -1 | -1 | -1 | 1 |
| ReticleTargetter | ReticleTargetter | 0 | 0 | 427 | 240 | -1 | -1 | 40 | 40 | 1 |
| reticle_up/down/left/right | MenuControl | 0 | 0 | 427 | 240 | -1 | -1 | -1 | -1 | 0 |
| ReticleTurret | Thumbstick | 427 | 180 | 427 | 180 | -1 | -1 | -1 | -1 | 1 |
| ipod_library_previous / next | MenuControl | 220 / 260 | 310 | | | -1 | -1 | -1 | -1 | 0 |
| damage_direction / grenade_direction / flash_grenade_direction | MenuControl | 427 | 240 | 427 | 240 | -1 | -1 | -1 | -1 | 0 |
| cutscene_bars | MenuControl | 427 | 240 | 427 | 240 | -1 | -1 | -1 | -1 | 0 |

Notes:
* `Fire` is a **disc of diameter 130 (radius 65)** at (725,352) — bottom-right.
* `iron_sight` (aim/ADS) is at the **exact bottom-right corner** (854,480) with a
  160x160 square zone, i.e. half the zone is off-screen; `crouch` is the mirror at the
  bottom-left corner (0,480).
* **There is no separate `reload` control.** The weapon widget `weapon_selector`
  (740,39, 200x80 zone) is the tap-to-reload / swipe-to-switch target — the same
  behaviour `MC2BP_NX` implements with a gesture on its weapon icon.
* `GrenadeThrowback` and `MeleeBack` carry no hit zone in this file (`-1`); they are
  activated by script (`Hud::ActivateButton`), so **do not synthesise touches on them**
  **[unverified]**.
* `right side look area` = `Thumbstick_camera` = the whole 854x480 screen centred at
  (427,240); its child `TouchPad` (type 5) carries seven extra ints
  `[0, 400, 700, 250, 350, 600, 150]` (camera2: `[0, 700, 1000, 400, 500, 800, 200]`)
  which look like dead-zone/sensitivity curve parameters **[unverified]**.
* The file's last 242 bytes are a byte-identical duplicate of the first child
  (`damage_overlay`); the engine reads a single control per file
  (`MenuEngine::Push/CreateAndLoadControl`), so it is ignored. All six HUD arrays have
  it.

### 3.5 Virtual thumbstick geometry (move stick)

* container `Thumbstick_move` (type 4): centre **(145, 360)**, disc zone.
* `Thumbstick_move_base` (type 6): 175 x 175 at the same centre → the visible ring,
  **radius 87.5** in design units. Extra ints:
  `[72, 0, 100, 150, 50, -1, 100, 150, 50, -1]` and the string `"Thumbstick_move_tip"`.
* `Thumbstick_move_tip` (type 7): the knob, same centre.
* `move_dead_zone`: 250 x 250 disc at (150,340) → **radius 125**, i.e. the maximum
  deflection the stick reports.

For the Switch pad the practical numbers are: centre (145,360), ring radius 87.5,
travel radius up to 125; the look area is the full 854x480 screen, so a right-stick
deflection can simply be sent as a touch anywhere on screen (as `mc2_input.c` does).

HUD2/HUD3 differ: the stick is wrapped in `MoveThumbstickContainer` at (80,240) with a
285x480 box, and the `Thumbstick_move` subtree is nested one level deeper. HUD2 has no
`Fire2`; HUD3 (20,049 B) is the largest **[diffs only spot-checked]**.

---

## 4. Flash HUD (`HUD.swf`, `HUD_Multi.swf`, `mainmenu.swf`)

Minimal header parse (no external tools):

| file | signature | version | stage (px) | fps | frames | bytes |
|---|---|---|---|---|---|---|
| HUD.swf | `FWS` (uncompressed) | 8 | **480 x 320** | 30 | 1 | 631,167 |
| HUD_Multi.swf | `FWS` | 8 | **480 x 320** | 30 | 1 | 685,326 |
| mainmenu.swf | `CWS` (zlib) | 8 | **480 x 320** | 30 | 1 | 968,474 stored / 6,608,494 uncompressed |

So the Flash artwork is authored for a **480x320** stage — a different design space from
the 854x480 control arrays. The `.array` controls are the ones the engine hit-tests;
the SWF is the artwork/animation source (`HUD.swf` has 3,709 `PlaceObject2`, 152
`DefineSprite`, 83 `DefineEditText`; `mainmenu.swf` has 8,968 / 276 / 106).

Named instance extraction: **[unverified]** — a 150-line tag walker was written and run,
but it did not stay in sync through the sprite timelines (it recovered only a handful of
bogus names). The authoritative control names/positions are in the `.array` files
(§3.4), so this was not pursued further.

---

## 5. Files the engine reads at boot (evidence from `libsandstorm.so`)

String literals in the binary (`strings_mc1.txt`):

```
0040d160  /sdcard/gameloft/games/sandstorm
0040d190  /sdcard/gameloft/games/sandstorm/
00410abc  /sdcard/gameloft/games/sandstorm/data_common.pak
00411294  /sdcard/gameloft/games/sandstorm/data_characters.pak
004112cc  /sdcard/gameloft/games/sandstorm/data_effects.pak
00411300  /sdcard/gameloft/games/sandstorm/data_objects.pak
00411334  /sdcard/gameloft/games/sandstorm/data_scenes.pak
00411368  /sdcard/gameloft/games/sandstorm/data_skybox.pak
0041139c  /sdcard/gameloft/games/sandstorm/data_vehicles.pak
004113d0  /sdcard/gameloft/games/sandstorm/data_weapons.pak
0040fa7c  data/Res.array
004101e8  data/audio/sfx
00423c90  gll_font.pak
00423ca8  gll_res.pak
00423cb4  gll_str.pak
0041fcf4  oconf.bar
00411288  LOGO.mp4
00413fec  .swf            (suffix; the SWF names are built at run time)
```

Practical consequences:

* The eight `data_*.pak` are opened through **absolute** paths; the base dir is
  `/sdcard/gameloft/games/sandstorm/`.
* `data/Res.array` and `data/audio/sfx` are looked up as **paths inside the mounted
  data**, not as host files: `data/Res.array` is a member of `data_common.pak`, and
  `data/audio/sfx` corresponds to the loose `sfx/` folder (the `.ogg` files). So the
  engine treats the paks as a virtual filesystem rooted at the sd folder, with the
  loose folder tree as a fallback.
* `gll_font.pak`, `gll_res.pak`, `gll_str.pak`, `oconf.bar` are **relative** names, i.e.
  resolved against the same base dir.

Minimum required set under the SD folder (all present in this workspace's
`gameloft/games/sandstorm/sandstorm/`):

```
data_common.pak  data_characters.pak  data_effects.pak  data_objects.pak
data_scenes.pak  data_skybox.pak      data_vehicles.pak data_weapons.pak
gll_font.pak     gll_res.pak          gll_str.pak       oconf.bar
HUD.swf          HUD_Multi.swf        mainmenu.swf      LOGO.mp4
sfx/*.ogg        *.ttf (ATROX, CODE2000, komatunap)      ad.png
```

`sfx.pak` is present but **not referenced by any string** in the binary; the engine
opens `data/audio/sfx` (the folder) instead, so `sfx.pak` is likely a build leftover
**[unverified]**.

---

## 6. Open questions

1. `gll_*.pak` entry names: only 32-bit hashes are stored. Identifying the hash
   function would let the three resource paks be named/extracted usefully.
2. `HUDList.array` (32 B) is not a control array: `3, 0xa58, 0xa5a, 0xa5c, 3, 0xa59,
   0xa5b, 0xa5d`. Probably HUD id pairs / text ids. Not needed for input.
3. Anchored controls: `MenuControl::ResolvePosition` honours anchor bits
   (pure+0xec flags, bits 0..4) and can position a control from an anchor instead of
   the parent origin. The `abs_x/abs_y` column is the plain parent sum; a control that
   uses an anchor (e.g. right-aligned widgets) may resolve elsewhere. A frame capture
   would settle it.
4. Whether the engine scales the 854x480 design space to the real screen: MC2's port
   found that it does; MC1 was almost certainly built for 854x480 (FWVGA) and does the
   same, but the scale factor was not located in the binary **[unverified]**.
5. The SWF's named instances (control names + matrix) were not recovered — the tag
   walker needs the `DefineSprite`/`CXFORM` handling finished.
6. `oconf.bar` (298 B) not parsed.
