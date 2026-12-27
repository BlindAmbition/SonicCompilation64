/* 68000 helpers used by the translated code: status register, multiply/divide,
 * BCD, rotates by register. */
#include "m68k_rt.h"
#include "machine.h"

s32 m68k_fn;
u32 m68k_fz, m68k_fv, m68k_fc, m68k_fx, m68k_imask, m68k_usp, m68k_resume;
#ifndef N64
u32 D0, D1, D2, D3, D4, D5, D6, D7, A0, A1, A2, A3, A4, A5, A6, A7;
s32 CYC;
#endif

u32 m68k_get_sr(void)
{
	return 0x2000 | m68k_imask << 8 | FX_ << 4 | (FN_ < 0) << 3 | (FZ_ == 0) << 2 | FV_ << 1 | FC_;
}

void m68k_set_ccr(u32 v)
{
	FC_ = v & 1;
	FV_ = v >> 1 & 1;
	FZ_ = !(v >> 2 & 1);
	FN_ = -(s32)(v >> 3 & 1);
	FX_ = v >> 4 & 1;
}

void m68k_set_sr(u32 v)
{
	m68k_set_ccr(v);
	u32 old = m68k_imask;
	m68k_imask = v >> 8 & 7;
	if (m68k_imask < old) machine_irq_poke();
}

u32 m68k_divu(u32 a, u32 b)
{
	FV_ = 0;
	if (!b) return a;
	u32 q = a / b;
	if (q > 0xFFFF) { FV_ = 1; return a; }
	return (a - q * b) << 16 | q;
}

u32 m68k_divs(u32 a, u32 b)
{
	FV_ = 0;
	s32 d = (s16)b;
	if (!d) return a;
	if (a == 0x80000000u && d == -1) { FV_ = 1; return a; }
	s32 q = (s32)a / d;
	if (q != (s16)q) { FV_ = 1; return a; }
	return (u32)((s32)a - q * d) << 16 | (u16)q;
}

/* BCD: result in the low byte, Z is sticky, C and X get the decimal carry */
u32 m68k_abcd(u32 a, u32 b)
{
	u32 lo = (a & 15) + (b & 15) + FX_;
	u32 r = (a & 0xF0) + (b & 0xF0) + lo;
	if (lo > 9) r += 6;
	FC_ = FX_ = r > 0x9F;
	if (r > 0x9F) r += 0x60;
	r &= 0xFF;
	FZ_ |= r;
	return r;
}

u32 m68k_sbcd(u32 a, u32 b)
{
	s32 lo = (s32)(a & 15) - (s32)(b & 15) - (s32)FX_;
	s32 r = (s32)a - (s32)b - (s32)FX_;
	if (lo < 0) r -= 6;
	FC_ = FX_ = r < 0;
	if ((s32)a - (s32)b - (lo < 0 ? 6 : 0) < 0) r -= 0x60;
	r &= 0xFF;
	FZ_ |= r;
	return r;
}

#define ROT(n) \
u32 m68k_rol##n(u32 a, u32 c) { if (!c) { FC_ = 0; return a; } c &= n - 1; u32 r = c ? (u##n)(a << c | a >> (n - c)) : a; FC_ = r & 1; return r; } \
u32 m68k_ror##n(u32 a, u32 c) { if (!c) { FC_ = 0; return a; } c &= n - 1; u32 r = c ? (u##n)(a >> c | a << (n - c)) : a; FC_ = r >> (n - 1) & 1; return r; } \
u32 m68k_roxl##n(u32 a, u32 c) { while (c--) { u32 o = a >> (n - 1) & 1; a = (u##n)(a << 1 | FX_); FX_ = o; } FC_ = FX_; return a; } \
u32 m68k_roxr##n(u32 a, u32 c) { while (c--) { u32 o = a & 1; a = a >> 1 | FX_ << (n - 1); FX_ = o; } FC_ = FX_; return a; } \
u32 m68k_asl##n(u32 a, u32 c) { u32 s = a >> (n - 1), v = 0; if (!c) { FC_ = FV_ = 0; return a; } \
	while (c--) { FC_ = FX_ = a >> (n - 1) & 1; a = (u##n)(a << 1); v |= (a >> (n - 1)) ^ s; } FV_ = v & 1; return a; }
ROT(8)
ROT(16)
ROT(32)

/* ------------------------------------------------------------ interpreter
 * Runs code that was not translated (RAM trampolines, anything the static
 * analysis missed) until control reaches a translated routine again. */
static u32 R[16], ipc;
#define F16() (ipc += 2, xrw(ipc - 2))
static inline u32 F32(void) { u32 h = F16(); return h << 16 | F16(); }

struct ea { u8 t; u8 r; u32 a; };       /* t: 0 = register, 1 = memory, 2 = immediate */
static const u8 SZT[4] = {1, 2, 4, 0};

static u32 brief(u32 base)
{
	u32 e = F16(), x = R[e >> 12];
	if (!(e & 0x800)) x = (u32)(s16)x;
	return base + x + (u32)(s8)e;
}

static struct ea ea(u32 mr, u32 sz)
{
	struct ea e = {1, 0, 0};
	u32 m = mr >> 3 & 7, r = mr & 7, n = sz;
	switch (m) {
	case 0: e.t = 0; e.r = r; break;
	case 1: e.t = 0; e.r = r + 8; break;
	case 2: e.a = R[r + 8]; break;
	case 3: if (r == 7 && sz == 1) n = 2; e.a = R[r + 8]; R[r + 8] += n; break;
	case 4: if (r == 7 && sz == 1) n = 2; R[r + 8] -= n; e.a = R[r + 8]; break;
	case 5: e.a = R[r + 8]; e.a += (u32)(s16)F16(); break;
	case 6: e.a = brief(R[r + 8]); break;
	default:
		switch (r) {
		case 0: e.a = (u32)(s16)F16(); break;
		case 1: e.a = F32(); break;
		case 2: e.a = ipc; e.a += (u32)(s16)F16(); break;
		case 3: e.a = ipc; e.a = brief(e.a); break;
		case 4: e.t = 2; e.a = sz == 4 ? F32() : F16(); if (sz == 1) e.a &= 0xFF; break;
		}
	}
	return e;
}

static u32 get(struct ea e, u32 sz)
{
	u32 v;
	if (e.t == 0) v = R[e.r];
	else if (e.t == 2) v = e.a;
	else return sz == 1 ? xrb(e.a) : sz == 2 ? xrw(e.a) : xrl(e.a);
	return sz == 1 ? (u8)v : sz == 2 ? (u16)v : v;
}

static void put(struct ea e, u32 sz, u32 v)
{
	if (e.t == 0) {
		if (e.r >= 8) R[e.r] = sz == 2 ? (u32)(s16)v : v;
		else if (sz == 1) SETB(R[e.r], v);
		else if (sz == 2) SETW(R[e.r], v);
		else R[e.r] = v;
	} else if (sz == 1) xwb(e.a, v);
	else if (sz == 2) xww(e.a, v);
	else xwl(e.a, v);
}

static inline s32 sx(u32 v, u32 sz) { return sz == 1 ? (s8)v : sz == 2 ? (s16)v : (s32)v; }
static inline u32 zx(u32 v, u32 sz) { return sz == 1 ? (u8)v : sz == 2 ? (u16)v : v; }
static void fl_log(u32 v, u32 sz) { FN_ = sx(v, sz); FZ_ = zx(v, sz); FV_ = FC_ = 0; }
static void fl_add(u32 a, u32 b, u32 r, u32 sz)
{
	u32 s = sz * 8 - 1;
	FN_ = sx(r, sz); FZ_ = zx(r, sz);
	FV_ = (~(a ^ b) & (a ^ r)) >> s & 1;
	FC_ = ((a & b) | ((a | b) & ~r)) >> s & 1;
}
static void fl_sub(u32 a, u32 b, u32 r, u32 sz)
{
	u32 s = sz * 8 - 1;
	FN_ = sx(r, sz); FZ_ = zx(r, sz);
	FV_ = ((a ^ b) & (a ^ r)) >> s & 1;
	FC_ = ((~a & b) | ((~a | b) & r)) >> s & 1;
}
static int cond(u32 c)
{
	int n = FN_ < 0, z = FZ_ == 0;
	switch (c) {
	case 0: return 1; case 1: return 0;
	case 2: return !FC_ && !z; case 3: return FC_ || z;
	case 4: return !FC_; case 5: return FC_;
	case 6: return !z; case 7: return z;
	case 8: return !FV_; case 9: return FV_;
	case 10: return !n; case 11: return n;
	case 12: return n == (int)FV_; case 13: return n != (int)FV_;
	case 14: return !z && n == (int)FV_; default: return z || n != (int)FV_;
	}
}
static void push32(u32 v) { R[15] -= 4; xwl(R[15], v); }

static u32 shift(u32 k, u32 left, u32 a, u32 c, u32 sz)
{
	u32 n = sz * 8, r = a;
	if (!c) { FC_ = k == 2 ? FX_ : 0; FV_ = 0; FN_ = sx(a, sz); FZ_ = zx(a, sz); return a; }
	u32 v = 0, o = 0, s = a >> (n - 1) & 1;
	for (u32 i = 0; i < c; i++) {
		if (left) {
			o = r >> (n - 1) & 1;
			r = zx(r << 1, sz) | (k == 2 ? FX_ : k == 3 ? o : 0);
			v |= (r >> (n - 1) & 1) ^ s;
		} else {
			o = r & 1;
			r = r >> 1 | (k == 0 ? s : k == 2 ? FX_ : k == 3 ? o : 0) << (n - 1);
		}
		if (k != 3) FX_ = o;
	}
	FC_ = o;
	FV_ = k == 0 && left ? v : 0;
	FN_ = sx(r, sz); FZ_ = zx(r, sz);
	return r;
}

/* executes one instruction; returns 1 if it changed the flow of control */
static int step(void)
{
	u32 op = F16(), sz = SZT[op >> 6 & 3], mr = op & 63, rx = op >> 9 & 7;
	struct ea e;
	u32 a, b, r;
	switch (op >> 12) {
	case 0:
		if (op & 0x100) {
			if ((op & 0x38) == 8) {
				a = R[8 + (op & 7)] + (u32)(s16)F16();
				switch (op >> 6 & 3) {
				case 0: b = xrb(a) << 8 | xrb(a + 2); SETW(R[rx], b); break;
				case 1: R[rx] = xrb(a) << 24 | xrb(a + 2) << 16 | xrb(a + 4) << 8 | xrb(a + 6); break;
				case 2: xwb(a, R[rx] >> 8); xwb(a + 2, R[rx]); break;
				case 3: xwb(a, R[rx] >> 24); xwb(a + 2, R[rx] >> 16); xwb(a + 4, R[rx] >> 8); xwb(a + 6, R[rx]); break;
				}
				return 0;
			}
			b = R[rx];
			goto bitop;
		}
		if (rx == 4) {
			b = F16();
bitop:
			sz = mr < 8 ? 4 : 1;
			b &= sz == 4 ? 31 : 7;
			e = ea(mr, sz);
			a = get(e, sz);
			FZ_ = a & 1u << b;
			switch (op >> 6 & 3) {
			case 1: put(e, sz, a ^ 1u << b); break;
			case 2: put(e, sz, a & ~(1u << b)); break;
			case 3: put(e, sz, a | 1u << b); break;
			}
			return 0;
		}
		b = sz == 4 ? F32() : F16();
		if (sz == 1) b &= 0xFF;
		if (mr == 0x3C) {
			a = m68k_get_sr();
			r = rx == 0 ? a | b : rx == 1 ? a & (sz == 1 ? b | 0xFF00 : b) : a ^ b;
			if (sz == 1) m68k_set_ccr(r); else m68k_set_sr(r);
			return 0;
		}
		e = ea(mr, sz);
		a = get(e, sz);
		switch (rx) {
		case 0: r = a | b; put(e, sz, r); fl_log(r, sz); break;
		case 1: r = a & b; put(e, sz, r); fl_log(r, sz); break;
		case 2: r = a - b; put(e, sz, r); fl_sub(a, b, r, sz); FX_ = FC_; break;
		case 3: r = a + b; put(e, sz, r); fl_add(a, b, r, sz); FX_ = FC_; break;
		case 5: r = a ^ b; put(e, sz, r); fl_log(r, sz); break;
		case 6: fl_sub(a, b, a - b, sz); break;
		}
		return 0;
	case 1: case 2: case 3:
		sz = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
		b = get(ea(mr, sz), sz);
		a = op >> 6 & 7;
		if (a == 1) { R[8 + rx] = sz == 2 ? (u32)(s16)b : b; return 0; }
		put(ea(a << 3 | rx, sz), sz, b);
		fl_log(b, sz);
		return 0;
	case 4:
		if (op == 0x4E71 || op == 0x4E70) return 0;
		if (op == 0x4E75) { ipc = xrl(R[15]); R[15] += 4; return 1; }
		if (op == 0x4E73) { a = xrw(R[15]); ipc = xrl(R[15] + 2); R[15] += 6; m68k_set_sr(a); return 1; }
		if (op == 0x4E77) { m68k_set_ccr(xrw(R[15])); ipc = xrl(R[15] + 2); R[15] += 6; return 1; }
		if ((op & 0xFFF8) == 0x4E50) { push32(R[8 + (op & 7)]); R[8 + (op & 7)] = R[15]; R[15] += (u32)(s16)F16(); return 0; }
		if ((op & 0xFFF8) == 0x4E58) { R[15] = R[8 + (op & 7)]; R[8 + (op & 7)] = xrl(R[15]); R[15] += 4; return 0; }
		if ((op & 0xFFF0) == 0x4E60) { if (op & 8) R[8 + (op & 7)] = m68k_usp; else m68k_usp = R[8 + (op & 7)]; return 0; }
		if ((op & 0xFFC0) == 0x4E80) { e = ea(mr, 4); push32(ipc); ipc = e.a; return 1; }
		if ((op & 0xFFC0) == 0x4EC0) { e = ea(mr, 4); ipc = e.a; return 1; }
		if ((op & 0xF1C0) == 0x41C0) { e = ea(mr, 4); R[8 + rx] = e.a; return 0; }
		if ((op & 0xFFC0) == 0x40C0) { put(ea(mr, 2), 2, m68k_get_sr()); return 0; }
		if ((op & 0xFFC0) == 0x44C0) { m68k_set_ccr(get(ea(mr, 2), 2)); return 0; }
		if ((op & 0xFFC0) == 0x46C0) { m68k_set_sr(get(ea(mr, 2), 2)); return 0; }
		if ((op & 0xFFF8) == 0x4840) { a = R[op & 7]; a = a >> 16 | a << 16; R[op & 7] = a; fl_log(a, 4); return 0; }
		if ((op & 0xFFC0) == 0x4840) { e = ea(mr, 4); push32(e.a); return 0; }
		if ((op & 0xFFF8) == 0x4880) { a = (u16)(s8)R[op & 7]; SETW(R[op & 7], a); fl_log(a, 2); return 0; }
		if ((op & 0xFFF8) == 0x48C0) { a = (u32)(s16)R[op & 7]; R[op & 7] = a; fl_log(a, 4); return 0; }
		if ((op & 0xFB80) == 0x4880) {
			b = F16();
			sz = op & 0x40 ? 4 : 2;
			CYC -= (__builtin_popcount(b) - 1) * sz * 2;
			if (op & 0x400) {
				if ((mr >> 3) == 3) { a = R[8 + (mr & 7)]; } else a = ea(mr, sz).a;
				for (int i = 0; i < 16; i++) if (b >> i & 1) { R[i] = sz == 4 ? xrl(a) : (u32)(s16)xrw(a); a += sz; }
				if ((mr >> 3) == 3) R[8 + (mr & 7)] = a;
			} else if ((mr >> 3) == 4) {
				a = R[8 + (mr & 7)];
				for (int i = 0; i < 16; i++) if (b >> i & 1) { a -= sz; if (sz == 4) xwl(a, R[15 - i]); else xww(a, R[15 - i]); }
				R[8 + (mr & 7)] = a;
			} else {
				a = ea(mr, sz).a;
				for (int i = 0; i < 16; i++) if (b >> i & 1) { if (sz == 4) xwl(a, R[i]); else xww(a, R[i]); a += sz; }
			}
			return 0;
		}
		if ((op & 0xFFC0) == 0x4800) { e = ea(mr, 1); a = get(e, 1); r = m68k_sbcd(0, a); put(e, 1, r); FN_ = (s8)r; return 0; }
		if ((op & 0xFFC0) == 0x4AC0) { e = ea(mr, 1); a = get(e, 1); fl_log(a, 1); put(e, 1, a | 0x80); return 0; }
		switch (op & 0xFF00) {
		case 0x4000: { u32 x = FX_, z = FZ_; e = ea(mr, sz); a = get(e, sz); r = 0 - a - x; put(e, sz, r); fl_sub(0, a, r, sz); FX_ = FC_; FZ_ = zx(r, sz) | z; return 0; }
		case 0x4200: put(ea(mr, sz), sz, 0); fl_log(0, sz); return 0;
		case 0x4400: e = ea(mr, sz); a = get(e, sz); r = 0 - a; put(e, sz, r); fl_sub(0, a, r, sz); FX_ = FC_; return 0;
		case 0x4600: e = ea(mr, sz); a = ~get(e, sz); put(e, sz, a); fl_log(a, sz); return 0;
		case 0x4A00: fl_log(get(ea(mr, sz), sz), sz); return 0;
		}
		break;
	case 5:
		if (!sz) {
			if ((mr >> 3) == 1) {
				a = ipc; b = (u32)(s16)F16();
				if (!cond(op >> 8 & 15)) {
					u32 c = R[mr & 7] - 1;
					SETW(R[mr & 7], c);
					if ((u16)c != 0xFFFF) { ipc = a + b; return 1; }
				}
				return 0;
			}
			put(ea(mr, 1), 1, cond(op >> 8 & 15) ? 0xFF : 0);
			return 0;
		}
		b = rx ? rx : 8;
		if ((mr >> 3) == 1) { if (op & 0x100) R[8 + (mr & 7)] -= b; else R[8 + (mr & 7)] += b; return 0; }
		e = ea(mr, sz); a = get(e, sz);
		if (op & 0x100) { r = a - b; put(e, sz, r); fl_sub(a, b, r, sz); }
		else { r = a + b; put(e, sz, r); fl_add(a, b, r, sz); }
		FX_ = FC_;
		return 0;
	case 6:
		a = ipc;
		b = (u32)(s8)op;
		if (!b) b = (u32)(s16)F16();
		if ((op >> 8 & 15) == 1) { push32(ipc); ipc = a + b; return 1; }
		if (cond(op >> 8 & 15)) { ipc = a + b; return 1; }
		return 0;
	case 7:
		R[rx] = (u32)(s8)op; fl_log(R[rx], 4);
		return 0;
	case 8: case 12:
		if ((op & 0xC0) == 0xC0) {
			b = get(ea(mr, 2), 2);
			if (op >> 12 == 8) {
				R[rx] = op & 0x100 ? m68k_divs(R[rx], b) : m68k_divu(R[rx], b);
				FN_ = (s16)R[rx]; FZ_ = (u16)R[rx]; FC_ = 0;
			} else {
				R[rx] = op & 0x100 ? (u32)((s32)(s16)R[rx] * (s16)b) : (u32)(u16)R[rx] * b;
				fl_log(R[rx], 4);
			}
			return 0;
		}
		if ((op & 0x130) == 0x100 && op >> 12 == 12 && (op & 0xC0)) {      /* exg */
			u32 x = rx, y = op & 7;
			if ((op & 0x1F8) == 0x148) { x += 8; y += 8; } else if ((op & 0x1F8) == 0x188) y += 8;
			a = R[x]; R[x] = R[y]; R[y] = a;
			return 0;
		}
		if ((op & 0x1F0) == 0x100) {
			struct ea s;
			if (op & 8) { s = ea(0x20 | (op & 7), 1); b = get(s, 1); e = ea(0x20 | rx, 1); }
			else { b = (u8)R[op & 7]; e = ea(rx, 1); }
			a = get(e, 1);
			r = op >> 12 == 8 ? m68k_sbcd(a, b) : m68k_abcd(a, b);
			put(e, 1, r); FN_ = (s8)r; FV_ = 0;
			return 0;
		}
		e = ea(mr, sz); b = get(e, sz); a = zx(R[rx], sz);
		r = op >> 12 == 8 ? a | b : a & b;
		if (!(op & 0x100)) { e.t = 0; e.r = rx; }
		put(e, sz, r); fl_log(r, sz);
		return 0;
	case 9: case 13:
		if (!sz) {
			sz = op & 0x100 ? 4 : 2;
			b = get(ea(mr, sz), sz);
			if (sz == 2) b = (u32)(s16)b;
			if (op >> 12 == 9) R[8 + rx] -= b; else R[8 + rx] += b;
			return 0;
		}
		if ((op & 0x130) == 0x100) {
			struct ea s;
			if (op & 8) { s = ea(0x20 | (op & 7), sz); b = get(s, sz); e = ea(0x20 | rx, sz); }
			else { b = zx(R[op & 7], sz); e = ea(rx, sz); }
			u32 z = FZ_, x = FX_;
			a = get(e, sz);
			if (op >> 12 == 9) { r = a - b - x; fl_sub(a, b, r, sz); } else { r = a + b + x; fl_add(a, b, r, sz); }
			put(e, sz, r); FX_ = FC_; FZ_ = zx(r, sz) | z;
			return 0;
		}
		e = ea(mr, sz);
		if (op & 0x100) { a = get(e, sz); b = zx(R[rx], sz); }
		else { b = get(e, sz); a = zx(R[rx], sz); e.t = 0; e.r = rx; }
		if (op >> 12 == 9) { r = a - b; put(e, sz, r); fl_sub(a, b, r, sz); }
		else { r = a + b; put(e, sz, r); fl_add(a, b, r, sz); }
		FX_ = FC_;
		return 0;
	case 11:
		if (!sz) {
			sz = op & 0x100 ? 4 : 2;
			b = get(ea(mr, sz), sz);
			if (sz == 2) b = (u32)(s16)b;
			fl_sub(R[8 + rx], b, R[8 + rx] - b, 4);
			return 0;
		}
		if (op & 0x100) {
			if ((mr >> 3) == 1) {
				b = get(ea(0x18 | (op & 7), sz), sz);
				a = get(ea(0x18 | rx, sz), sz);
				fl_sub(a, b, a - b, sz);
				return 0;
			}
			e = ea(mr, sz); r = get(e, sz) ^ zx(R[rx], sz);
			put(e, sz, r); fl_log(r, sz);
			return 0;
		}
		b = get(ea(mr, sz), sz); a = zx(R[rx], sz);
		fl_sub(a, b, a - b, sz);
		return 0;
	case 14:
		if (!sz) {
			e = ea(mr, 2);
			put(e, 2, shift(op >> 9 & 3, op >> 8 & 1, get(e, 2), 1, 2));
			return 0;
		}
		b = op & 0x20 ? R[rx] & 63 : rx ? rx : 8;
		r = shift(op >> 3 & 3, op >> 8 & 1, zx(R[op & 7], sz), b, sz);
		if (sz == 1) SETB(R[op & 7], r); else if (sz == 2) SETW(R[op & 7], r); else R[op & 7] = r;
		return 0;
	}
	machine_fault("illegal instruction", ipc - 2);
	return 1;
}

static void regs_in(void)
{
	R[0] = D0; R[1] = D1; R[2] = D2; R[3] = D3; R[4] = D4; R[5] = D5; R[6] = D6; R[7] = D7;
	R[8] = A0; R[9] = A1; R[10] = A2; R[11] = A3; R[12] = A4; R[13] = A5; R[14] = A6; R[15] = A7;
}
static void regs_out(void)
{
	D0 = R[0]; D1 = R[1]; D2 = R[2]; D3 = R[3]; D4 = R[4]; D5 = R[5]; D6 = R[6]; D7 = R[7];
	A0 = R[8]; A1 = R[9]; A2 = R[10]; A3 = R[11]; A4 = R[12]; A5 = R[13]; A6 = R[14]; A7 = R[15];
}

#ifndef N64
extern u8 interp_cycles[65536];
extern int interp_only;
int machine_checkpoint(u32 pc);
void host_missed(u32 pc);
extern int host_trace_on; void host_trace(u32 pc);
static int interp_resuming;
#endif
u32 interp_count;
#ifdef N64
int platform_code_here(u32 pc);          /* is this address in the game that is loaded? */
#endif

FN(m68k_interp)
{
	ipc = m68k_resume;
	regs_in();
#ifndef N64
	if (!interp_only && !interp_resuming) host_missed(ipc);
	interp_resuming = 0;
#endif
	for (;;) {
#ifdef N64
		if (UNLIKELY(CYC < 0)) {
#else
		if (UNLIKELY(CYC < 0) && (!interp_only || machine_checkpoint(ipc & 0xFFFFFF))) {
#endif
			regs_out();
			m68k_resume = ipc;
#ifndef N64
			interp_resuming = 1;
#endif
			TAIL(m68k_sync);
		}
		interp_count++;
#ifndef N64
		if (UNLIKELY(host_trace_on)) { regs_out(); host_trace(ipc); }
#endif
#ifdef N64
		CYC -= 10;
#else
		CYC -= interp_cycles[xrw(ipc)];
#endif
		if (step()) {
#ifdef N64
			if ((s32)ipc < 0 || machine_lookup(ipc) || !platform_code_here(ipc)) {
#else
			ipc &= 0xFFFFFF;
			if (machine_lookup(ipc)) {
#endif
				regs_out();
				GO(ipc);
			}
		}
	}
}

FN(m68k_illegal)
{
	machine_fault("trap/illegal", m68k_resume);
}

FN(m68k_nocont)
{
	machine_fault("return to untranslated code", 0);
}
