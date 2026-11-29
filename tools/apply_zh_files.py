#!/usr/bin/env python3
"""Put the Chinese files of the fixed APK into the local data folder and APK.

The fixed "现代战争1沙漠风暴.apk" (Bilibili, 阳光的酥皮) carries the game data
under assets/sdcard/gameloft/games/sandstorm/ and its Chinese localisation is
two files:

  data_common.pak   its text.JP.lang is Chinese (the patch replaced the
                    Japanese slot; Constants.bin differs too, inside this pak)
  komatunap.ttf     the CJK font the patch ships for that slot

Everything else in it differs only by the author's unrelated "fix" changes
(SWFs, ATROX, some paks re-compressed) or not at all (gll_*.pak, oconf.bar,
CODE2000.ttf, the .glyph sets).

This script:

  1. backs up the local originals into backup_mc1/
  2. copies the two files over the local data folder
  3. writes the same two files into the local APK, under the fixed APK's own
     asset path (assets/sdcard/gameloft/games/sandstorm/), keeping every
     other APK entry as it was (engine library, dex, manifest)
  4. verifies both

  python3 tools/apply_zh_files.py <fixed.apk> [local.apk] [data dir]
"""
import hashlib
import os
import shutil
import sys
import zipfile

SRC_PREFIX = "assets/sdcard/gameloft/games/sandstorm/"
FILES = ["data_common.pak", "komatunap.ttf"]
BACKUP = "backup_mc1"


def sha1_file(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def backup(path):
    if not os.path.exists(path):
        return
    os.makedirs(BACKUP, exist_ok=True)
    dst = os.path.join(BACKUP, os.path.basename(path) + ".orig")
    if os.path.exists(dst):
        print(f"  backup already there: {dst}")
        return
    shutil.copy2(path, dst)
    print(f"  backed up {path} -> {dst}")


def copy_into_apk(apk, fixed, files):
    tmp = apk + ".new"
    with zipfile.ZipFile(apk) as old, zipfile.ZipFile(tmp, "w") as new:
        for info in old.infolist():
            data = old.read(info.filename)
            zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            zi.compress_type = info.compress_type
            zi.external_attr = info.external_attr
            new.writestr(zi, data)
        with zipfile.ZipFile(fixed) as fz:
            for name in files:
                data = fz.read(SRC_PREFIX + name)
                new.writestr(SRC_PREFIX + name, data, compress_type=zipfile.ZIP_DEFLATED)
    os.replace(tmp, apk)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    fixed = sys.argv[1]
    apk = sys.argv[2] if len(sys.argv) > 2 else "Modern-Combat-Sandstorm-HD.apk"
    data = sys.argv[3] if len(sys.argv) > 3 else os.path.join(
        "gameloft", "games", "sandstorm", "sandstorm")

    if not os.path.exists(fixed):
        sys.exit(f"{fixed}: not found")
    with zipfile.ZipFile(fixed) as z:
        have = [n for n in FILES if SRC_PREFIX + n in z.namelist()]
    if len(have) != len(FILES):
        sys.exit(f"{fixed}: missing {set(FILES) - set(have)} under {SRC_PREFIX}")

    print("1. backups")
    backup(os.path.join(data, "data_common.pak"))
    backup(os.path.join(data, "komatunap.ttf"))
    backup(apk)

    print("2. the local data folder")
    with zipfile.ZipFile(fixed) as z:
        for name in FILES:
            dst = os.path.join(data, name)
            tmp = dst + ".tmp"
            with z.open(SRC_PREFIX + name) as src, open(tmp, "wb") as f:
                shutil.copyfileobj(src, f, 1 << 20)
            os.replace(tmp, dst)
            print(f"  {dst}: {os.path.getsize(dst)} bytes, sha1 {sha1_file(dst)[:16]}")

    print("3. the local APK")
    copy_into_apk(apk, fixed, FILES)
    print(f"  {apk}: {os.path.getsize(apk)} bytes")

    print("4. verify")
    ok = True
    with zipfile.ZipFile(apk) as z:
        names = z.namelist()
        for need in ["lib/armeabi/libsandstorm.so", "AndroidManifest.xml"] + [
                SRC_PREFIX + n for n in FILES]:
            print(f"  {'ok ' if need in names else 'MISSING '}{need}")
            ok = ok and need in names
    # the Chinese text really is in the data folder's pak now
    with zipfile.ZipFile(os.path.join(data, "data_common.pak")) as z:
        jp = z.read("text.JP.lang")
        has_cn = "你" in jp.decode("utf-8", "ignore")
        print(f"  data_common.pak text.JP.lang: {len(jp)} bytes, Chinese sample "
              f"{'found' if has_cn else 'NOT FOUND'}")
        ok = ok and has_cn
    print("done" if ok else "PROBLEMS -- see above")


if __name__ == "__main__":
    main()
