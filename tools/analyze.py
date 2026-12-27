"""Whole-program analysis of one 68000 program: code discovery, regions, liveness."""
import re
import collections
import m68k
from m68k import s16, u32

ALLF = 0x1F                 # N Z V C X
FN, FZ, FV, FC, FX = 1, 2, 4, 8, 16
ALL = (1 << 21) - 1         # flags + 8 x (mid byte, high word)


def hbit(r):
    return 1 << (5 + r * 2)      # bits 31-16 of Dn


def mbit(r):
    return 1 << (6 + r * 2)      # bits 15-8 of Dn


CCUSE = {'t': 0, 'f': 0, 'hi': FC | FZ, 'ls': FC | FZ, 'cc': FC, 'cs': FC, 'ne': FZ, 'eq': FZ, 'vc': FV, 'vs': FV,
         'pl': FN, 'mi': FN, 'ge': FN | FV, 'lt': FN | FV, 'gt': FN | FV | FZ, 'le': FN | FV | FZ}
NZVC = FN | FZ | FV | FC
TERM = ('bra', 'jmp', 'rts', 'rte', 'rtr', 'illegal')


def load_map(path, lo, hi):
    """symbols from a 2500AD linker map, restricted to [lo,hi)"""
    sym = {}
    objs = {}
    for l in open(path, 'rb').read().decode('latin-1').replace('\r', '').split('\n'):
        m = re.match(r'^(\S+)\s+([0-9A-Fa-f]{8})\s+.*\\([^\\]+)\.(?:obj|OBJ)\s*$', l)
        if m:
            a = int(m.group(2), 16)
            if lo <= a < hi:
                sym.setdefault(a, m.group(1))
                objs.setdefault(a, m.group(3).lower())
    return sym, objs


class Block:
    __slots__ = ('a', 'ins', 'succ', 'call', 'cont', 'kind', 'use', 'df', 'lin', 'lout', 'need', 'depth', 'preds', 'jt')

    def __init__(self, a):
        self.a = a
        self.ins = []
        self.succ = []      # direct intra-procedural successors
        self.call = None    # known call target
        self.cont = None    # continuation address
        self.kind = ''      # ''|rts|rte|rtr|dyncall|dynjmp|ill|call|jt
        self.lin = 0
        self.lout = 0
        self.need = 0
        self.depth = None
        self.preds = 0
        self.jt = None


class Program:
    def __init__(self, name, rom, code, entries, sym=None, extra=(), notcode=(), tables=None, ptr_scan=()):
        self.name = name
        self.rom = rom
        self.code = code                 # list of (lo,hi) ranges that may hold code
        self.sym = sym or {}
        self.entries = list(entries)
        self.extra = list(extra)
        self.notcode = notcode
        self.tables = tables or {}       # manual jump tables: insn addr -> list of targets
        self.ins = {}
        self.calls = set()               # direct call targets
        self.conts = set()
        self.dyn = set(entries) | set(extra)   # reachable through pointers
        self.jt = {}                     # insn addr -> targets
        self.unres = {}
        self.ptr_scan = ptr_scan

    def incode(self, a):
        if a & 1:
            return False
        for lo, hi in self.notcode:
            if lo <= a < hi:
                return False
        for lo, hi in self.code:
            if lo <= a < hi:
                return True
        return False

    def w(self, a):
        return self.rom[a] << 8 | self.rom[a + 1]

    def l(self, a):
        return self.w(a) << 16 | self.w(a + 2)

    # ------------------------------------------------------------ discovery
    def plausible(self, a, n=12):
        """does a run of legal instructions start here?"""
        for _ in range(n):
            if not self.incode(a):
                return False
            if a in self.ins:
                return True
            i = m68k.decode(self.rom, a)
            if i is None or i.op in ('illegal', 'chk', 'trapv', 'reset', 'move_usp', 'stop'):
                return False
            if i.op in ('bra', 'bsr', 'bcc', 'dbcc', 'jsr', 'jmp') and i.t is not None and not self.incode(i.t):
                return False
            if i.op in TERM:
                return True
            a = i.next
        return True

    def trace(self, starts):
        work = [a for a in starts]
        while work:
            a = work.pop()
            prev = []
            while True:
                if a in self.ins or not self.incode(a):
                    break
                i = m68k.decode(self.rom, a)
                if i is None:
                    break
                self.ins[a] = i
                op = i.op
                if op in ('bra', 'bcc', 'dbcc'):
                    work.append(i.t)
                elif op == 'bsr' or (op == 'jsr' and i.t is not None):
                    self.calls.add(i.t)
                    work.append(i.t)
                    self.conts.add(i.next)
                elif op == 'jmp' and i.t is not None:
                    if self.incode(i.t):
                        work.append(i.t)
                elif op in ('jmp', 'jsr'):
                    if op == 'jsr':
                        self.conts.add(i.next)
                    ts = self.find_table(i, prev)
                    if ts:
                        self.jt[i.a] = ts
                        for t in ts:
                            self.dyn.add(t)
                            work.append(t)
                    else:
                        self.unres[i.a] = i
                if op in TERM:
                    break
                prev.append(i)
                a = i.next

    def find_table(self, i, prev):
        if i.a in self.tables:
            return self.tables[i.a]
        s = i.s
        if s[0] != 'pcidx':
            return None
        base, xr = s[1], s[2]
        tbl = None
        if not prev:
            for back in range(24, 2, -2):       # reached mid-block: recover the instructions before it
                a = i.a - back
                ch = []
                while a < i.a and self.incode(a):
                    j = m68k.decode(self.rom, a)
                    if j is None or j.op in TERM:
                        break
                    ch.append(j)
                    a = j.next
                if a == i.a and ch:
                    prev = ch
                    break
        for p in reversed(prev[-8:]):
            if p.d == ('d', xr) and p.op == 'move' and p.sz == 2:
                if p.s[0] == 'pcidx':
                    tbl = p.s[1]
                elif p.s[0] in ('idx', 'ind', 'disp'):
                    ar = p.s[1]
                    for q in reversed(prev):
                        if q.op == 'lea' and q.d == ('a', ar) and q.s[0] in ('pc', 'abs'):
                            tbl = (q.s[1] & 0xFFFFFF) + (p.s[4] if p.s[0] == 'idx' else 0)
                            break
                break
        out = []
        if tbl is not None:
            lim = 1 << 30
            a = tbl
            t0 = base + s16(self.w(a))
            if not self.incode(t0) or not self.plausible(t0, 6) or t0 == base:
                a += 2                          # index starts at 2: slot 0 is not an entry
            while a < lim and self.incode(a):
                t = base + s16(self.w(a))
                if t == base and out:           # unused slot: the table goes on until its first routine
                    a += 2
                    continue
                if not self.incode(t) or not self.plausible(t, 6):
                    break
                if t > a:
                    lim = min(lim, t)
                out.append(t)
                a += 2
            return out or None
        # jump straight into a run of branches / unrolled code
        a = base
        k = 0
        first = m68k.decode(self.rom, a)
        if first is None:
            return None
        if first.op in ('bra', 'jmp', 'bsr', 'jsr') or first.op == 'rts':
            while k < 128:
                j = m68k.decode(self.rom, a)
                if j is None or j.op not in ('bra', 'jmp', 'rts', 'nop', 'bsr', 'jsr'):
                    break
                if j.t is not None and not self.incode(j.t):
                    break
                out.append(a)
                a = j.next
                k += 1
            return out
        # unrolled loop: every instruction boundary up to the first control transfer
        while k < 300:
            j = m68k.decode(self.rom, a)
            if j is None:
                break
            out.append(a)
            if j.op in TERM or j.op in ('bcc', 'dbcc', 'bsr', 'jsr'):
                break
            a = j.next
            k += 1
        return out

    def after_term(self, a):
        """is the word before a the end of an unconditional transfer?"""
        for n in (2, 4, 6):
            j = self.ins.get(a - n)
            if j is not None and j.n == n:
                return j.op in TERM
        return False

    def ptr_targets(self):
        """32-bit values in the program that point at something that looks like the start of a routine"""
        found = set()
        lo = min(r[0] for r in self.code)
        hi = max(r[1] for r in self.code)
        rom = self.rom
        rng = list(self.code) + list(self.ptr_scan)

        def ok(v):
            return lo <= v < hi and not v & 1 and self.incode(v)
        for clo, chi in rng:
            for a in range(clo, chi - 3, 2):
                v = self.l(a) & 0xFFFFFF
                if self.rom[a] == 0 and ok(v) and v not in self.ins and a not in self.ins and a - 2 not in self.ins:
                    # neighbours in a table of long pointers
                    n = 0
                    for q in (a - 8, a - 4, a + 4, a + 8):
                        if clo <= q < chi - 3 and self.rom[q] == 0 and ok(self.l(q)) and (self.l(q) in self.ins or self.plausible(self.l(q), 12)):
                            n += 1
                    if n >= 2 and self.plausible(v, 60):
                        found.add(v)
                        continue
                if lo <= v < hi and not v & 1 and v not in self.ins and self.incode(v):
                    if (v in self.sym or self.after_term(v) or self.w(v - 2) in (0x4E75, 0x4E73)) and self.plausible(v):
                        found.add(v)
        # lea/pea code addresses (pc relative)
        for i in list(self.ins.values()):
            if i.op in ('lea', 'pea') and i.s[0] in ('pc', 'abs'):
                v = i.s[1] & 0xFFFFFF
                if v not in self.ins and self.incode(v) and self.plausible(v, 16):
                    if v in self.sym or self.w(v - 2) in (0x4E75, 0x4E73) or self.after_term(v):
                        found.add(v)
        return found

    def ptr_known(self):
        """pointer constants that hit already-known instructions: they are dynamic entries too"""
        out = set()
        for clo, chi in list(self.code) + list(self.ptr_scan):
            for a in range(clo, chi - 3, 2):
                v = self.l(a) & 0xFFFFFF
                if v in self.ins and (v in self.sym or v in self.calls or self.after_term(v)):
                    out.add(v)
        for i in self.ins.values():
            if i.op in ('lea', 'pea') and i.s[0] in ('pc', 'abs'):
                v = i.s[1] & 0xFFFFFF
                if v in self.ins:
                    out.add(v)
        return out

    def discover(self, verbose=True):
        self.trace(self.entries + self.extra)
        while True:
            new = self.ptr_targets()
            if not new:
                break
            self.dyn |= new
            self.trace(sorted(new))
        # symbols that directly follow a terminator and decode: unreferenced routines (cheap insurance)
        for v in sorted(self.sym):
            if v not in self.ins and self.incode(v) and self.after_term(v) and self.plausible(v, 16):
                self.dyn.add(v)
                self.trace([v])
        self.dyn |= self.ptr_known()
        self.dyn = {a for a in self.dyn if a in self.ins}
        self.pruned = self.prune()
        if verbose:
            n = sum(i.n for i in self.ins.values())
            print('%s: %d instructions, %d bytes of code, %d call targets, %d dynamic entries, %d unresolved indirect' % (
                self.name, len(self.ins), n, len(self.calls), len(self.dyn), len(self.unres)))

    # ------------------------------------------------------------ blocks
    def prune(self):
        """drop pointer-scan finds that run into undecodable words: they were data"""
        ins = self.ins
        bad = set()
        succ = {}
        rev = collections.defaultdict(list)
        for a, i in ins.items():
            ss = []
            if i.op in ('bra', 'bcc', 'dbcc') or (i.op == 'jmp' and i.t is not None):
                ss.append(i.t)
            if i.op not in TERM:
                ss.append(i.next)
            if i.op == 'illegal':
                bad.add(a)
            for x in ss:
                if x not in ins:
                    bad.add(a)
                else:
                    rev[x].append(a)
        work = list(bad)
        while work:
            x = work.pop()
            for y in rev[x]:
                if y not in bad:
                    bad.add(y)
                    work.append(y)
        keep = set(self.entries) | self.calls
        self.garbage = {a for a in self.dyn if a in bad and a not in keep}
        self.dyn -= self.garbage
        # keep only what is reachable from the surviving entries
        seen = set()
        work = [a for a in (self.dyn | set(self.entries)) if a in ins]
        while work:
            a = work.pop()
            while a in ins and a not in seen:
                seen.add(a)
                i = ins[a]
                if i.op in ('bra', 'bcc', 'dbcc', 'bsr') or (i.op in ('jmp', 'jsr') and i.t is not None):
                    work.append(i.t)
                for t in self.jt.get(a, ()):
                    work.append(t)
                if i.op in TERM:
                    break
                a = i.next
        n0 = len(ins)
        self.ins = {a: i for a, i in ins.items() if a in seen}
        self.jt = {a: t for a, t in self.jt.items() if a in seen}
        self.unres = {a: t for a, t in self.unres.items() if a in seen}
        self.calls = set()
        self.conts = set()
        for a, i in self.ins.items():
            if i.op in ('bsr', 'jsr'):
                if i.t is not None:
                    self.calls.add(i.t)
                self.conts.add(i.next)
        return n0 - len(self.ins)

    def build(self):
        ins = self.ins
        self.calls = {a for a in self.calls if a in ins}
        self.conts = {a for a in self.conts if a in ins}
        heads = set(self.dyn) | self.calls | self.conts
        leaders = set(heads)
        for a, i in ins.items():
            if i.op in ('bra', 'bcc', 'dbcc') or (i.op == 'jmp' and i.t is not None):
                if i.t in ins:
                    leaders.add(i.t)
                    if i.t <= a:
                        heads.add(i.t)
                if i.op in ('bcc', 'dbcc') and i.next in ins:
                    leaders.add(i.next)
        # overlapping decodes: an instruction inside another one must start its own block
        blocks = {}
        for a in leaders:
            b = Block(a)
            p = a
            while True:
                i = ins.get(p)
                if i is None:
                    b.kind = 'ill'
                    break
                b.ins.append(i)
                op = i.op
                if op == 'bra' or (op == 'jmp' and i.t is not None):
                    if i.t in ins:
                        b.succ = [i.t]
                    else:
                        b.kind = 'far'
                    break
                if op in ('bcc', 'dbcc'):
                    b.succ = [i.t, i.next]
                    if i.t not in ins or i.next not in ins:
                        b.kind = 'brk'
                    break
                if op == 'bsr' or op == 'jsr':
                    b.cont = i.next
                    if i.t is not None and i.t in ins:
                        b.kind = 'call'
                        b.call = i.t
                    else:
                        b.kind = 'dyncall'
                        b.jt = self.jt.get(i.a)
                    break
                if op == 'jmp':
                    b.jt = self.jt.get(i.a)
                    b.kind = 'jt' if b.jt else 'dynjmp'
                    break
                if op in ('rts', 'rte', 'rtr'):
                    b.kind = op
                    break
                if op == 'illegal':
                    b.kind = 'ill'
                    break
                p = i.next
                if p in leaders:
                    b.succ = [p]
                    b.kind = 'fall'
                    break
            blocks[a] = b
        for b in blocks.values():
            b.succ = [s for s in b.succ if s in blocks]
        # iterate region ownership until every non-head block has one owner
        while True:
            owner = {}
            newheads = set()
            for h in heads:
                st = [h]
                while st:
                    x = st.pop()
                    for s in blocks[x].succ:
                        if s in heads:
                            continue
                        o = owner.get(s)
                        if o is None:
                            owner[s] = h
                            st.append(s)
                        elif o != h:
                            newheads.add(s)
            if not newheads:
                break
            heads |= newheads
        self.heads = heads
        self.owner = owner
        self.blocks = blocks
        reg = collections.defaultdict(list)
        for h in heads:
            reg[h].append(h)
        for s, h in owner.items():
            reg[h].append(s)
        for h in reg:
            reg[h] = [h] + sorted(x for x in reg[h] if x != h)
        self.regions = reg
        for b in blocks.values():
            for s in b.succ:
                blocks[s].preds += 1
        self.loopheads = set()
        for b in blocks.values():
            for s in b.succ:
                if s <= b.a or s <= b.ins[-1].a:
                    self.loopheads.add(s)
        for ts in self.jt.values():
            self.loopheads |= {t for t in ts if t in blocks}

    # ------------------------------------------------------------ liveness
    def reads(self, o, sz, acc):
        """bits used by evaluating operand o as a source (acc True) or its address only"""
        k = o[0]
        if k == 'd':
            if not acc:
                return 0
            return (hbit(o[1]) | mbit(o[1])) if sz == 4 else (mbit(o[1]) if sz == 2 else 0)
        if k in ('idx', 'pcidx'):
            xr, xl = (o[2], o[3])
            if xr < 8:
                return (hbit(xr) | mbit(xr)) if xl else mbit(xr)
        return 0

    def usedef(self, i):
        op = i.op
        u = 0
        d = 0
        if i.s:
            u |= self.reads(i.s, i.sz if op not in ('mulu', 'muls', 'divu', 'divs') else 2, True)
        dd = i.d

        def wr(o, sz):
            if o and o[0] == 'd':
                return (hbit(o[1]) | mbit(o[1])) if sz == 4 else (mbit(o[1]) if sz == 2 else 0)
            return 0
        if op in ('move', 'moveq'):
            u |= self.reads(dd, i.sz, False)
            d |= NZVC | wr(dd, i.sz)
        elif op == 'movea' or op == 'lea' or op == 'pea' or op == 'link' or op == 'unlk' or op == 'move_usp':
            pass
        elif op in ('adda', 'suba'):
            pass
        elif op == 'cmpa':
            d |= NZVC
        elif op in ('add', 'sub', 'and', 'or', 'eor', 'neg', 'not'):
            u |= self.reads(dd, i.sz, True)
            d |= NZVC | wr(dd, i.sz) | (FX if op in ('add', 'sub', 'neg') else 0)
        elif op == 'cmp':
            u |= self.reads(dd, i.sz, True)
            d |= NZVC
        elif op in ('addx', 'subx', 'negx', 'abcd', 'sbcd', 'nbcd'):
            u |= self.reads(dd, i.sz, True) | FX | FZ
            d |= NZVC | FX | wr(dd, i.sz)
        elif op == 'clr':
            u |= self.reads(dd, i.sz, False)
            d |= NZVC | wr(dd, i.sz)
        elif op == 'tst':
            d |= NZVC
        elif op == 'tas':
            u |= self.reads(dd, 1, True)
            d |= NZVC
        elif op == 'ext':
            r = dd[1]
            if i.sz == 2:
                d |= NZVC | mbit(r)
            else:
                u |= mbit(r)
                d |= NZVC | hbit(r)
        elif op == 'swap':
            u |= hbit(dd[1]) | mbit(dd[1])
            d |= NZVC
        elif op == 'exg':
            for o in (i.s, i.d):
                if o[0] == 'd':
                    u |= hbit(o[1]) | mbit(o[1])
        elif op in ('mulu', 'muls'):
            u |= mbit(dd[1])
            d |= NZVC | hbit(dd[1]) | mbit(dd[1])
        elif op in ('divu', 'divs'):
            u |= mbit(dd[1]) | hbit(dd[1])
            d |= NZVC
        elif op in ('asl', 'asr', 'lsl', 'lsr', 'rol', 'ror', 'roxl', 'roxr'):
            if i.s[0] == 'd':
                u = 0       # only the low 6 bits of the count matter
            u |= self.reads(dd, i.sz, True)
            d |= NZVC | wr(dd, i.sz)
            if op.startswith('rox'):
                u |= FX
            if op not in ('rol', 'ror') and i.s[0] == 'imm':
                d |= FX
        elif op in ('btst', 'bchg', 'bclr', 'bset'):
            if i.s[0] == 'd':
                u = 0
            u |= self.reads(dd, i.sz, True)
            d |= FZ
        elif op == 'scc':
            u |= CCUSE[i.cc] | self.reads(dd, 1, False)
        elif op == 'dbcc':
            u |= CCUSE[i.cc] | mbit(dd[1])
        elif op == 'bcc':
            u |= CCUSE[i.cc]
        elif op == 'movem':
            if dd:
                m = i.x
                if dd[0] == 'pre':
                    m = int('{:016b}'.format(m)[::-1], 2)
                for r in range(8):
                    if m >> r & 1:
                        u |= mbit(r) | (hbit(r) if i.sz == 4 else 0)
                u |= self.reads(dd, 4, False)
            else:
                for r in range(8):
                    if i.x >> r & 1:
                        d |= mbit(r) | hbit(r)
        elif op == 'movep':
            u |= self.reads(dd, i.sz, True) if dd[0] == 'd' else 0
            d |= wr(dd, i.sz)
        elif op in ('move_from_sr', 'andi_ccr', 'ori_ccr', 'eori_ccr', 'andi_sr', 'ori_sr', 'eori_sr'):
            if op == 'move_from_sr' and dd[0] == 'd':
                u |= NZVC
            elif op.endswith('_ccr'):
                u |= ALLF
            if dd:
                u |= self.reads(dd, 2, False)
                d |= wr(dd, 2)
        elif op in ('move_to_ccr', 'move_to_sr'):
            d |= ALLF
        elif op in ('trap', 'trapv', 'chk', 'illegal', 'stop'):
            u |= ALL
        return u, d

    def liveness(self):
        blocks = self.blocks
        for b in blocks.values():
            use = 0
            df = 0
            for i in b.ins:
                u, d = self.usedef(i)
                use |= u & ~df
                df |= d
            b.use = use
            b.df = df
        # stack depth per function to spot return-address games
        for b in blocks.values():
            b.depth = {}
        weird = set()

        def delta(i):
            op = i.op
            n = 0
            if op in ('move', 'movea', 'clr', 'tst', 'add', 'sub', 'cmp', 'and', 'or', 'scc', 'move_from_sr', 'move_to_sr', 'move_to_ccr'):
                for o in (i.s, i.d):
                    if o == ('pre', 7):
                        n -= 2 if i.sz == 1 else i.sz
                    elif o == ('post', 7):
                        n += 2 if i.sz == 1 else i.sz
                if i.d == ('a', 7):
                    return None
            elif op in ('adda', 'suba') and i.d == ('a', 7):
                if i.s[0] != 'imm':
                    return None
                v = i.s[1] if op == 'adda' else -i.s[1]
                n += v
            elif op == 'lea' and i.d == ('a', 7):
                if i.s[0] == 'disp' and i.s[1] == 7:
                    n += i.s[2]
                else:
                    return None
            elif op == 'pea':
                n -= 4
            elif op == 'movem':
                c = bin(i.x).count('1') * i.sz
                if i.d == ('pre', 7):
                    n -= c
                elif i.s == ('post', 7):
                    n += c
            elif op in ('link', 'unlk'):
                return None
            return n
        roots = self.calls | self.dyn
        self.weirdrts = set()
        self.rtsdepth = {}
        self.popret = set()
        dep = {}
        work = []
        for r in roots:
            dep[r] = 0
            work.append(r)
        dep = {r: frozenset([0]) for r in roots}
        work = list(roots)
        while work:
            a = work.pop()
            b = blocks.get(a)
            if b is None:
                continue
            ds = dep[a]
            for i in b.ins:
                x = delta(i)
                if i.op in ('move', 'movea') and i.s == ('post', 7) and i.sz == 4 and 0 in ds:
                    self.popret.add(a)
                if x is None:
                    ds = frozenset(['?'])
                elif x:
                    ds = frozenset(['?' if d == '?' or abs(d + x) > 256 else d + x for d in ds])
            if b.kind == 'rts' and ds != {0}:
                self.weirdrts.add(a)
                self.rtsdepth[a] = ds
            ns = list(b.succ)
            if b.cont in blocks:
                ns.append(b.cont)
            if b.jt and b.kind == 'jt':
                ns += [t for t in b.jt if t in blocks]
            for s in ns:
                o = dep.get(s)
                n = ds if o is None else (o | ds)
                if len(n) > 6:
                    n = frozenset(['?'])
                if n != o:
                    dep[s] = n
                    work.append(s)
        for b in blocks.values():
            b.depth = dep.get(b.a)
        # routines that keep their return address (coroutine style): what follows the call is a dynamic entry
        grab = set()
        for f in roots:
            seen = {f}
            q = [f]
            while q:
                x = q.pop()
                if x in self.popret:
                    grab.add(f)
                    break
                for y in blocks[x].succ:
                    if y not in seen:
                        seen.add(y)
                        q.append(y)
        self.grab = grab
        for b in blocks.values():
            if b.kind == 'call' and b.call in grab and b.cont in blocks:
                self.dyn.add(b.cont)
        roots = self.calls | self.dyn
        need1 = dict.fromkeys(blocks, 0)
        # iterate liveness together with "needed by whoever we return to"
        rpreds = collections.defaultdict(set)
        callers = collections.defaultdict(set)
        sites = collections.defaultdict(set)
        dynsites = set()
        dynconts = set()
        for b in blocks.values():
            for s in b.succ:
                rpreds[s].add(b.a)
            if b.kind == 'jt':
                for t in b.jt:
                    if t in blocks:
                        rpreds[t].add(b.a)
            if b.kind == 'call':
                rpreds[b.call].add(b.a)
                callers[b.call].add(b.cont)
                sites[b.call].add(b.a)
            if b.kind == 'dyncall' and not b.jt:
                dynconts.add(b.cont)
                dynsites.add(b.a)
            if b.kind == 'dyncall':
                if b.jt:
                    for t in b.jt:
                        if t in blocks:
                            callers[t].add(b.cont)
                            rpreds[t].add(b.a)
        changed = True
        rounds = 0
        self.dynlin = 0
        while changed:
            changed = False
            rounds += 1
            # forward: need
            dn = 0
            for c in dynconts:
                if c in blocks:
                    dn |= blocks[c].lin
            work = []
            dn1 = 0
            for c in dynsites:
                dn1 |= blocks[c].need
            for f in roots:
                n1 = need1[f] | (dn1 if f in self.dyn else 0)
                for c in sites.get(f, ()):
                    n1 |= blocks[c].need
                if n1 != need1[f]:
                    need1[f] = n1
                    work.append(f)
                b = blocks[f]
                n = b.need | (dn if f in self.dyn else 0)
                for c in callers.get(f, ()):
                    if c in blocks:
                        n |= blocks[c].lin
                if n != b.need:
                    b.need = n
                    work.append(f)
            while work:
                a = work.pop()
                b = blocks[a]
                ns = list(b.succ)
                if b.cont in blocks:
                    ns.append(b.cont)
                if b.kind == 'jt':
                    ns += [t for t in b.jt if t in blocks]
                for s in ns:
                    c = blocks[s]
                    if b.need & ~c.need or need1[a] & ~need1[s]:
                        c.need |= b.need
                        need1[s] |= need1[a]
                        work.append(s)
                        changed = True
            # backward: liveness
            dl = 0
            for f in self.dyn:
                dl |= blocks[f].lin
            if dl != self.dynlin:
                self.dynlin = dl
                changed = True
            work = list(blocks)
            inw = set(work)
            while work:
                a = work.pop()
                inw.discard(a)
                b = blocks[a]
                out = 0
                for s in b.succ:
                    out |= blocks[s].lin
                k = b.kind
                if k == 'call':
                    out |= blocks[b.call].lin
                elif k == 'jt':
                    for t in b.jt:
                        if t in blocks:
                            out |= blocks[t].lin
                elif k == 'dyncall' and b.jt:
                    for t in b.jt:
                        if t in blocks:
                            out |= blocks[t].lin
                elif k in ('dyncall', 'dynjmp'):
                    out = self.dynlin
                elif k in ('far', 'brk'):
                    out = ALL
                elif k == 'ill':
                    out = 0
                elif k == 'rts':
                    if a in self.weirdrts:
                        out = 0
                        for d in self.rtsdepth[a]:
                            if d == 0 or (d != '?' and d > 12):     # >12: root in the middle of a routine
                                out |= b.need
                            elif d == 4:
                                out |= need1[a]
                            elif d == '?' or len(self.rtsdepth[a]) == 1:
                                out = ALL
                    else:
                        out = b.need
                elif k == 'rte':
                    out = ALL & ~ALLF
                elif k == 'rtr':
                    out = ALL & ~ALLF
                lin = b.use | (out & ~b.df)
                b.lout = out
                if lin != b.lin:
                    b.lin = lin
                    changed = True
                    for p in rpreds.get(a, ()):
                        if p not in inw:
                            inw.add(p)
                            work.append(p)
        self.rounds = rounds

    # ------------------------------------------------------------ which address registers can point at I/O
    @staticmethod
    def isio(v):
        v &= 0xFFFFFF
        return 0x400000 <= v < 0xE00000

    def io_step(self, i, st, pushed):
        """st: bitmask over d0-7,a0-7"""
        op = i.op

        def g(o):
            k = o[0]
            if k == 'd':
                return st >> o[1] & 1
            if k == 'a':
                return st >> (8 + o[1]) & 1
            if k == 'imm':
                return 1 if self.isio(o[1]) and o[1] >= 0x400000 else 0
            if k == 'post' and o[1] == 7:
                return None
            return 0
        if op in ('move', 'movea', 'moveq') and i.sz == 4 and i.d:
            v = g(i.s)
            if i.d[0] in ('d', 'a'):
                r = i.d[1] + (8 if i.d[0] == 'a' else 0)
                if v is None:
                    v = pushed >> r & 1
                return st & ~(1 << r) | (v << r)
            if i.d == ('pre', 7) and v and i.s[0] in 'da':
                r = i.s[1] + (8 if i.s[0] == 'a' else 0)
                self.pushed |= 1 << r
            return st
        if op == 'lea':
            s = i.s
            r = 8 + i.d[1]
            if s[0] in ('abs', 'pc'):
                v = 1 if self.isio(s[1]) else 0
            elif s[0] == 'pcidx':
                v = 0
            else:
                v = st >> (8 + s[1]) & 1
                if s[0] == 'idx' and s[3]:
                    v |= st >> s[2] & 1
            return st & ~(1 << r) | (v << r)
        if op == 'movea' and i.sz == 2:
            return st & ~(1 << (8 + i.d[1]))
        if op in ('adda', 'add') and i.sz == 4 and i.d[0] in ('d', 'a'):
            v = g(i.s) or 0
            r = i.d[1] + (8 if i.d[0] == 'a' else 0)
            return st | (v << r)
        if op == 'exg':
            r1 = i.s[1] + (8 if i.s[0] == 'a' else 0)
            r2 = i.d[1] + (8 if i.d[0] == 'a' else 0)
            v1, v2 = st >> r1 & 1, st >> r2 & 1
            return st & ~(1 << r1) & ~(1 << r2) | v1 << r2 | v2 << r1
        if op == 'movem' and i.sz == 4:
            if i.d is not None:
                m = i.x
                if i.d[0] == 'pre':
                    m = int('{:016b}'.format(m)[::-1], 2)
                self.pushed |= m & st
                return st
            if i.s[0] in ('post', 'ind', 'disp') and i.s[1] == 7:
                return st & ~i.x | (i.x & pushed)
            return st | (i.x & 0xFF00)      # pointers from a table: could be anything
        if op == 'swap':
            return st & ~(1 << i.d[1])
        return st

    def io_analysis(self):
        blocks = self.blocks
        self.pushed = 0
        gen = {}
        for phase in (0, 1):
            while True:
                pushed0 = self.pushed
                st = {}
                ex = collections.defaultdict(int)
                dynstate = 0
                changed = True
                state = collections.defaultdict(lambda: None)
                roots = self.calls | self.dyn | self.heads
                work = []
                for r in roots:
                    state[r] = 0
                    work.append(r)
                memb = collections.defaultdict(set)      # callee -> conts waiting
                retof = collections.defaultdict(int)     # function entry -> gen mask
                # function membership by simple propagation of root sets is expensive; use a global exit union per callee
                self._out = {}
                guard = 0
                while work:
                    a = work.pop()
                    b = blocks[a]
                    s = state[a]
                    for i in b.ins:
                        s = self.io_step(i, s, self.pushed)
                    self._out[a] = s
                    ns = [(x, s) for x in b.succ]
                    if b.kind == 'jt':
                        ns += [(t, s) for t in b.jt if t in blocks]
                    if b.kind == 'call':
                        if phase == 1:
                            ns.append((b.call, s))
                        if b.cont in blocks:
                            ns.append((b.cont, s | gen.get(b.call, 0)))
                    if b.kind == 'dyncall':
                        if b.jt:
                            for t in b.jt:
                                if t in blocks:
                                    if phase == 1:
                                        ns.append((t, s))
                        elif phase == 1 and s & ~dynstate:
                            dynstate |= s
                            ns += [(t, dynstate) for t in self.dyn if t in blocks]
                        if b.cont in blocks:
                            ns.append((b.cont, s))
                    if b.kind == 'dynjmp' and phase == 1 and s & ~dynstate:
                        dynstate |= s
                        ns += [(t, dynstate) for t in self.dyn if t in blocks]
                    for x, v in ns:
                        o = state[x]
                        if o is None or v & ~o:
                            state[x] = (o or 0) | v
                            work.append(x)
                if phase == 0:
                    # exit summaries: walk each called function once
                    newgen = {}
                    for f in self.calls:
                        seen = {f}
                        q = [f]
                        g = 0
                        while q:
                            x = q.pop()
                            b = blocks[x]
                            if b.kind == 'rts':
                                g |= self._out.get(x, 0)
                            ns = list(b.succ)
                            if b.cont in blocks:
                                ns.append(b.cont)
                            if b.kind == 'jt':
                                ns += [t for t in b.jt if t in blocks]
                            for y in ns:
                                if y not in seen:
                                    seen.add(y)
                                    q.append(y)
                        newgen[f] = g
                    if newgen == gen and self.pushed == pushed0:
                        break
                    gen = newgen
                else:
                    if self.pushed == pushed0:
                        break
        self.iostate = state
        self.gen = gen
