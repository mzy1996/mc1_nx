#!/bin/sh
# build.sh -- build mc1_nx.nsp with devkitARM + libnx32, no Docker.
#
# This machine has the same pieces natively, in MSYS2:
#   * devkitARM / devkitA64 / switch-tools from devkitPro;
#   * libnx32 installed at $(DEVKITPRO)/libnx32;
#   * Mesa built into ./portlibs32 (mesa32, Mesa 20.1 + nouveau).
# Run from MSYS2:  ./build.sh [make args]   (e.g. ./build.sh clean)
#
# After a build the two artifact checks run on their own: the NSO's segments
# and hashes (check_nso.py) and whether the launcher could install and
# retarget this NSP at all (check_npdm.py). Both are what a console would
# reject silently, so they are cheaper to catch here.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO
export DEVKITARM="$DEVKITPRO/devkitARM"
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"

TARGET=mc1_nx
PROGRAM_ID=0x01000000000010D3

make -C "$HERE" -j"$(nproc)" "$@"

case " $* " in
*" clean "* | *" rt-files "*) exit 0 ;;
esac

[ -f "$HERE/$TARGET.nsp" ] || exit 0
PY=python3
command -v "$PY" >/dev/null 2>&1 || PY=python
"$PY" "$HERE/tools/check_nso.py" "$HERE/build/$TARGET.nso" "$HERE/$TARGET.elf"
"$PY" "$HERE/tools/check_npdm.py" "$HERE/$TARGET.nsp" "$PROGRAM_ID"
