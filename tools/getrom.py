#!/usr/bin/env python3
"""Finds images of the games and checks them. The names of the files do not matter. They may be packed (.zip),
byte-swapped, or in the old SMD format.

getrom.py FOLDER-OR-FILE OUT                the image of the cartridge "Sonic Compilation" goes to OUT
getrom.py --singles FOLDER OUTFOLDER        the three single games go to OUTFOLDER, if all of them are there
getrom.py --missing FOLDER                  tells which of the three are not there"""
import hashlib
import os
import sys
import zipfile

WANTED = '109e6d7b31d00fbdb9d4ecb304d4ea19e96c8607'
SINGLES = {
    'sonic1': ('6ddb7de1e17e7f6cdb88927bd906352030daa194', 'Sonic the Hedgehog (USA, Europe)'),
    'sonic2': ('8bca5dcef1af3e00098666fd892dc1c2a76333f9', 'Sonic the Hedgehog 2 (World) (Rev A)'),
    'bean': ('aa6b60103fa92bc95fcc824bf1675e411627c8d3', "Dr. Robotnik's Mean Bean Machine (USA)"),
}
OTHERS = {h: name + ', a single game' for h, name in SINGLES.values()}
OTHERS['2196cbe754cfcd1d7bbbd0a8a45ae44de4deb2fb'] = 'the later version of the cartridge (Rev A, in the USA "Sonic Classics")'
HELP = """
This port is built from the European cartridge "Sonic Compilation" (Sega, 1995, MK-1190).
Put an image of your own cartridge into the folder "rom". It must have
    size    3145728 bytes
    SHA-1   %s
    CRC-32  8c70b84e""" % WANTED


def smd(d):
    """a header of 512 bytes, then blocks of 16 KB: first the odd bytes, then the even ones"""
    d, out = d[512:], bytearray(len(d) - 512)
    for i in range(0, len(d), 0x4000):
        out[i + 1:i + 0x4000:2] = d[i:i + 0x2000]
        out[i:i + 0x4000:2] = d[i + 0x2000:i + 0x4000]
    return bytes(out)


def swapped(d):
    out = bytearray(d)
    out[0::2], out[1::2] = d[1::2], d[0::2]
    return bytes(out)


def files(path):
    if os.path.isdir(path):
        for name in sorted(os.listdir(path)):
            full = os.path.join(path, name)
            if os.path.isfile(full) and not name.startswith('.') and name.lower() != 'readme.md':
                yield from files(full)
    elif zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z:
            for i in z.infolist():
                if 0x40000 <= i.file_size <= 0x800000:
                    yield '%s in %s' % (i.filename, path), z.read(i)
    elif os.path.getsize(path) <= 0x800000:
        with open(path, 'rb') as f:
            yield path, f.read()


def forms(d):
    """the image as it should be and the ways in which it may have been stored"""
    yield d
    if len(d) % 2 == 0:
        yield swapped(d)
    if len(d) % 0x4000 == 512:
        yield smd(d)


def write(path, d):
    with open(path, 'wb') as f:
        f.write(d)


def compilation(src, out):
    if not os.path.exists(src):
        sys.exit('ERROR: "%s" does not exist.%s' % (src, HELP))
    seen = []
    for name, d in files(src):
        for f in forms(d):
            h = hashlib.sha1(f).hexdigest()
            if h == WANTED:
                write(out, f)
                print('    [ROM] %s: Sonic Compilation (Europe), MK-1190' % name)
                return
            if h in OTHERS:
                seen.append('%s is %s' % (name, OTHERS[h]))
                break
        else:
            seen.append('%s: %d bytes, SHA-1 %s' % (name, len(d), hashlib.sha1(d).hexdigest()))
    sys.exit('ERROR: the image of the cartridge was not found.%s\n\n%s' % (
        HELP, 'Files that were looked at:\n    ' + '\n    '.join(seen) if seen else 'There is no image in "%s" yet.' % src))


def singles(src, out=None):
    found = {}
    for name, d in files(src) if os.path.exists(src) else ():
        for f in forms(d):
            h = hashlib.sha1(f).hexdigest()
            for game, (sha, title) in SINGLES.items():
                if h == sha and game not in found:
                    found[game] = f
                    if out:
                        print('    [ROM] %s: %s' % (name, title))
    for game in SINGLES if out else ():
        path = os.path.join(out, game + '.bin')
        if len(found) == len(SINGLES):
            write(path, found[game])
        elif os.path.exists(path):
            os.remove(path)
    if len(found) < len(SINGLES) and not out:
        print('    [ROM] This builder only takes "Sonic Compilation". To make one that takes the three single games as well, put these into the folder "rom":')
        for game, (sha, title) in SINGLES.items():
            if game not in found:
                print('              %s, SHA-1 %s' % (title, sha))


if __name__ == '__main__':
    if sys.argv[1] in ('--singles', '--missing'):
        singles(*sys.argv[2:4])
    else:
        compilation(*sys.argv[1:3])
