#!/bin/sh
# package.sh -- build both artifacts, verify them, and make the SD-card zip.
#
#   ./package.sh          -> dist/mc1_nx_sd_v<version>.zip
#
# The version is the one in dist/README.txt's first line; bump it there (and
# in the Makefiles) before packaging a release.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
cd "$HERE"

./build.sh
./launcher/build.sh

VERSION=$(sed -n '1s/.*[^0-9]\([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\).*/\1/p' dist/README.txt)
[ -n "$VERSION" ] || { echo "package.sh: no version in dist/README.txt"; exit 1; }

python3 tools/package.py "dist/mc1_nx_sd_v$VERSION.zip"
