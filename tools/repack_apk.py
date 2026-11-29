#!/usr/bin/env python3
"""repack_apk.py -- wrap a bare libsandstorm.so in an APK the port accepts.

Some sources ship the engine library on its own (an .so extracted from an
APK, or a data pack's copy). The port only needs `lib/armeabi/libsandstorm.so`
and a readable AndroidManifest.xml (for the package name), so this builds a
minimal APK around the library from a donor APK's manifest:

  python3 tools/repack_apk.py <libsandstorm.so> <donor.apk> <out.apk>
"""
import sys
import zipfile

LIB_ENTRY = "lib/armeabi/libsandstorm.so"


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    lib, donor, out = sys.argv[1:]
    with open(lib, "rb") as f:
        data = f.read()
    with zipfile.ZipFile(donor) as z:
        manifest = z.read("AndroidManifest.xml")

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("AndroidManifest.xml", manifest)
        z.writestr(LIB_ENTRY, data)
    print(f"{out}: {LIB_ENTRY} ({len(data)} bytes) + the donor's manifest")


if __name__ == "__main__":
    main()
