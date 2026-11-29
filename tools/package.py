#!/usr/bin/env python3
"""package.py -- assemble the SD-card zip from the built artifacts.

The zip is what a player copies to the SD card, so its layout is a contract:

    switch/mc1_nx/mc1_nx.nro
    switch/mc1_nx/README.txt
    docs/FIRST_TEST.txt          (the triage guide, for the PC side)

and nothing else: no sources, no game files, no build output. The version
comes from the README's first line and the NRO from launcher/, so this cannot
package a stale one by accident if the build ran first.

  python3 tools/package.py [out.zip]
"""
import os
import re
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NRO = os.path.join(ROOT, "launcher", "mc1_nx.nro")
README = os.path.join(ROOT, "dist", "README.txt")
GUIDE = os.path.join(ROOT, "docs", "FIRST_TEST.md")


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "dist", "mc1_nx_sd.zip")
    for p in (NRO, README):
        if not os.path.exists(p):
            sys.exit(f"missing {p} -- run ./build.sh and ./launcher/build.sh first")

    with open(README, encoding="utf-8") as f:
        first = f.readline().strip()
    m = re.search(r"([0-9]+\.[0-9]+\.[0-9]+)", first)
    version = m.group(1) if m else "unknown"

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(NRO, "switch/mc1_nx/mc1_nx.nro")
        z.write(README, "switch/mc1_nx/README.txt")
        if os.path.exists(GUIDE):
            z.write(GUIDE, "docs/FIRST_TEST.txt")

    size = os.path.getsize(out)
    print(f"{out}: {version}, {size / 1048576:.2f} MB, "
          f"{len(zipfile.ZipFile(out).namelist())} files")


if __name__ == "__main__":
    main()
