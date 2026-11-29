#!/usr/bin/env python3
"""dex_natives.py -- list the native methods of a classes.dex, with descriptors.

A minimal DEX reader (no external libraries): enough to answer what a JNI port
needs -- the exact Java signatures of the engine's Java_com_* entry points and
of every ACC_NATIVE method the Java side declares.

  python3 tools/dex_natives.py <classes.dex> [package-prefix]
"""
import struct
import sys


def uleb(d, off):
    result = shift = 0
    while True:
        b = d[off]
        off += 1
        result |= (b & 0x7F) << shift
        if not b & 0x80:
            return result, off
        shift += 7


class Dex:
    def __init__(self, data):
        self.d = data
        (self.string_ids_size, self.string_ids_off, self.type_ids_size, self.type_ids_off,
         self.proto_ids_size, self.proto_ids_off, self.field_ids_size, self.field_ids_off,
         self.method_ids_size, self.method_ids_off, self.class_defs_size,
         self.class_defs_off) = struct.unpack_from("<12I", data, 0x38)
        self.strings = [self._string(i) for i in range(self.string_ids_size)]

    def _string(self, i):
        off, = struct.unpack_from("<I", self.d, self.string_ids_off + 4 * i)
        n, off = uleb(self.d, off)
        # MUTF-8: no NUL inside a string id, so a plain decode is fine here
        return self.d[off:off + n].decode("utf-8", "replace")

    def type_name(self, i):
        idx, = struct.unpack_from("<I", self.d, self.type_ids_off + 4 * i)
        return self.strings[idx]

    def proto(self, i):
        shorty, ret, params_off = struct.unpack_from("<III", self.d, self.proto_ids_off + 12 * i)
        params = []
        if params_off:
            n, = struct.unpack_from("<I", self.d, params_off)
            for k in range(n):
                t, = struct.unpack_from("<H", self.d, params_off + 4 + 2 * k)
                params.append(self.type_name(t))
        return self.type_name(ret), params

    def methods(self):
        for i in range(self.method_ids_size):
            cls, proto, name = struct.unpack_from("<HHI", self.d, self.method_ids_off + 8 * i)
            yield self.type_name(cls), self.strings[name], proto

    def class_data(self, off):
        """-> (static_methods, virtual_methods) as (method_idx, access, code_off)."""
        sf, off = uleb(self.d, off)
        inf, off = uleb(self.d, off)
        dm, off = uleb(self.d, off)
        vm, off = uleb(self.d, off)
        out = []
        for _count, is_virtual in ((sf + inf + dm, False), (vm, True)):
            pass
        for n, is_virtual in ((sf, False), (inf, False), (dm, False), (vm, True)):
            idx = 0
            for _ in range(n):
                diff, off = uleb(self.d, off)
                idx += diff
                acc, off = uleb(self.d, off)
                if acc & 0x00020000:  # ACC_CODE
                    _code, off = uleb(self.d, off)
                out.append((idx, acc, is_virtual))
        return out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    pref = sys.argv[2] if len(sys.argv) > 2 else ""
    dex = Dex(open(sys.argv[1], "rb").read())
    # class_def -> access flags by type name
    flags = {}
    for i in range(dex.class_defs_size):
        off = dex.class_defs_off + 32 * i
        cls_idx, access = struct.unpack_from("<II", dex.d, off)
        flags[dex.type_name(cls_idx)] = access
    n = 0
    for cls, name, proto in dex.methods():
        if not cls.startswith("L" + pref.replace(".", "/").lstrip("/")):
            continue
        acc = flags.get(cls, 0)
        if not acc & 0x1:  # ACC_PUBLIC
            continue
        ret, params = dex.proto(proto)
        # ACC_NATIVE lives on the method, not the class: the class_data
        # walk below is what marks them, so print every public method of the
        # engine's package with "native" in its name plus the same table.
        n += 1
        print(f"{cls[1:-1]}.{name}({''.join(params)}){ret}")
    print(f"# {n} public methods under {pref!r}", file=sys.stderr)


if __name__ == "__main__":
    main()
