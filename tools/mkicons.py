#!/usr/bin/env python3
"""mkicons.py ARTDIR : builder.ico and icons.png from the SVG files (needs rsvg-convert and Pillow; the results are part of the repository)"""
import io
import os
import struct
import subprocess
import sys

from PIL import Image

art = sys.argv[1]


def render(name, width):
    return Image.open(io.BytesIO(subprocess.run(['rsvg-convert', '-w', str(width), os.path.join(art, name)], capture_output=True, check=True).stdout)).convert('RGBA')


def bmp(im):
    w, h = im.size
    px = im.tobytes('raw', 'BGRA', 0, -1)
    return struct.pack('<IiiHHIIiiII', 40, w, h * 2, 1, 32, 0, len(px), 0, 0, 0, 0) + px + bytes((w + 31) // 32 * 4 * h)


files = []
for s in (16, 20, 24, 32, 40, 48, 64, 256):
    im = render('icon.svg', s)
    if s == 256:
        b = io.BytesIO()
        im.save(b, 'PNG')
        files.append((s, b.getvalue()))
    else:
        files.append((s, bmp(im)))
at, head, data = 6 + 16 * len(files), struct.pack('<HHH', 0, 1, len(files)), b''
for s, d in files:
    head += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), at + len(data))
    data += d
open(os.path.join(art, 'builder.ico'), 'wb').write(head + data)
im = render('icons.svg', 48 * 9 * 3).convert('L')
im.save(os.path.join(art, 'icons.png'))
print('builder.ico: %d bytes, icons.png: %s' % (len(head + data), im.size))
