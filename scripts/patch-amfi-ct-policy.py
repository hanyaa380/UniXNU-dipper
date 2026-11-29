#!/usr/bin/env python3
"""Patch the AMFI CT-policy rejection branch in the Mi 8 21H461 kernel.

The owner probe is a valid 4 KiB ad-hoc signature and its CDHash is present in the owner trust
module, but this AMFI also requires a CoreTrust policy value. Skip only the reject block at
0xfffffff004ab6344 so all signature, hash and entitlement checks before it remain active.
"""

import argparse
import hashlib
import struct
from pathlib import Path


LC_SEGMENT_64 = 0x19
SITE = 0xFFFFFFF004AB6344
ORIGINAL = 0x370000B6  # tbnz w22, #0, reject
PATCHED = 0x14000005   # b accept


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
    raise SystemExit(f"{SITE:#x} is not file-backed by a Mach-O segment")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kernel", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.kernel.resolve() == args.output.resolve():
        raise SystemExit("output must differ from the input kernel")

    data = bytearray(args.kernel.read_bytes())
    at = file_offset(data, SITE)
    current = struct.unpack_from("<I", data, at)[0]
    if current != ORIGINAL:
        raise SystemExit(
            f"{SITE:#x}: expected {ORIGINAL:#010x}, found {current:#010x}"
        )
    struct.pack_into("<I", data, at, PATCHED)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    print(
        f"patched {args.output}: {SITE:#x} {current:#010x} -> {PATCHED:#010x}, "
        f"sha256 {hashlib.sha256(data).hexdigest()}"
    )


if __name__ == "__main__":
    main()
