#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Replace only the kernel in the verified CTG30 Android-v2 boot image.

This is intentionally not a generic Android/AVB repacker. It never flashes,
executes ramdisk files, rewrites DTBs, or overwrites an existing output.
"""
import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib

STOCK_SHA256 = "874ba63258a664c012938563aea9a87acbf9799c2f64f5df56155ed7bcc6f675"
MODELS = (
    "rockchip,rk3588s-tablet-ctg30-ssd-v10",
    "rockchip,rk3588s-tablet-ctg30-ssd-v11",
)
RESOURCE_NAMES = (
    "rk-kernel.dtb",
    "rk3588s-tablet-ctg30-ssd-v10#_saradc_ch5=24.dtb",
    "rk3588s-tablet-ctg30-ssd-v11#_saradc_ch5=694.dtb",
)


@dataclass(frozen=True)
class Layout:
    name: str
    partition_bytes: int
    kernel_load_address: int
    kernel_ram_limit: int  # exclusive, conservative upper bound


# Measured on the 2.09.2.2461 CTG30 SSD v11: 48 MiB boot and a zero-filled
# tail after the stock length. The first RAM bank ends at 0x08400000;
# use the lower compressed-kernel staging address from the matching U-Boot
# as the conservative upper limit, even though the payload stays uncompressed.
CTG30_V11_MEASURED = Layout("ctg30-ssd-v11-2.09.2.2461", 48 * 1024 * 1024,
                            0x00400000, 0x05480000)
LAYOUTS = {CTG30_V11_MEASURED.name: CTG30_V11_MEASURED}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def align(size, page=2048):
    return (size + page - 1) // page * page


def cstring(data):
    return data.split(b"\0", 1)[0].decode("ascii")


def image_info(data):
    require(len(data) >= 64, "ARM64 Image is too short")
    header = struct.unpack_from("<IIQQQQQQII", data)
    _, _, offset, size, flags, r2, r3, r4, magic, _ = header
    require(magic == 0x644D5241, "Not an uncompressed ARM64 Image")
    require(size >= len(data), "ARM64 Image declares an undersized memory region")
    require(not (flags & 1), "Big-endian Image is unsupported")
    require(((flags >> 1) & 3) == 1, "Expected a 4-KiB kernel page size")
    require(not (r2 or r3 or r4), "Unexpected ARM64 reserved fields")
    return {"bytes": len(data), "sha256": sha256(data),
            "text_offset": offset, "effective_image_size": size, "flags": flags}


def check_replacement_image(original, replacement, layout=None):
    old, new = image_info(original), image_info(replacement)
    for field in ("text_offset", "flags"):
        require(new[field] == old[field], "Changed ARM64 boot field: " + field)
    if layout is None:
        require(new["effective_image_size"] <= old["effective_image_size"],
                "ARM64 memory footprint grew beyond the original Image")
    else:
        load = layout.kernel_load_address + new["text_offset"]
        require(load + new["effective_image_size"] <= layout.kernel_ram_limit,
                "ARM64 Image exceeds measured kernel placement window")


def embedded_config(kernel):
    start = kernel.index(b"IKCFG_ST") + 8
    end = kernel.index(b"IKCFG_ED", start)
    raw = zlib.decompress(kernel[start:end], 16 + zlib.MAX_WBITS)
    values = {}
    for line in raw.decode().splitlines():
        match = re.fullmatch(r"(CONFIG_\w+)=(.*)", line)
        disabled = re.fullmatch(r"# (CONFIG_\w+) is not set", line)
        if match:
            values[match[1]] = match[2]
        elif disabled:
            values[disabled[1]] = "n"
    return raw, values


def check_ksu(kernel):
    raw, values = embedded_config(kernel)
    for key in ("KSU", "KSU_MANUAL_HOOK", "CTG30", "MODVERSIONS",
                "SECURITY_SELINUX", "KALLSYMS", "KALLSYMS_ALL"):
        require(values.get("CONFIG_" + key) == "y", "Required CONFIG_" + key)
    for key in ("DEBUG", "DISABLE_MANAGER", "DISABLE_POLICY", "ALLOWLIST_WORKAROUND",
                "KPROBES_HOOK", "SYSCALL_TABLE_HOOK"):
        require(values.get("CONFIG_KSU_" + key, "n") == "n", "Unexpected KSU_" + key)
    require(values.get("CONFIG_LOCALVERSION") == '""', "Unexpected kernel release suffix")
    require(values.get("CONFIG_LOCALVERSION_AUTO") == "n", "Automatic release suffix enabled")
    return raw, values


class BootV2:
    def __init__(self, data):
        require(len(data) >= 2048 and data[:8] == b"ANDROID!", "Not an Android boot image")
        self.data = data
        k, ka, r, ra, s, sa, tags, page, version, osv = struct.unpack_from("<10I", data, 8)
        rdsize, rdoffset, hsize = struct.unpack_from("<IQI", data, 1632)
        dsize, daddr = struct.unpack_from("<IQ", data, 1648)
        require(version == 2 and hsize == 1660 and page == 2048, "Unexpected boot header/layout")
        require(rdsize == rdoffset == 0, "Recovery DTBO is not supported by this targeted repacker")
        require(all(n > 0 for n in (k, r, s, dsize)), "Missing boot component")
        self.page = page
        self.sizes = dict(zip(("kernel", "ramdisk", "second", "dtb"), (k, r, s, dsize)))
        self.offsets = {}
        self.parts = {}
        position = page
        for name, size in self.sizes.items():
            require(position + align(size, page) <= len(data), "Truncated " + name)
            self.offsets[name] = position
            self.parts[name] = data[position:position + size]
            require(not any(data[position + size:position + align(size, page)]),
                    "Nonzero component padding: " + name)
            position += align(size, page)
        self.logical_end = position
        require(not any(data[position:]), "Unexpected trailing data or signature")
        require(len(data) % page == 0, "Image file is not page aligned")
        require(self.digest() == data[576:596], "Android v2 SHA-1 mismatch")
        require(data[596:608] == bytes(12), "Unexpected SHA-1 ID padding")
        self.addresses = dict(kernel=ka, ramdisk=ra, second=sa, tags=tags, dtb=daddr)
        self.os_version_field = osv
        self.cmdline = cstring(data[64:576]) + cstring(data[608:1632])
        image_info(self.parts["kernel"])

    def digest(self):
        digest = hashlib.sha1()
        for name in ("kernel", "ramdisk", "second"):
            digest.update(self.parts[name])
            digest.update(struct.pack("<I", self.sizes[name]))
        digest.update(struct.pack("<I", 0))  # absent recovery_dtbo still contributes its size
        digest.update(self.parts["dtb"])
        digest.update(struct.pack("<I", self.sizes["dtb"]))
        return digest.digest()

    def summary(self):
        return {"bytes": len(self.data), "sha256": sha256(self.data),
                "logical_bytes": self.logical_end, "header_version": 2,
                "page_size": self.page, "header_size": 1660,
                "addresses": {k: hex(v) for k, v in self.addresses.items()},
                "os_version_field": self.os_version_field, "cmdline": self.cmdline,
                "header_sha1": self.digest().hex(),
                "components": {name: {"bytes": len(value), "sha256": sha256(value),
                                      "offset": self.offsets[name]}
                               for name, value in self.parts.items()}}


def fdt_properties(blob):
    require(len(blob) >= 40, "Truncated FDT header")
    magic, total, structs, strings, reserve, ver, last, cpu, ns, nt = struct.unpack_from(">10I", blob)
    require(magic == 0xD00DFEED and total == len(blob) and ver == 17, "Invalid FDT header")
    require(40 <= structs <= total and structs + nt <= total and
            40 <= strings <= total and strings + ns <= total and
            40 <= reserve < total, "Invalid FDT ranges")
    names = blob[strings:strings + ns]
    properties, stack, pos, ended = {}, [], structs, False
    while pos + 4 <= structs + nt:
        token, = struct.unpack_from(">I", blob, pos)
        pos += 4
        if token == 1:
            end = blob.index(b"\0", pos, structs + nt)
            stack.append(blob[pos:end].decode("ascii"))
            pos = align(end + 1, 4)
        elif token == 2:
            require(bool(stack), "Unbalanced FDT node")
            stack.pop()
        elif token == 3:
            require(stack and pos + 8 <= structs + nt, "Invalid FDT property")
            size, off = struct.unpack_from(">II", blob, pos)
            pos += 8
            require(off < len(names) and pos + size <= structs + nt, "Invalid FDT property range")
            end = names.index(b"\0", off)
            name = names[off:end].decode("ascii")
            properties.setdefault("/" + "/".join(x for x in stack if x), {})[name] = blob[pos:pos + size]
            pos = align(pos + size, 4)
        elif token == 4:
            pass
        elif token == 9:
            require(not stack, "Unterminated FDT node")
            ended = True
            break
        else:
            raise ValueError("Unknown FDT token")
    require(ended, "Missing FDT end token")
    return properties


def check_board_payload(boot):
    component = boot.parts["dtb"]
    blobs, models, pos = [], [], 0
    while pos < len(component):
        require(pos + 8 <= len(component), "Truncated concatenated FDT")
        length, = struct.unpack_from(">I", component, pos + 4)
        require(length >= 40 and pos + length <= len(component), "Invalid concatenated FDT size")
        blob = component[pos:pos + length]
        properties = fdt_properties(blob)
        compatible = properties["/"]["compatible"].rstrip(b"\0").decode("ascii").split("\0")
        models.append(compatible[0])
        blobs.append(blob)
        pos += length
    require(tuple(models) == MODELS, "Not the expected CTG30 SSD v10/v11 DTBs")
    resource = boot.parts["second"]
    require(len(resource) >= 512, "Truncated resource image")
    magic, version, cv, blocks, offset, stride, count = struct.unpack_from("<4sHHBBBxI", resource)
    require((magic, version, cv, blocks, offset, stride, count) ==
            (b"RSCE", 0, 0, 1, 1, 1, 14), "Unexpected Rockchip resource layout")
    entries, ranges, payload = [], [], {}
    for i in range(count):
        start = (offset + i * stride) * 512
        require(start + 268 <= len(resource) and resource[start:start + 4] == b"ENTR",
                "Invalid resource entry")
        name = cstring(resource[start + 4:start + 224])
        hash_size, sector, length = struct.unpack_from("<III", resource, start + 256)
        end = sector * 512 + length
        require(name not in payload and hash_size in (20, 32), "Invalid resource name/hash")
        require(sector >= offset + stride * count and end <= len(resource) and length > 0,
                "Invalid resource payload range")
        raw = resource[sector * 512:end]
        digest = (hashlib.sha1 if hash_size == 20 else hashlib.sha256)(raw).digest()
        require(resource[start + 224:start + 224 + hash_size] == digest, "Resource hash mismatch: " + name)
        ranges.append((sector * 512, align(end, 512)))
        payload[name] = raw
        entries.append({"name": name, "bytes": length, "sha256": sha256(raw), "hash_verified": True})
    ordered = sorted(ranges)
    require(all(a[1] <= b[0] for a, b in zip(ordered, ordered[1:])), "Overlapping resource payloads")
    for name, expected in zip(RESOURCE_NAMES, (blobs[0], blobs[0], blobs[1])):
        require(payload.get(name) == expected, "Resource DTB differs from header DTB: " + name)
    return {"models": models, "dtb_sha256": [sha256(x) for x in blobs], "resource_entries": entries}


def output_size(old, logical_bytes, layout):
    size = max(len(old.data), logical_bytes)
    if layout is None:
        require(size == len(old.data),
                "Repacked boot exceeds verified stock file size; partition capacity unknown")
    else:
        require(0 < layout.partition_bytes and layout.partition_bytes % old.page == 0,
                "Invalid measured boot partition size")
        require(size <= layout.partition_bytes, "Repacked boot exceeds measured partition capacity")
    return size


def replace_kernel(stock, kernel, layout=None):
    original = BootV2(stock)
    check_replacement_image(original.parts["kernel"], kernel, layout)
    require(len(kernel) <= 0xFFFFFFFF, "Kernel exceeds v2 size field")
    header = bytearray(stock[:original.page])
    struct.pack_into("<I", header, 8, len(kernel))
    digest = hashlib.sha1()
    for name, payload in (("kernel", kernel), ("ramdisk", original.parts["ramdisk"]),
                          ("second", original.parts["second"]), ("recovery_dtbo", b""),
                          ("dtb", original.parts["dtb"])):
        digest.update(payload)
        digest.update(struct.pack("<I", len(payload)))
    header[576:608] = digest.digest() + bytes(12)
    result = bytes(header) + kernel + bytes(align(len(kernel)) - len(kernel))
    result += stock[original.offsets["ramdisk"]:original.logical_end]
    result += bytes(output_size(original, len(result), layout) - len(result))
    verify_replacement(stock, result, kernel, layout)
    return result


def verify_replacement(stock, result, kernel, layout=None):
    old, new = BootV2(stock), BootV2(result)
    require(len(result) == output_size(old, new.logical_end, layout), "Unexpected output padding or file size")
    allowed = set(range(8, 12)) | set(range(576, 608))
    require(all(a == b or i in allowed for i, (a, b) in
                enumerate(zip(stock[:old.page], result[:new.page]))), "Unintended header change")
    require(new.parts["kernel"] == kernel, "Packed kernel mismatch")
    check_replacement_image(old.parts["kernel"], kernel, layout)
    for name in ("ramdisk", "second", "dtb"):
        require(new.parts[name] == old.parts[name], "Changed original " + name)
    require(result[new.offsets["ramdisk"]:new.logical_end] ==
            stock[old.offsets["ramdisk"]:old.logical_end], "Nonkernel span or padding changed")
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock", type=Path, required=True)
    parser.add_argument("--kernel", type=Path, required=True)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--output", type=Path, help="new boot image; must not already exist")
    action.add_argument("--verify", type=Path, help="verify an already packed image without changing it")
    parser.add_argument("--report", type=Path, help="new JSON report; must not already exist")
    parser.add_argument("--measured-layout", choices=LAYOUTS,
                        help="explicitly allow growth only within a measured board layout")
    args = parser.parse_args()
    layout = LAYOUTS.get(args.measured_layout)
    stock, kernel = args.stock.read_bytes(), args.kernel.read_bytes()
    require(sha256(stock) == STOCK_SHA256, "Input is not the pinned verified stock image")
    old = BootV2(stock)
    board = check_board_payload(old)
    raw, _ = check_ksu(kernel)
    if args.output:
        require(not args.output.exists(), "Refusing to overwrite existing output")
        result = replace_kernel(stock, kernel, layout)
    else:
        result = args.verify.read_bytes()
    new = verify_replacement(stock, result, kernel, layout)
    require(check_board_payload(new) == board, "Board/resource audit changed")
    require(sha256(args.stock.read_bytes()) == STOCK_SHA256, "Original file changed during operation")
    if args.report:
        require(not args.report.exists(), "Refusing to overwrite existing report")
    if args.output:
        with args.output.open("xb") as output:
            output.write(result)
        require(args.output.read_bytes() == result, "Output readback failed")
    measured = None
    if layout:
        measured = {"profile": layout.name, "boot_partition_bytes": layout.partition_bytes,
                    "remaining_partition_bytes": layout.partition_bytes - len(result),
                    "kernel_load_address": hex(layout.kernel_load_address),
                    "kernel_ram_end_limit": hex(layout.kernel_ram_limit),
                    "kernel_ram_end": hex(layout.kernel_load_address +
                                          image_info(kernel)["text_offset"] +
                                          image_info(kernel)["effective_image_size"])}
    report = {"stock_path": str(args.stock.resolve()), "stock_sha256": STOCK_SHA256,
              "output_path": str((args.output or args.verify).resolve()),
              "boot": new.summary(), "kernel": image_info(kernel),
              "embedded_config_sha256": sha256(raw), "board": board,
              "unchanged_components": ["ramdisk", "second", "dtb"],
              "unchanged_header_except": ["kernel_size", "id"],
              "stock_file_unchanged": True, "stock_bytes": len(stock),
              "same_file_size_as_stock": len(result) == len(stock),
              "measured_layout": measured,
              "no_avb_added": True, "flashed": False, "target_boot_tested": False}
    if args.report:
        with args.report.open("x", encoding="utf-8") as output:
            json.dump(report, output, indent=2, ensure_ascii=False)
            output.write("\n")
    print(json.dumps(report, indent=2, ensure_ascii=False))


if __name__ == "__main__":
    main()
