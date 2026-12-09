#!/usr/bin/env python3
"""Validate every index, block, CRC and optionally original source byte in a ZPK."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import time
import zlib
from prepare_assets import HEADER, FILE, BLOCK, BLOCK_SIZE, INDEX_LIMIT, MAX_SIZE, MAGIC, Folder, Disc


def verify(path, compare=None):
    source = None
    try:
        expected = None
        if compare is not None:
            source = Folder(compare) if compare.is_dir() else Disc(compare)
            expected = {name: (size, reference) for name, size, reference in source.entries()}
        with path.open("rb") as f:
            total = path.stat().st_size
            h = f.read(64)
            if len(h) != 64:
                raise ValueError("Short package header")
            magic, version, header_size, chunk_size, files, blocks, fi, bi, data, fr, br, flags, crc, r0, r1 = HEADER.unpack(h)
            if (magic, version, header_size, chunk_size, fr, br, flags, r0, r1) != (MAGIC, 1, 64, BLOCK_SIZE, FILE.size, BLOCK.size, 0, 0, 0):
                raise ValueError("Unsupported package header")
            index_size = files * FILE.size + blocks * BLOCK.size
            if files > 4096 or blocks > 32768 or index_size > INDEX_LIMIT or fi != 64 or bi != fi + files * FILE.size or data != bi + blocks * BLOCK.size or data > total or total > MAX_SIZE:
                raise ValueError("Package bounds/budget mismatch")
            index = f.read(index_size)
            if len(index) != index_size or zlib.crc32(index) != crc:
                raise ValueError("Index CRC mismatch")
            names, used, raw_bytes, compressed_blocks = [], set(), 0, 0
            checksum = hashlib.sha256()
            last_progress = time.monotonic()
            for i in range(files):
                _, first, count, size, file_crc, ff, name = FILE.unpack_from(index, i * FILE.size)
                if b"\0" not in name:
                    raise ValueError("Unterminated filename")
                name = name.split(b"\0", 1)[0].decode("ascii")
                if not name or ".." in name or ff or first > blocks or count > blocks - first or count != (size + BLOCK_SIZE - 1) // BLOCK_SIZE or (names and name <= names[-1]):
                    raise ValueError("Invalid file record")
                names.append(name)
                if expected is not None and (name not in expected or expected[name][0] != size):
                    raise ValueError(f"Source manifest mismatch: {name}")
                remaining, calculated, offset = size, 0, 0
                for block_id in range(first, first + count):
                    if block_id in used:
                        raise ValueError("Aliased package block")
                    used.add(block_id)
                    at, stored, raw, block_crc, codec = BLOCK.unpack_from(index, files * FILE.size + block_id * BLOCK.size)
                    if at < data or not 0 < stored <= BLOCK_SIZE or at > total or stored > total - at or raw != min(BLOCK_SIZE, remaining) or codec not in (0, 1):
                        raise ValueError("Invalid block bounds")
                    f.seek(at); encoded = f.read(stored)
                    if codec:
                        decoder = zlib.decompressobj(-15)
                        decoded = decoder.decompress(encoded, raw + 1)
                        if not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
                            raise ValueError("Invalid compressed block boundary")
                        compressed_blocks += 1
                    else:
                        decoded = encoded
                    if len(decoded) != raw or zlib.crc32(decoded) != block_crc:
                        raise ValueError(f"Block data/CRC mismatch: {name}")
                    if source is not None and source.read(expected[name][1], offset, raw) != decoded:
                        raise ValueError(f"Original source bytes differ: {name}, offset {offset}")
                    calculated = zlib.crc32(decoded, calculated)
                    checksum.update(decoded)
                    offset += raw; remaining -= raw
                if calculated != file_crc or remaining:
                    raise ValueError(f"Whole-file CRC mismatch: {name}")
                raw_bytes += size
                if time.monotonic() - last_progress > 5:
                    print(f"Verified {i + 1}/{files} files; {raw_bytes // 1048576} MiB original bytes", flush=True)
                    last_progress = time.monotonic()
            if len(used) != blocks or (expected is not None and set(names) != set(expected)):
                raise ValueError("Unreferenced blocks or omitted source files")
            return {"verified_files": files, "verified_blocks": blocks, "compressed_blocks": compressed_blocks,
                    "original_bytes": raw_bytes, "package_bytes": total,
                    "source_byte_comparison": source is not None, "decoded_stream_sha256": checksum.hexdigest()}
    finally:
        if isinstance(source, Disc):
            source.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("package", type=Path)
    p.add_argument("--compare", type=Path, help="Compare every decoded byte with original folder/ISO/GDI")
    p.add_argument("--report", type=Path)
    args = p.parse_args()
    result = verify(args.package, args.compare)
    print(json.dumps(result, indent=2))
    if args.report:
        args.report.write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    main()
