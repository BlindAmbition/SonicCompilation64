#!/usr/bin/env python3
"""spindash.py IN OUT : adds the Spin Dash to Sonic 1. IN is the image of the cartridge "Sonic Compilation".

The program is spindash.s, assembled to spindash.bin for $290000, an empty area of the cartridge. Pictures and sound are copied
from Sonic 2, which is on the same cartridge. Every change checks the original bytes first, so that another version of the image
is refused instead of being damaged."""
import os
import sys

BASE = 0x290000
CODE_END = 0x290700                     # tables follow
ART, DUST, SFX, END = 0x291000, 0x291C00, 0x292540, 0x29257C


def patch(rom, a, old, new):
    old, new = bytes.fromhex(old), bytes.fromhex(new)
    if bytes(rom[a:a + len(old)]) != old:
        raise SystemExit('Spin Dash: unexpected bytes at %06X: %s' % (a, bytes(rom[a:a + len(old)]).hex()))
    rom[a:a + len(new)] = new


def rev_sound(rom):
    """Sonic 2's sound $E0, rewritten from the format of its Z80 driver to that of Sonic 1's 68000 driver"""
    s = bytes(rom[0xFFC5E:0xFFC5E + 59])
    if s[:10].hex() != '80fc0101800568fcfe00' or s[10 + 18] != 0xF7:
        raise SystemExit('Spin Dash: sound data not found')
    head = bytes([0, 34, s[2], s[3], s[4], s[5], 0, 10, s[8], s[9]])    # offsets from the start instead of addresses
    track = bytearray(s[10:34])
    track[21:23] = b'\xFF\xF8'                                          # loop: relative to the byte behind the pointer
    v = s[34:59]                                                        # operators 2 and 3 change places
    voice = v[:1] + b''.join(bytes([v[i], v[i + 2], v[i + 1], v[i + 3]]) for i in range(1, 25, 4))
    return head + bytes(track) + voice + b'\0'


def apply(rom):
    code = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'spindash.bin'), 'rb').read()
    if any(b != 0xFF for b in rom[BASE:END]) or len(code) > ART - BASE:
        raise SystemExit('Spin Dash: the area at $290000 is not empty')
    rom[BASE:BASE + len(code)] = code
    rom[ART:ART + 96 * 32] = rom[0x50000 + 0x450 * 32:0x50000 + 0x4B0 * 32]     # six frames of Sonic
    rom[DUST:DUST + 74 * 32] = rom[0x71FFC + 0x70 * 32:0x71FFC + 0xBA * 32]     # seven frames of dust
    snd = rev_sound(rom)
    rom[SFX:SFX + len(snd)] = snd
    patch(rom, 0x212DD4, '610005D0610006B6', '4EF900290000')            # what Sonic does on the ground
    patch(rom, 0x212C62, '61000D1C4A38F7C8', '4EF900290004')            # the end of what he does in every frame
    patch(rom, 0x200CFE, '11FC0000F767', '4EB900290008')                # vertical interrupt: Sonic's patterns sent
    patch(rom, 0x20D34E, '0020D56E', '0029000C')                        # object 5: the dust
    patch(rom, 0x278B70, '00278DE4', 'FFFFD3C2')                        # sound $AB: built in RAM
    # the camera has to keep up with a Spin Dash (see the comments in spindash.s)
    patch(rom, 0x2132F2, '3038F72E064000E0', '4EB9002900104E71')        # the lower edge of the level
    patch(rom, 0x2137E2, '3038F72E064000E0', '4EB9002900104E71')        # the same while he is hurt
    patch(rom, 0x206D74, '08380001D0226704D241D241', '4EB900290014' + '4E71' * 3)       # the edge moves down
    patch(rom, 0x212F5E, '0C780008F73E6718', '4EB9002900186018')        # ducking
    patch(rom, 0x206618, '0C780060F73E', '4EB90029001C')                # following the camera
    # item boxes have to break (see there, too)
    for a in (0x208A6C, 0x20A220, 0x20FB56):
        patch(rom, a, '337C0001001C', '4EB900290020')                   # Sonic stops pushing something
    patch(rom, 0x20A1B8, '4A6900126B080C290002001C6752', '4EB900290024' + '6758' + '4E71' * 3)  # does the box stop him?


def main():
    with open(sys.argv[1], 'rb') as f:
        rom = bytearray(f.read())
    if len(rom) != 0x300000:
        raise SystemExit('expected the 3 MB image of the cartridge')
    apply(rom)
    with open(sys.argv[2], 'wb') as f:
        f.write(rom)
    print('    [ROM] Sonic 1: Spin Dash added')


if __name__ == '__main__':
    main()
