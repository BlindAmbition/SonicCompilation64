"""68000 instruction decoder used by the static translator.

decode(rom, addr) -> Insn or None (None = not a legal 68000 instruction)

Operands are tuples:
  ('d',r) ('a',r) ('ind',r) ('post',r) ('pre',r) ('disp',r,d16)
  ('idx',r,xr,xl,d8)          xr 0-15 (8+ = An), xl = True for .l index
  ('abs',addr)                absolute, sign extended to 32 bits for abs.w
  ('pc',addr)  ('pcidx',base,xr,xl)
  ('imm',value)
"""

CC = ['t', 'f', 'hi', 'ls', 'cc', 'cs', 'ne', 'eq', 'vc', 'vs', 'pl', 'mi', 'ge', 'lt', 'gt', 'le']


class Insn:
    __slots__ = ('a', 'n', 'op', 'sz', 's', 'd', 'cc', 't', 'cyc', 'cyc2', 'x')

    def __init__(self, a, op, sz=0, s=None, d=None, cc=None, t=None, x=None):
        self.a = a
        self.op = op
        self.sz = sz
        self.s = s
        self.d = d
        self.cc = cc
        self.t = t
        self.x = x
        self.n = 2
        self.cyc = 4
        self.cyc2 = 0

    @property
    def next(self):
        return self.a + self.n


class Bad(Exception):
    pass


def s8(v):
    return v - 256 if v & 0x80 else v


def s16(v):
    return v - 65536 if v & 0x8000 else v


def u32(v):
    return v & 0xFFFFFFFF


EA_BW = {'d': 0, 'a': 0, 'ind': 4, 'post': 4, 'pre': 6, 'disp': 8, 'idx': 10, 'abs': 12, 'pc': 8, 'pcidx': 10, 'imm': 4}
EA_L = {'d': 0, 'a': 0, 'ind': 8, 'post': 8, 'pre': 10, 'disp': 12, 'idx': 14, 'abs': 16, 'pc': 12, 'pcidx': 14, 'imm': 8}
DST_BW = {'d': 0, 'a': 0, 'ind': 4, 'post': 4, 'pre': 4, 'disp': 8, 'idx': 10, 'abs': 12}
DST_L = {'d': 0, 'a': 0, 'ind': 8, 'post': 8, 'pre': 8, 'disp': 12, 'idx': 14, 'abs': 16}


def eat(o, sz, wabs=False):
    t = (EA_L if sz == 4 else EA_BW)[o[0]]
    if o[0] == 'abs' and len(o) > 2:  # abs.w
        t -= 4
    return t


class Dec:
    def __init__(self, rom, a):
        self.rom = rom
        self.a = a
        self.p = a

    def w(self):
        if self.p + 2 > len(self.rom) or self.p < 0:
            raise Bad()
        v = (self.rom[self.p] << 8) | self.rom[self.p + 1]
        self.p += 2
        return v

    def l(self):
        h = self.w()
        return (h << 16) | self.w()

    def ea(self, mode, reg, sz, allow):
        """allow: string of permitted classes: d a m(emory alterable) p(c-relative) i(mmediate)
        c = control modes only (no post/pre)"""
        if mode == 0:
            if 'd' not in allow:
                raise Bad()
            return ('d', reg)
        if mode == 1:
            if 'a' not in allow or sz == 1:
                raise Bad()
            return ('a', reg)
        if mode == 2:
            return ('ind', reg)
        if mode == 3:
            if 'c' in allow and '+' not in allow:
                raise Bad()
            return ('post', reg)
        if mode == 4:
            if 'c' in allow and '-' not in allow:
                raise Bad()
            return ('pre', reg)
        if mode == 5:
            return ('disp', reg, s16(self.w()))
        if mode == 6:
            e = self.w()
            if e & 0x0700:
                raise Bad()
            return ('idx', reg, e >> 12, bool(e & 0x800), s8(e & 0xFF))
        if reg == 0:
            return ('abs', u32(s16(self.w())), 'w')
        if reg == 1:
            return ('abs', self.l())
        if reg == 2:
            if 'p' not in allow:
                raise Bad()
            b = self.p
            return ('pc', b + s16(self.w()))
        if reg == 3:
            if 'p' not in allow:
                raise Bad()
            b = self.p
            e = self.w()
            if e & 0x0700:
                raise Bad()
            return ('pcidx', b + s8(e & 0xFF), e >> 12, bool(e & 0x800))
        if reg == 4:
            if 'i' not in allow:
                raise Bad()
            return self.imm(sz)
        raise Bad()

    def imm(self, sz):
        if sz == 4:
            return ('imm', self.l())
        v = self.w()
        if sz == 1:
            if v & 0xFF00 not in (0, 0xFF00):
                raise Bad()
            v &= 0xFF
        return ('imm', v)


SZ = [1, 2, 4]


def decode(rom, a):
    if a & 1 or a < 0 or a + 2 > len(rom):
        return None
    d = Dec(rom, a)
    try:
        i = _dec(d, a)
    except Bad:
        return None
    if i is None:
        return None
    i.n = d.p - a
    return i


def _dec(d, a):
    op = d.w()
    top = op >> 12
    mode = (op >> 3) & 7
    reg = op & 7
    r9 = (op >> 9) & 7
    szf = (op >> 6) & 3
    if top == 0:
        if op & 0x100:
            if mode == 1:
                om = (op >> 6) & 3
                sz = 4 if om & 1 else 2
                disp = s16(d.w())
                m = ('disp', reg, disp)
                i = Insn(a, 'movep', sz, m, ('d', r9)) if om < 2 else Insn(a, 'movep', sz, ('d', r9), m)
                i.cyc = 24 if sz == 4 else 16
                return i
            name = ['btst', 'bchg', 'bclr', 'bset'][szf]
            sz = 4 if mode == 0 else 1
            dst = d.ea(mode, reg, 1 if sz == 1 else 4, 'dmpi' if name == 'btst' else 'dm')
            i = Insn(a, name, sz, ('d', r9), dst)
            if sz == 4:
                i.cyc = {'btst': 6, 'bchg': 8, 'bclr': 10, 'bset': 8}[name]
            else:
                i.cyc = (4 if name == 'btst' else 8) + eat(dst, 1)
            return i
        k = r9
        if k == 4:
            name = ['btst', 'bchg', 'bclr', 'bset'][szf]
            n = d.w()
            if n & 0xFF00:
                return None
            sz = 4 if mode == 0 else 1
            dst = d.ea(mode, reg, 1 if sz == 1 else 4, 'dmp' if name == 'btst' else 'dm')
            i = Insn(a, name, sz, ('imm', n & (31 if sz == 4 else 7)), dst)
            if sz == 4:
                i.cyc = {'btst': 10, 'bchg': 12, 'bclr': 14, 'bset': 12}[name]
            else:
                i.cyc = (8 if name == 'btst' else 12) + eat(dst, 1)
            return i
        if k == 7 or szf == 3:
            return None
        name = ['or', 'and', 'sub', 'add', None, 'eor', 'cmp'][k]
        sz = SZ[szf]
        if (op & 0x3F) == 0x3C:
            if name not in ('or', 'and', 'eor') or sz == 4:
                return None
            v = d.w()
            i = Insn(a, name + ('i_ccr' if sz == 1 else 'i_sr'), sz, ('imm', v & (0xFF if sz == 1 else 0xFFFF)))
            i.cyc = 20
            return i
        im = d.imm(sz)
        dst = d.ea(mode, reg, sz, 'dm')
        i = Insn(a, name, sz, im, dst)
        if dst[0] == 'd':
            i.cyc = (14 if name == 'cmp' else 16) if sz == 4 else 8
        elif name == 'cmp':
            i.cyc = (12 if sz == 4 else 8) + eat(dst, sz)
        else:
            i.cyc = (20 if sz == 4 else 12) + eat(dst, sz)
        return i
    if top in (1, 2, 3):
        sz = {1: 1, 3: 2, 2: 4}[top]
        src = d.ea(mode, reg, sz, 'dampi')
        dm = (op >> 6) & 7
        if dm == 1:
            if sz == 1:
                return None
            i = Insn(a, 'movea', sz, src, ('a', r9))
            i.cyc = 4 + eat(src, sz)
            return i
        dst = d.ea(dm, r9, sz, 'dm')
        i = Insn(a, 'move', sz, src, dst)
        i.cyc = 4 + eat(src, sz) + (DST_L if sz == 4 else DST_BW)[dst[0]] - (4 if dst[0] == 'abs' and len(dst) > 2 else 0)
        return i
    if top == 4:
        return _dec4(d, a, op, mode, reg, r9, szf)
    if top == 5:
        if szf == 3:
            cc = CC[(op >> 8) & 15]
            if mode == 1:
                b = d.p
                t = b + s16(d.w())
                i = Insn(a, 'dbcc', 2, None, ('d', reg), cc=cc, t=t)
                i.cyc = 10
                i.cyc2 = 14
                return i
            dst = d.ea(mode, reg, 1, 'dm')
            i = Insn(a, 'scc', 1, None, dst, cc=cc)
            i.cyc = 6 if dst[0] == 'd' else 8 + eat(dst, 1)
            return i
        sz = SZ[szf]
        n = r9 or 8
        dst = d.ea(mode, reg, sz, 'dam')
        name = 'sub' if op & 0x100 else 'add'
        if dst[0] == 'a':
            i = Insn(a, name + 'a', 4, ('imm', n), dst)
            i.cyc = 8
            return i
        i = Insn(a, name, sz, ('imm', n), dst)
        if dst[0] == 'd':
            i.cyc = 8 if sz == 4 else 4
        else:
            i.cyc = (12 if sz == 4 else 8) + eat(dst, sz)
        return i
    if top == 6:
        cc = (op >> 8) & 15
        b = d.p
        disp = op & 0xFF
        wide = False
        if disp == 0:
            disp = s16(d.w())
            wide = True
        elif disp == 0xFF:
            return None
        else:
            disp = s8(disp)
        t = b + disp
        if t & 1:
            return None
        if cc == 0:
            i = Insn(a, 'bra', 0, t=t)
            i.cyc = 10
        elif cc == 1:
            i = Insn(a, 'bsr', 0, t=t)
            i.cyc = 18
        else:
            i = Insn(a, 'bcc', 0, cc=CC[cc], t=t)
            i.cyc = 10
            i.cyc2 = 12 if wide else 8
        return i
    if top == 7:
        if op & 0x100:
            return None
        return Insn(a, 'moveq', 4, ('imm', u32(s8(op & 0xFF))), ('d', r9))
    if top in (8, 12):
        om = (op >> 6) & 7
        if om == 3 or om == 7:
            src = d.ea(mode, reg, 2, 'dmpi')
            if top == 8:
                i = Insn(a, 'divu' if om == 3 else 'divs', 2, src, ('d', r9))
                i.cyc = (120 if om == 3 else 140) + eat(src, 2)
            else:
                i = Insn(a, 'mulu' if om == 3 else 'muls', 2, src, ('d', r9))
                i.cyc = 54 + eat(src, 2)
            return i
        if om >= 4 and mode < 2:
            if top == 12 and om == 5:
                i = Insn(a, 'exg', 4, ('d', r9) if mode == 0 else ('a', r9), ('d', reg) if mode == 0 else ('a', reg))
                i.cyc = 6
                return i
            if top == 12 and om == 6 and mode == 1:
                i = Insn(a, 'exg', 4, ('d', r9), ('a', reg))
                i.cyc = 6
                return i
            if om != 4:
                return None
            name = 'sbcd' if top == 8 else 'abcd'
            if mode == 0:
                i = Insn(a, name, 1, ('d', reg), ('d', r9))
                i.cyc = 6
            else:
                i = Insn(a, name, 1, ('pre', reg), ('pre', r9))
                i.cyc = 18
            return i
        name = 'or' if top == 8 else 'and'
        sz = SZ[om & 3]
        if om < 3:
            src = d.ea(mode, reg, sz, 'dmpi')
            return _alu_r(a, name, sz, src, r9)
        dst = d.ea(mode, reg, sz, 'm')
        i = Insn(a, name, sz, ('d', r9), dst)
        i.cyc = (12 if sz == 4 else 8) + eat(dst, sz)
        return i
    if top in (9, 13, 11):
        om = (op >> 6) & 7
        base = {9: 'sub', 13: 'add', 11: 'cmp'}[top]
        if om == 3 or om == 7:
            sz = 2 if om == 3 else 4
            src = d.ea(mode, reg, sz, 'dampi')
            i = Insn(a, base + 'a', sz, src, ('a', r9))
            if base == 'cmp':
                i.cyc = 6 + eat(src, sz)
            else:
                i.cyc = (8 if sz == 2 or src[0] in 'da' or src[0] == 'imm' else 6) + eat(src, sz)
            return i
        sz = SZ[om & 3]
        if om < 3:
            src = d.ea(mode, reg, sz, 'dampi')
            return _alu_r(a, base, sz, src, r9)
        if mode < 2:
            if base == 'cmp':
                if mode == 1:
                    i = Insn(a, 'cmp', sz, ('post', reg), ('post', r9))
                    i.cyc = 20 if sz == 4 else 12
                    return i
                i = Insn(a, 'eor', sz, ('d', r9), ('d', reg))
                i.cyc = 8 if sz == 4 else 4
                return i
            if mode == 0:
                i = Insn(a, base + 'x', sz, ('d', reg), ('d', r9))
                i.cyc = 8 if sz == 4 else 4
            else:
                i = Insn(a, base + 'x', sz, ('pre', reg), ('pre', r9))
                i.cyc = 30 if sz == 4 else 18
            return i
        dst = d.ea(mode, reg, sz, 'm')
        i = Insn(a, 'eor' if base == 'cmp' else base, sz, ('d', r9), dst)
        i.cyc = (12 if sz == 4 else 8) + eat(dst, sz)
        return i
    if top == 14:
        if szf == 3:
            if op & 0x800:
                return None
            k = (op >> 9) & 3
            name = ['as', 'ls', 'rox', 'ro'][k] + ('l' if op & 0x100 else 'r')
            dst = d.ea(mode, reg, 2, 'm')
            if dst[0] in 'da':
                return None
            i = Insn(a, name, 2, ('imm', 1), dst)
            i.cyc = 8 + eat(dst, 2)
            return i
        k = (op >> 3) & 3
        name = ['as', 'ls', 'rox', 'ro'][k] + ('l' if op & 0x100 else 'r')
        sz = SZ[szf]
        if op & 0x20:
            i = Insn(a, name, sz, ('d', r9), ('d', reg))
            i.cyc = (8 if sz == 4 else 6) + 8
        else:
            n = r9 or 8
            i = Insn(a, name, sz, ('imm', n), ('d', reg))
            i.cyc = (8 if sz == 4 else 6) + 2 * n
        return i
    return None


def _alu_r(a, name, sz, src, r9):
    i = Insn(a, name, sz, src, ('d', r9))
    if sz == 4:
        i.cyc = (8 if src[0] in ('d', 'a', 'imm') and name != 'cmp' else 6) + eat(src, 4)
    else:
        i.cyc = 4 + eat(src, sz)
    return i


JMPT = {'ind': 8, 'disp': 10, 'idx': 14, 'abs': 12, 'pc': 10, 'pcidx': 14}


def _dec4(d, a, op, mode, reg, r9, szf):
    if op == 0x4AFC:
        return Insn(a, 'illegal')
    if op & 0xFFF0 == 0x4E40:
        i = Insn(a, 'trap', s=('imm', op & 15))
        i.cyc = 34
        return i
    if op & 0xFFF8 == 0x4E50:
        i = Insn(a, 'link', 4, ('imm', u32(s16(d.w()))), ('a', reg))
        i.cyc = 16
        return i
    if op & 0xFFF8 == 0x4E58:
        i = Insn(a, 'unlk', 4, None, ('a', reg))
        i.cyc = 12
        return i
    if op & 0xFFF0 == 0x4E60:
        return Insn(a, 'move_usp', 4, ('a', reg), None, x=(op >> 3) & 1)
    if op == 0x4E70:
        return Insn(a, 'reset')
    if op == 0x4E71:
        return Insn(a, 'nop')
    if op == 0x4E72:
        return Insn(a, 'stop', s=('imm', d.w()))
    if op == 0x4E73:
        i = Insn(a, 'rte')
        i.cyc = 20
        return i
    if op == 0x4E75:
        i = Insn(a, 'rts')
        i.cyc = 16
        return i
    if op == 0x4E76:
        return Insn(a, 'trapv')
    if op == 0x4E77:
        i = Insn(a, 'rtr')
        i.cyc = 20
        return i
    k = op & 0xFFC0
    if k in (0x4E80, 0x4EC0):
        t = d.ea(mode, reg, 4, 'cp')
        if t[0] in ('d', 'a'):
            return None
        i = Insn(a, 'jsr' if k == 0x4E80 else 'jmp', 0, t)
        i.cyc = JMPT[t[0]] + (8 if k == 0x4E80 else 0)
        if t[0] in ('abs', 'pc'):
            i.t = t[1] & 0xFFFFFF
        return i
    if k == 0x40C0:
        dst = d.ea(mode, reg, 2, 'dm')
        i = Insn(a, 'move_from_sr', 2, None, dst)
        i.cyc = 6 if dst[0] == 'd' else 8 + eat(dst, 2)
        return i
    if k in (0x44C0, 0x46C0):
        src = d.ea(mode, reg, 2, 'dmpi')
        i = Insn(a, 'move_to_ccr' if k == 0x44C0 else 'move_to_sr', 2, src)
        i.cyc = 12 + eat(src, 2)
        return i
    if op & 0xF1C0 == 0x41C0:
        s = d.ea(mode, reg, 4, 'cp')
        if s[0] in ('d', 'a'):
            return None
        i = Insn(a, 'lea', 4, s, ('a', r9))
        i.cyc = {'ind': 4, 'disp': 8, 'idx': 12, 'abs': 12, 'pc': 8, 'pcidx': 12}[s[0]]
        return i
    if op & 0xF1C0 == 0x4180:
        s = d.ea(mode, reg, 2, 'dmpi')
        i = Insn(a, 'chk', 2, s, ('d', r9))
        i.cyc = 10 + eat(s, 2)
        return i
    h = op & 0xFF00
    if h in (0x4000, 0x4200, 0x4400, 0x4600) and szf != 3:
        sz = SZ[szf]
        name = {0x4000: 'negx', 0x4200: 'clr', 0x4400: 'neg', 0x4600: 'not'}[h]
        dst = d.ea(mode, reg, sz, 'dm')
        i = Insn(a, name, sz, None, dst)
        i.cyc = (6 if sz == 4 else 4) if dst[0] == 'd' else (12 if sz == 4 else 8) + eat(dst, sz)
        return i
    if k == 0x4800:
        dst = d.ea(mode, reg, 1, 'dm')
        i = Insn(a, 'nbcd', 1, None, dst)
        i.cyc = 6 if dst[0] == 'd' else 8 + eat(dst, 1)
        return i
    if k == 0x4840:
        if mode == 0:
            return Insn(a, 'swap', 4, None, ('d', reg))
        s = d.ea(mode, reg, 4, 'cp')
        if s[0] in ('d', 'a'):
            return None
        i = Insn(a, 'pea', 4, s)
        i.cyc = {'ind': 12, 'disp': 16, 'idx': 20, 'abs': 20, 'pc': 16, 'pcidx': 20}[s[0]]
        return i
    if k in (0x4880, 0x48C0) and mode == 0:
        return Insn(a, 'ext', 2 if k == 0x4880 else 4, None, ('d', reg))
    if k in (0x4880, 0x48C0):
        sz = 2 if k == 0x4880 else 4
        m = d.w()
        dst = d.ea(mode, reg, sz, 'c-')
        if dst[0] in ('d', 'a') or m == 0:
            return None
        i = Insn(a, 'movem', sz, None, dst, x=m)
        n = bin(m).count('1')
        i.cyc = 8 + n * (8 if sz == 4 else 4) + {'ind': 0, 'pre': 0, 'disp': 4, 'idx': 6, 'abs': 8}[dst[0]]
        return i
    if k in (0x4C80, 0x4CC0):
        sz = 2 if k == 0x4C80 else 4
        m = d.w()
        s = d.ea(mode, reg, sz, 'cp+')
        if s[0] in ('d', 'a') or m == 0:
            return None
        i = Insn(a, 'movem', sz, s, None, x=m)
        n = bin(m).count('1')
        i.cyc = 12 + n * (8 if sz == 4 else 4) + {'ind': 0, 'post': 0, 'disp': 4, 'idx': 6, 'abs': 8, 'pc': 4, 'pcidx': 6}[s[0]]
        return i
    if k == 0x4AC0:
        dst = d.ea(mode, reg, 1, 'dm')
        i = Insn(a, 'tas', 1, None, dst)
        i.cyc = 4 if dst[0] == 'd' else 10 + eat(dst, 1)
        return i
    if h == 0x4A00:
        sz = SZ[szf]
        s = d.ea(mode, reg, sz, 'dm')
        i = Insn(a, 'tst', sz, s)
        i.cyc = 4 + eat(s, sz)
        return i
    return None


# ---------------------------------------------------------------- text output
R = ['d0', 'd1', 'd2', 'd3', 'd4', 'd5', 'd6', 'd7', 'a0', 'a1', 'a2', 'a3', 'a4', 'a5', 'a6', 'sp']


def otext(o, sym=None):
    k = o[0]

    def nm(v):
        v &= 0xFFFFFF
        if sym and v in sym:
            return sym[v]
        return '$%X' % v
    if k == 'd':
        return 'd%d' % o[1]
    if k == 'a':
        return R[8 + o[1]]
    if k == 'ind':
        return '(%s)' % R[8 + o[1]]
    if k == 'post':
        return '(%s)+' % R[8 + o[1]]
    if k == 'pre':
        return '-(%s)' % R[8 + o[1]]
    if k == 'disp':
        return '%s$%X(%s)' % ('-' if o[2] < 0 else '', abs(o[2]), R[8 + o[1]])
    if k == 'idx':
        return '%s$%X(%s,%s.%s)' % ('-' if o[4] < 0 else '', abs(o[4]), R[8 + o[1]], R[o[2]], 'l' if o[3] else 'w')
    if k == 'abs':
        return '(%s).%s' % (nm(o[1]), 'w' if len(o) > 2 else 'l')
    if k == 'pc':
        return '%s(pc)' % nm(o[1])
    if k == 'pcidx':
        return '%s(pc,%s.%s)' % (nm(o[1]), R[o[2]], 'l' if o[3] else 'w')
    if k == 'imm':
        return '#$%X' % o[1]


def reglist(m, pre):
    if pre:
        m = int('{:016b}'.format(m)[::-1], 2)
    out = []
    i = 0
    while i < 16:
        if m >> i & 1:
            j = i
            while j + 1 < 16 and (m >> (j + 1)) & 1 and (j + 1) != 8:
                j += 1
            out.append(R[i] if i == j else R[i] + '-' + R[j])
            i = j + 1
        else:
            i += 1
    return '/'.join(out)


def text(i, sym=None):
    s = {1: '.b', 2: '.w', 4: '.l'}.get(i.sz, '')

    def nm(v):
        return sym[v] if sym and v in sym else '$%X' % v
    op = i.op
    if op in ('bra', 'bsr'):
        return '%s %s' % (op, nm(i.t))
    if op == 'bcc':
        return 'b%s %s' % (i.cc, nm(i.t))
    if op == 'dbcc':
        return 'db%s d%d,%s' % ('ra' if i.cc == 'f' else i.cc, i.d[1], nm(i.t))
    if op == 'scc':
        return 's%s %s' % (i.cc, otext(i.d, sym))
    if op in ('jmp', 'jsr'):
        return '%s %s' % (op, otext(i.s, sym))
    if op == 'movem':
        if i.d:
            return 'movem%s %s,%s' % (s, reglist(i.x, i.d[0] == 'pre'), otext(i.d, sym))
        return 'movem%s %s,%s' % (s, otext(i.s, sym), reglist(i.x, False))
    if op in ('nop', 'rts', 'rte', 'rtr', 'illegal', 'reset', 'trapv'):
        return op
    ops = [otext(o, sym) for o in (i.s, i.d) if o]
    return '%s%s %s' % (op, s, ','.join(ops))
