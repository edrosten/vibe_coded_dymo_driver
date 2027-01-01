#!/usr/bin/env python3
"""Unpack a .NET single-file application bundle (an apphost .exe with the
assemblies appended), such as DYMOID.exe from DYMO ID 1.6.

Usage: extract_dotnet_bundle.py BUNDLE.exe OUTDIR [--list]

The apphost stores the offset of the bundle header in the 8 bytes just before
a fixed 32-byte marker (the SHA-256 of ".net core bundle"). The header lists
every embedded file with its offset, size and optional deflate-compressed size.
Run with `python3 -I`: the input is untrusted.
"""
import os
import struct
import sys
import zlib

MARKER = bytes.fromhex(
    "8b1202b96a612038727b930214d7a03213f5b9e6efae3318ee3b2dce24b36aae"
)
FILE_TYPES = {
    0: "unknown", 1: "assembly", 2: "native", 3: "deps.json",
    4: "runtimeconfig.json", 5: "symbols",
}


class Reader:
    def __init__(self, data, pos):
        self.data, self.pos = data, pos

    def unpack(self, fmt):
        size = struct.calcsize(fmt)
        vals = struct.unpack_from(fmt, self.data, self.pos)
        self.pos += size
        return vals if len(vals) > 1 else vals[0]

    def string(self):
        # .NET BinaryWriter string: 7-bit encoded length, then UTF-8 bytes
        length, shift = 0, 0
        while True:
            b = self.data[self.pos]
            self.pos += 1
            length |= (b & 0x7F) << shift
            shift += 7
            if not b & 0x80:
                break
        s = self.data[self.pos:self.pos + length].decode("utf-8")
        self.pos += length
        return s


def read_manifest(data):
    at = data.find(MARKER)
    if at < 8:
        raise SystemExit("not a .NET single-file bundle (marker not found)")
    header_offset = struct.unpack_from("<q", data, at - 8)[0]
    if header_offset <= 0 or header_offset >= len(data):
        raise SystemExit("apphost has no bundle attached (header offset is 0)")
    r = Reader(data, header_offset)
    major, minor, count = r.unpack("<IIi")
    bundle_id = r.string()
    if major >= 2:
        r.unpack("<qqqqQ")  # deps.json and runtimeconfig.json locations, flags
    entries = []
    for _ in range(count):
        offset, size = r.unpack("<qq")
        compressed = r.unpack("<q") if major >= 6 else 0
        kind = r.unpack("<B")
        path = r.string()
        entries.append((path, offset, size, compressed, kind))
    return (major, minor, bundle_id), entries


def safe_join(outdir, rel):
    rel = rel.replace("\\", "/")
    dest = os.path.normpath(os.path.join(outdir, rel))
    root = os.path.abspath(outdir)
    if os.path.commonpath([root, os.path.abspath(dest)]) != root:
        raise SystemExit(f"refusing path outside the output directory: {rel!r}")
    return dest


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)
    bundle, outdir = argv[1], argv[2]
    list_only = "--list" in argv[3:]
    with open(bundle, "rb") as f:
        data = f.read()
    (major, minor, bundle_id), entries = read_manifest(data)
    print(f"bundle v{major}.{minor} id={bundle_id} files={len(entries)}")
    for path, offset, size, compressed, kind in entries:
        print(f"{size:>10} {FILE_TYPES.get(kind, kind):<18} {path}")
        if list_only:
            continue
        if compressed:
            blob = zlib.decompress(data[offset:offset + compressed], -15)
            if len(blob) != size:
                raise SystemExit(f"{path}: inflated to {len(blob)}, expected {size}")
        else:
            blob = data[offset:offset + size]
        dest = safe_join(outdir, path)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, "wb") as out:
            out.write(blob)


if __name__ == "__main__":
    main(sys.argv)
