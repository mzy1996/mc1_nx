#!/usr/bin/env python3
"""pak_mc1.py -- read Modern Combat: Sandstorm HD's .pak containers (Android, 2010).

Two container formats live in gameloft/games/sandstorm/sandstorm:

  data_*.pak, sfx.pak
      A plain ZIP archive (PK\\x03\\x04), deflate or stored.  All entries are
      present with their real names, so `zipfile` is enough.  MC2 (GloftBPHP)
      uses the same thing: <stem>.pak is a ZIP and <stem>.header holds the entry
      count as its first uint32.

  gll_font.pak, gll_res.pak, gll_str.pak
      Gameloft's own "resource" container.  Layout, little endian:

          u32 recordCount        # includes the terminating sentinel record
          u32 version            # always 1 in this game
          recordCount x { u32 hash; u32 offset }
          payloads

      The records are sorted by hash.  The last record is the sentinel
      {0xFFFFFFFF, fileSize}, so it yields the size of the previous payload.
      Each payload is

          u32 uncompressedSize
          zlib stream            # exactly uncompressedSize bytes

      Names are not stored; only the 32-bit hash is, so entries are listed and
      extracted by hash.  (gll_str's payloads are "key\\0value\\0" lists per
      language; gll_font/gll_res payloads are texture atlases.)

Usage
    python tools/pak_mc1.py list PAK [--long] [--grep TEXT]
    python tools/pak_mc1.py extract PAK OUTDIR [--grep TEXT]
    python tools/pak_mc1.py info PAK [PAK ...]
    python tools/pak_mc1.py hud PAK ENTRY      # decode a HUD *.array
    python tools/pak_mc1.py hud-file FILE

`hud` needs the record layout of Gameloft's MENU ARRAYS, which this tool also
carries: see HUD notes at the bottom of this file.

MIT.
"""
import os
import struct
import sys
import zipfile
import zlib

ZIP_MAGIC = b"PK\x03\x04"


# --------------------------------------------------------------------------
# container access
# --------------------------------------------------------------------------
class Entry:
    __slots__ = ("name", "size", "usize", "index", "payload")

    def __init__(self, name, size, usize, index, payload):
        self.name = name
        self.size = size        # bytes as stored in the pak
        self.usize = usize      # bytes after decompression
        self.index = index
        self.payload = payload  # callable returning bytes


def _open_zip(path):
    z = zipfile.ZipFile(path)
    out = []
    for i, info in enumerate(z.infolist()):
        if info.filename.endswith("/"):
            continue  # directory entry
        out.append(Entry(info.filename, info.compress_size, info.file_size, i,
                         lambda n=info.filename: z.read(n)))
    return out, z


def _gll_records(blob):
    """[(hash, offset)] plus the payload end.  Raises ValueError if not GLL."""
    if len(blob) < 16:
        raise ValueError("too short")
    count, version = struct.unpack_from("<II", blob, 0)
    if version != 1 or count < 2 or count > 100000:
        raise ValueError("bad header")
    if 8 + 8 * count > len(blob):
        raise ValueError("index runs past EOF")
    recs = [struct.unpack_from("<II", blob, 8 + 8 * i) for i in range(count)]
    if recs[-1][0] != 0xFFFFFFFF:
        raise ValueError("no sentinel")
    if recs[-1][1] != len(blob):
        raise ValueError("sentinel offset != file size")
    if recs[0][1] != 8 + 8 * count:
        raise ValueError("payload does not follow the index")
    prev = -1
    for h, off in recs:
        if off < prev:
            raise ValueError("offsets not monotonic")
        prev = off
    return recs


def open_pak(path):
    """-> (entries, kind) where kind is 'zip' or 'gll'."""
    with open(path, "rb") as f:
        head = f.read(4)
    if head == ZIP_MAGIC:
        entries, z = _open_zip(path)
        return entries, "zip"
    blob = open(path, "rb").read()
    recs = _gll_records(blob)
    out = []
    for i in range(len(recs) - 1):
        h, off = recs[i]
        end = recs[i + 1][1]
        declared = struct.unpack_from("<I", blob, off)[0]

        def payload(off=off, end=end, declared=declared):
            raw = blob[off + 4:end]
            data = zlib.decompress(raw)
            if len(data) != declared:
                raise ValueError("size mismatch")
            return data

        out.append(Entry("0x%08x" % h, end - off, declared, i, payload))
    return out, "gll"


def describe(path):
    entries, kind = open_pak(path)
    return kind, entries


# --------------------------------------------------------------------------
# HUD / menu arrays
# --------------------------------------------------------------------------
# The engine reads these with MenuEngine::CreateAndLoadControl (DataStream,
# 0x24854c in libsandstorm.so).  It peeks a uint32 type, then dispatches to
# Structs::<T>Pure::Read and <T>Load.  MenuControlPure::Read (0x247f50) is the
# base of every record and is byte-for-byte:
#
#   i32  +0x000                       record type, repeated
#   i32 n, n x string                 +0x004 list of names
#   i32 n, n x string                 +0x00c
#   i32 n, n x i32                    +0x014
#   i32 n, n x i32                    +0x01c
#   i32 n, n x i32                    +0x024
#   i32 n, n x i32                    +0x02c
#   string                            +0x034
#   25 x i32                          +0x038 .. +0x098
#   string                            +0x09c  <- control NAME
#   i32                               +0x0a0
#   i32 n, n x i32                    +0x0a4  (array, ptr at 0x0a8)
#   i32 n, n x i32                    +0x0ac
#   i32 +0x0b4 zone shape: 0 rect, 1 disc, 3 disc+angle
#   i32 +0x0b8 width     (-1: from the anim)
#   i32 +0x0bc height    (-1: from the anim)
#   i32 +0x0c0, +0x0c4, +0x0c8, +0x0cc(text id)
#   i32 +0x0d0 hit width,  +0x0d4 hit height        (IsRelativePointInZone)
#   string +0x0d8
#   i32 +0x0dc
#   i32 +0x0e0 x, i32 +0x0e4 y                       (MenuControl::Load)
#
# A string is i32 length followed by that many bytes; there is no padding, so
# the stream becomes unaligned.  Derived records append their own fields:
#
#   type 3 Digits            +0x0e8 i32
#   type 4 Thumbstick        (base only)
#   type 5 TouchPad          +0x0e8 string, +0x0ec..0x104 7 x i32
#   type 6 ThumbstickBase    +0x0e8 string, +0x0ec..0x114 11 x i32
#   type 7 ThumbstickTip     +0x0e8 string
#   type 8 ReticleTargetter  +0x0e8 i32
#
# and every record ends with
#
#   i32 nchildren, nchildren x record   (recursively)
TYPE_NAMES = {0: "MenuControl", 1: "MenuControl", 2: "MenuControl",
              3: "Digits", 4: "Thumbstick", 5: "TouchPad", 6: "ThumbstickBase",
              7: "ThumbstickTip", 8: "ReticleTargetter"}
# "S" = one string, "I" = one i32, read in this order after the base record.
EXTRA = {0: "", 1: "", 2: "",
         3: "I" * 4, 4: "", 5: "S" + "I" * 7, 6: "S" + "I" * 10, 7: "S",
         8: "I"}


class Stream:
    """The menu arrays are BIG-endian: MenuEngine::CreateAndLoadControl(int,int)
    builds its DataStream with endian == 1, and little-endian reads only produce
    nonsense (the name length of the root record is 00 00 00 03 = 3 only when
    read big-endian).  Strings are an i32 length followed by that many bytes,
    with no padding, so every later read can be unaligned."""

    def __init__(self, data):
        self.d = data
        self.p = 0

    def i32(self):
        v = struct.unpack_from(">i", self.d, self.p)[0]
        self.p += 4
        return v

    def string(self):
        n = self.i32()
        if n < 0 or self.p + n > len(self.d):
            raise ValueError("bad string length %d at %d" % (n, self.p - 4))
        s = self.d[self.p:self.p + n]
        self.p += n
        return s.decode("latin-1")


def _read_pure(st):
    rec = {"type": st.i32()}
    rec["lists"] = []
    for _ in range(2):
        n = st.i32()
        rec["lists"].append([st.string() for _ in range(max(n, 0))])
    for _ in range(4):
        n = st.i32()
        rec["lists"].append([st.i32() for _ in range(max(n, 0))])
    rec["s034"] = st.string()
    rec["ints"] = [st.i32() for _ in range(25)]
    rec["name"] = st.string()
    rec["a0"] = st.i32()
    rec["arr_a4"] = [st.i32() for _ in range(max(st.i32(), 0))]
    rec["arr_ac"] = [st.i32() for _ in range(max(st.i32(), 0))]
    tail = [st.i32() for _ in range(9)]
    rec["zone"] = tail[0]
    rec["w"] = tail[1]
    rec["h"] = tail[2]
    rec["c0"] = tail[3]
    rec["c4"] = tail[4]
    rec["c8"] = tail[5]
    rec["text_id"] = tail[6]
    rec["hit_w"] = tail[7]
    rec["hit_h"] = tail[8]
    rec["s_d8"] = st.string()
    rec["dc"] = st.i32()
    rec["x"] = st.i32()
    rec["y"] = st.i32()
    return rec


def read_control(st):
    rec = _read_pure(st)
    extra = EXTRA.get(rec["type"])
    if extra is None:
        raise ValueError("unknown control type %d at %d"
                         % (rec["type"], st.p))
    rec["extra"] = {}
    if extra:
        for tok in extra:
            if tok == "S":
                rec["extra"]["string"] = st.string()
            else:
                rec["extra"].setdefault("ints", []).append(st.i32())
    n = st.i32()
    if n < 0 or n > 4096:
        raise ValueError("bad child count %d at %d" % (n, st.p - 4))
    rec["children"] = [read_control(st) for _ in range(n)]
    return rec


def _split_extra(spec):
    return list(spec)


def parse_hud(data):
    """-> (root, trailing) where trailing is a list of records after the root.

    Every HUD array in this game ends with one extra record that duplicates the
    root's first child (byte for byte, 242 bytes); MenuEngine::CreateAndLoadControl
    reads a single control per file, so the duplicate is not part of the tree.
    It is returned separately instead of being treated as an error."""
    st = Stream(data)
    root = read_control(st)
    trailing = []
    while st.p + 4 <= len(data):
        trailing.append(read_control(st))
    return root, trailing


def walk(rec, depth=0):
    yield rec, depth
    for c in rec["children"]:
        yield from walk(c, depth + 1)


def walk_abs(rec, depth=0, px=0, py=0):
    """(record, depth, abs_x, abs_y); abs is the sum of the x/y up the tree, which
    is what the engine's ResolvePosition ends up with for the plain (un-anchored)
    controls.  Anchored controls can resolve differently -- see the report."""
    ax, ay = px + rec["x"], py + rec["y"]
    yield rec, depth, ax, ay
    for c in rec["children"]:
        yield from walk_abs(c, depth + 1, ax, ay)


def hud_table(data, out=sys.stdout, absolute=True, verbose=False):
    root, trailing = parse_hud(data)
    print("# root: %s type=%s kids=%d" %
          (root["name"], TYPE_NAMES.get(root["type"], "?"), len(root["children"])),
          file=out)
    if trailing:
        print("# trailing record(s) after the root, not loaded: %s"
              % ", ".join(repr(t["name"]) for t in trailing), file=out)
    print("%-30s %-15s %3s %5s %5s %5s %5s %4s %4s %5s %5s"
          % ("name", "class", "dep", "x", "y", "abs_x", "abs_y",
             "w", "h", "hit_w", "hit_h"), file=out)
    for rec, depth, ax, ay in walk_abs(root):
        print("%-30s %-15s %3d %5d %5d %5d %5d %4d %4d %5d %5d"
              % (rec["name"][:30], TYPE_NAMES.get(rec["type"], "?"), depth,
                 rec["x"], rec["y"], ax if absolute else rec["x"],
                 ay if absolute else rec["y"],
                 rec["w"], rec["h"], rec["hit_w"], rec["hit_h"]), file=out)
        if verbose and rec["extra"]:
            print("%-30s   zone=%d %s" % ("", rec["zone"], rec["extra"]), file=out)
    return root


# --------------------------------------------------------------------------
# command line
# --------------------------------------------------------------------------
def cmd_info(paths):
    for path in paths:
        try:
            entries, kind = open_pak(path)
        except Exception as exc:                       # noqa: BLE001
            print("%-40s FAIL %s: %s" % (path, type(exc).__name__, exc))
            continue
        stored = sum(e.size for e in entries)
        raw = sum(e.usize for e in entries)
        print("%-40s %-3s entries=%5d stored=%11d decompressed=%11d"
              % (path, kind, len(entries), stored, raw))


def cmd_list(path, long_form, grep):
    entries, kind = open_pak(path)
    print("# %s: %d entries, container=%s" % (path, len(entries), kind))
    for e in entries:
        if grep and grep.lower() not in e.name.lower():
            continue
        if long_form:
            print("%10d %10d  %s" % (e.size, e.usize, e.name))
        else:
            print(e.name)


def safe_name(name):
    bad = '<>:"\\|?*'
    out = "".join("_" if c in bad else c for c in name)
    return out.replace("/", os.sep)


def cmd_extract(path, outdir, grep):
    entries, kind = open_pak(path)
    n = 0
    for e in entries:
        if grep and grep.lower() not in e.name.lower():
            continue
        dst = os.path.join(outdir, safe_name(e.name))
        os.makedirs(os.path.dirname(dst) or outdir, exist_ok=True)
        data = e.payload()
        with open(dst, "wb") as f:
            f.write(data)
        n += 1
    print("extracted %d/%d entries from %s to %s" % (n, len(entries), path, outdir))


def cmd_hud(path, entry, verbose):
    entries, kind = open_pak(path)
    for e in entries:
        if e.name == entry or e.name.endswith("/" + entry):
            hud_table(e.payload(), verbose=verbose)
            return
    sys.exit("%s: no entry %s" % (path, entry))


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    cmd = argv[1]
    args = argv[2:]
    grep = None
    long_form = False
    verbose = False
    keep = []
    i = 0
    while i < len(args):
        if args[i] == "--long":
            long_form = True
        elif args[i] == "--verbose":
            verbose = True
        elif args[i] == "--grep":
            i += 1
            grep = args[i]
        else:
            keep.append(args[i])
        i += 1

    if cmd == "info":
        cmd_info(keep)
    elif cmd == "list":
        cmd_list(keep[0], long_form, grep)
    elif cmd == "extract":
        cmd_extract(keep[0], keep[1], grep)
    elif cmd == "hud":
        cmd_hud(keep[0], keep[1], verbose)
    elif cmd == "hud-file":
        hud_table(open(keep[0], "rb").read(), verbose=verbose)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv)
