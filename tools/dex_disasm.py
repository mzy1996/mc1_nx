#!/usr/bin/env python3
"""dex_disasm.py -- a tiny DEX method disassembler, enough to read a call site.

Prints one method's instructions (offset, opcode, operands, and for invoke*
the target class.name+sig), so a port can read the exact arguments the Java
side passes to a native method.

  python3 tools/dex_disasm.py <classes.dex> <ClassSimpleName> <methodName>
"""
import struct
import sys


def uleb(d, off):
    r = s = 0
    while True:
        b = d[off]
        off += 1
        r |= (b & 0x7F) << s
        if not b & 0x80:
            return r, off
        s += 7


WIDTH2 = set([0x02, 0x05, 0x08, 0x13, 0x15, 0x16, 0x17, 0x19, 0x1A, 0x1C, 0x1F, 0x20, 0x22, 0x23,
              0x29, 0x2D, 0x2E, 0x2F, 0x30, 0x31] +
             list(range(0x32, 0x3E)) + list(range(0x44, 0x6E)) + list(range(0x90, 0xB0)) +
             list(range(0xD0, 0xE3)) + [0xFE, 0xFF])
WIDTH3 = set([0x03, 0x06, 0x09, 0x14, 0x18, 0x1B, 0x24, 0x25, 0x26, 0x2A, 0x2B, 0x2C] +
             list(range(0x6E, 0x73)) + list(range(0x74, 0x79)) + [0xFC, 0xFD] + [0xFA])


class Dex:
    def __init__(self, data):
        self.d = data
        (self.nstr, self.str_off, self.ntype, self.type_off, self.nproto, self.proto_off,
         self.nfield, self.field_off, self.nmethod, self.method_off, self.nclass,
         self.class_off) = struct.unpack_from("<12I", data, 0x38)
        self.strings = []
        for i in range(self.nstr):
            off, = struct.unpack_from("<I", data, self.str_off + 4 * i)
            n, off = uleb(data, off)
            self.strings.append(data[off:off + n].decode("utf-8", "replace"))

    def type(self, i):
        idx, = struct.unpack_from("<I", self.d, self.type_off + 4 * i)
        return self.strings[idx]

    def proto(self, i):
        _s, ret, poff = struct.unpack_from("<III", self.d, self.proto_off + 12 * i)
        ps = []
        if poff:
            n, = struct.unpack_from("<I", self.d, poff)
            for k in range(n):
                t, = struct.unpack_from("<H", self.d, poff + 4 + 2 * k)
                ps.append(self.type(t))
        return self.type(ret), ps

    def method(self, i):
        cls, proto, name = struct.unpack_from("<HHI", self.d, self.method_off + 8 * i)
        return self.type(cls), self.strings[name], proto

    def class_data(self, cls_simple):
        for i in range(self.nclass):
            off = self.class_off + 32 * i
            cls_idx, _acc, _sup, _if, _src, _ann, data_off, _sv = struct.unpack_from("<8I", self.d, off)
            name = self.type(cls_idx)
            if name[1:-1].split("/")[-1] != cls_simple:
                continue
            if not data_off:
                return []
            p = data_off
            sf, p = uleb(self.d, p)
            inf, p = uleb(self.d, p)
            dm, p = uleb(self.d, p)
            vm, p = uleb(self.d, p)
            out = []
            for _ in range(sf + inf):
                _d, p = uleb(self.d, p)
                _a, p = uleb(self.d, p)
            for count in (dm, vm):
                idx = 0
                for _ in range(count):
                    diff, p = uleb(self.d, p)
                    idx += diff
                    acc, p = uleb(self.d, p)
                    code = 0
                    if not (acc & (0x0100 | 0x0400)):  # ACC_NATIVE | ACC_ABSTRACT: no code
                        code, p = uleb(self.d, p)
                    out.append((idx, acc, code))
            return out
        return []

    def code(self, off):
        regs, ins, outs, tries, dbg, n, = struct.unpack_from("<HHHHII", self.d, off)[:6]
        p = off + 16
        insns = list(struct.unpack_from("<%dH" % n, self.d, p))
        return insns

    def disasm(self, method_idx):
        cls, name, proto = self.method(method_idx)
        ret, params = self.proto(proto)
        print(f"== {cls[1:-1]}.{name}({''.join(params)}){ret}")
        for mi, acc, code in self.class_data(cls[1:-1].split("/")[-1]):
            if mi != method_idx or not code:
                continue
            insns = self.code(code)
            i = 0
            while i < len(insns):
                u = insns[i]
                op = u & 0xFF
                w = 3 if op in WIDTH3 else (2 if op in WIDTH2 else 1)
                args = insns[i + 1:i + w]
                extra = ""
                if 0x6E <= op <= 0x72 or 0x74 <= op <= 0x78:
                    m = (args[0] if args else u >> 8) & 0xFFFF
                    c2, n2, p2 = self.method(m)
                    r2, ps2 = self.proto(p2)
                    extra = f"  -> {c2[1:-1]}.{n2}({''.join(ps2)}){r2}"
                elif 0x1A <= op <= 0x1B:
                    si = args[0] if args else (u >> 8)
                    extra = f'  "{self.strings[si]}"'
                print(f"  {i*2:5d}: {op:02x} {u>>8:02x} " + " ".join("%04x" % a for a in args) + extra)
                i += w


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    dex = Dex(open(sys.argv[1], "rb").read())
    cls, name = sys.argv[2], sys.argv[3]
    for mi in range(dex.nmethod):
        c, n, _p = dex.method(mi)
        if c[1:-1].split("/")[-1] == cls and n == name:
            dex.disasm(mi)


if __name__ == "__main__":
    main()

