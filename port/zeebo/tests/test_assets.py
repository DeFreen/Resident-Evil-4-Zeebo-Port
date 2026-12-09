from pathlib import Path
import random
import struct
import sys
import tempfile
import unittest
import zlib

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
import prepare_assets as packer
from verify_package import verify


def iso_record(lba, size, name, directory=False):
    length = 33 + len(name)
    if length & 1:
        length += 1
    r = bytearray(length)
    r[0] = length
    struct.pack_into("<I", r, 2, lba); struct.pack_into(">I", r, 6, lba)
    struct.pack_into("<I", r, 10, size); struct.pack_into(">I", r, 14, size)
    r[25] = 2 if directory else 0
    r[28:32] = b"\x01\0\0\x01"
    r[32] = len(name); r[33:33 + len(name)] = name
    return bytes(r)


class AssetsTest(unittest.TestCase):
    def test_folder_roundtrip_and_corruption(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td); folder = root / "input"; folder.mkdir()
            (folder / "EMPTY").write_bytes(b"")
            (folder / "test-data.bin").write_bytes(b"RE4" * 50000)
            (folder / "noise.bin").write_bytes(random.Random(42).randbytes(65537))
            out = root / "game.zpk"
            report = packer.pack(packer.Folder(folder), out)
            checked = verify(out, folder)
            self.assertEqual(checked["verified_files"], 3)
            self.assertLess(report["package_bytes"], report["source_bytes"])
            self.assertGreater(checked["compressed_blocks"], 0)
            self.assertLess(checked["compressed_blocks"], checked["verified_blocks"])
            changed = bytearray(out.read_bytes()); changed[-1] ^= 1; out.write_bytes(changed)
            with self.assertRaises((ValueError, zlib.error)):
                verify(out)

    def test_identical_payload_deduplication(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); folder=root/'input'; folder.mkdir()
            content=random.Random(123).randbytes(65536)
            (folder/'one.bin').write_bytes(content)
            (folder/'two.bin').write_bytes(content)
            out=root/'game.zpk'; report=packer.pack(packer.Folder(folder),out)
            self.assertEqual(report['deduplicated_blocks'],1)
            self.assertEqual(report['unique_payload_blocks'],1)
            self.assertEqual(verify(out,folder)['verified_files'],2)

    def test_iso_and_raw_gdi_roundtrip(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            for base, raw in [(0, False), (45000, True)]:
                sectors = [bytearray(2048) for _ in range(24)]
                pvd = sectors[16]; pvd[:7] = b"\x01CD001\x01"
                pvd[40:72] = b"TEST".ljust(32, b" ")
                pvd[156:190] = iso_record(base + 20, 2048, b"\0", True)
                records = iso_record(base + 20, 2048, b"\0", True) + iso_record(base + 20, 2048, b"\1", True) + iso_record(base + 21, 7, b"DATA.BIN;1")
                sectors[20][:len(records)] = records; sectors[21][:7] = b"RE4TEST"
                image = root / ("track03.bin" if raw else "disc.iso")
                if raw:
                    with image.open("wb") as f:
                        for sector in sectors:
                            header = bytearray(16); header[15] = 1
                            f.write(header + sector + bytes(288))
                    source = root / "disc.gdi"
                    source.write_text("1\n3 45000 4 2352 track03.bin 0\n")
                else:
                    image.write_bytes(b"".join(sectors)); source = image
                reader = packer.Disc(source)
                try:
                    out = root / "result.zpk"; packer.pack(reader, out)
                    self.assertEqual(verify(out, source)["original_bytes"], 7)
                    with self.assertRaises(ValueError):
                        packer.pack(reader, image)
                    with self.assertRaises(ValueError):
                        packer.pack(reader, source)
                finally:
                    reader.close()

    def test_names_and_output_safety(self):
        self.assertEqual(packer.canonical("DC/TEST-1.BIN"), "dc/test_1.bin")
        for value in ("../secret", "a//b", "fs:/mod/file", "a\0b"):
            with self.assertRaises(ValueError): packer.canonical(value)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td); (root / "a-b").write_bytes(b"a"); (root / "a_b").write_bytes(b"b")
            with self.assertRaises(ValueError): packer.pack(packer.Folder(root), root.parent / "invalid.zpk")
            (root / "a_b").unlink()
            with self.assertRaises(ValueError): packer.pack(packer.Folder(root), root / "invalid.zpk")


if __name__ == "__main__":
    unittest.main()
