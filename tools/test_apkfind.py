#!/usr/bin/env python3
"""test_apkfind.py -- build the folders/tools for tools/test_apkfind.c.

Creates test_apkfind/ with two zips standing in for the game's APKs (one with
lib/armeabi/libsandstorm.so, one with lib/armeabi-v7a/libsandstorm.so) and
compiles/runs the host test with the MSYS2 gcc, without any game content:

  python3 tools/test_apkfind.py
"""
import os
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
WORK = os.path.join(ROOT, "test_apkfind")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    for name, entry in (("a.apk", "lib/armeabi/libsandstorm.so"),
                        ("b.apk", "lib/armeabi-v7a/libsandstorm.so")):
        with zipfile.ZipFile(os.path.join(WORK, name), "w") as z:
            z.writestr(entry, b"\x7fELF fake")
            z.writestr("AndroidManifest.xml", b"package='com.gameloft.android.GAND.GloftMCHP'")
    exe = os.path.join(WORK, "test_apkfind.exe")
    cmd = ["gcc", "-O1", "-o", exe, os.path.join(HERE, "test_apkfind.c"),
           os.path.join(ROOT, "runtime", "source", "rt_apkfind.c"),
           "-I" + os.path.join(ROOT, "runtime", "source")]
    print(" ".join(cmd))
    subprocess.check_call(cmd)
    r = subprocess.call([exe, WORK])
    return r


if __name__ == "__main__":
    sys.exit(main())
