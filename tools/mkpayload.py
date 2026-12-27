#!/usr/bin/env python3
"""mkpayload.py BUILD COMMON OUT : packs what the ROM builder brings along (see builder/payload.c)

BUILD       build/release: the program for the console, the translated games, and the "Sonic Team" screen
COMMON      build/common: rom.bin, the image of the cartridge "Sonic Compilation"; patched.bin, the same with the Spin Dash;
            maybe sonic1.bin, sonic2.bin and bean.bin, the three single games. With them, the builder accepts these three ROMs as well

What was made from the games is encrypted. The keys are computed from the images."""
import hashlib
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from delta import delta


def chacha20(key, data):
    out = bytearray()
    k = struct.unpack('<8I', key)
    M = 0xFFFFFFFF
    for block in range((len(data) + 63) // 64):
        s = [0x61707865, 0x3320646e, 0x79622d32, 0x6b206574, *k, block, 0, 0, 0]
        x = s[:]
        for _ in range(10):
            for a, b, c, d in ((0, 4, 8, 12), (1, 5, 9, 13), (2, 6, 10, 14), (3, 7, 11, 15), (0, 5, 10, 15), (1, 6, 11, 12), (2, 7, 8, 13), (3, 4, 9, 14)):
                x[a] = (x[a] + x[b]) & M; t = x[d] ^ x[a]; x[d] = (t << 16 | t >> 16) & M
                x[c] = (x[c] + x[d]) & M; t = x[b] ^ x[c]; x[b] = (t << 12 | t >> 20) & M
                x[a] = (x[a] + x[b]) & M; t = x[d] ^ x[a]; x[d] = (t << 8 | t >> 24) & M
                x[c] = (x[c] + x[d]) & M; t = x[b] ^ x[c]; x[b] = (t << 7 | t >> 25) & M
        out += struct.pack('<16I', *((p + q) & M for p, q in zip(x, s)))
    n = len(data)
    return (int.from_bytes(data, 'little') ^ int.from_bytes(out[:n], 'little')).to_bytes(n, 'little')


def deflate(d):
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    return c.compress(d) + c.flush()


def main():
    build, common, dest = sys.argv[1:4]

    def read(*path):
        with open(os.path.join(*path), 'rb') as f:
            return f.read()
    rom, patched = read(common, 'rom.bin'), read(common, 'patched.bin')
    z64, dfs = read(build, 'program.bin'), read(build, 'soniccomp.dfs')
    at = z64.find(dfs[:4096])
    assert at > 0 and z64[at:at + len(dfs)] == dfs, 'the program and the file system do not belong together'

    def lock(name, image):
        return name, hashlib.sha1(image).digest(), hashlib.sha256(b'Sonic Compilation for the Nintendo 64\0' + image).digest()
    locks = [lock(b'compilation', rom)]
    things = [(b'boot', z64[:at], None), (b'sonicteam', read(build, 'sonicteam.sprite'), None), (b'patch', delta(rom, patched), {0})]
    singles = [read(common, n + '.bin') for n in ('sonic1', 'sonic2', 'bean') if os.path.exists(os.path.join(common, n + '.bin'))]
    if len(singles) == 3:
        locks += [lock(n, d) for n, d in zip((b'sonic1', b'sonic2', b'bean'), singles)]
        s1x = patched[0x290000:0x293000]                # the Spin Dash
        things += [(b's1.dif', delta(singles[0], patched[0x200000:0x280000] + s1x), {1}), (b's2.dif', delta(singles[1], patched[:0x100000]), {2}),
                   (b'bean.dif', delta(singles[2], patched[0x100000:0x200000]), {3})]
    things += [(b's1.ovl', read(build, 's1.ovl'), {0, 1}), (b's2.ovl', read(build, 's2.ovl'), {0, 2}), (b'mbm.ovl', read(build, 'mbm.ovl'), {0, 3})]
    head = b'SCN64-1\n' + struct.pack('>II', len(locks), len(things)) + b''.join(n.ljust(16, b'\0') + h for n, h, _ in locks)
    pos = len(head) + len(things) * (48 + 32 * len(locks))
    data = b''
    for name, d, opens in things:
        name = name.ljust(16, b'\0')
        packed, wrapped = deflate(d), [bytes(32)] * len(locks)
        if opens is not None:
            key = hashlib.sha256(b'key of ' + name + d).digest()
            packed = chacha20(key, packed)
            wrapped = [bytes(p ^ q for p, q in zip(key, hashlib.sha256(k + name).digest())) if i in opens else bytes(32) for i, (_, _, k) in enumerate(locks)]
        head += name + struct.pack('>IIII', len(d), len(packed), pos + len(data), opens is not None) + hashlib.sha256(d).digest()[:16] + b''.join(wrapped)
        data += packed
        print('    [PACK] %-10s %8d -> %7d bytes%s' % (name.rstrip(b'\0').decode(), len(d), len(packed), ', locked' if opens is not None else ''))
    assert len(head) == pos
    with open(dest, 'wb') as f:
        f.write(head + data)


main()
