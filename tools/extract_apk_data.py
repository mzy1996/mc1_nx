#!/usr/bin/env python3
"""extract_apk_data.py -- copy the game data an APK carries to a folder.

Some Sandstorm APKs ship the data pack inside the APK itself, under
`assets/sdcard/gameloft/games/sandstorm/` (the Chinese "fixed" APK does; the
5.2 MB Xperia Play downloader does not). This pulls that tree out in the
engine's own flat layout:

    <out>/gameloft/games/sandstorm/data_common.pak
    <out>/gameloft/games/sandstorm/gll_res.pak
    <out>/gameloft/games/sandstorm/sfx/...

which is exactly what /switch/mc1_nx/ expects (the port also accepts the
extra "sandstorm" level a downloaded data pack has).

  python3 tools/extract_apk_data.py <game.apk> [out dir: gameloft_zh]

Then verify it:  python3 tools/check_data.py gameloft_zh/gameloft/games/sandstorm
"""
import os
import sys
import zipfile

PREFIX = "assets/sdcard/gameloft/games/sandstorm/"
DEST = os.path.join("gameloft", "games", "sandstorm")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    apk = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else "gameloft_zh"
    base = os.path.join(out, DEST)
    os.makedirs(base, exist_ok=True)

    n = total = 0
    with zipfile.ZipFile(apk) as z:
        entries = [i for i in z.infolist()
                   if i.filename.startswith(PREFIX) and not i.filename.endswith("/")]
        if not entries:
            sys.exit(f"{apk}: no {PREFIX}* entries (this APK is a stub: it "
                     f"downloads the data instead of carrying it)")
        for i in entries:
            rel = i.filename[len(PREFIX):]
            dst = os.path.join(base, rel.replace("/", os.sep))
            os.makedirs(os.path.dirname(dst) or base, exist_ok=True)
            with z.open(i) as src, open(dst, "wb") as f:
                while True:
                    chunk = src.read(1 << 20)
                    if not chunk:
                        break
                    f.write(chunk)
            n += 1
            total += i.file_size
    print(f"{out}: {n} files, {total / 1048576:.1f} MB under {base}")


if __name__ == "__main__":
    main()
