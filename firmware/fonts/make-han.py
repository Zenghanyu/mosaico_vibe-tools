"""Reproduce firmware/device/han.bin from the unmodified 17.0.03 .hex.gz."""
import gzip
import hashlib
from pathlib import Path
import sys

src = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(src).hexdigest() != 'a331625847ecbb88e1d0e54dcb4871f53ff85c1046b6706b758f3bf6cc4ac7cf':
    raise SystemExit('Expected unifont-17.0.03.hex.gz')
glyphs = dict(line.split(':') for line in gzip.decompress(src).decode('ascii').splitlines())
points = set(range(0x3000, 0x3040)) | set(range(0xff01, 0xff61))
for row in range(0xb0, 0xd8):  # GB2312 level-one Han rows (last 5 cells unassigned)
    for col in range(0xa1, 0xfa if row == 0xd7 else 0xff):
        points.add(ord(bytes([row, col]).decode('gb2312')))
raw = bytearray()
for cp in sorted(points):
    glyph = bytes.fromhex(glyphs[f'{cp:04X}'])
    if len(glyph) == 16:
        glyph = b''.join((row << 4).to_bytes(2, 'big') for row in glyph)
    if len(glyph) != 32:
        raise SystemExit(f'Unexpected bitmap width at U+{cp:04X}')
    raw.extend(cp.to_bytes(2, 'big') + glyph)
Path(sys.argv[2]).write_bytes(raw)
