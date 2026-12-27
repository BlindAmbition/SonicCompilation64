"""C generation: one C function per region, 68000 registers are plain variables."""
import re
import m68k
from m68k import u32, s16
from analyze import (ALLF, FN, FZ, FV, FC, FX, CCUSE, hbit, mbit, ALL)

BITS = {1: 8, 2: 16, 4: 32}
FLAGS = 'NZVCX'
FBIT = {'N': FN, 'Z': FZ, 'V': FV, 'C': FC, 'X': FX}


def S(sz, x):
    return '(s%d)(%s)' % (BITS[sz], x)


def U(sz, x):
    return x if sz == 4 else '(u%d)(%s)' % (BITS[sz], x)


def hx(v):
    v &= 0xFFFFFFFF
    return '%d' % v if v < 10 else '0x%Xu' % v


class Src:
    """where a flag's value comes from"""
    __slots__ = ('k', 'sz', 'a', 'b', 'r')

    def __init__(self, k, sz=0, a=None, b=None, r=None):
        self.k = k
        self.sz = sz
        self.a = a
        self.b = b
        self.r = r


VAR = Src('var')


class Emitter:
    def __init__(self, prog, ident, hooks=None):
        self.p = prog
        self.ident = ident        # function giving a C name for an address
        self.hooks = hooks or {}
        self.stats = {'fast': 0, 'chk': 0, 'io': 0, 'ram': 0, 'rom': 0}

    # ------------------------------------------------ low level output
    def o(self, s):
        self.out.append('\t' + s)

    def tmp(self, expr, ty='u32'):
        n = 't%d' % self.tn
        self.tn += 1
        self.o('%s %s = %s;' % (ty, n, expr))
        return n

    # ------------------------------------------------ operands
    def region(self, a):
        a &= 0xFFFFFF
        if a >= 0xE00000:
            return 'ram'
        if a < 0x400000:
            return 'rom'
        return 'io'

    def idx(self, xr, xl):
        r = 'D%d' % xr if xr < 8 else 'A%d' % (xr - 8)
        return r if xl else '(u32)(s16)%s' % r

    def ea(self, o, sz):
        """returns (address expression, class); class in fast/chk/ram/rom/io"""
        k = o[0]
        if k == 'abs' or k == 'pc':
            a = o[1]
            c = self.region(a)
            if c == 'ram':
                return hx(0xFFFF0000 | (a & 0xFFFF)), 'ram'
            return hx(a & 0xFFFFFF), c
        if k == 'pcidx':
            return '%s + %s' % (hx(o[1]), self.idx(o[2], o[3])), 'fast'
        r = o[1]
        A = 'A%d' % r
        c = 'chk' if self.io >> (8 + r) & 1 else 'fast'
        if k == 'ind':
            return A, c
        if k == 'post':
            n = 2 if (r == 7 and sz == 1) else sz
            t = self.tmp(A)
            self.o('%s = %s + %d;' % (A, t, n))
            return t, c
        if k == 'pre':
            n = 2 if (r == 7 and sz == 1) else sz
            self.o('%s -= %d;' % (A, n))
            return A, c
        if k == 'disp':
            if o[2] == 0:
                return A, c
            return '%s %s %d' % (A, '-' if o[2] < 0 else '+', abs(o[2])), c
        if k == 'idx':
            if o[3] and self.io >> o[2] & 1:
                c = 'chk'
            d = '' if o[4] == 0 else ' %s %d' % ('-' if o[4] < 0 else '+', abs(o[4]))
            return '%s + %s%s' % (A, self.idx(o[2], o[3]), d), c
        raise Exception('ea ' + repr(o))

    def load(self, a, c, sz):
        self.stats[c] += 1
        pre = {'fast': 'r', 'ram': 'r', 'rom': 'r', 'chk': 'xr', 'io': 'ior'}[c]
        if c == 'rom' and re.match(r'^(0x[0-9A-F]+u|\d+)$', a):
            v = int(a.rstrip('u'), 0)
            if v + sz <= len(self.p.rom):
                return hx(int.from_bytes(self.p.rom[v:v + sz], 'big'))
        sfx = {1: 'b', 2: 'w', 4: 'l'}[sz]
        if sz == 4 and c == 'ram' and not int(a.rstrip('u'), 0) & 3:
            sfx = 'l4'
        return '%s%s(%s)' % (pre, sfx, a)

    def store(self, a, c, sz, v):
        self.stats[c] += 1
        pre = {'fast': 'w', 'ram': 'w', 'rom': 'xw', 'chk': 'xw', 'io': 'iow'}[c]
        sfx = {1: 'b', 2: 'w', 4: 'l'}[sz]
        if sz == 4 and c == 'ram' and not int(a.rstrip('u'), 0) & 3:
            sfx = 'l4'
        self.o('%s%s(%s, %s);' % (pre, sfx, a, v))

    def rd(self, o, sz):
        """value of an operand, zero extended, as an atomic expression safe against later writes"""
        k = o[0]
        if k == 'imm':
            return hx(o[1] & (0xFFFFFFFF >> (32 - BITS[sz])))
        if k == 'd':
            return self.tmp(U(sz, 'D%d' % o[1]))
        if k == 'a':
            return self.tmp(U(sz, 'A%d' % o[1]))
        a, c = self.ea(o, sz)
        v = self.load(a, c, sz)
        if v[0].isdigit():
            return v
        return self.tmp(v)

    def setd(self, r, sz, v, live, zmask=0):
        """write the low part of Dn; `live` = liveness after this instruction; zmask: known-zero bits of v"""
        D = 'D%d' % r
        if sz == 4:
            self.o('%s = %s;' % (D, v))
            self.kz[r] = zmask
            return
        m = 0xFF if sz == 1 else 0xFFFF
        need = 0
        if live & hbit(r):
            need |= 0xFFFF0000
        if sz == 1 and live & mbit(r):
            need |= 0xFF00
        keep = need & ~self.kz[r]       # bits that must survive and are not known to be zero
        if not keep:
            self.o('%s = %s;' % (D, U(sz, v)))
            self.kz[r] = (0xFFFFFFFF & ~m) | (zmask & m)
        else:
            self.o('SET%s(%s, %s);' % ('B' if sz == 1 else 'W', D, v))
            self.kz[r] = (self.kz[r] & ~m) | (zmask & m)

    def wr(self, o, sz, v, live, ea=None, zmask=0):
        if o[0] == 'd':
            self.setd(o[1], sz, v, live, zmask)
            return
        if o[0] == 'a':
            self.o('A%d = %s;' % (o[1], v))
            return
        if ea is None:
            ea = self.ea(o, sz)
        self.store(ea[0], ea[1], sz, v)

    # ------------------------------------------------ flags
    def setf(self, src, which):
        for f in which:
            self.st[f] = src

    def fexpr(self, f):
        """C expression (0/1) for a flag"""
        s = self.st[f]
        k = s.k
        if k == 'var':
            return {'N': '(FN_ < 0)', 'Z': '(FZ_ == 0)', 'V': 'FV_', 'C': 'FC_', 'X': 'FX_'}[f]
        if k == 'expr':
            return s.a
        b = BITS[s.sz] if s.sz else 0
        if f == 'N':
            return '(%s < 0)' % S(s.sz, self.res(s))
        if f == 'Z':
            if k == 'sub':
                return '(%s == %s)' % (s.a, s.b)
            return '(%s == 0)' % U(s.sz, self.res(s))
        if k == 'log':
            return '0'
        if k == 'sub':
            if f in 'CX':
                return '(%s < %s)' % (s.a, s.b)
            return '((((%s ^ %s) & (%s ^ %s)) >> %d) & 1)' % (s.a, s.b, s.a, self.res(s), b - 1)
        if k == 'add':
            if f in 'CX':
                return '(%s < %s)' % (s.r, s.a) if s.sz == 4 else '(%s >> %d)' % (s.r, b)
            return '(((~(%s ^ %s) & (%s ^ %s)) >> %d) & 1)' % (s.a, s.b, s.a, s.r, b - 1)
        raise Exception(k)

    def res(self, s):
        if s.r is not None:
            return s.r
        return '(%s - %s)' % (s.a, s.b)

    def materialize(self, mask):
        """bring the flags in mask into the global flag variables (does not change symbolic state)"""
        st = self.st
        if mask & (FN | FZ) and st['N'] is st['Z'] and st['N'].k in ('sub', 'add', 'log') and mask & FN and mask & FZ:
            s = st['N']
            r = self.res(s)
            self.o('FN_ = %s; FZ_ = %s;' % (S(s.sz, r), U(s.sz, r)))
        else:
            if mask & FN and st['N'].k != 'var':
                s = st['N']
                self.o('FN_ = %s;' % (S(s.sz, self.res(s)) if s.k in ('sub', 'add', 'log') else '-(s32)%s' % s.a))
            if mask & FZ and st['Z'].k != 'var':
                s = st['Z']
                self.o('FZ_ = %s;' % (U(s.sz, self.res(s)) if s.k in ('sub', 'add', 'log') else '!%s' % s.a))
        for f in 'VCX':
            if mask & FBIT[f] and st[f].k != 'var':
                self.o('F%s_ = %s;' % (f, self.fexpr(f)))

    def flush(self, mask=ALLF):
        self.materialize(mask)
        for f in FLAGS:
            if mask & FBIT[f]:
                self.st[f] = VAR

    def cond(self, cc):
        if cc == 't':
            return '1'
        if cc == 'f':
            return '0'
        st = self.st
        need = [f for f in FLAGS if CCUSE[cc] & FBIT[f]]
        s = st[need[0]]
        same = all(st[f] is s for f in need) and s.k in ('sub', 'add', 'log')
        if same:
            z = s.sz
            if s.k == 'sub':
                a, b = s.a, s.b
                m = {'hi': '%s > %s', 'ls': '%s <= %s', 'cc': '%s >= %s', 'cs': '%s < %s', 'eq': '%s == %s', 'ne': '%s != %s'}
                if cc in m:
                    return m[cc] % (a, b)
                m = {'ge': '>=', 'lt': '<', 'gt': '>', 'le': '<='}
                if cc in m:
                    return '%s %s %s' % (S(z, a), m[cc], S(z, b))
                if cc in ('pl', 'mi'):
                    return '%s %s 0' % (S(z, self.res(s)), '>=' if cc == 'pl' else '<')
            elif s.k == 'log':
                r = s.r
                m = {'hi': '!=', 'ls': '==', 'eq': '==', 'ne': '!='}
                if cc in m:
                    return '%s %s 0' % (U(z, r), m[cc])
                m = {'ge': '>=', 'lt': '<', 'gt': '>', 'le': '<=', 'pl': '>=', 'mi': '<'}
                if cc in m:
                    return '%s %s 0' % (S(z, r), m[cc])
                return {'cc': '1', 'cs': '0', 'vc': '1', 'vs': '0'}[cc]
            elif s.k == 'add':
                if cc in ('eq', 'ne'):
                    return '%s %s 0' % (U(z, s.r), '==' if cc == 'eq' else '!=')
                if cc in ('pl', 'mi'):
                    return '%s %s 0' % (S(z, s.r), '>=' if cc == 'pl' else '<')
                m = {'ge': '>=', 'lt': '<', 'gt': '>', 'le': '<='}
                if cc in m:
                    if z == 4:
                        return '(s64)%s + (s64)%s %s 0' % (S(4, s.a), S(4, s.b), m[cc])
                    return '%s + %s %s 0' % (S(z, s.a), S(z, s.b), m[cc])
        F = self.fexpr
        return {
            'hi': lambda: '!%s && !%s' % (F('C'), F('Z')),
            'ls': lambda: '%s || %s' % (F('C'), F('Z')),
            'cc': lambda: '!%s' % F('C'),
            'cs': lambda: '%s' % F('C'),
            'ne': lambda: '!%s' % F('Z'),
            'eq': lambda: '%s' % F('Z'),
            'vc': lambda: '!%s' % F('V'),
            'vs': lambda: '%s' % F('V'),
            'pl': lambda: '!%s' % F('N'),
            'mi': lambda: '%s' % F('N'),
            'ge': lambda: '%s == %s' % (F('N'), F('V')),
            'lt': lambda: '%s != %s' % (F('N'), F('V')),
            'gt': lambda: '!%s && %s == %s' % (F('Z'), F('N'), F('V')),
            'le': lambda: '%s || %s != %s' % (F('Z'), F('N'), F('V')),
        }[cc]()

    # ------------------------------------------------ instructions
    def ins(self, i, live):
        op = i.op
        sz = i.sz
        s, d = i.s, i.d
        if op == 'move':
            v = self.rd(s, sz)
            z = 0
            if s[0] == 'imm':
                z = ~s[1] & 0xFFFFFFFF
            self.wr(d, sz, v, live, zmask=z)
            self.setf(Src('log', sz, r=v), 'NZVC')
        elif op == 'moveq':
            self.o('D%d = %s;' % (d[1], hx(s[1])))
            self.kz[d[1]] = ~s[1] & 0xFFFFFFFF
            self.setf(Src('log', 4, r=hx(s[1])), 'NZVC')
        elif op == 'movea':
            if s[0] == 'imm':
                v = hx(s[1] if sz == 4 else u32(s16(s[1])))
            else:
                v = self.rd(s, sz)
                if sz == 2:
                    v = '(u32)(s16)' + v
            self.o('A%d = %s;' % (d[1], v))
        elif op == 'lea':
            if s[0] in ('abs', 'pc'):
                a = hx(s[1])
            else:
                a, c = self.ea(s, 4)
            if a != 'A%d' % d[1]:
                self.o('A%d = %s;' % (d[1], a))
        elif op == 'pea':
            if s[0] in ('abs', 'pc'):
                a = hx(s[1])
            else:
                a = self.tmp(self.ea(s, 4)[0])
            self.o('A7 -= 4; wl(A7, %s);' % a)
        elif op in ('adda', 'suba'):
            if s[0] == 'imm':
                v = hx(s[1] if sz == 4 else u32(s16(s[1])))
            else:
                v = self.rd(s, sz)
                if sz == 2:
                    v = '(u32)(s16)' + v
            self.o('A%d %s= %s;' % (d[1], '+' if op == 'adda' else '-', v))
        elif op == 'cmpa':
            if s[0] == 'imm':
                v = hx(s[1] if sz == 4 else u32(s16(s[1])))
            else:
                v = self.rd(s, sz)
                if sz == 2:
                    v = self.tmp('(u32)(s16)' + v)
            a = self.tmp('A%d' % d[1])
            self.setf(Src('sub', 4, a, v), 'NZVC')
        elif op in ('add', 'sub', 'cmp', 'and', 'or', 'eor'):
            b = self.rd(s, sz)
            if d[0] == 'd':
                a = self.tmp(U(sz, 'D%d' % d[1]))
                e = None
            else:
                e = self.ea(d, sz)
                a = self.load(e[0], e[1], sz)
                if not a[0].isdigit():
                    a = self.tmp(a)
            if op == 'cmp':
                self.setf(Src('sub', sz, a, b), 'NZVC')
                return
            z = 0
            if op == 'and' and s[0] == 'imm':
                z = ~s[1] & 0xFFFFFFFF
            if op in ('and', 'or') and d[0] == 'd' and op == 'or':
                z = 0
            r = self.tmp('%s %s %s' % (a, {'add': '+', 'sub': '-', 'and': '&', 'or': '|', 'eor': '^'}[op], b))
            if op == 'and' and d[0] == 'd':
                z |= self.kz[d[1]]
                # and.w #imm with a zero-extending mask keeps the upper word: handled by setd
            self.wr(d, sz, r, live, e, zmask=z)
            if op in ('add', 'sub'):
                self.setf(Src(op, sz, a, b, r), 'NZVCX')
            else:
                self.setf(Src('log', sz, r=r), 'NZVC')
        elif op in ('neg', 'not', 'clr', 'negx'):
            if op == 'clr':
                self.wr(d, sz, '0', live, zmask=0xFFFFFFFF)
                self.setf(Src('log', sz, r='0'), 'NZVC')
                return
            e = None
            if d[0] == 'd':
                a = self.tmp(U(sz, 'D%d' % d[1]))
            else:
                e = self.ea(d, sz)
                a = self.tmp(self.load(e[0], e[1], sz))
            if op == 'not':
                r = self.tmp('~%s' % a)
                self.wr(d, sz, r, live, e)
                self.setf(Src('log', sz, r=r), 'NZVC')
            elif op == 'neg':
                r = self.tmp('0u - %s' % a)
                self.wr(d, sz, r, live, e)
                self.setf(Src('sub', sz, '0u', a, r), 'NZVCX')
            else:
                x = self.tmp(self.fexpr('X'))
                zp = self.tmp('!' + self.fexpr('Z'))
                r = self.tmp('0u - %s - %s' % (a, x))
                self.wr(d, sz, r, live, e)
                self.addsubx_flags('sub', sz, '0u', a, r, x, zp)
        elif op in ('addx', 'subx'):
            b = self.rd(s, sz)
            e = None
            if d[0] == 'd':
                a = self.tmp(U(sz, 'D%d' % d[1]))
            else:
                e = self.ea(d, sz)
                a = self.tmp(self.load(e[0], e[1], sz))
            x = self.tmp(self.fexpr('X'))
            zp = self.tmp('!' + self.fexpr('Z'))
            sg = '+' if op == 'addx' else '-'
            r = self.tmp('%s %s %s %s %s' % (a, sg, b, sg, x))
            self.wr(d, sz, r, live, e)
            self.addsubx_flags(op[:3], sz, a, b, r, x, zp)
        elif op in ('abcd', 'sbcd', 'nbcd'):
            e = None
            if op == 'nbcd':
                b = None
            else:
                b = self.rd(s, 1)
            if d[0] == 'd':
                a = self.tmp(U(1, 'D%d' % d[1]))
            else:
                e = self.ea(d, 1)
                a = self.tmp(self.load(e[0], e[1], 1))
            self.flush(FX | FZ)
            if op == 'nbcd':
                r = self.tmp('m68k_sbcd(0, %s)' % a)
            else:
                r = self.tmp('m68k_%s(%s, %s)' % (op, a, b))
            self.wr(d, 1, r, live, e)
            self.st['N'] = Src('log', 1, r=r)
            self.st['V'] = Src('expr', a='0')
            self.st['C'] = VAR
        elif op == 'tst':
            v = self.rd(s, sz)
            self.setf(Src('log', sz, r=v), 'NZVC')
        elif op == 'tas':
            if d[0] == 'd':
                a = self.tmp(U(1, 'D%d' % d[1]))
                self.setd(d[1], 1, '%s | 0x80' % a, live)
            else:
                e = self.ea(d, 1)
                a = self.tmp(self.load(e[0], e[1], 1))
                self.store(e[0], e[1], 1, '%s | 0x80' % a)
            self.setf(Src('log', 1, r=a), 'NZVC')
        elif op == 'ext':
            r = d[1]
            if sz == 2:
                t = self.tmp('(u16)(s8)D%d' % r)
                self.setd(r, 2, t, live)
                self.setf(Src('log', 2, r=t), 'NZVC')
            else:
                self.o('D%d = (u32)(s16)D%d;' % (r, r))
                self.kz[r] = 0
                self.setf(Src('log', 4, r=self.tmp('D%d' % r)), 'NZVC')
        elif op == 'swap':
            r = d[1]
            self.o('D%d = (D%d >> 16) | (D%d << 16);' % (r, r, r))
            k = self.kz[r]
            self.kz[r] = ((k >> 16) | (k << 16)) & 0xFFFFFFFF
            self.setf(Src('log', 4, r=self.tmp('D%d' % r)), 'NZVC')
        elif op == 'exg':
            a = ('D%d' if s[0] == 'd' else 'A%d') % s[1]
            b = ('D%d' if d[0] == 'd' else 'A%d') % d[1]
            t = self.tmp(a)
            self.o('%s = %s; %s = %s;' % (a, b, b, t))
            for q in (s, d):
                if q[0] == 'd':
                    self.kz[q[1]] = 0
        elif op in ('mulu', 'muls'):
            v = self.rd(s, 2)
            r = d[1]
            if op == 'mulu':
                self.o('D%d = (u32)(u16)D%d * (u32)%s;' % (r, r, v))
            else:
                self.o('D%d = (u32)((s32)(s16)D%d * (s32)(s16)%s);' % (r, r, v))
            self.kz[r] = 0
            self.setf(Src('log', 4, r=self.tmp('D%d' % r)), 'NZVC')
        elif op in ('divu', 'divs'):
            v = self.rd(s, 2)
            r = d[1]
            self.o('D%d = m68k_%s(D%d, %s);' % (r, op, r, v))
            self.kz[r] = 0
            self.st['V'] = VAR          # helper leaves V, C in the globals
            self.st['C'] = Src('expr', a='0')
            t = self.tmp('(u16)D%d' % r)
            q = Src('log', 2, r=t)
            self.st['N'] = q
            self.st['Z'] = q
        elif op in ('asl', 'asr', 'lsl', 'lsr', 'rol', 'ror', 'roxl', 'roxr'):
            self.shift(i, live)
        elif op in ('btst', 'bchg', 'bclr', 'bset'):
            if s[0] == 'imm':
                m = hx(1 << s[1])
            else:
                m = self.tmp('1u << (D%d & %d)' % (s[1], 31 if d[0] == 'd' else 7))
            if d[0] == 'd':
                D = 'D%d' % d[1]
                t = self.tmp('%s & %s' % (D, m))
                if op == 'bset':
                    self.o('%s |= %s;' % (D, m))
                    self.kz[d[1]] &= ~(int(m.rstrip('u'), 0)) if s[0] == 'imm' else 0
                elif op == 'bclr':
                    self.o('%s &= ~%s;' % (D, m))
                elif op == 'bchg':
                    self.o('%s ^= %s;' % (D, m))
                    self.kz[d[1]] = 0
            elif d[0] == 'imm':
                t = self.tmp('%s & %s' % (hx(d[1]), m))
            else:
                e = self.ea(d, 1)
                v = self.load(e[0], e[1], 1)
                if op == 'btst':
                    t = self.tmp('%s & %s' % (v, m))
                else:
                    v = self.tmp(v)
                    t = self.tmp('%s & %s' % (v, m))
                    self.store(e[0], e[1], 1, {'bset': '%s | %s', 'bclr': '%s & ~%s', 'bchg': '%s ^ %s'}[op] % (v, m))
            self.st['Z'] = Src('log', 4, r=t)
        elif op == 'scc':
            c = self.cond(i.cc)
            self.wr(d, 1, '(%s) ? 0xFF : 0' % c if c not in '01' else ('0xFF' if c == '1' else '0'), live)
        elif op == 'movem':
            self.movem(i)
        elif op == 'movep':
            if s[0] == 'disp':
                e, c = self.ea(s, 1)
                e = self.tmp(e)
                n = sz
                v = ' | '.join('(%s << %d)' % (self.load('%s + %d' % (e, 2 * j), c, 1), 8 * (n - 1 - j)) for j in range(n))
                self.setd(d[1], sz, self.tmp(v), live)
            else:
                e, c = self.ea(d, 1)
                e = self.tmp(e)
                for j in range(sz):
                    self.store('%s + %d' % (e, 2 * j), c, 1, '(u8)(D%d >> %d)' % (s[1], 8 * (sz - 1 - j)))
        elif op == 'link':
            self.o('A7 -= 4; wl(A7, A%d); A%d = A7; A7 += %s;' % (d[1], d[1], hx(s[1])))
        elif op == 'unlk':
            self.o('A7 = A%d; A%d = rl(A7); A7 += 4;' % (d[1], d[1]))
        elif op == 'move_usp':
            self.o('A%d = m68k_usp;' % s[1] if i.x else 'm68k_usp = A%d;' % s[1])
        elif op == 'move_from_sr':
            if d[0] == 'd':         # saved on the stack only for the interrupt mask otherwise
                self.flush(ALLF & ~FX)
            t = self.tmp('m68k_get_sr()')
            self.wr(d, 2, t, live)
        elif op in ('move_to_sr', 'move_to_ccr'):
            v = self.rd(s, 2)
            self.o('m68k_set_%s(%s);' % (op[-3:].strip('_') if op.endswith('ccr') else 'sr', v))
            self.setf(VAR, FLAGS)
        elif op in ('andi_sr', 'ori_sr', 'eori_sr', 'andi_ccr', 'ori_ccr', 'eori_ccr', 'ori_ccr', 'andi_ccr'):
            if op.endswith('_ccr'):
                self.flush()
            k = {'a': '&', 'o': '|', 'e': '^'}[op[0]]
            self.o('m68k_set_%s(m68k_get_sr() %s %s);' % ('sr' if op.endswith('_sr') else 'ccr', k, hx(s[1] | (0 if op.endswith('_sr') or k != '&' else 0xFF00))))
            self.setf(VAR, FLAGS)
        elif op in ('ori_sr',):
            pass
        elif op in ('nop', 'reset', 'trapv', 'chk'):
            pass
        else:
            raise Exception('unhandled ' + op)

    def addsubx_flags(self, k, sz, a, b, r, x, zp):
        n = BITS[sz]
        self.st['N'] = Src('log', sz, r=r)
        self.st['Z'] = Src('log', 4, r=self.tmp('%s | %s' % (U(sz, r), zp)))
        if k == 'add':
            self.st['V'] = Src('expr', a='(((~(%s ^ %s) & (%s ^ %s)) >> %d) & 1)' % (a, b, a, r, n - 1))
            c = '(((%s & %s) | ((%s | %s) & ~%s)) >> %d & 1)' % (a, b, a, b, r, n - 1)
        else:
            self.st['V'] = Src('expr', a='((((%s ^ %s) & (%s ^ %s)) >> %d) & 1)' % (a, b, a, r, n - 1))
            c = '(((~%s & %s) | ((~%s | %s) & %s)) >> %d & 1)' % (a, b, a, b, r, n - 1)
        q = Src('expr', a=self.tmp(c))
        self.st['C'] = q
        self.st['X'] = q

    def shift(self, i, live):
        op, sz, s, d = i.op, i.sz, i.s, i.d
        n = BITS[sz]
        e = None
        if d[0] == 'd':
            a = self.tmp(U(sz, 'D%d' % d[1]))
        else:
            e = self.ea(d, sz)
            a = self.tmp(self.load(e[0], e[1], sz))
        zm = 0
        if s[0] == 'imm':
            c = s[1]
            V = '0'
            if op in ('lsl', 'asl'):
                r = self.tmp('%s << %d' % (a, c))
                C = '((%s >> %d) & 1)' % (a, n - c) if c <= n else '0'
                if op == 'asl':
                    V = 'asl_v%d(%s, %d)' % (n, a, c)
            elif op == 'lsr':
                r = self.tmp('%s >> %d' % (a, c))
                C = '((%s >> %d) & 1)' % (a, c - 1)
                zm = (0xFFFFFFFF << (n - c)) & (0xFFFFFFFF >> (32 - n))
            elif op == 'asr':
                r = self.tmp('(u32)(%s >> %d)' % (S(sz, a), c))
                C = '((%s >> %d) & 1)' % (S(sz, a), c - 1)
            elif op == 'rol':
                c %= n
                r = self.tmp('(%s << %d) | (%s >> %d)' % (a, c, a, n - c)) if c else a
                C = '(%s & 1)' % r
            elif op == 'ror':
                c %= n
                r = self.tmp('(%s >> %d) | (%s << %d)' % (a, c, a, n - c)) if c else a
                C = '((%s >> %d) & 1)' % (r, n - 1)
            else:
                x = self.tmp(self.fexpr('X'))
                if op == 'roxl':
                    if c == 1:
                        r = self.tmp('(%s << 1) | %s' % (a, x))
                        C = '((%s >> %d) & 1)' % (a, n - 1)
                    else:
                        r = self.tmp('(%s << %d) | (%s << %d) | (%s >> %d)' % (a, c, x, c - 1, a, n + 1 - c))
                        C = '((%s >> %d) & 1)' % (a, n - c)
                else:
                    if c == 1:
                        r = self.tmp('(%s >> 1) | (%s << %d)' % (a, x, n - 1))
                        C = '(%s & 1)' % a
                    else:
                        r = self.tmp('(%s >> %d) | (%s << %d) | (%s << %d)' % (a, c, x, n - c, a, n + 1 - c))
                        C = '((%s >> %d) & 1)' % (a, c - 1)
            self.wr(d, sz, r, live, e, zmask=zm)
            q = Src('log', sz, r=r)
            self.st['N'] = q
            self.st['Z'] = q
            cs = Src('expr', a=C)
            self.st['C'] = cs
            self.st['V'] = Src('expr', a=V)
            if op not in ('rol', 'ror'):
                self.st['X'] = cs
        else:
            c = self.tmp('D%d & 63' % s[1])
            if op in ('roxl', 'roxr', 'rol', 'ror', 'asl'):
                self.flush(FX if op in ('roxl', 'roxr', 'asl') else 0)
                r = self.tmp('m68k_%s%d(%s, %s)' % (op, n, a, c))     # helper leaves C (and X, V) in the globals
                self.st['C'] = VAR
                self.st['V'] = VAR if op == 'asl' else Src('expr', a='0')
                if op in ('roxl', 'roxr', 'asl'):
                    self.st['X'] = VAR
            else:
                xo = self.fexpr('X') if live & FX else '0'
                if op == 'lsl':
                    r = self.tmp('(u32)((u64)%s << %s)' % (a, c))
                    C = '(%s ? (u32)(((u64)%s << %s) >> %d) & 1 : 0)' % (c, a, c, n)
                    X = '(%s ? (u32)(((u64)%s << %s) >> %d) & 1 : %s)' % (c, a, c, n, xo)
                elif op == 'lsr':
                    r = self.tmp('(u32)((u64)%s >> %s)' % (a, c))
                    C = '(%s ? (u32)((u64)%s >> (%s - 1)) & 1 : 0)' % (c, a, c)
                    X = '(%s ? (u32)((u64)%s >> (%s - 1)) & 1 : %s)' % (c, a, c, xo)
                else:
                    r = self.tmp('(u32)((s64)%s >> %s)' % (S(sz, a), c))
                    C = '(%s ? (u32)((s64)%s >> (%s - 1)) & 1 : 0)' % (c, S(sz, a), c)
                    X = '(%s ? (u32)((s64)%s >> (%s - 1)) & 1 : %s)' % (c, S(sz, a), c, xo)
                if live & FX:
                    self.st['X'] = Src('expr', a=self.tmp(X))
                self.st['C'] = Src('expr', a=C)
                self.st['V'] = Src('expr', a='0')
            self.wr(d, sz, r, live, e)
            q = Src('log', sz, r=r)
            self.st['N'] = q
            self.st['Z'] = q

    def movem(self, i):
        sz = i.sz
        if i.d is not None:
            d = i.d
            m = i.x
            if d[0] == 'pre':
                A = 'A%d' % d[1]
                regs = [15 - k for k in range(16) if m >> k & 1]      # a7 first
                n = len(regs)
                c = 'chk' if self.io >> (8 + d[1]) & 1 else 'fast'
                b = self.tmp('%s - %d' % (A, n * sz))
                for j, r in enumerate(reversed(regs)):               # ascending addresses
                    R = 'D%d' % r if r < 8 else 'A%d' % (r - 8)
                    self.store('%s + %d' % (b, j * sz), c, sz, R if sz == 4 else '(u16)' + R)
                self.o('%s = %s;' % (A, b))
                return
            regs = [k for k in range(16) if m >> k & 1]
            e, c = self.ea(d, sz)
            isram = c == 'ram'
            base = e if isram else self.tmp(e)
            for j, r in enumerate(regs):
                R = 'D%d' % r if r < 8 else 'A%d' % (r - 8)
                a = hx(int(e.rstrip('u'), 0) + j * sz) if isram else '%s + %d' % (base, j * sz)
                self.store(a, c, sz, R if sz == 4 else '(u16)' + R)
            return
        s = i.s
        regs = [k for k in range(16) if i.x >> k & 1]
        if s[0] == 'post':
            A = 'A%d' % s[1]
            c = 'chk' if self.io >> (8 + s[1]) & 1 else 'fast'
            base = self.tmp(A)
        else:
            e, c = self.ea(s, sz)
            base = e if c in ('ram', 'rom') else self.tmp(e)
        for j, r in enumerate(regs):
            R = 'D%d' % r if r < 8 else 'A%d' % (r - 8)
            if c in ('ram', 'rom'):
                a = hx(int(base.rstrip('u'), 0) + j * sz)
            else:
                a = '%s + %d' % (base, j * sz)
            v = self.load(a, c, sz)
            self.o('%s = %s;' % (R, v if sz == 4 else '(u32)(s16)' + v))
            if r < 8:
                self.kz[r] = 0
        if s[0] == 'post':
            self.o('A%d = %s + %d;' % (s[1], base, len(regs) * sz))

    # ------------------------------------------------ control flow
    def goto(self, t, frm):
        """transfer to block t (a region block or another function)"""
        p = self.p
        if t in p.blocks and p.owner.get(t) == self.head and t not in p.heads:
            return 'goto L_%06X;' % t
        if t in p.heads:
            return 'TAIL(%s);' % self.ident(t)
        return 'JUMP(%s);' % hx(t)

    def edge(self, b, t):
        """flag materialisation needed for the edge b->t; returns list of statements"""
        p = self.p
        bl = p.blocks.get(t)
        if bl is None:
            mask = ALLF
        elif self.inherits(t):
            return []
        else:
            mask = bl.lin & ALLF
        save = self.out
        self.out = []
        self.materialize(mask)
        r = [x.strip() for x in self.out]
        self.out = save
        return r

    def inherits(self, t):
        p = self.p
        return t in p.blocks and p.owner.get(t) == self.head and t not in p.heads and p.blocks[t].preds == 1

    def exitflags(self, mask):
        self.materialize(mask & ALLF)

    def function(self, head):
        p = self.p
        self.head = head
        self.out = []
        self.tn = 0
        state = {}
        blocks = p.regions[head]
        name = self.ident(head)
        self.out.append('FN(%s)' % name)
        self.out.append('{')
        if head in p.loopheads:
            self.o('CHECK(%s, %s);' % (name, hx(head)))
        if head in self.hooks:
            for l in self.hooks[head]:
                self.o(l)
        for n, a in enumerate(blocks):
            b = p.blocks[a]
            if a != head:
                self.out.append('L_%06X:;' % a)
            if a in state:
                self.st, self.io, self.kz = state[a]
                self.st = dict(self.st)
                self.kz = list(self.kz)
            else:
                self.st = {f: VAR for f in FLAGS}
                self.kz = [0] * 8
            self.io = p.iostate[a] if p.iostate[a] is not None else 0
            # per-instruction liveness inside the block
            live = b.lout
            lv = []
            for i in reversed(b.ins):
                lv.append(live)
                u, d = p.usedef(i)
                live = u | (live & ~d)
            lv.reverse()
            cyc = 0
            for i in b.ins:
                cyc += (i.cyc + i.cyc2) // 2 if i.cyc2 else i.cyc
            self.o('CYC -= %d;' % cyc)
            nxt = blocks[n + 1] if n + 1 < len(blocks) else None
            ended = False
            for i, l in zip(b.ins, lv):
                self.out.append('\t/* %06X %s */' % (i.a, m68k.text(i, p.sym)))
                op = i.op
                if op in ('bra', 'bcc', 'dbcc', 'jmp', 'jsr', 'bsr', 'rts', 'rte', 'rtr', 'illegal', 'trap', 'stop'):
                    self.term(b, i, l, nxt, state)
                    ended = op not in ('trap', 'stop')
                    if op in ('trap', 'stop'):
                        ended = True
                        break
                else:
                    self.ins(i, l)
                    self.io = p.io_step(i, self.io, p.pushed)
            if not ended:
                if b.kind == 'fall':
                    t = b.succ[0]
                    for x in self.edge(b, t):
                        self.o(x)
                    if self.inherits(t):
                        state[t] = (dict(self.st), self.io, list(self.kz))
                    if t != nxt or t in p.heads:
                        self.o(self.goto(t, b))
                else:
                    self.exitflags(ALLF)
                    self.o('JUMP(%s);' % hx(b.ins[-1].next if b.ins else a))
        self.out.append('}')
        return self.out

    def term(self, b, i, live, nxt, state):
        p = self.p
        op = i.op
        if op == 'bra' or (op == 'jmp' and i.t is not None):
            t = i.t
            if t not in p.blocks:
                self.exitflags(ALLF)
                self.o('JUMP(%s);' % hx(t))
                return
            for x in self.edge(b, t):
                self.o(x)
            if self.inherits(t):
                state[t] = (dict(self.st), self.io, list(self.kz))
            if t == b.a and len(b.ins) == 1:
                self.o('IDLE();')
            if t != nxt or t in p.heads:
                self.o(self.goto(t, b))
        elif op in ('bcc', 'dbcc'):
            t, f = i.t, i.next
            if op == 'bcc':
                c = self.cond(i.cc)
                pre = []
                post = []
            else:
                r = i.d[1]
                D = 'D%d' % r
                cc = self.cond(i.cc)
                if cc == '1':
                    c = '0'
                    post = []
                else:
                    c = '%s & 0xFFFF' % D
                    post = ['%s |= 0xFFFF;' % D]
                pre = ['%s -= 1;' % D]
                if cc not in ('0', '1'):
                    # condition true: fall through with the counter untouched
                    n = self.tmp(cc, 'int')
                    c = '!%s && (%s)' % (n, c)
                    post = ['if (!%s) %s |= 0xFFFF;' % (n, D)]
                self.kz[r] = 0
            et = self.edge(b, t)
            if self.inherits(t):
                state[t] = (dict(self.st), self.io, list(self.kz))
            idle = ''
            if op == 'bcc' and t == b.a and self.idle_loop(b):
                idle = 'IDLE(); '
            if t in p.blocks:
                j = self.goto(t, b)
            else:
                et = self.edge(b, t)
                j = 'JUMP(%s);' % hx(t)
            self.o('if (%s) { %s }' % (c, ' '.join(pre + et + [idle + j])))
            for x in post:
                self.o(x)
            for x in self.edge(b, f):
                self.o(x)
            if self.inherits(f):
                state[f] = (dict(self.st), self.io, list(self.kz))
            if f != nxt or f in p.heads or f not in p.blocks:
                self.o(self.goto(f, b) if f in p.blocks else 'JUMP(%s);' % hx(f))
        elif op in ('bsr', 'jsr'):
            k = i.next
            if op == 'jsr' and i.t is None:
                if i.s[0] == 'pcidx':
                    a = '%s + %s' % (hx(i.s[1]), self.idx(i.s[2], i.s[3]))
                else:
                    a = self.ea(i.s, 4)[0]
                a = self.tmp(a)
                self.exitflags(ALLF if not b.jt else live)
                self.o('PUSHRET(%s, %s);' % (self.ident(k) if k in p.heads else 'NOCONT', hx(k)))
                self.o('JUMP(%s);' % a)
            else:
                t = i.t
                self.exitflags(live)
                self.o('PUSHRET(%s, %s);' % (self.ident(k) if k in p.heads else 'NOCONT', hx(k)))
                self.o('TAIL(%s);' % self.ident(t) if t in p.heads else 'JUMP(%s);' % hx(t))
        elif op == 'jmp':
            if i.s[0] == 'pcidx':
                a = '%s + %s' % (hx(i.s[1]), self.idx(i.s[2], i.s[3]))
            else:
                a = self.ea(i.s, 4)[0]
            self.exitflags(ALLF if not b.jt else live)
            self.o('JUMP(%s);' % a)
        elif op == 'rts':
            self.exitflags(live)
            self.o('RTS();')
        elif op == 'rte':
            self.o('RTE();')
        elif op == 'rtr':
            self.o('m68k_set_ccr(rw(A7)); A7 += 2;')
            self.o('RTS();')
        elif op == 'stop':
            self.o('STOP(%s, %s);' % (hx(i.s[1]), hx(i.next)))
        elif op == 'trap':
            self.exitflags(ALLF)
            self.o('TRAP(%s, %s);' % (hx(i.s[1]), hx(i.next)))
        else:
            self.exitflags(ALLF)
            self.o('ILLEGAL(%s);' % hx(i.a))

    def idle_loop(self, b):
        """a self loop that only looks at RAM: nothing but an interrupt can end it"""
        for i in b.ins[:-1]:
            if i.op not in ('tst', 'cmp', 'btst'):
                return False
            for o in (i.s, i.d):
                if o and o[0] in ('post', 'pre'):
                    return False
                if o and o[0] == 'abs' and self.region(o[1]) == 'io':
                    return False
                if o and o[0] in ('ind', 'disp', 'idx') and self.p.iostate[b.a] and self.p.iostate[b.a] >> (8 + o[1]) & 1:
                    return False
        return True
