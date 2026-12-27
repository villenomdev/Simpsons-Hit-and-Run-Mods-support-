#!/usr/bin/env python3
"""
extract_lmlm.py - Lucas Mod Launcher (.lmlm) extractor

Formats:
1. Standard ZIP (PK\\x03\\x04).
2. LSPA binary package: 512-byte blocks. Directory table starts at block 3;
   each node is a name block (u16 marker + UTF-16LE name) followed by an
   info block. In the timestamped layout the info block holds a SYSTEMTIME,
   then u64 size at +12 and u64 data offset at +20; a directory has
   offset 0 and its child count in the low 16 bits of the size field.
   Each file node is followed by one trailing block (zero or 0x01 marker),
   except possibly the very last node of the archive.

IMPORTANT: the name-block marker is NOT always 2. In "Cops in Springfield
1.1.1" three files carry other markers (desktop.ini = 0x13,
KrustEasy.con = 0x06, M6dest.con = 0x06). Scanning forward for a block
starting with byte 0x02 skips those files, desynchronises every parent
child count, and the walk ends up interpreting file data as directory
entries. Parse deterministically instead: name block, info block, and
one trailing block after each file.
"""

import os
import struct
import sys
import zipfile

BLOCK = 512


def extract_zip(file_path, out_dir):
    print(f"[+] ZIP format: {file_path}")
    with zipfile.ZipFile(file_path, "r") as zf:
        zf.extractall(out_dir)
    print(f"[ok] Extracted to: {out_dir}")


class LSPA:
    def __init__(self, data):
        self.data = data
        self.total = len(data)
        if data[:4] != b"LSPA":
            raise ValueError(f"Invalid magic: {data[:4]!r} (expected b'LSPA')")
        root = data[2 * BLOCK:3 * BLOCK]
        self.num_root = struct.unpack("<H", root[2:4])[0]
        sample = data[4 * BLOCK:5 * BLOCK]
        tag10 = struct.unpack("<H", sample[10:12])[0]
        self.timestamped = 1 <= tag10 <= 3
        self.cur = 3
        self.files = 0
        self.dirs = 0
        self.bytes_written = 0

    def block(self, index):
        chunk = self.data[index * BLOCK:(index + 1) * BLOCK]
        if len(chunk) < BLOCK:
            raise ValueError(f"Short block {index}")
        return chunk

    def extract_node(self, parent_rel, out_dir):
        name_block = self.block(self.cur)
        self.cur += 1
        name = name_block[2:].decode("utf-16le", errors="strict").split("\x00")[0]
        if not name or name in (".", "..") or "/" in name or "\\" in name:
            raise ValueError(f"Invalid node name {name!r} under {parent_rel!r}")
        info = self.block(self.cur)
        self.cur += 1
        if self.timestamped:
            size = struct.unpack("<Q", info[12:20])[0]
            offset = struct.unpack("<Q", info[20:28])[0]
        else:
            size = struct.unpack("<I", info[2:6])[0]
            offset = struct.unpack("<I", info[10:14])[0]
        rel = f"{parent_rel}/{name}" if parent_rel else name
        disk_path = os.path.join(out_dir, *rel.split("/"))
        if offset == 0 and size > 0:
            # Directory. A zero node (offset 0, size 0, e.g.
            # CustomFiles/djhcocky in Some Law Enforcement) still has a
            # trailing block, so it goes through the file path below to
            # consume it; treating it as a 0-child directory desyncs.
            self.dirs += 1
            os.makedirs(disk_path, exist_ok=True)
            for _ in range(size & 0xFFFF):
                self.extract_node(rel, out_dir)
        else:
            if offset + size > self.total:
                raise ValueError(
                    f"{rel}: offset {offset} + size {size} exceeds archive {self.total}")
            os.makedirs(os.path.dirname(disk_path), exist_ok=True)
            with open(disk_path, "wb") as out:
                out.write(self.data[offset:offset + size])
            self.files += 1
            self.bytes_written += size
            # One trailing block after each file node (absent only when the
            # file is the last node in the directory table).
            self.cur += 1

    def extract(self, out_dir):
        os.makedirs(out_dir, exist_ok=True)
        for _ in range(self.num_root):
            self.extract_node("", out_dir)
        print(f"[ok] {self.files} files, {self.dirs} directories, "
              f"{self.bytes_written / (1024 * 1024):.2f} MB -> {out_dir}")


def main(argv):
    if len(argv) < 2:
        print("Usage: python3 extract_lmlm.py <mod.lmlm> [output_directory]")
        return 1
    src = argv[1]
    out_dir = argv[2] if len(argv) > 2 else os.path.splitext(os.path.basename(src))[0]
    with open(src, "rb") as f:
        header = f.read(4)
    if header == b"LSPA":
        with open(src, "rb") as f:
            LSPA(f.read()).extract(out_dir)
    elif header.startswith(b"PK"):
        extract_zip(src, out_dir)
    else:
        raise ValueError(f"Unknown mod package format, header: {header!r}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
