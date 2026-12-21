"""Check only asset packaging in memory. Never generate or install firmware."""
import gzip
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_boot_assets as boot


class RecoveryAssetsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.template = boot.DEFAULT_STOCK_LOGO
        cls.original = boot.unpack_aml_res(cls.template.read_bytes())
        cls.raw = {name: data for name, data, _ in cls.original}

    def test_artwork_and_container_roundtrip(self):
        items = boot.load_logo_items(self.template, boot.RECOVERY_DIR)
        packed = boot.pack_aml_res(items)
        self.assertLessEqual(len(packed), 4 * 1024 * 1024)
        decoded = boot.unpack_aml_res(packed)
        self.assertEqual(decoded, items)
        self.assertEqual([(n, i) for n, _, i in self.original], [(n, i) for n, _, i in decoded])
        seen = set()
        for name, data, _ in decoded:
            with self.subTest(name=name):
                old = self.raw[name]
                if name not in boot.RECOVERY_SIZES:
                    self.assertEqual(old, data)
                    continue
                seen.add(name)
                if name == "sysrecovery_footer":
                    self.assertEqual(data[:2], b"BM")
                    offset = 138
                else:
                    self.assertEqual(data[:2], b"\x1f\x8b")
                    old, data = gzip.decompress(old), gzip.decompress(data)
                    offset = 70
                self.assertEqual(data[:offset], old[:offset])
                self.assertEqual(len(data), len(old))
                self.assertEqual(struct.unpack_from("<I", data, 10)[0], offset)
                w, h = struct.unpack_from("<ii", data, 18)
                end = offset + w * h * 2
                self.assertEqual(data[end:], old[end:])
                with Image.open(boot.RECOVERY_DIR / f"{name}.png") as image:
                    self.assertEqual(image.size, (w, h))
                    rgb = np.asarray(image.convert("RGB"))
                # Check all bottom-up pixel rows independently against source RGB.
                pixels = np.frombuffer(data, dtype="<u2", count=w * h, offset=offset).reshape(h, w)[::-1]
                self.assertTrue(np.array_equal(pixels >> 11, rgb[:, :, 0] >> 3))
                self.assertTrue(np.array_equal((pixels >> 5) & 63, rgb[:, :, 1] >> 2))
                self.assertTrue(np.array_equal(pixels & 31, rgb[:, :, 2] >> 3))
        self.assertEqual(seen, {"sysrecovery_footer", "sysrecovery_fail",
                                "sysrecovery_fail_1k", "sysrecovery_fail_4k"})

    def test_reject_missing_or_wrong_size_for_each_png(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in boot.RECOVERY_SIZES:
                with self.subTest(name=name):
                    target = Path(tmp) / f"{name}.png"
                    with self.assertRaises(FileNotFoundError):
                        boot.recovery_bmp(name, self.raw[name], target)
                    other = next(n for n in boot.RECOVERY_SIZES if n != name)
                    shutil.copyfile(boot.RECOVERY_DIR / f"{other}.png", target)
                    with self.assertRaisesRegex(ValueError, "expected a"):
                        boot.recovery_bmp(name, self.raw[name], target)

    def test_reject_corrupt_or_incomplete_template(self):
        with tempfile.TemporaryDirectory() as tmp:
            template = Path(tmp) / "logo.img"
            for name in (*boot.RECOVERY_SIZES, "bootup"):
                with self.subTest(name=name):
                    template.write_bytes(boot.pack_aml_res([i for i in self.original if i[0] != name]))
                    with self.assertRaisesRegex(ValueError, "missing"):
                        boot.load_logo_items(template, boot.RECOVERY_DIR)
            damaged = bytearray(self.template.read_bytes())
            damaged[0] ^= 1
            template.write_bytes(damaged)
            with self.assertRaisesRegex(ValueError, "CRC"):
                boot.load_logo_items(template, boot.RECOVERY_DIR)
            with self.assertRaisesRegex(ValueError, "overflow"):
                boot.pack_aml_res([("too_large", bytes(boot.PART_TOTAL_BYTES), 0)])

    def test_no_fallback_or_outputs_on_missing_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            args = ["build_boot_assets.py", "--out-logo", str(folder / "logo.img"),
                    "--out-bootanim", str(folder / "animation.zip")]
            for source in (folder / "missing.img", self.template):
                with self.subTest(source=source), patch.object(boot, "RECOVERY_DIR", folder), \
                        patch.object(sys, "argv", args + ["--stock-logo", str(source)]):
                    with self.assertRaises(FileNotFoundError) as missing:
                        boot.main()
                    if source != self.template:
                        self.assertEqual(Path(missing.exception.filename), source)
                    else:
                        self.assertEqual(Path(missing.exception.filename).suffix, ".png")
                    self.assertEqual(list(folder.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
