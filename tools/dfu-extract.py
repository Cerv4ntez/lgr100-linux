#!/usr/bin/python3 -I
# SPDX-License-Identifier: BSL-1.0
"""Unpack an ST DfuSe (.dfu) file into one raw .bin per element.

usage: dfu-extract.py FILE.dfu OUTDIR

For the LG 360 VR firmware (see docs/firmware.md) this gives
fw_08000000.bin (bootloader), fw_08010000.bin (download/update mode) and
fw_08020000.bin (main program). Disassemble a part with e.g.
  arm-none-eabi-objdump -D -b binary -marm -Mforce-thumb \\
      --adjust-vma=0x08020000 fw_08020000.bin
"""

import os
import struct
import sys
import zlib


def main():
    if len(sys.argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    path, out = sys.argv[1], sys.argv[2]
    d = open(path, "rb").read()
    sig, ver, size, ntargets = struct.unpack_from("<5sBIB", d, 0)
    if sig != b"DfuSe":
        print("not a DfuSe file", file=sys.stderr)
        return 1
    # suffix: last 16 bytes, CRC32 over everything before the CRC field
    crc_stored = struct.unpack_from("<I", d, len(d) - 4)[0]
    crc_calc = zlib.crc32(d[:-4]) ^ 0xFFFFFFFF
    vid, pid = struct.unpack_from("<HH", d, len(d) - 14)[::-1]
    print(f"DfuSe v{ver}, {size} bytes, {ntargets} target(s), device {pid:04x}:{vid:04x}, "
          f"CRC {'ok' if crc_stored == crc_calc else 'MISMATCH'}")
    os.makedirs(out, exist_ok=True)
    o = 11
    for _ in range(ntargets):
        _, alt, _, name, tsize, nel = struct.unpack_from("<6sBI255sII", d, o)
        o += 274
        print(f"target alt {alt} '{name.split(bytes(1))[0].decode('latin-1')}', {nel} element(s)")
        for _ in range(nel):
            addr, esize = struct.unpack_from("<II", d, o)
            o += 8
            fn = os.path.join(out, f"fw_{addr:08x}.bin")
            with open(fn, "wb") as f:
                f.write(d[o:o + esize])
            print(f"  {addr:#010x}  {esize:7d} bytes -> {fn}")
            o += esize
    return 0


if __name__ == "__main__":
    sys.exit(main())
