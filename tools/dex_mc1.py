#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Minimal pure-Python reader for Android DEX files (dex 035) + binary AXML.

Written for the Modern Combat: Sandstorm HD (Gameloft, 2010) Switch port to
recover the Java layer that the C port has to replace.  No third-party
dependencies, no disassembler binary required -- everything below is parsed
directly from the byte stream.

Implemented
-----------
  * header, string_ids, type_ids, proto_ids, field_ids, method_ids
  * class_defs, class_data_item (fields + methods), code_item
  * static values (encoded_array) for `static final` constants
  * Dalvik instruction decoding (all dex 035 formats), so call sites,
    field/type/string references and branches can be listed accurately.
  * binary AndroidManifest.xml (AXML) decoding, including resource maps
  * optional direct reading of classes.dex out of an APK (zipfile)

CLI
---
  classes   [--filter SUBSTR] [--brief]
  class     CLASS [--disasm] [--method NAME] [--no-code]
  natives   [--package PKG] [--all]
  calls     CLASS.METHOD        call sites + type/field/string refs
  callers   CLASS.METHOD        who invokes this method
  strings   REGEX
  fields    CLASS
  manifest  [--xml] [--dump-tree]
  stats

Input selection: --apk FILE (default: Modern-Combat-Sandstorm-HD.apk next to
this repo root or cwd, if present) else --dex FILE (default classes.dex).
`classes.dex` may also be given as the single positional argument.

Examples
--------
  python tools/dex_mc1.py classes --filter GloftMCHP
  python tools/dex_mc1.py class com.gameloft.android.GAND.GloftMCHP.Sandstorm
  python tools/dex_mc1.py class ...Sandstorm --disasm --method onCreate
  python tools/dex_mc1.py natives
  python tools/dex_mc1.py calls com.gameloft.android.GAND.GloftMCHP.Sandstorm.onCreate
  python tools/dex_mc1.py manifest
"""

import argparse
import os
import re
import struct
import sys
import zipfile

# ---------------------------------------------------------------------------
# constants
# ---------------------------------------------------------------------------

NO_INDEX = 0xFFFFFFFF

ACC = [
    (0x00001, "public"), (0x00002, "private"), (0x00004, "protected"),
    (0x00008, "static"), (0x00010, "final"), (0x00020, "synchronized"),
    (0x00040, "volatile/bridge"), (0x00080, "transient/varargs"),
    (0x00100, "native"), (0x00200, "interface"), (0x00400, "abstract"),
    (0x00800, "strict"), (0x01000, "synthetic"), (0x02000, "annotation"),
    (0x04000, "enum"), (0x10000, "constructor"),
    (0x20000, "declared-synchronized"),
]

TYPE_NAMES = {
    "V": "void", "Z": "boolean", "B": "byte", "S": "short", "C": "char",
    "I": "int", "J": "long", "F": "float", "D": "double",
}


def acc_string(flags):
    return " ".join(n for b, n in ACC if flags & b)


def pretty_type(desc):
    """Lcom/foo/Bar; -> com.foo.Bar ; [I -> int[] ; I -> int."""
    if desc is None:
        return "<none>"
    if desc.startswith("L") and desc.endswith(";"):
        return desc[1:-1].replace("/", ".")
    if desc.startswith("["):
        return pretty_type(desc[1:]) + "[]"
    return TYPE_NAMES.get(desc, desc)


def java_method_sig(ret, params):
    return "%s(%s)" % (pretty_type(ret), ", ".join(pretty_type(p) for p in params))


def descriptor(ret, params):
    return "(" + "".join(params) + ")" + ret


# ---------------------------------------------------------------------------
# low level helpers
# ---------------------------------------------------------------------------

class DexError(Exception):
    pass


def _u1(b, o):
    return b[o]


def _u2(b, o):
    return struct.unpack_from("<H", b, o)[0]


def _u4(b, o):
    return struct.unpack_from("<I", b, o)[0]


def _s2(b, o):
    return struct.unpack_from("<h", b, o)[0]


def _s4(b, o):
    return struct.unpack_from("<i", b, o)[0]


def _s8(b, o):
    return struct.unpack_from("<q", b, o)[0]


def read_uleb128(b, o):
    result = 0
    shift = 0
    while True:
        x = b[o]
        o += 1
        result |= (x & 0x7F) << shift
        if not (x & 0x80):
            return result, o
        shift += 7


def read_sleb128(b, o):
    result = 0
    shift = 0
    while True:
        x = b[o]
        o += 1
        result |= (x & 0x7F) << shift
        shift += 7
        if not (x & 0x80):
            if x & 0x40:
                result -= 1 << shift
            return result, o


def decode_mutf8(raw):
    """Decode Modified UTF-8 (NUL = C0 80, surrogate pairs encoded singly)."""
    cps = []
    i = 0
    n = len(raw)
    while i < n:
        b0 = raw[i]
        if b0 < 0x80:
            cps.append(b0)
            i += 1
        elif (b0 & 0xE0) == 0xC0:
            if i + 1 >= n:
                break
            b1 = raw[i + 1]
            cps.append(((b0 & 0x1F) << 6) | (b1 & 0x3F))
            i += 2
        elif (b0 & 0xF0) == 0xE0:
            if i + 2 >= n:
                break
            b1 = raw[i + 1]
            b2 = raw[i + 2]
            cps.append(((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F))
            i += 3
        else:
            # invalid lead byte: skip
            i += 1
    # combine UTF-16 surrogate pairs into real code points
    out = []
    j = 0
    while j < len(cps):
        c = cps[j]
        if 0xD800 <= c <= 0xDBFF and j + 1 < len(cps) and 0xDC00 <= cps[j + 1] <= 0xDFFF:
            out.append(0x10000 + ((c - 0xD800) << 10) + (cps[j + 1] - 0xDC00))
            j += 2
        else:
            out.append(c)
            j += 1
    return "".join(chr(c) for c in out)


# ---------------------------------------------------------------------------
# opcode table (dex 035)
# ---------------------------------------------------------------------------

OP_NAMES = [
    "nop", "move", "move/from16", "move/16", "move-wide",
    "move-wide/from16", "move-wide/16", "move-object",
    "move-object/from16", "move-object/16", "move-result",
    "move-result-wide", "move-result-object", "move-exception",
    "return-void", "return", "return-wide", "return-object", "const/4",
    "const/16", "const", "const/high16", "const-wide/16",
    "const-wide/32", "const-wide", "const-wide/high16", "const-string",
    "const-string/jumbo", "const-class", "monitor-enter", "monitor-exit",
    "check-cast", "instance-of", "array-length", "new-instance",
    "new-array", "filled-new-array", "filled-new-array/range",
    "fill-array-data", "throw", "goto", "goto/16", "goto/32",
    "packed-switch", "sparse-switch",
    "cmpl-float", "cmpg-float", "cmpl-double", "cmpg-double", "cmp-long",
    "if-eq", "if-ne", "if-lt", "if-ge", "if-gt", "if-le",
    "if-eqz", "if-nez", "if-ltz", "if-gez", "if-gtz", "if-lez",
]
# 0x3e..0x43 unused
OP_NAMES += ["unused-3e", "unused-3f", "unused-40", "unused-41",
             "unused-42", "unused-43"]
OP_NAMES += [
    "aget", "aget-wide", "aget-object", "aget-boolean", "aget-byte",
    "aget-char", "aget-short", "aput", "aput-wide", "aput-object",
    "aput-boolean", "aput-byte", "aput-char", "aput-short",
    "iget", "iget-wide", "iget-object", "iget-boolean", "iget-byte",
    "iget-char", "iget-short", "iput", "iput-wide", "iput-object",
    "iput-boolean", "iput-byte", "iput-char", "iput-short",
    "sget", "sget-wide", "sget-object", "sget-boolean", "sget-byte",
    "sget-char", "sget-short", "sput", "sput-wide", "sput-object",
    "sput-boolean", "sput-byte", "sput-char", "sput-short",
    "invoke-virtual", "invoke-super", "invoke-direct", "invoke-static",
    "invoke-interface", "unused-73",
    "invoke-virtual/range", "invoke-super/range", "invoke-direct/range",
    "invoke-static/range", "invoke-interface/range", "unused-79", "unused-7a",
    "neg-int", "not-int", "neg-long", "not-long", "neg-float", "neg-double",
    "int-to-long", "int-to-float", "int-to-double", "long-to-int",
    "long-to-float", "long-to-double", "float-to-int", "float-to-long",
    "float-to-double", "double-to-int", "double-to-long", "double-to-float",
    "int-to-byte", "int-to-char", "int-to-short",
]
_ALU = ["add-int", "sub-int", "mul-int", "div-int", "rem-int", "and-int",
        "or-int", "xor-int", "shl-int", "shr-int", "ushr-int",
        "add-long", "sub-long", "mul-long", "div-long", "rem-long",
        "and-long", "or-long", "xor-long", "shl-long", "shr-long",
        "ushr-long", "add-float", "sub-float", "mul-float", "div-float",
        "rem-float", "add-double", "sub-double", "mul-double",
        "div-double", "rem-double"]
OP_NAMES += _ALU
OP_NAMES += [n + "/2addr" for n in _ALU]
OP_NAMES += ["add-int/lit16", "rsub-int", "mul-int/lit16", "div-int/lit16",
             "rem-int/lit16", "and-int/lit16", "or-int/lit16",
             "xor-int/lit16"]
OP_NAMES += ["add-int/lit8", "rsub-int/lit8", "mul-int/lit8",
             "div-int/lit8", "rem-int/lit8", "and-int/lit8",
             "or-int/lit8", "xor-int/lit8", "shl-int/lit8",
             "shr-int/lit8", "ushr-int/lit8"]
assert len(OP_NAMES) == 0xE3, len(OP_NAMES)
OP_NAMES += ["unused-%02x" % i for i in range(0xE3, 0xFA)]
OP_NAMES += ["invoke-polymorphic", "invoke-polymorphic/range",
             "invoke-custom", "invoke-custom/range",
             "const-method-handle", "const-method-type"]
assert len(OP_NAMES) == 256, len(OP_NAMES)

# instruction width in 16-bit code units
_WIDTH = [1] * 256
for _op in (0x02, 0x05, 0x08,                    # move/from16
            0x13, 0x15, 0x16, 0x19,              # const/16, high16
            0x1A, 0x1C, 0x1F, 0x20, 0x22, 0x23,
            0x29, 0x2D, 0x2E, 0x2F, 0x30, 0x31,
            0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
            0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D,
            0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A,
            0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50, 0x51,
            0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
            0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F,
            0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66,
            0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D,
            0x6E, 0x6F, 0x70, 0x71, 0x72, 0xFE, 0xFF,
            0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
            0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F,
            0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
            0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
            0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7,
            0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
            0xE0, 0xE1, 0xE2):
    _WIDTH[_op] = 2
for _op in (0x03, 0x06, 0x09,                    # move/16
            0x14, 0x17, 0x1B,                    # const, const-wide/32, jumbo
            0x24, 0x25, 0x26, 0x2A, 0x2B, 0x2C,
            0x6E, 0x6F, 0x70, 0x71, 0x72,
            0x74, 0x75, 0x76, 0x77, 0x78, 0xFC, 0xFD):
    _WIDTH[_op] = 3
for _op in (0xFA, 0xFB):
    _WIDTH[_op] = 4
_WIDTH[0x18] = 5                                 # const-wide


INVOKE_OPS = {0x6E: "virtual", 0x6F: "super", 0x70: "direct", 0x71: "static",
              0x72: "interface"}
INVOKE_RANGE_OPS = {0x74: "virtual", 0x75: "super", 0x76: "direct",
                    0x77: "static", 0x78: "interface"}

# opcodes whose second code unit is a 16-bit pool index
IDX16_21C = set(range(0x60, 0x6E)) | {0x1A, 0x1C, 0x1F, 0x22, 0xFE, 0xFF}
IDX16_22C = set(range(0x52, 0x60)) | {0x20, 0x23}
FIELD_OPS = set(range(0x52, 0x6E))


# ---------------------------------------------------------------------------
# DEX model
# ---------------------------------------------------------------------------

class Insn(object):
    __slots__ = ("off", "op", "width", "units", "text", "ref", "target",
                 "literal", "regs", "method_idx")

    def __init__(self, off, op, units):
        self.off = off
        self.op = op
        self.units = units
        self.width = len(units)
        self.text = ""
        self.ref = None          # (kind, index) kind in method/field/type/string
        self.target = None       # branch target (code units)
        self.literal = None
        self.regs = []
        self.method_idx = None

    def __str__(self):
        return "%04x: %s" % (self.off, self.text)


class Method(object):
    def __init__(self, dex, method_idx, access, code_off):
        self.dex = dex
        self.idx = method_idx
        self.access = access
        self.code_off = code_off
        self._code = None

    @property
    def name(self):
        return self.dex.method_name(self.idx)

    @property
    def class_name(self):
        return self.dex.method_class(self.idx)

    @property
    def proto(self):
        return self.dex.method_proto(self.idx)

    @property
    def descriptor(self):
        p = self.proto
        return descriptor(p["ret"], p["params"])

    @property
    def is_native(self):
        return bool(self.access & 0x100)

    @property
    def code(self):
        if self._code is None and self.code_off:
            self._code = self.dex.parse_code(self.code_off)
        return self._code

    def signature(self):
        p = self.proto
        return "%s%s" % (self.name, descriptor(p["ret"], p["params"]))

class ClassDef(object):
    def __init__(self, dex, idx, access, super_idx, interfaces, source,
                 data_off, static_values_off):
        self.dex = dex
        self.idx = idx
        self.access = access
        self.super_idx = super_idx
        self.interfaces = interfaces
        self.source = source
        self.data_off = data_off
        self.static_values_off = static_values_off
        self.static_fields = []
        self.instance_fields = []
        self.direct_methods = []
        self.virtual_methods = []
        self.static_values = {}
        self._parsed = False

    @property
    def name(self):
        return self.dex.type_name(self.idx)

    @property
    def superclass(self):
        if self.super_idx == NO_INDEX:
            return None
        return self.dex.type_name(self.super_idx)

    def parse(self):
        if self._parsed:
            return
        self._parsed = True
        d = self.dex
        if self.data_off:
            o = self.data_off
            sf, o = read_uleb128(d.data, o)
            inf, o = read_uleb128(d.data, o)
            dm, o = read_uleb128(d.data, o)
            vm, o = read_uleb128(d.data, o)
            fidx = 0
            for _ in range(sf):
                diff, o = read_uleb128(d.data, o)
                flags, o = read_uleb128(d.data, o)
                fidx += diff
                self.static_fields.append((fidx, flags))
            fidx = 0
            for _ in range(inf):
                diff, o = read_uleb128(d.data, o)
                flags, o = read_uleb128(d.data, o)
                fidx += diff
                self.instance_fields.append((fidx, flags))
            midx = 0
            for _ in range(dm):
                diff, o = read_uleb128(d.data, o)
                flags, o = read_uleb128(d.data, o)
                code_off, o = read_uleb128(d.data, o)
                midx += diff
                self.direct_methods.append(Method(d, midx, flags, code_off))
            midx = 0
            for _ in range(vm):
                diff, o = read_uleb128(d.data, o)
                flags, o = read_uleb128(d.data, o)
                code_off, o = read_uleb128(d.data, o)
                midx += diff
                self.virtual_methods.append(Method(d, midx, flags, code_off))
        if self.static_values_off:
            try:
                vals = d.parse_encoded_array(self.static_values_off)
                for i, (fidx, _flags) in enumerate(self.static_fields):
                    if i < len(vals):
                        self.static_values[fidx] = vals[i]
            except Exception:
                pass

    @property
    def methods(self):
        self.parse()
        return self.direct_methods + self.virtual_methods

    def find_method(self, name):
        for m in self.methods:
            if m.name == name:
                return m
        return None


class DexFile(object):
    def __init__(self, data, label="classes.dex"):
        self.data = data
        self.label = label
        self._parse_header()
        self._parse_ids()
        self._parse_classes()

    # -- header ---------------------------------------------------------
    def _parse_header(self):
        b = self.data
        if len(b) < 0x70:
            raise DexError("file too small for a dex header")
        if b[:4] != b"dex\n":
            raise DexError("not a dex file (magic %r)" % b[:8])
        self.version = b[4:8].decode("ascii", "replace").rstrip("\x00")
        self.file_size = _u4(b, 32)
        self.header_size = _u4(b, 36)
        self.endian_tag = _u4(b, 40)
        if self.endian_tag != 0x12345678:
            raise DexError("unsupported endian tag 0x%08x" % self.endian_tag)
        self.map_off = _u4(b, 52)
        self.string_ids_size = _u4(b, 56)
        self.string_ids_off = _u4(b, 60)
        self.type_ids_size = _u4(b, 64)
        self.type_ids_off = _u4(b, 68)
        self.proto_ids_size = _u4(b, 72)
        self.proto_ids_off = _u4(b, 76)
        self.field_ids_size = _u4(b, 80)
        self.field_ids_off = _u4(b, 84)
        self.method_ids_size = _u4(b, 88)
        self.method_ids_off = _u4(b, 92)
        self.class_defs_size = _u4(b, 96)
        self.class_defs_off = _u4(b, 100)
        self.data_size = _u4(b, 104)
        self.data_off = _u4(b, 108)
        if self.file_size > len(b):
            raise DexError("truncated dex: header says %d bytes, file has %d"
                           % (self.file_size, len(b)))

    def _parse_ids(self):
        b = self.data
        # strings
        self.strings = []
        for i in range(self.string_ids_size):
            off = _u4(b, self.string_ids_off + 4 * i)
            _size, o = read_uleb128(b, off)
            end = b.index(b"\x00", o)
            self.strings.append(decode_mutf8(b[o:end]))
        # types
        self.type_string_idx = [_u4(b, self.type_ids_off + 4 * i)
                                for i in range(self.type_ids_size)]
        # protos (store resolved descriptors, not type indices)
        self.protos = []
        for i in range(self.proto_ids_size):
            o = self.proto_ids_off + 12 * i
            shorty = _u4(b, o)
            ret = self.type_name(_u4(b, o + 4))
            params_off = _u4(b, o + 8)
            params = []
            if params_off:
                n = _u4(b, params_off)
                params = [self.type_name(_u2(b, params_off + 4 + 2 * j))
                          for j in range(n)]
            self.protos.append({"shorty": shorty, "ret": ret,
                                "params": params})
        # fields
        self.fields = []
        for i in range(self.field_ids_size):
            o = self.field_ids_off + 8 * i
            self.fields.append((_u2(b, o), _u2(b, o + 2), _u4(b, o + 4)))
        # methods
        self.methods = []
        for i in range(self.method_ids_size):
            o = self.method_ids_off + 8 * i
            self.methods.append((_u2(b, o), _u2(b, o + 2), _u4(b, o + 4)))

    def _parse_classes(self):
        b = self.data
        self.classes = []
        self.class_by_name = {}
        for i in range(self.class_defs_size):
            o = self.class_defs_off + 32 * i
            idx = _u4(b, o)
            access = _u4(b, o + 4)
            super_idx = _u4(b, o + 8)
            ifaces_off = _u4(b, o + 12)
            source_idx = _u4(b, o + 16)
            data_off = _u4(b, o + 24)
            static_vals = _u4(b, o + 28)
            ifaces = []
            if ifaces_off:
                n = _u4(b, ifaces_off)
                ifaces = [self.type_name(_u2(b, ifaces_off + 4 + 2 * j))
                          for j in range(n)]
            source = None
            if source_idx != NO_INDEX and source_idx < len(self.strings):
                source = self.strings[source_idx]
            cd = ClassDef(self, idx, access, super_idx, ifaces, source,
                          data_off, static_vals)
            self.classes.append(cd)
            self.class_by_name[self.type_name(idx)] = cd

    # -- name helpers ---------------------------------------------------
    def string(self, i):
        if 0 <= i < len(self.strings):
            return self.strings[i]
        return "<bad string %d>" % i

    def type_name(self, i):
        if i == NO_INDEX:
            return None
        if not (0 <= i < len(self.type_string_idx)):
            return "<bad type %d>" % i
        return self.strings[self.type_string_idx[i]]

    def _type_source(self, type_idx):
        if type_idx == NO_INDEX:
            return None
        sidx = self.type_string_idx[type_idx]
        return self.strings[sidx]

    def field_ref(self, i):
        c, t, n = self.fields[i]
        return "%s.%s:%s" % (pretty_type(self.type_name(c)),
                             self.string(n), self.type_name(t))

    def method_ref(self, i):
        c, p, n = self.methods[i]
        proto = self.protos[p]
        return "%s.%s%s" % (pretty_type(self.type_name(c)), self.string(n),
                            descriptor(proto["ret"], proto["params"]))

    def method_name(self, i):
        return self.string(self.methods[i][2])

    def method_class(self, i):
        return self.type_name(self.methods[i][0])

    def method_proto(self, i):
        return self.protos[self.methods[i][1]]

    # -- code item ------------------------------------------------------
    def parse_code(self, off):
        b = self.data
        regs = _u2(b, off)
        ins = _u2(b, off + 2)
        outs = _u2(b, off + 4)
        tries = _u2(b, off + 6)
        _dbg = _u4(b, off + 8)
        n = _u4(b, off + 12)
        base = off + 16
        units = list(struct.unpack_from("<%dH" % n, b, base))
        return {"registers": regs, "ins": ins, "outs": outs,
                "tries": tries, "insns_size": n, "units": units,
                "base": base, "insns": self.decode_units(units)}

    @staticmethod
    def decode_units(units):
        """Decode a method's code units.

        Dalvik embeds switch/fill-array-data payloads inline in the
        instruction stream (4-byte aligned).  They are located by the
        fill-array-data / packed-switch / sparse-switch instructions that
        reference them, so we first sweep for those references and then
        decode again while skipping the payload ranges.  Without this the
        decoder would desynchronise on the payload bytes.
        """
        n = len(units)
        payloads = {}

        def payload_len(pos):
            magic = units[pos]
            if magic == 0x0300 and pos + 3 < n:          # fill-array-data
                width = units[pos + 1]
                size = units[pos + 2] | (units[pos + 3] << 16)
                return 4 + (size * width + 1) // 2
            if magic == 0x0100 and pos + 1 < n:          # packed-switch
                return 4 + 2 * units[pos + 1]
            if magic == 0x0200 and pos + 1 < n:          # sparse-switch
                return 2 + 4 * units[pos + 1]
            return None

        # pass 1: collect payload ranges (payloads normally follow the insn)
        pc = 0
        while pc < n:
            op = units[pc] & 0xFF
            w = _WIDTH[op]
            if pc + w <= n and op in (0x26, 0x2B, 0x2C):
                tgt = units[pc + 1] | (units[pc + 2] << 16)
                if tgt >= 0x80000000:
                    tgt -= 0x100000000
                tgt = pc + tgt
                if 0 <= tgt < n and (tgt & 1) == 0:
                    ln = payload_len(tgt)
                    if ln:
                        payloads[tgt] = ln
            pc += w

        out = []
        pc = 0
        while pc < n:
            if pc in payloads:
                pc += payloads[pc]
                continue
            op = units[pc] & 0xFF
            w = _WIDTH[op]
            if pc + w > n:
                # malformed tail: emit raw remainder
                ins = Insn(pc, op, units[pc:])
                ins.text = "raw %s" % (" ".join("%04x" % u for u in units[pc:]))
                out.append(ins)
                break
            ins = Insn(pc, op, units[pc:pc + w])
            DexFile._decode_insn(ins)
            out.append(ins)
            pc += w
        return out

    @staticmethod
    def _decode_insn(ins):
        u = ins.units
        op = ins.op
        name = OP_NAMES[op]
        a8 = (u[0] >> 8) & 0xFF
        a4 = (u[0] >> 8) & 0xF
        b4 = (u[0] >> 12) & 0xF

        if op == 0x00:
            ins.text = "nop"
        elif op in (0x01, 0x04, 0x07, 0x21):        # 12x
            ins.text = "%s v%d, v%d" % (name, a4, b4)
            ins.regs = [a4, b4]
        elif op in (0x02, 0x05, 0x08):              # 22x
            ins.text = "%s v%d, v%d" % (name, a8, u[1])
            ins.regs = [a8, u[1]]
        elif op in (0x03, 0x06, 0x09):              # 32x
            ins.text = "%s v%d, v%d" % (name, u[1], u[2])
            ins.regs = [u[1], u[2]]
        elif op in (0x0A, 0x0B, 0x0C, 0x0D, 0x0F, 0x10, 0x11):  # 11x
            ins.text = "%s v%d" % (name, a8)
            ins.regs = [a8]
        elif op == 0x0E:
            ins.text = "return-void"
        elif op in (0x12,):                          # const/4
            lit = b4 if b4 < 8 else b4 - 16
            ins.text = "const/4 v%d, #%d" % (a4, lit)
            ins.literal = lit
            ins.regs = [a4]
        elif op in (0x13, 0x16):                     # 21s
            lit = ins.units[1]
            if lit >= 0x8000:
                lit -= 0x10000
            ins.text = "%s v%d, #%d" % (name, a8, lit)
            ins.literal = lit
            ins.regs = [a8]
        elif op in (0x14, 0x17):                     # 31i
            lit = u[1] | (u[2] << 16)
            if lit >= 0x80000000:
                lit -= 0x100000000
            ins.text = "%s v%d, #%d" % (name, a8, lit)
            ins.literal = lit
            ins.regs = [a8]
        elif op == 0x18:                             # 51l
            lit = u[1] | (u[2] << 16) | (u[3] << 32) | (u[4] << 48)
            if lit >= 0x8000000000000000:
                lit -= 0x10000000000000000
            ins.text = "const-wide v%d, #%d" % (a8, lit)
            ins.literal = lit
            ins.regs = [a8]
        elif op in (0x15, 0x19):                     # 21h
            lit = u[1] << 16
            ins.text = "%s v%d, #0x%x" % (name, a8, lit)
            ins.literal = lit
            ins.regs = [a8]
        elif op in (0x1A, 0x1C, 0x1F, 0x22, 0xFE, 0xFF):  # 21c
            idx = u[1]
            kind = ("string" if op == 0x1A else
                    "type" if op in (0x1C, 0x1F, 0x22, 0xFE, 0xFF)
                    else "?")
            ins.ref = (kind, idx)
            ins.text = "%s v%d, %s" % (name, a8, "@%d" % idx)
            ins.regs = [a8]
        elif op == 0x1B:                             # 31c
            idx = u[1] | (u[2] << 16)
            ins.ref = ("string", idx)
            ins.text = "const-string/jumbo v%d, @%d" % (a8, idx)
            ins.regs = [a8]
        elif op in (0x20, 0x23):                     # 22c
            ins.ref = ("type", u[1])
            ins.text = "%s v%d, v%d, @%d" % (name, a4, b4, u[1])
            ins.regs = [a4, b4]
        elif op in (0x24, 0x6E, 0x6F, 0x70, 0x71, 0x72):  # 35c
            # format A|G|op BBBB F|E|D|C : A = arg count, G = high nibble of v5
            count = b4
            g = a4
            regs = [(u[2] >> 0) & 0xF, (u[2] >> 4) & 0xF,
                    (u[2] >> 8) & 0xF, (u[2] >> 12) & 0xF]
            if count == 5:
                regs.append(g)
            regs = regs[:count]
            ins.regs = regs
            if op == 0x24:
                ins.ref = ("type", u[1])
            else:
                ins.method_idx = u[1]
                ins.ref = ("method", u[1])
            ins.text = "%s {%s}, @%d" % (
                name, ", ".join("v%d" % r for r in regs), u[1])
        elif op in (0x25, 0x74, 0x75, 0x76, 0x77, 0x78):  # 3rc
            ins.regs = ["v%d..v%d" % (u[2], u[2] + a8 - 1)] if a8 else []
            if op == 0x25:
                ins.ref = ("type", u[1])
            else:
                ins.method_idx = u[1]
                ins.ref = ("method", u[1])
            ins.text = "%s {%s}, @%d" % (
                name, ", ".join(str(r) for r in ins.regs), u[1])
        elif op in FIELD_OPS:                        # 22c / 21c
            idx = u[1]
            ins.ref = ("field", idx)
            if op in IDX16_22C:
                ins.regs = [a4, b4]
                ins.text = "%s v%d, v%d, @%d" % (name, a4, b4, idx)
            else:
                ins.regs = [a8]
                ins.text = "%s v%d, @%d" % (name, a8, idx)
        elif op in (0x26, 0x2B, 0x2C):               # 31t
            tgt = u[1] | (u[2] << 16)
            if tgt >= 0x80000000:
                tgt -= 0x100000000
            ins.target = ins.off + tgt
            ins.text = "%s v%d, %+d (->%04x)" % (name, a8, tgt, ins.target)
            ins.regs = [a8]
        elif op == 0x28:                             # 10t
            tgt = ((u[0] >> 8) & 0xFF)
            if tgt >= 0x80:
                tgt -= 0x100
            ins.target = ins.off + tgt
            ins.text = "goto %+d (->%04x)" % (tgt, ins.target)
        elif op == 0x29:                             # 20t
            tgt = u[1]
            if tgt >= 0x8000:
                tgt -= 0x10000
            ins.target = ins.off + tgt
            ins.text = "goto/16 %+d (->%04x)" % (tgt, ins.target)
        elif op == 0x2A:                             # 30t
            tgt = u[1] | (u[2] << 16)
            if tgt >= 0x80000000:
                tgt -= 0x100000000
            ins.target = ins.off + tgt
            ins.text = "goto/32 %+d (->%04x)" % (tgt, ins.target)
        elif 0x32 <= op <= 0x37:                     # 22t
            tgt = u[1]
            if tgt >= 0x8000:
                tgt -= 0x10000
            ins.target = ins.off + tgt
            ins.regs = [a4, b4]
            ins.text = "%s v%d, v%d, %+d (->%04x)" % (
                name, a4, b4, tgt, ins.target)
        elif 0x38 <= op <= 0x3D:                     # 21t
            tgt = u[1]
            if tgt >= 0x8000:
                tgt -= 0x10000
            ins.target = ins.off + tgt
            ins.regs = [a8]
            ins.text = "%s v%d, %+d (->%04x)" % (name, a8, tgt, ins.target)
        elif 0x44 <= op <= 0x51:                     # 23x
            ins.regs = [a8, u[1] & 0xFF, u[1] >> 8]
            ins.text = "%s v%d, v%d, v%d" % (
                name, a8, u[1] & 0xFF, u[1] >> 8)
        elif op in (0x2D, 0x2E, 0x2F, 0x30, 0x31):   # 23x cmp
            ins.regs = [a8, u[1] & 0xFF, u[1] >> 8]
            ins.text = "%s v%d, v%d, v%d" % (
                name, a8, u[1] & 0xFF, u[1] >> 8)
        elif 0xD0 <= op <= 0xD7:                     # 22s
            lit = u[1]
            if lit >= 0x8000:
                lit -= 0x10000
            ins.literal = lit
            ins.regs = [a4, b4]
            ins.text = "%s v%d, v%d, #%d" % (name, a4, b4, lit)
        elif 0xD8 <= op <= 0xE2:                     # 22b
            lit = (u[1] >> 8) & 0xFF
            if lit >= 0x80:
                lit -= 0x100
            ins.literal = lit
            ins.regs = [a8, u[1] & 0xFF]
            ins.text = "%s v%d, v%d, #%d" % (name, a8, u[1] & 0xFF, lit)
        elif 0x90 <= op <= 0xAF:                     # 23x binary
            ins.regs = [a8, u[1] & 0xFF, u[1] >> 8]
            ins.text = "%s v%d, v%d, v%d" % (
                name, a8, u[1] & 0xFF, u[1] >> 8)
        elif 0x7B <= op <= 0x8F or 0xB0 <= op <= 0xCF:  # 12x
            ins.regs = [a4, b4]
            ins.text = "%s v%d, v%d" % (name, a4, b4)
        elif op == 0x1D or op == 0x1E or op == 0x27:  # 11x
            ins.regs = [a8]
            ins.text = "%s v%d" % (name, a8)
        else:
            ins.text = "%s %s" % (
                name, " ".join("%04x" % x for x in u[1:]))
        return ins

    # -- encoded values (static fields) --------------------------------
    def parse_encoded_array(self, off):
        size, o = read_uleb128(self.data, o=off)
        vals = []
        for _ in range(size):
            v, o = self._parse_encoded_value(o)
            vals.append(v)
        return vals

    def _parse_encoded_value(self, o):
        b = self.data
        head = b[o]
        o += 1
        vtype = head & 0x1F
        varg = head >> 5
        if vtype in (0x00, 0x02, 0x03, 0x04, 0x06, 0x10, 0x11):
            nbytes = varg + 1
            raw = b[o:o + nbytes]
            o += nbytes
            if vtype in (0x10, 0x11):
                # float/double are right-aligned: the stored bytes are the
                # most-significant ones, low-order zero bytes were omitted.
                width = 4 if vtype == 0x10 else 8
                bits = int.from_bytes(raw, "little") << (8 * (width - nbytes))
                fmt = "<f" if vtype == 0x10 else "<d"
                return struct.unpack(fmt, bits.to_bytes(width, "little"))[0], o
            val = int.from_bytes(raw, "little", signed=(vtype != 0x03))
            return val, o
        if vtype == 0x17:
            idx, o = read_uleb128(b, o)
            return self.string(idx), o
        if vtype in (0x18, 0x19, 0x1A, 0x1B, 0x15, 0x16):
            idx, o = read_uleb128(b, o)
            if vtype == 0x18:
                return self.type_name(idx), o
            if vtype == 0x19:
                return self.field_ref(idx), o
            if vtype == 0x1A:
                return self.method_ref(idx), o
            return idx, o
        if vtype == 0x1C:
            return self.parse_encoded_array(o)
        if vtype == 0x1D:
            return "<annotation>", o
        if vtype == 0x1E:
            return None, o
        if vtype == 0x1F:
            return bool(varg), o
        raise DexError("bad encoded_value type 0x%02x" % vtype)


# ---------------------------------------------------------------------------
# AXML (binary AndroidManifest.xml)
# ---------------------------------------------------------------------------

class AXML:
    RES_STRING_POOL = 0x0001
    RES_XML_START_NAMESPACE = 0x0100
    RES_XML_END_NAMESPACE = 0x0101
    RES_XML_START_ELEMENT = 0x0102
    RES_XML_END_ELEMENT = 0x0103
    RES_XML_CDATA = 0x0104
    RES_XML_RESOURCE_MAP = 0x0180

    def __init__(self, data):
        self.data = data
        self.strings = []
        self.res_ids = []
        self.elements = []       # list of dict(name, ns, attrs, children, parent)
        self._parse()

    def s(self, i):
        if i == 0xFFFFFFFF or i >= len(self.strings):
            return None
        return self.strings[i]

    def _parse_string_pool(self, start, size):
        b = self.data
        count = _u4(b, start + 8)
        _styles = _u4(b, start + 12)
        flags = _u4(b, start + 16)
        strings_start = _u4(b, start + 20)
        utf8 = bool(flags & 0x100)
        offsets = [_u4(b, start + 28 + 4 * i) for i in range(count)]
        base = start + strings_start
        out = []
        for o in offsets:
            p = base + o
            if utf8:
                def _len8(pp):
                    v = b[pp]
                    pp += 1
                    if v & 0x80:
                        v = ((v & 0x7F) << 8) | b[pp]
                        pp += 1
                    return v, pp
                _u16len, p = _len8(p)
                n, p = _len8(p)
                out.append(decode_mutf8(b[p:p + n]))
            else:
                n = _u2(b, p)
                p += 2
                if n & 0x8000:
                    n = ((n & 0x7FFF) << 16) | _u2(b, p)
                    p += 2
                out.append(b[p:p + n * 2].decode("utf-16-le", "replace"))
        return out

    def _parse(self):
        b = self.data
        if _u2(b, 0) != 0x0003:
            raise DexError("not an AXML document (chunk type 0x%04x)"
                           % _u2(b, 0))
        total = _u4(b, 4)
        o = 8
        stack = []
        root = {"name": "#document", "attrs": {}, "children": [],
                "parent": None, "ns": None}
        self.elements.append(root)
        stack.append(root)
        while o + 8 <= min(total, len(b)):
            ctype = _u2(b, o)
            hsize = _u2(b, o + 2)
            csize = _u4(b, o + 4)
            if csize == 0:
                break
            if ctype == self.RES_STRING_POOL:
                self.strings = self._parse_string_pool(o, csize)
            elif ctype == self.RES_XML_RESOURCE_MAP:
                n = (csize - hsize) // 4
                self.res_ids = [_u4(b, o + hsize + 4 * i) for i in range(n)]
            elif ctype == self.RES_XML_START_ELEMENT:
                self._start_element(o, stack)
            elif ctype == self.RES_XML_END_ELEMENT:
                if len(stack) > 1:
                    stack.pop()
            o += csize

    def _start_element(self, o, stack):
        b = self.data
        ns_idx = _u4(b, o + 16)
        name_idx = _u4(b, o + 20)
        attr_start = _u2(b, o + 24)
        attr_size = _u2(b, o + 26)
        attr_count = _u2(b, o + 28)
        attrs = {}
        attr_list = []
        p = o + 16 + attr_start
        for _ in range(attr_count):
            ans = _u4(b, p)
            aname = _u4(b, p + 4)
            raw = _u4(b, p + 8)
            tsize = _u2(b, p + 12)
            dtype = b[p + 15]
            data = _u4(b, p + 16)
            name = self.s(aname)
            val = self._attr_value(raw, dtype, data)
            attrs[name] = val
            attr_list.append((self.s(ans), name, val, dtype, data))
            p += attr_size if attr_size else 20
        el = {"name": self.s(name_idx), "ns": self.s(ns_idx),
              "attrs": attrs, "attr_list": attr_list,
              "children": [], "parent": stack[-1]}
        stack[-1]["children"].append(el)
        self.elements.append(el)
        stack.append(el)

    def _attr_value(self, raw, dtype, data):
        if dtype == 0x03:
            return self.s(data)
        if dtype == 0x01:
            return "@0x%08x" % data
        if dtype == 0x02:
            return "?0x%08x" % data
        if dtype == 0x04:
            return struct.unpack("<f", struct.pack("<I", data))[0]
        if dtype == 0x05:
            return ("dimension", data)
        if dtype == 0x06:
            return ("fraction", data)
        if dtype in (0x10, 0x11):
            return data
        if dtype == 0x12:
            return bool(data)
        if dtype == 0x1C or dtype == 0x1D:
            return ("color", data)
        if raw != 0xFFFFFFFF and self.s(raw) is not None:
            return self.s(raw)
        return ("type=0x%02x" % dtype, data)

    # -- reporting ------------------------------------------------------
    def applications(self):
        out = []
        for el in self.elements:
            if el["name"] == "application":
                out.append(el)
        return out

    def dump_tree(self, out=sys.stdout, el=None, depth=0):
        if el is None:
            el = self.elements[0]
        if el["name"] != "#document":
            line = "  " * depth + "<" + (el["name"] or "?")
            for ns, k, v, dt, dd in el.get("attr_list", []):
                line += " %s%s=%r" % (
                    (ns.split("/")[-1] + ":") if ns else "", k, v)
            print(line + ">", file=out)
        for c in el["children"]:
            self.dump_tree(out, c, depth + (0 if el["name"] == "#document" else 1))


# ---------------------------------------------------------------------------
# loader / index
# ---------------------------------------------------------------------------

DEFAULT_APK = "Modern-Combat-Sandstorm-HD.apk"


def find_default_input(explicit_apk=None, explicit_dex=None):
    if explicit_apk:
        return ("apk", explicit_apk)
    if explicit_dex:
        return ("dex", explicit_dex)
    for cand in (DEFAULT_APK,
                 os.path.join(os.path.dirname(__file__), "..", DEFAULT_APK),
                 os.path.join(os.path.dirname(__file__), "..", "..", DEFAULT_APK)):
        if os.path.isfile(cand):
            return ("apk", cand)
    if os.path.isfile("classes.dex"):
        return ("dex", "classes.dex")
    raise SystemExit("no input: pass --apk or --dex")


def load(args):
    kind, path = find_default_input(args.apk, args.dex)
    if kind == "apk":
        with zipfile.ZipFile(path) as z:
            data = z.read("classes.dex")
    else:
        with open(path, "rb") as f:
            data = f.read()
    return DexFile(data, label=path)


def resolve_class(dex, name):
    """Accept descriptor, dotted name, or a unique simple-name suffix."""
    if name.startswith("L") and name.endswith(";"):
        return dex.class_by_name.get(name)
    dotted = name.replace("/", ".")
    for cd in dex.classes:
        if pretty_type(cd.name) == dotted:
            return cd
    cands = [cd for cd in dex.classes if pretty_type(cd.name).endswith("." + dotted)
             or pretty_type(cd.name) == dotted]
    if len(cands) == 1:
        return cands[0]
    if len(cands) > 1:
        raise SystemExit("ambiguous class %r: %s" % (
            name, ", ".join(pretty_type(c.name) for c in cands)))
    return None


def split_member(spec):
    """'com.foo.Bar.baz' -> ('com.foo.Bar', 'baz') using dex-independent split
    at last dot; caller retries with shorter prefixes."""
    head, _, tail = spec.rpartition(".")
    return head, tail


def find_method_any(dex, spec):
    """Resolve Class.method, allowing dotted class names and unique suffixes."""
    if "." not in spec:
        raise SystemExit("expected Class.method")
    # try every split point (class may itself contain dots)
    parts = spec.split(".")
    for i in range(len(parts) - 1, 0, -1):
        cls_name = ".".join(parts[:i])
        meth = ".".join(parts[i:])
        cd = resolve_class(dex, cls_name)
        if cd is not None:
            m = cd.find_method(meth)
            if m is not None:
                return cd, m
    # fall back: search all classes for matching suffix + method name
    meth = parts[-1]
    hits = []
    for cd in dex.classes:
        if pretty_type(cd.name).endswith("." + ".".join(parts[-2:-1])):
            m = cd.find_method(meth)
            if m:
                hits.append((cd, m))
    if len(hits) == 1:
        return hits[0]
    return None, None


# ---------------------------------------------------------------------------
# reporting helpers
# ---------------------------------------------------------------------------

def fmt_insn(dex, ins, method=None):
    """Render one instruction with resolved references, java-style."""
    txt = ins.text
    if ins.ref:
        kind, idx = ins.ref
        if kind == "method" and idx < len(dex.methods):
            txt += "    ; " + dex.method_ref(idx)
        elif kind == "field" and idx < len(dex.fields):
            txt += "    ; " + dex.field_ref(idx)
        elif kind == "type":
            txt += "    ; " + pretty_type(dex.type_name(idx))
        elif kind == "string":
            txt += "    ; %r" % dex.string(idx)
    return txt


def print_method(dex, m, out=sys.stdout, show_code=True, index=None):
    p = m.proto
    flags = acc_string(m.access)
    label = "%s %s" % (pretty_type(p["ret"]), m.signature())
    head = "  %-4s %-42s %s" % (
        ("#%d" % index) if index is not None else "", label,
        "[%s]" % flags if flags else "")
    print(head, file=out)
    print("        descriptor: %s" % m.descriptor, file=out)
    if m.is_native:
        print("        native (no code item)", file=out)
        return
    if not show_code:
        return
    code = m.code
    if not code:
        print("        (no code item)", file=out)
        return
    print("        code: %d insns, registers=%d ins=%d outs=%d tries=%d"
          % (code["insns_size"], code["registers"], code["ins"], code["outs"],
             code["tries"]), file=out)
    for ins in code["insns"]:
        print("        %04x: %s" % (ins.off, fmt_insn(dex, ins)), file=out)


# ---------------------------------------------------------------------------
# commands
# ---------------------------------------------------------------------------

def cmd_classes(dex, args):
    flt = args.filter.lower() if args.filter else None
    n = 0
    for cd in sorted(dex.classes, key=lambda c: c.name):
        name = pretty_type(cd.name)
        if flt and flt not in name.lower():
            continue
        n += 1
        cd.parse()
        if args.brief:
            print(name)
        else:
            print("%-72s super=%-40s methods=%d fields=%d%s" % (
                name, pretty_type(cd.superclass), len(cd.methods),
                len(cd.static_fields) + len(cd.instance_fields),
                ("  source=" + cd.source) if cd.source else ""))
    print("# %d classes" % n, file=sys.stderr)


def cmd_class(dex, args):
    cd = resolve_class(dex, args.name)
    if cd is None:
        raise SystemExit("class not found: %s" % args.name)
    cd.parse()
    print("class %s%s%s" % (
        pretty_type(cd.name),
        (" extends " + pretty_type(cd.superclass)) if cd.superclass else "",
        (" implements " + ", ".join(pretty_type(i) for i in cd.interfaces))
        if cd.interfaces else ""))
    print("  descriptor : %s" % cd.name)
    print("  flags      : %s" % (acc_string(cd.access) or "(none)"))
    if cd.source:
        print("  source     : %s" % cd.source)
    if cd.static_values:
        print("  static values:")
        for fidx, val in cd.static_values.items():
            c, t, n = dex.fields[fidx]
            print("    %s %s = %r" % (pretty_type(dex.type_name(t)),
                                      dex.string(n), val))
    for group, label in ((cd.static_fields, "static fields"),
                         (cd.instance_fields, "instance fields")):
        if group:
            print("  %s:" % label)
            for fidx, flags in group:
                c, t, n = dex.fields[fidx]
                print("    %-30s %s %s" % (
                    acc_string(flags), pretty_type(dex.type_name(t)),
                    dex.string(n)))
    printed_any = False
    for group, label in ((cd.direct_methods, "direct methods"),
                         (cd.virtual_methods, "virtual methods")):
        methods = group
        if args.method:
            methods = [m for m in group if args.method in m.name]
        if not methods:
            continue
        printed_any = True
        print("  %s:" % label)
        for i, m in enumerate(methods):
            print_method(dex, m, show_code=not args.no_code, index=i)
    if not printed_any:
        print("  (no methods matched)")


def cmd_natives(dex, args):
    pkg = args.package
    total = 0
    per_class = {}
    for cd in sorted(dex.classes, key=lambda c: c.name):
        if pkg and not pretty_type(cd.name).startswith(pkg):
            continue
        for m in cd.methods:
            if m.access & 0x100:
                per_class.setdefault(cd, []).append(m)
    for cd, ms in per_class.items():
        print("%s  (%s)" % (pretty_type(cd.name), cd.name))
        for m in ms:
            total += 1
            print("    %-6s %-52s %s" % (
                "native", m.name + m.descriptor,
                "[" + acc_string(m.access) + "]"))
            print("           java: %s" % java_method_sig(
                m.proto["ret"], m.proto["params"]))
    print("# %d native methods in %d classes (package filter: %s)"
          % (total, len(per_class), pkg or "<all>"), file=sys.stderr)


def cmd_calls(dex, args):
    cd, m = find_method_any(dex, args.method)
    if m is None:
        raise SystemExit("method not found: %s" % args.method)
    print("method %s.%s  (%s)" % (pretty_type(cd.name), m.signature(),
                                  m.descriptor))
    code = m.code
    if not code:
        raise SystemExit("method has no code (native/abstract?)")
    calls = []
    refs = []
    for ins in code["insns"]:
        if ins.op in INVOKE_OPS or ins.op in INVOKE_RANGE_OPS:
            calls.append(ins)
        elif ins.ref:
            refs.append(ins)
    print("\ncall sites (%d):" % len(calls))
    for ins in calls:
        print("  %04x: %-44s ; %s" % (
            ins.off, OP_NAMES[ins.op] + " " + str(ins.regs),
            dex.method_ref(ins.method_idx)))
    print("\ntype/field/string references (%d):" % len(refs))
    for ins in refs:
        kind, idx = ins.ref
        if kind == "method":
            continue
        if kind == "type":
            what = "type   " + pretty_type(dex.type_name(idx))
        elif kind == "field":
            what = "field  " + dex.field_ref(idx)
        else:
            what = "string %r" % dex.string(idx)
        print("  %04x: %-40s ; %s" % (ins.off, OP_NAMES[ins.op], what))
    if args.context:
        print("\ncontext around call sites:")
        for ins in calls:
            lo = max(0, ins.off - args.context)
            hi = ins.off + args.context + 1
            print("  --- call at %04x ---" % ins.off)
            for other in code["insns"]:
                if lo <= other.off <= hi:
                    mark = ">>" if other is ins else "  "
                    print("  %s %04x: %s" % (mark, other.off,
                                             fmt_insn(dex, other)))


def cmd_callers(dex, args):
    cd, target = find_method_any(dex, args.method)
    if target is None:
        raise SystemExit("method not found: %s" % args.method)
    print("callers of %s.%s:" % (pretty_type(cd.name), target.signature()))
    n = 0
    for c in dex.classes:
        for m in c.methods:
            code = m.code
            if not code:
                continue
            for ins in code["insns"]:
                if ins.method_idx == target.idx:
                    n += 1
                    print("  %04x  %s.%s" % (
                        ins.off, pretty_type(c.name), m.signature()))
    print("# %d call sites" % n, file=sys.stderr)


def cmd_strings(dex, args):
    rx = re.compile(args.pattern)
    for s in dex.strings:
        if rx.search(s):
            print(repr(s))


def cmd_fields(dex, args):
    cd = resolve_class(dex, args.name)
    if cd is None:
        raise SystemExit("class not found")
    cd.parse()
    for fidx, flags in cd.static_fields + cd.instance_fields:
        c, t, n = dex.fields[fidx]
        print("%-30s %-24s %s" % (acc_string(flags),
                                  pretty_type(dex.type_name(t)), dex.string(n)))


def cmd_manifest(dex, args):
    kind, path = find_default_input(args.apk, args.dex)
    if kind != "apk":
        raise SystemExit("manifest command needs --apk")
    with zipfile.ZipFile(path) as z:
        data = z.read("AndroidManifest.xml")
    ax = AXML(data)
    if args.dump_tree:
        ax.dump_tree()
        return
    root = ax.applications()[0] if ax.applications() else None
    if root is None:
        raise SystemExit("no <application> element")
    app = root["attrs"]
    man = {}
    for el in ax.elements:
        if el["name"] == "manifest":
            man = el["attrs"]
            break
    print("package        : %s" % man.get("package"))
    print("versionCode    : %s" % man.get("versionCode"))
    print("versionName    : %s" % man.get("versionName"))
    print("installLocation: %s" % man.get("installLocation"))
    print("application")
    for k, v in app.items():
        if k in ("package", "versionCode", "versionName"):
            continue
        print("  %-18s %r" % (k, v))
    print("uses-permission:")
    for el in ax.elements:
        if el["name"] == "uses-permission":
            print("  %s" % el["attrs"].get("name"))
    print("uses-sdk:")
    for el in ax.elements:
        if el["name"] == "uses-sdk":
            print("  %r" % (el["attrs"],))
    for el in ax.elements:
        if el["name"] in ("activity", "activity-alias", "service", "receiver",
                          "provider"):
            a = el["attrs"]
            print("%s:" % el["name"])
            for k, v in a.items():
                print("  %-18s %r" % (k, v))
            for c in el["children"]:
                if c["name"] == "intent-filter":
                    print("  intent-filter:")
                    for g in c["children"]:
                        print("    %s %r" % (g["name"], g["attrs"]))
                elif c["name"] == "meta-data":
                    print("  meta-data %r" % (c["attrs"],))
    if args.xml:
        print("\n--- full tree ---")
        ax.dump_tree()


def _manifest_package(ax):
    for el in ax.elements:
        if el["name"] == "manifest":
            return el["attrs"].get("package")
    return None


def cmd_stats(dex, args):
    n_native = 0
    n_methods = 0
    n_code = 0
    for cd in dex.classes:
        for m in cd.methods:
            n_methods += 1
            if m.access & 0x100:
                n_native += 1
            if m.code_off:
                n_code += 1
    print("dex version   : %s" % dex.version)
    print("file size     : %d" % dex.file_size)
    print("strings       : %d" % len(dex.strings))
    print("types         : %d" % len(dex.type_string_idx))
    print("protos        : %d" % len(dex.protos))
    print("fields        : %d" % len(dex.fields))
    print("methods       : %d" % len(dex.methods))
    print("classes       : %d" % len(dex.classes))
    print("methods parsed: %d (with code: %d)" % (n_methods, n_code))
    print("native methods: %d" % n_native)


# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------

def build_parser():
    ap = argparse.ArgumentParser(
        description="Minimal pure-python DEX + AXML reader (MC1 port helper)")
    ap.add_argument("--apk", help="APK containing classes.dex")
    ap.add_argument("--dex", help="standalone classes.dex")
    sub = ap.add_subparsers(dest="cmd")

    p = sub.add_parser("classes", help="list classes")
    p.add_argument("--filter", "-f")
    p.add_argument("--brief", action="store_true")
    p.set_defaults(func=cmd_classes)

    p = sub.add_parser("class", help="dump one class")
    p.add_argument("name")
    p.add_argument("--disasm", action="store_true", default=True,
                   help="decode bytecode (default)")
    p.add_argument("--no-code", action="store_true", help="signatures only")
    p.add_argument("--method", help="only methods whose name contains this")
    p.set_defaults(func=cmd_class)

    p = sub.add_parser("natives", help="list ACC_NATIVE methods")
    p.add_argument("--package", default="com.gameloft.android.GAND.GloftMCHP")
    p.add_argument("--all", action="store_true")
    p.set_defaults(func=cmd_natives)

    p = sub.add_parser("calls", help="call sites / refs of one method")
    p.add_argument("method")
    p.add_argument("--context", type=int, default=0)
    p.set_defaults(func=cmd_calls)

    p = sub.add_parser("callers", help="who calls a method")
    p.add_argument("method")
    p.set_defaults(func=cmd_callers)

    p = sub.add_parser("strings", help="grep the dex string pool")
    p.add_argument("pattern")
    p.set_defaults(func=cmd_strings)

    p = sub.add_parser("fields", help="list fields of a class")
    p.add_argument("name")
    p.set_defaults(func=cmd_fields)

    p = sub.add_parser("manifest", help="decode AndroidManifest.xml")
    p.add_argument("--xml", action="store_true")
    p.add_argument("--dump-tree", action="store_true")
    p.set_defaults(func=cmd_manifest)

    p = sub.add_parser("stats", help="dex header / table sizes")
    p.set_defaults(func=cmd_stats)
    return ap


def main(argv=None):
    args = build_parser().parse_args(argv)
    if not getattr(args, "cmd", None):
        build_parser().print_help()
        return 1
    if args.cmd == "manifest":
        args.func(None, args)
        return 0
    dex = load(args)
    args.func(dex, args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
