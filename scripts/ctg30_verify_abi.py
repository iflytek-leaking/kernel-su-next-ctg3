#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare vmlinux.symvers with the exports in the pinned CTG30 factory boot."""

import argparse
from hashlib import sha256 as sha256_digest
from pathlib import Path
import re
import struct

from ctg30_boot_image import BootV2, STOCK_SHA256, sha256


# Offsets apply only to STOCK_SHA256. This is not a general Image symbol finder.
KSYMTAB_START = 0x1D6C4C0
NORMAL_EXPORTS = 6396
TOTAL_EXPORTS = 13111
KSYMTAB_ENTRY = struct.Struct("<iii")
CRC_ENTRY = struct.Struct("<I")
# Canonical exports recovered from STOCK_SHA256, not a hash of a .ko file.
EXPORTS_SHA256 = "12321598c813e7c4b79a3f5935cc7cc8a1fc35170eda3a4f8eed8ad9bc1e1649"


def relative_string(image, field, displacement):
    start = field + displacement
    if not 0 <= start < len(image):
        raise ValueError("export string offset outside the factory Image")
    end = image.index(b"\0", start, start + 256)
    return image[start:end].decode("ascii")


def factory_exports(stock):
    data = stock.read_bytes()
    if sha256(data) != STOCK_SHA256:
        raise ValueError("boot image does not match the pinned factory SHA-256")
    image = BootV2(data).parts["kernel"]
    crc_start = KSYMTAB_START + TOTAL_EXPORTS * KSYMTAB_ENTRY.size
    if crc_start + TOTAL_EXPORTS * CRC_ENTRY.size > len(image):
        raise ValueError("factory export table outside the kernel Image")
    result = {}
    for i in range(TOTAL_EXPORTS):
        entry = KSYMTAB_START + i * KSYMTAB_ENTRY.size
        _, name_rel, ns_rel = KSYMTAB_ENTRY.unpack_from(image, entry)
        name = relative_string(image, entry + 4, name_rel)
        namespace = relative_string(image, entry + 8, ns_rel) if ns_rel else ""
        crc, = CRC_ENTRY.unpack_from(image, crc_start + i * CRC_ENTRY.size)
        kind = "EXPORT_SYMBOL" if i < NORMAL_EXPORTS else "EXPORT_SYMBOL_GPL"
        if not name or name in result:
            raise ValueError("empty or duplicate factory export")
        result[name] = (crc, kind, namespace)
    return result


def read_symvers(path):
    result = {}
    for n, line in enumerate(path.read_text(encoding="ascii").splitlines(), 1):
        fields = line.split()
        if len(fields) not in (4, 5):
            raise ValueError(f"invalid vmlinux.symvers row {n}")
        crc, name, module, kind = fields[:4]
        if module != "vmlinux" or not re.fullmatch(r"0x[0-9a-fA-F]{8}", crc) or name in result:
            raise ValueError(f"invalid or duplicate vmlinux export at row {n}")
        result[name] = (int(crc, 16), kind, fields[4] if len(fields) == 5 else "")
    if not result:
        raise ValueError("vmlinux.symvers has no exports")
    return result


def export_digest(exports):
    digest = sha256_digest()
    for name, (crc, kind, namespace) in sorted(exports.items()):
        digest.update(f"{name}\t{crc:08x}\t{kind}\t{namespace}\n".encode("ascii"))
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    reference = parser.add_mutually_exclusive_group(required=True)
    reference.add_argument("--stock", type=Path, help="pinned factory boot image")
    reference.add_argument("--pinned-digest", action="store_true",
                           help="compare the normalized ABI without reading factory firmware")
    parser.add_argument("--symvers", type=Path, required=True, help="vmlinux.symvers from the candidate build")
    args = parser.parse_args()
    try:
        built = read_symvers(args.symvers)
        if args.pinned_digest:
            digest = export_digest(built)
            print(f"Exports: {len(built)}; normalized ABI SHA-256: {digest}")
            if len(built) != TOTAL_EXPORTS or digest != EXPORTS_SHA256:
                raise ValueError("factory ABI mismatch; use --stock for a detailed comparison")
            return 0
        stock = factory_exports(args.stock)
        if export_digest(stock) != EXPORTS_SHA256:
            raise ValueError("pinned ABI digest disagrees with the factory export table")
    except (OSError, ValueError) as exc:
        parser.error(str(exc))

    missing = sorted(stock.keys() - built.keys())
    added = sorted(built.keys() - stock.keys())
    changed = sorted(name for name in stock.keys() & built.keys() if stock[name] != built[name])
    print(f"Factory exports: {len(stock)}; built exports: {len(built)}")
    for label, names in (("Missing", missing), ("Added", added), ("Changed", changed)):
        print(f"{label}: {len(names)}" + (" (" + ", ".join(names[:10]) + ")" if names else ""))
    return int(bool(missing or added or changed))


if __name__ == "__main__":
    raise SystemExit(main())
