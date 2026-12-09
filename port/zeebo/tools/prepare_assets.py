#!/usr/bin/env python3
"""Build a bounded/random-access Zeebo package from an extracted disc, ISO or GDI.
Lossless block compression only: never modifies collision, scripts, models or textures.
Game-specific visual conversion is a separate step; this is storage preparation.
"""
import argparse
import contextlib
import hashlib
import json
from pathlib import Path
import shlex
import struct
import tempfile
import time
import zlib

MAGIC = b"R4ZPK001"
HEADER = struct.Struct("<8s14I")
FILE = struct.Struct("<6I192s")
BLOCK = struct.Struct("<5I")
BLOCK_SIZE = 65536
INDEX_LIMIT = 1024 * 1024
MAX_SIZE = 0x7fffffff  # IFILE_Seek uses a signed 32-bit offset on this target.


def canonical(name):
    # kos3ds/disc.cpp treats ISO9660 '-' and '_' as equivalent.
    name = name.replace("\\", "/").replace("-", "_").strip("/").lower()
    if not name or ".." in name or ":" in name or "\0" in name:
        raise ValueError(f"Invalid asset path: {name!r}")
    if any(part in ("", ".", "..") for part in name.split("/")):
        raise ValueError(f"Invalid asset components: {name!r}")
    encoded = name.encode("ascii")
    if len(encoded) >= 192:
        raise ValueError(f"Asset path exceeds 191 ASCII bytes: {name}")
    return name


class Folder:
    def __init__(self, path):
        self.root = path.resolve()

    def entries(self):
        result = []
        for path in self.root.rglob("*"):
            if path.is_symlink():
                raise ValueError(f"Symlinks are not disc files: {path}")
            if path.is_file():
                result.append((canonical(path.relative_to(self.root).as_posix()), path.stat().st_size, path))
        return result

    def read(self, reference, offset, size):
        with reference.open("rb") as f:
            f.seek(offset)
            return f.read(size)


class Disc:
    """ISO9660 sectors, matching kos3ds/disc.cpp's absolute-LBA GDI convention."""
    def __init__(self, path):
        self.path = path.resolve()
        self.tracks = []
        self.opened = []
        try:
            if path.suffix.lower() == ".gdi":
                lines = path.read_text(encoding="utf-8-sig").splitlines()
                for line in lines[1:]:
                    a = shlex.split(line)
                    if not a:
                        continue
                    if len(a) != 6:
                        raise ValueError("Malformed GDI track row")
                    _, lba, kind, sector, filename, skip = a
                    if int(kind) != 4:
                        continue
                    track = (path.parent / filename).resolve()
                    if not track.is_relative_to(path.parent.resolve()):
                        raise ValueError("GDI track escapes its directory")
                    self._track(track, int(lba), int(sector), int(skip))
            else:
                self._track(path, 0, 2048, 0)
            if not self.tracks:
                raise ValueError("No ISO9660 data track")
            self.tracks.sort(key=lambda t: t[0])
            self.pvd_lba = self.tracks[-1][0] + 16
            pvd = self.read_sector(self.pvd_lba)
            if pvd[:7] != b"\x01CD001\x01":
                raise ValueError("Expected an ISO9660/GDI data image; original GC/Wii images need the existing RE4DC asset converter first")
            self.root = self.record(pvd[156:])
            self.volume = pvd[40:72].decode("ascii", "replace").strip()
        except BaseException:
            self.close()
            raise

    def _track(self, path, lba, sector, skip):
        if sector not in (2048, 2352) or min(lba, skip) < 0:
            raise ValueError("Unsupported GDI sector/offset")
        size = path.stat().st_size - skip
        if size < 0 or size % sector:
            raise ValueError(f"Truncated track: {path}")
        f = path.open("rb")
        self.opened.append(f)
        self.tracks.append((lba, size // sector, sector, skip, f))

    def close(self):
        for f in self.opened:
            f.close()

    def read_sector(self, lba):
        for start, count, sector, skip, f in reversed(self.tracks):
            if start <= lba < start + count:
                f.seek(skip + (lba - start) * sector)
                raw = f.read(sector)
                # Same Mode-1 raw layout supported by the 3DS source.
                if sector == 2352:
                    if len(raw) != 2352 or raw[15] != 1:
                        raise ValueError("Only Mode-1 2352-byte tracks are supported")
                    raw = raw[16:2064]
                if len(raw) != 2048:
                    raise ValueError("Short disc sector")
                return raw
        raise ValueError(f"Disc LBA outside data tracks: {lba}")

    def read(self, reference, offset, size):
        lba, file_size, _ = reference
        if offset < 0 or offset + size > file_size:
            raise ValueError("Disc file read outside extent")
        out = bytearray()
        while len(out) < size:
            at = offset + len(out)
            data = self.read_sector(lba + at // 2048)
            take = min(2048 - at % 2048, size - len(out))
            out.extend(data[at % 2048:at % 2048 + take])
        return bytes(out)

    @staticmethod
    def record(rec):
        if len(rec) < 34 or rec[0] < 34 or rec[0] > len(rec):
            raise ValueError("Invalid ISO directory record")
        if rec[25] & 0x80:
            raise ValueError("Multi-extent ISO files are not supported")
        return struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0], bool(rec[25] & 2)

    def entries(self):
        result, todo, visited = [], [("", self.root)], set()
        while todo:
            prefix, reference = todo.pop()
            lba, size, is_dir = reference
            if not is_dir or (lba, size) in visited or size > 16 * 1024 * 1024:
                raise ValueError("Cyclic/oversized ISO directory")
            visited.add((lba, size))
            data = self.read(reference, 0, size)
            pos = 0
            while pos < size:
                length = data[pos]
                if not length:
                    pos = (pos // 2048 + 1) * 2048
                    continue
                if length < 34 or pos + length > size:
                    raise ValueError("Truncated ISO directory record")
                rec = data[pos:pos + length]
                if 33 + rec[32] > length:
                    raise ValueError("Truncated ISO filename")
                raw_name = rec[33:33 + rec[32]]
                child = self.record(rec)
                pos += length
                if raw_name in (b"\0", b"\1"):
                    continue
                name = raw_name.decode("ascii").split(";", 1)[0].rstrip(".")
                name = canonical(prefix + name)
                if child[2]:
                    todo.append((name + "/", child))
                else:
                    result.append((name, child[1], child))
        return result


def pack(source, output, level=9):
    entries = sorted(source.entries())
    names = [e[0] for e in entries]
    if len(names) != len(set(names)):
        raise ValueError("Asset names collide after case normalization")
    if any(size < 0 or size > MAX_SIZE for _, size, _ in entries):
        raise ValueError("Individual file exceeds BREW seek limit")
    count = sum((size + BLOCK_SIZE - 1) // BLOCK_SIZE for _, size, _ in entries)
    index_size = len(entries) * FILE.size + count * BLOCK.size
    if len(entries) > 4096 or count > 32768 or index_size > INDEX_LIMIT:
        raise ValueError(f"Index exceeds validation profile's 1 MiB budget ({index_size} bytes); partition/reduce the asset set before installation")
    output = output.resolve()
    if isinstance(source, Disc) and output in {source.path, *(Path(f.name).resolve() for f in source.opened)}:
        raise ValueError("Output cannot overwrite an input disc track")
    if isinstance(source, Folder) and output.is_relative_to(source.root):
        raise ValueError("Output must be outside the asset input directory")
    output.parent.mkdir(parents=True, exist_ok=True)
    records, blocks, raw_total = [], [], 0
    payloads, duplicate_blocks = {}, 0
    progress_at = time.monotonic()
    # Atomic replacement: an interrupted conversion cannot destroy a valid package.
    with tempfile.NamedTemporaryFile(prefix=output.name + ".", suffix=".tmp", dir=output.parent, delete=False) as f:
        temporary = Path(f.name)
        try:
            f.write(b"\0" * (64 + index_size))
            for name, size, reference in entries:
                first, crc = len(blocks), 0
                for offset in range(0, size, BLOCK_SIZE):
                    chunk = source.read(reference, offset, min(BLOCK_SIZE, size - offset))
                    if len(chunk) != min(BLOCK_SIZE, size - offset):
                        raise ValueError(f"Short source read: {name}")
                    key = hashlib.sha256(chunk).digest()
                    block = payloads.get(key)
                    if block is not None:
                        duplicate_blocks += 1
                    else:
                        compressor = zlib.compressobj(level, zlib.DEFLATED, -15)
                        compressed = compressor.compress(chunk) + compressor.flush()
                        codec, data = (1, compressed) if len(compressed) < len(chunk) else (0, chunk)
                        at = f.tell()
                        if at + len(data) > MAX_SIZE:
                            raise ValueError("Package exceeds signed 2-GiB BREW seek limit")
                        f.write(data)
                        block = BLOCK.pack(at, len(data), len(chunk), zlib.crc32(chunk), codec)
                        payloads[key] = block
                    blocks.append(block)
                    crc = zlib.crc32(chunk, crc)
                records.append(FILE.pack(0, first, len(blocks) - first, size, crc, 0, name.encode("ascii")))
                raw_total += size
                if time.monotonic() - progress_at >= 5:
                    print(f"Packed {len(records)}/{len(entries)} files; source {raw_total // 1048576} MiB -> package {f.tell() // 1048576} MiB", flush=True)
                    progress_at = time.monotonic()
            index = b"".join(records + blocks)
            header = HEADER.pack(MAGIC, 1, 64, BLOCK_SIZE, len(entries), len(blocks), 64,
                                 64 + len(entries) * FILE.size, 64 + index_size, FILE.size,
                                 BLOCK.size, 0, zlib.crc32(index), 0, 0)
            end = f.tell()
            f.seek(0); f.write(header); f.write(index); f.flush()
        except BaseException:
            f.close(); temporary.unlink(missing_ok=True)
            raise
    temporary.replace(output)
    return {"files": len(entries), "blocks": len(blocks), "source_bytes": raw_total,
            "package_bytes": end, "index_bytes": index_size,
            "deduplicated_blocks": duplicate_blocks, "unique_payload_blocks": len(payloads),
            "runtime_package_ram_bound": index_size + 2 * BLOCK_SIZE + 16384,
            "compression": "independent raw-deflate blocks; incompressible blocks stored raw",
            "content_changes": "none; original game assets retained losslessly"}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("input", type=Path, help="Extracted RE4DC/3DS disc directory, ISO9660 .iso or .gdi")
    p.add_argument("output", type=Path, help="Output game.zpk, outside the input directory")
    p.add_argument("--level", type=int, choices=range(10), default=9)
    args = p.parse_args()
    source = Folder(args.input) if args.input.is_dir() else Disc(args.input)
    with contextlib.ExitStack() as stack:
        if isinstance(source, Disc):
            stack.callback(source.close)
        report = pack(source, args.output, args.level)
    print(json.dumps(report, indent=2))
    args.output.with_suffix(args.output.suffix + ".report.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
