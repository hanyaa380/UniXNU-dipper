#!/usr/bin/env python3
"""Patch the AMFI owner-code policy rejections in the Mi 8 21H461 kernel.

The owner probe is a valid 4 KiB ad-hoc signature and its CDHash is present in the owner trust
module, but this AMFI also requires CoreTrust and model-policy values. Skip only the two reject
branches at 0xfffffff004ab6344 and 0xfffffff004ab667c so signature, hash and entitlement checks
before them remain active.
"""

import argparse
import hashlib
import struct
from pathlib import Path


LC_SEGMENT_64 = 0x19
SITES = (
    (0xFFFFFFF004AB6344, 0x370000B6, 0x14000005, "tbnz w22, #0, reject -> b accept"),
    (0xFFFFFFF004AB667C, 0x34000E48, 0xD503201F, "cbz w8, model reject -> nop"),
)


def file_offset(data, address):
    if len(data) < 32 or struct.unpack_from("<I", data)[0] != 0xFEEDFACF:
        raise SystemExit("input is not a 64-bit little-endian Mach-O")
    commands = struct.unpack_from("<I", data, 16)[0]
    at = 32
    for _ in range(commands):
        command, size = struct.unpack_from("<II", data, at)
        if size < 8 or at + size > len(data):
            raise SystemExit("invalid Mach-O load command")
        if command == LC_SEGMENT_64:
            name, vmaddr, _, fileoff, filesize, _, _, _, _ = struct.unpack_from(
                "<16sQQQQiiII", data, at + 8
            )
            if vmaddr <= address and address + 4 <= vmaddr + filesize:
                return fileoff + address - vmaddr
        at += size
    raise SystemExit(f"{address:#x} is not file-backed by a Mach-O segment")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kernel", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.kernel.resolve() == args.output.resolve():
        raise SystemExit("output must differ from the input kernel")

    data = bytearray(args.kernel.read_bytes())
    for site, original, patched, description in SITES:
        at = file_offset(data, site)
        current = struct.unpack_from("<I", data, at)[0]
        if current != original:
            raise SystemExit(
                f"{site:#x}: expected {original:#010x}, found {current:#010x}"
            )
        struct.pack_into("<I", data, at, patched)
        print(f"{site:#x}: {original:#010x} -> {patched:#010x} ({description})")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    print(
        f"patched {args.output}: sha256 {hashlib.sha256(data).hexdigest()}"
    )


if __name__ == "__main__":
    main()
