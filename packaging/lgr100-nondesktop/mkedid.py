# SPDX-License-Identifier: BSL-1.0
import sys, uuid
src, dst = sys.argv[1], sys.argv[2]
e = bytearray(open(src, "rb").read())
assert len(e) == 256 and e[128] == 0x02, "expected base + CTA block"
cta = e[128:256]
d = cta[2]                      # offset of first DTD within the CTA block
blocks, dtds = cta[4:d], cta[d:127]
# Microsoft HMD VSDB (kernel drm_parse_microsoft_vsdb): tag 3, 21-byte payload =
# OUI CA125C (LSB first), version 3, flags (bit6 desktop usage = 0 -> non-desktop,
# bit5 third-party HMD), 16-byte container ID.
cid = uuid.uuid5(uuid.NAMESPACE_URL, "lgr100-hmd").bytes
vsdb = bytes([(3 << 5) | 21, 0x5C, 0x12, 0xCA, 0x03, 0x20 | 0x07]) + cid
assert len(vsdb) == 22
blocks = bytes(blocks) + vsdb
new = bytearray(cta[0:4]) + blocks
new[2] = 4 + len(blocks)
new += dtds.rstrip(b"\0")       # keep the four DTDs, drop old padding
assert len(new) <= 127, len(new)
new += bytes(127 - len(new))
new.append((-sum(new)) & 0xFF)
e[128:256] = new
open(dst, "wb").write(e)
