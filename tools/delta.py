"""delta(old, new) : how to make new out of old, as in bsdiff but simple. builder/payload.c has the other half (undelta).

A list of steps, numbers big endian: take N bytes of old from position P and add the next N bytes of the first stream to them;
then take M bytes from the second stream. Result: number of steps, steps (P, N, M), first stream, second stream."""
import struct

SEED = 12


def delta(old, new):
    index = {}
    for i in range(len(old) - SEED, -1, -1):
        index.setdefault(old[i:i + SEED], i)
    n, m = len(new), len(old)
    pieces = []                                         # position in new, position in old, length
    i = 0

    def good(a, b, k=48):
        """bytes that agree in the next k"""
        return sum(x == y for x, y in zip(old[a:a + k], new[b:b + k]))
    off = 0                                             # old position minus new position
    start = 0
    while i < n:
        a = i + off
        if 0 <= a < m and old[a] == new[i]:
            i += 1
            continue
        here = good(a, i) if 0 <= a < m else 0
        k = index.get(new[i:i + SEED])
        if here < 40 and k is not None and good(k, i) > here + 6:
            if i > start:
                pieces.append((start, start + off, i - start))
            off, start = k - i, i
        i += 1
    if n > start:
        pieces.append((start, start + off, n - start))
    # what does not agree with the old bytes at the end of a piece becomes new data
    steps, add, extra = [], bytearray(), bytearray()
    for s, a, k in pieces:
        best = keep = score = 0
        for j in range(k):
            ok = 0 <= a + j < m and old[a + j] == new[s + j]
            score += 1 if ok else -1.2
            if score > best:
                best, keep = score, j + 1
        if a < 0 or a + keep > m:
            keep = 0
        steps.append((a if keep else 0, keep, k - keep))
        add += bytes((new[s + j] - old[a + j]) & 255 for j in range(keep))
        extra += new[s + keep:s + k]
    out = struct.pack('>I', len(steps)) + b''.join(struct.pack('>III', *t) for t in steps) + bytes(add) + bytes(extra)
    assert undelta(old, out) == new
    return out


def undelta(old, d):
    n, = struct.unpack('>I', d[:4])
    p = 4 + n * 12
    steps = [struct.unpack('>III', d[4 + i * 12:16 + i * 12]) for i in range(n)]
    q, out = p + sum(t[1] for t in steps), bytearray()
    for a, k, e in steps:
        out += bytes((x + y) & 255 for x, y in zip(old[a:a + k], d[p:p + k]))
        out += d[q:q + e]
        p += k
        q += e
    return bytes(out)
