#!/usr/bin/env python3
"""check_data.py -- verify a copied game data folder before booting the game.

The engine mounts the eight data_*.pak as its virtual file system; they are
plain ZIPs (verified: `PK\\x03\\x04`, stored and deflated entries, real entry
names). The three gll_*.pak are not ZIPs: they are Gameloft resource paks
(u32 count, u32 version, then {hash, offset} records and zlib payloads), and
they are checked here by structure only.

  python3 tools/check_data.py [the data folder]

Default: gameloft/games/sandstorm/sandstorm (and the flat
gameloft/games/sandstorm is accepted too). Exit 0 when the folder is usable.
"""
import os
import struct
import sys
import zipfile
import zlib

DATA_PAKS = ["data_common", "data_characters", "data_effects", "data_objects",
             "data_scenes", "data_skybox", "data_vehicles", "data_weapons"]
GLL_PAKS = ["gll_font", "gll_res", "gll_str"]
# Loose files the engine opens before it can draw anything.
LOOSE = ["HUD.swf", "mainmenu.swf", "oconf.bar", "LOGO.mp4"]


def find_root(argv):
    if len(argv) > 1:
        return argv[1]
    for cand in ("gameloft/games/sandstorm/sandstorm", "gameloft/games/sandstorm"):
        if os.path.isdir(cand):
            return cand
    return "gameloft/games/sandstorm/sandstorm"


def check_zip(path):
    try:
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            broken = z.testzip()
    except zipfile.BadZipFile as e:
        return 0, f"not a readable zip: {e}"
    if broken is not None:
        return 0, f"{broken} fails its CRC -- the copy is damaged"
    return len(names), f"{len(names)} entries, CRC ok"


def check_gll(path):
    with open(path, "rb") as f:
        d = f.read()
    if len(d) < 16:
        return "too small"
    count, version = struct.unpack_from("<II", d, 0)
    if not (1 < count < 1 << 20) or version != 1:
        return f"unexpected header (count {count}, version {version})"
    if 8 + 8 * count > len(d):
        return "index runs past the end"
    first, = struct.unpack_from("<I", d, 8 + 4)
    if first != 8 + 8 * count:
        return f"first payload at {first}, expected {8 + 8 * count}"
    # every payload: u32 uncompressed size + zlib stream
    offs = [struct.unpack_from("<I", d, 8 + 8 * i + 4)[0] for i in range(count)]
    for i in range(count - 1):
        a, b = offs[i], offs[i + 1]
        if not (8 + 8 * count <= a < b <= len(d)):
            return f"record {i}: bad offsets {a}..{b}"
        try:
            raw = zlib.decompress(d[a + 4:b])
        except zlib.error as e:
            return f"record {i}: {e}"
        want, = struct.unpack_from("<I", d, a)
        if len(raw) != want:
            return f"record {i}: {len(raw)} bytes, header says {want}"
    return f"{count} records, zlib ok"


def main():
    root = find_root(sys.argv)
    if not os.path.isdir(root):
        sys.exit(f"{root}: not a directory")
    print(f"data folder: {root}")
    bad = 0

    for name in DATA_PAKS:
        p = os.path.join(root, name + ".pak")
        if not os.path.exists(p):
            print(f"  {name + '.pak':24} MISSING")
            bad += 1
            continue
        n, msg = check_zip(p)
        print(f"  {name + '.pak':24} {os.path.getsize(p):>12} bytes  {msg}")
        if not n:
            bad += 1

    for name in GLL_PAKS:
        p = os.path.join(root, name + ".pak")
        if not os.path.exists(p):
            print(f"  {name + '.pak':24} MISSING")
            bad += 1
            continue
        try:
            msg = check_gll(p)
        except Exception as e:  # a truncated file, mostly
            msg = f"unreadable: {e}"
        print(f"  {name + '.pak':24} {os.path.getsize(p):>12} bytes  {msg}")
        if "ok" not in msg:
            bad += 1

    for name in LOOSE:
        p = os.path.join(root, name)
        size = os.path.getsize(p) if os.path.exists(p) else -1
        print(f"  {name:24} {'MISSING' if size < 0 else f'{size:>12} bytes'}")
        if size <= 0:
            bad += 1

    sfx = os.path.join(root, "sfx")
    n = len([f for f in os.listdir(sfx) if f.endswith(".ogg")]) if os.path.isdir(sfx) else 0
    print(f"  {'sfx/':24} {n:>12} .ogg files")
    if n == 0:
        bad += 1

    if bad:
        sys.exit(f"{bad} problem(s) in {root}")
    print(f"{root}: ok")


if __name__ == "__main__":
    main()
