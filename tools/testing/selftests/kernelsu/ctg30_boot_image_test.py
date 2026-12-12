#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Host regressions for the restricted CTG30 boot-v2 packer; never flashes."""
import hashlib
import importlib.util
import os
from pathlib import Path
import struct
import unittest

ROOT = Path(__file__).resolve().parents[4]
SPEC = importlib.util.spec_from_file_location("ctg30_boot_image", ROOT / "scripts/ctg30_boot_image.py")
boot = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(boot)


def kernel(length, memory_size=None):
    data = bytearray(b"K" * length)
    struct.pack_into("<IIQQQQQQII", data, 0, 0x14000000, 0, 0,
                     memory_size or boot.align(length, 4096), 10, 0, 0, 0, 0x644D5241, 0)
    return bytes(data)


def fixture(kern=None):
    kern = kern or kernel(12289)
    parts = [kern, b"ramdisk", b"resource", b"dtb"]
    header = bytearray(2048)
    header[:8] = b"ANDROID!"
    struct.pack_into("<10I", header, 8, len(kern), 0x10008000,
                     len(parts[1]), 0x11000000, len(parts[2]), 0x10F00000,
                     0x10000100, 2048, 2, 0x12345678)
    header[48:64] = b"nondefault-board"
    header[64:79] = b"console=ttyFIQ0"
    header[608:613] = b"EXTRA"
    struct.pack_into("<IQI", header, 1632, 0, 0, 1660)
    struct.pack_into("<IQ", header, 1648, len(parts[3]), 0x11F00000)
    header[1660:1668] = b"keptmeta"
    # Deliberately separate from production's loop implementation.
    hash_input = (kern + struct.pack("<I", len(kern)) +
                  parts[1] + struct.pack("<I", len(parts[1])) +
                  parts[2] + struct.pack("<I", len(parts[2])) +
                  b"\0\0\0\0" + parts[3] + struct.pack("<I", len(parts[3])))
    header[576:596] = hashlib.sha1(hash_input).digest()
    return bytes(header) + b"".join(x + bytes(boot.align(len(x)) - len(x)) for x in parts)


class RepackTests(unittest.TestCase):
    def setUp(self):
        self.original = fixture()

    def test_identity_is_byte_exact(self):
        old = boot.BootV2(self.original)
        self.assertEqual(boot.replace_kernel(self.original, old.parts["kernel"]), self.original)

    def test_boot_v2_sha1_fixed_oracle(self):
        self.assertEqual(boot.BootV2(self.original).digest().hex(),
                         "d692d2cdfeeb806723ab090fc17367b1e438df9a")

    def test_one_page_growth_exact_fit_and_overflow(self):
        stock_with_reserve = fixture(kernel(12289, memory_size=20480)) + bytes(2048)
        replacement = kernel(14500)  # crosses one 2048-byte page boundary
        result = boot.replace_kernel(stock_with_reserve, replacement)
        self.assertEqual(len(result), len(stock_with_reserve))
        with self.assertRaisesRegex(ValueError, "exceeds verified"):
            boot.replace_kernel(stock_with_reserve, kernel(16385))

    def test_changed_text_offset_or_flags_are_rejected(self):
        for offset, value in ((8, 0x80000), (24, 2)):
            with self.subTest(header_offset=offset):
                replacement = bytearray(kernel(8193))
                struct.pack_into("<Q", replacement, offset, value)
                with self.assertRaisesRegex(ValueError, "Changed ARM64 boot field"):
                    boot.replace_kernel(self.original, bytes(replacement))

    def test_larger_runtime_memory_footprint_is_rejected(self):
        replacement = bytearray(kernel(8193))
        struct.pack_into("<Q", replacement, 16, 5 * 4096)
        with self.assertRaisesRegex(ValueError, "memory footprint grew"):
            boot.replace_kernel(self.original, bytes(replacement))

    def test_measured_partition_can_accept_larger_image(self):
        layout = boot.Layout("fixture", len(self.original) + 4096, 0x400000, 0x410000)
        replacement = kernel(16385)
        result = boot.replace_kernel(self.original, replacement, layout)
        self.assertEqual(len(result), len(self.original) + 4096)
        self.assertEqual(boot.verify_replacement(self.original, result, replacement, layout).logical_end,
                         len(result))
        with self.assertRaisesRegex(ValueError, "exceeds verified"):
            boot.verify_replacement(self.original, result, replacement)
        with self.assertRaisesRegex(ValueError, "exceeds measured partition"):
            boot.replace_kernel(self.original, kernel(18433), layout)

    def test_measured_layout_rejects_exceeding_ram(self):
        layout = boot.Layout("fixture", len(self.original) + 4096, 0x400000, 0x404000)
        with self.assertRaisesRegex(ValueError, "exceeds measured kernel placement"):
            boot.replace_kernel(self.original, kernel(16385), layout)

    def test_smaller_kernel_preserves_metadata_and_nonkernel_bytes(self):
        new_kernel = kernel(8193)
        result = boot.replace_kernel(self.original, new_kernel)
        new = boot.verify_replacement(self.original, result, new_kernel)
        self.assertEqual(len(result), len(self.original))
        self.assertEqual(new.data[48:64], b"nondefault-board")
        self.assertEqual(new.data[1660:1668], b"keptmeta")
        self.assertEqual(new.cmdline, "console=ttyFIQ0EXTRA")
        self.assertEqual(new.offsets["ramdisk"], 12288)
        self.assertEqual(new.parts["kernel"], new_kernel)

    def test_same_page_growth(self):
        new_kernel = kernel(13000)
        self.assertEqual(len(boot.replace_kernel(self.original, new_kernel)), len(self.original))

    def test_size_growth_rejected(self):
        with self.assertRaisesRegex(ValueError, "exceeds verified"):
            boot.replace_kernel(self.original, kernel(16000))

    def test_bad_magic(self):
        with self.assertRaisesRegex(ValueError, "Not an Android"):
            boot.BootV2(b"NOBOOT!!" + self.original[8:])

    def test_recovery_dtbo_rejected(self):
        data = bytearray(self.original)
        struct.pack_into("<I", data, 1632, 4)
        with self.assertRaisesRegex(ValueError, "Recovery DTBO"):
            boot.BootV2(data)

    def test_truncation_rejected(self):
        with self.assertRaisesRegex(ValueError, "Truncated"):
            boot.BootV2(self.original[:-2])

    def test_nonzero_padding_rejected(self):
        data = bytearray(self.original)
        data[2048 + 12289] = 1
        with self.assertRaisesRegex(ValueError, "padding"):
            boot.BootV2(data)

    def test_trailing_signature_rejected(self):
        with self.assertRaisesRegex(ValueError, "trailing data"):
            boot.BootV2(self.original + b"AVBf" + bytes(2044))

    def test_payload_corruption_rejected(self):
        data = bytearray(self.original)
        data[2048 + 65] ^= 1
        with self.assertRaisesRegex(ValueError, "SHA-1 mismatch"):
            boot.BootV2(data)

    def test_bad_arm64_header(self):
        with self.assertRaisesRegex(ValueError, "uncompressed ARM64"):
            boot.replace_kernel(self.original, b"x" * 100)

    def test_header_change_rejected_even_with_valid_payload_hash(self):
        data = bytearray(self.original)
        struct.pack_into("<I", data, 12, 0x20008000)
        with self.assertRaisesRegex(ValueError, "header change"):
            boot.verify_replacement(self.original, data, boot.BootV2(self.original).parts["kernel"])

    def test_non_kernel_mutation_rejected_even_with_valid_hash(self):
        old = boot.BootV2(self.original)
        data = bytearray(self.original)
        data[old.offsets["ramdisk"]] ^= 1
        digest = hashlib.sha1()
        for name in ("kernel", "ramdisk", "second"):
            start, size = old.offsets[name], old.sizes[name]
            digest.update(data[start:start + size])
            digest.update(struct.pack("<I", size))
        digest.update(bytes(4))
        digest.update(old.parts["dtb"])
        digest.update(struct.pack("<I", old.sizes["dtb"]))
        data[576:596] = digest.digest()
        with self.assertRaisesRegex(ValueError, "Changed original ramdisk"):
            boot.verify_replacement(self.original, data, old.parts["kernel"])

    def test_missing_ksu_config_rejected(self):
        with self.assertRaises(ValueError):
            boot.check_ksu(kernel(100))

    def test_wrong_resource_board_rejected(self):
        with self.assertRaises(ValueError):
            boot.check_board_payload(boot.BootV2(self.original))

    def test_verified_stock_roundtrip_and_board_hashes(self):
        stock = os.environ.get("CTG30_STOCK_BOOT")
        if not stock:
            self.skipTest("set CTG30_STOCK_BOOT for the factory image round-trip test")
        data = Path(stock).read_bytes()
        self.assertEqual(boot.sha256(data), boot.STOCK_SHA256)
        old = boot.BootV2(data)
        self.assertEqual(boot.replace_kernel(data, old.parts["kernel"]), data)
        board = boot.check_board_payload(old)
        self.assertEqual(tuple(board["models"]), boot.MODELS)
        self.assertEqual(len(board["resource_entries"]), 14)
        self.assertTrue(all(x["hash_verified"] for x in board["resource_entries"]))


if __name__ == "__main__":
    unittest.main(verbosity=2)
