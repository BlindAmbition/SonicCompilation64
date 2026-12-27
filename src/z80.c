/* Z80 interpreter. Straightforward, but the pieces the sound drivers lean on
 * (delay loops, block copies, RAM fetches) take short cuts. */
#include <string.h>
#include "types.h"
#include "z80.h"
#include "snd.h"
#include "machine.h"

u8 z80_ram[0x2000] __attribute__((aligned(16)));
u32 z80_icount;

static struct {
	u8 a, f, b, c, d, e, h, l;
	u8 a2, f2, b2, c2, d2, e2, h2, l2;
	u16 ix, iy, sp, pc;
	u8 i, r, iff1, iff2, im, halt, ei;
	u8 irq;
	s32 irq_end;
	s32 cyc;                /* Z80 cycles since the start of the frame */
	u32 bank;               /* 9 bit latch */
	const u8 *bankp;
	u32 running;
} z;

#define T68(c) ((c) * 15 / 7)
#define TZ(c) ((c) * 7 / 15)

enum { SF = 0x80, ZF = 0x40, YF = 0x20, HF = 0x10, XF = 8, PF = 4, NF = 2, CF = 1 };
static u8 szp[256], sz_[256];
static int tab_ok;
#ifdef YMLOG
void host_z80lost(u32 pc, u32 iff, u32 run);
#endif

static void tables(void)
{
	for (int i = 0; i < 256; i++) {
		int p = i ^ i >> 4; p ^= p >> 2; p ^= p >> 1;
		sz_[i] = (i & (SF | YF | XF)) | (i ? 0 : ZF);
		szp[i] = sz_[i] | (p & 1 ? 0 : PF);
	}
	tab_ok = 1;
}

void z80_bank_w(u32 v)
{
	z.bank = (z.bank >> 1 | (v & 1) << 8) & 0x1FF;
	z.bankp = platform_rom_ptr(z.bank << 15);
}

/* another game was loaded into the cartridge space */
void z80_rom_changed(void) { z.bankp = platform_rom_ptr(z.bank << 15); }

static u32 rd_slow(u32 a)
{
	if (a >= 0x8000) {
		if (z.bankp) return z.bankp[a & 0x7FFF];
		return 0xFF;
	}
	if ((a & 0xE000) == 0x4000) return snd_ym_read(T68(z.cyc));
	return 0xFF;
}

static void wr_slow(u32 a, u32 v)
{
	if ((a & 0xE000) == 0x4000) { snd_ym_write(T68(z.cyc), a & 3, v); return; }
	if ((a & 0xFF00) == 0x6000) { z80_bank_w(v); return; }
	if ((a & 0xFFF8) == 0x7F10 && (a & 1)) { snd_psg_write(T68(z.cyc), v); return; }
}

#define RD(a) ({ u32 a_ = (u16)(a); a_ < 0x4000 ? z80_ram[a_ & 0x1FFF] : (z.cyc = cyc, rd_slow(a_)); })
#define WR(a, x) do { u32 a_ = (u16)(a); u32 x_ = (u8)(x); if (a_ < 0x4000) z80_ram[a_ & 0x1FFF] = x_; else { z.cyc = cyc; wr_slow(a_, x_); } } while (0)
#define FE() ({ u32 p_ = pc; pc = (u16)(pc + 1); p_ < 0x4000 ? z80_ram[p_ & 0x1FFF] : rd_slow(p_); })
#define FE16() ({ u32 l_ = FE(); l_ | FE() << 8; })
#define RD16(a) ({ u32 q_ = (a); u32 l_ = RD(q_); l_ | RD(q_ + 1) << 8; })
#define WR16(a, v) do { u32 q_ = (a), v_ = (v); WR(q_, v_); WR(q_ + 1, v_ >> 8); } while (0)
#define PUSH(v) do { u32 w_ = (v); sp = (u16)(sp - 1); WR(sp, w_ >> 8); sp = (u16)(sp - 1); WR(sp, w_); } while (0)
#define POP() ({ u32 w_ = RD(sp); sp = (u16)(sp + 1); w_ |= RD(sp) << 8; sp = (u16)(sp + 1); w_; })
#define BC (b << 8 | c)
#define DE (d << 8 | e)
#define HL (h << 8 | l)
#define SETHL(v) do { u32 y_ = (v); h = (u8)(y_ >> 8); l = (u8)y_; } while (0)
#define SETBC(v) do { u32 y_ = (v); b = (u8)(y_ >> 8); c = (u8)y_; } while (0)
#define SETDE(v) do { u32 y_ = (v); d = (u8)(y_ >> 8); e = (u8)y_; } while (0)

#define ADD(v) do { u32 x_ = (v), r_ = a + x_; f = sz_[(u8)r_] | (r_ >> 8 & CF) | ((a ^ x_ ^ r_) & HF) | ((~(a ^ x_) & (a ^ r_)) >> 5 & PF); a = (u8)r_; } while (0)
#define ADC(v) do { u32 x_ = (v), r_ = a + x_ + (f & CF); f = sz_[(u8)r_] | (r_ >> 8 & CF) | ((a ^ x_ ^ r_) & HF) | ((~(a ^ x_) & (a ^ r_)) >> 5 & PF); a = (u8)r_; } while (0)
#define SUBF(v, cy, keep) do { u32 x_ = (v), r_ = a - x_ - (cy); f = sz_[(u8)r_] | (r_ >> 8 & CF) | NF | ((a ^ x_ ^ r_) & HF) | (((a ^ x_) & (a ^ r_)) >> 5 & PF); if (!(keep)) a = (u8)r_; else f = (f & ~(XF | YF)) | (x_ & (XF | YF)); } while (0)
#define AND(v) do { a &= (v); f = szp[a] | HF; } while (0)
#define OR(v) do { a |= (v); f = szp[a]; } while (0)
#define XOR(v) do { a ^= (v); f = szp[a]; } while (0)
#define INC8(x) do { x = (u8)(x + 1); f = (f & CF) | sz_[x] | ((x & 15) ? 0 : HF) | (x == 0x80 ? PF : 0); } while (0)
#define DEC8(x) do { x = (u8)(x - 1); f = (f & CF) | NF | sz_[x] | ((x & 15) == 15 ? HF : 0) | (x == 0x7F ? PF : 0); } while (0)
#define ADD16(x, y) ({ u32 p_ = (x), q_ = (y), r_ = p_ + q_; f = (f & (SF | ZF | PF)) | (r_ >> 16 & CF) | ((p_ ^ q_ ^ r_) >> 8 & HF) | (r_ >> 8 & (XF | YF)); (u16)r_; })

static u32 cbop(u32 op, u32 v, u8 *fp)
{
	u32 f = *fp, r = v, cy;
	switch (op >> 3 & 31) {
	case 0: cy = v >> 7; r = (v << 1 | cy) & 0xFF; f = szp[r] | cy; break;
	case 1: cy = v & 1; r = v >> 1 | cy << 7; f = szp[r] | cy; break;
	case 2: cy = v >> 7; r = (v << 1 | (f & 1)) & 0xFF; f = szp[r] | cy; break;
	case 3: cy = v & 1; r = v >> 1 | (f & 1) << 7; f = szp[r] | cy; break;
	case 4: cy = v >> 7; r = v << 1 & 0xFF; f = szp[r] | cy; break;
	case 5: cy = v & 1; r = v >> 1 | (v & 0x80); f = szp[r] | cy; break;
	case 6: cy = v >> 7; r = (v << 1 | 1) & 0xFF; f = szp[r] | cy; break;
	case 7: cy = v & 1; r = v >> 1; f = szp[r] | cy; break;
	default: {
		u32 m = 1u << (op >> 3 & 7);
		if ((op >> 6) == 1) { u32 t = v & m; f = (f & CF) | HF | (t ? (t & SF) : ZF | PF) | (v & (XF | YF)); }
		else if ((op >> 6) == 2) r = v & ~m;
		else r = v | m;
	} }
	*fp = f;
	return r;
}

#define DJ(n) (13 * ((n) - 1) + 8)      /* time of a djnz that jumps to itself */

/* The sound drivers spend most of their time waiting. A polled byte can only be changed by the 68000,
 * which ends the time slice, or by an interrupt, so the waiting loops can be skipped in one go: as many
 * whole rounds as fit are taken off the clock, and the state is exactly what running them would leave.
 * pc is the start of the loop, o the branch distance; returns the cycles to skip. */
int z80_noskip;                         /* for tests */
/* with FE in $1FF8 every round also calls a routine that stops the sample: ld hl,$C000; ld de,0 */
static int idle_fe(void)
{
	const u8 *q = z80_ram + 0x1AA;
	return z80_ram[0x1FF8] == 0xFE && q[0] == 0xFE && q[1] == 0xFE && q[2] == 0x20 && q[4] == 0x21 && !q[5] && q[6] == 0xC0 && q[7] == 0x11 && !q[8] && !q[9] && q[10] == 0xC9;
}
static s32 idle(u32 pc, s32 o, s32 cyc, s32 target)
{
	const u8 *q = z80_ram + (pc & 0x1FFF);
	s32 len;
	if (pc >= 0x3FC0) return 0;
	if (o == -4 && q[0] == 0x7A && q[1] == 0xB3) len = 20;                          /* ld a,d; or e; jr z */
	else if (o == -6 && q[0] == 0x3A && q[2] < 0x40 && q[3] == 0xB7 && !z80_ram[(q[1] | q[2] << 8) & 0x1FFF]) len = 29;     /* ld a,(nn); or a; jr z */
	else if (o == -35 && q[0] == 0x3A && q[1] == 0 && q[2] == 0x40 && q[3] == 0xE6 && q[4] == 2 && q[13] == 6 && q[15] == 0x10 && q[16] == 0xFE
		&& q[17] == 0x3A && q[18] == 0xFF && q[19] == 0x1F && q[24] == 0x3A && q[25] == 0xF8 && q[26] == 0x1F && q[31] == 0x7A && q[32] == 0xB3
		&& !z80_ram[0x1FFF] && (!z80_ram[0x1FF8] || idle_fe())) {
		/* Mean Bean Machine's main loop: also waits for timer B of the YM2612 */
		s32 t = snd_timer_next(T68(cyc));
		if (t < 0x7000000) { t = TZ(t) - 15; if (t < target) target = t; }
		len = (z80_ram[0x1FF8] ? 164 : 113) + DJ(q[14] ? q[14] : 256);      /* q[14]: a delay that sets the sample rate */
	} else return 0;
	s32 k = target - cyc - 1;
	return k < len ? 0 : k - k % len;
}

/* The drum players of the three sound drivers are short fixed loops. When one of them jumps back to its
 * start, as many whole rounds as fit into the time slice are done here at once; everything out of the
 * ordinary (last byte, new request, timer, interrupt) is left to the interpreter. The sum of what a round
 * costs and what it leaves in registers and memory is that of the original instructions. */
struct drum { u32 a, f, b, c, d, e, h, l; s32 cyc; };
#define ROM8(p) ((p) < 0x4000 ? z80_ram[(p) & 0x1FFF] : (p) & 0x8000 ? bank ? bank[(p) & 0x7FFF] : 0xFF : 0xFF)

static void drum_s1(struct drum *r, s32 target)
{
	const u8 *q = z80_ram + 0x77, *bank = z.bankp;
	if (q[0] != 0x1A || q[1] != 0xE6 || q[2] != 0xF0 || q[7] != 0xC6 || q[8] != 0x22 || q[0x17] != 0x10 || q[0x1A] != 0x1A || q[0x2D] != 0x10 || q[0x30] != 0x3A
		|| z.ix != 0x4000 || z.h2 != 0x1F || z.l2 != 0xFD || z.e2 != 0x2A || r->h || z.irq) return;
	u32 n = r->b << 8 | r->c, p = r->d << 8 | r->e, v = z.d2, w = z.c2 ? z.c2 : 256, dj = DJ(w), l = r->l, m = 0;
	s32 cyc = r->cyc, len = 285 + 2 * dj;
	while (n > 1 && z80_ram[0x1FFF] < 0x80 && cyc + len <= target) {
		u32 x = ROM8(p);
		l = (x >> 4) + 0x22; v = (v + z80_ram[l]) & 0xFF;
		snd_dac_write(T68(cyc + 105), v);
		l = (x & 15) + 0x22; v = (v + z80_ram[l]) & 0xFF;
		snd_dac_write(T68(cyc + 105 + 11 + dj + 93), v);
		p = (u16)(p + 1); n--; cyc += len; m = 1;
	}
	if (!m) return;
	z80_ram[0x1FFD] = 0x1F;
	z.d2 = v; z.b2 = 0;
	r->b = n >> 8; r->c = n & 0xFF; r->d = p >> 8; r->e = p & 0xFF; r->l = l;
	r->a = r->b | r->c; r->f = szp[r->a];
	r->cyc = cyc;
	/* the other register set holds the flags of nothing we know: the last ones it saw were those of its additions, which are not kept */
}

static void drum_s2(struct drum *r, s32 target, u32 sp)
{
	u8 *q = z80_ram + 0x174;
	const u8 *bank = z.bankp;
	if (q[0] != 0x7A || q[1] != 0xB3 || q[4] != 0x10 || q[6] != 0xF3 || q[7] != 0x3E || q[8] != 0x2A || q[0x17] != 0xFD || q[0x18] != 0x86 || q[0x20] != 0x10
		|| q[0x34] != 0xFD || q[0x35] != 0x86 || z.iy >= 0x1F00 || sp < 0x100 || sp > 0x2000 || z.irq) return;
	u32 n = r->d << 8 | r->e, p = r->h << 8 | r->l, b = r->b, c = r->c, v = z.a2, d2 = DJ(c ? c : 256), x = 0, k = 0, o = 0, m = 0;
	s32 cyc = r->cyc;
	const u8 *tab = z80_ram + z.iy;
	while (n > 1) {
		u32 d1 = DJ(b ? b : 256);
		s32 len = 15 + d1 + 103 + 12 + d2 + 124 + 18;
		if (cyc + len > target) break;
		x = ROM8(p);
		v = (v + tab[x >> 4]) & 0xFF;
		snd_dac_write(T68(cyc + 15 + d1 + 103), v);
		o = v; k = tab[x & 15]; v = (v + k) & 0xFF;
		snd_dac_write(T68(cyc + 15 + d1 + 103 + 12 + d2 + 124), v);
		p = (u16)(p + 1); n--; b = c; cyc += len; m = 1;
	}
	if (!m) return;
	z80_ram[0x18D] = x >> 4; z80_ram[0x1AA] = x & 15;
	z80_ram[(sp - 1) & 0x1FFF] = x >> 4; z80_ram[(sp - 2) & 0x1FFF] = szp[x >> 4] | HF;
	z.a2 = v;
	z.f2 = sz_[v] | (o + k > 255 ? CF : 0) | ((o ^ k ^ v) & HF) | ((~(o ^ k) & (o ^ v)) >> 5 & PF);
	r->a = x & 15; r->f = szp[x & 15] | HF; r->b = b;
	r->d = n >> 8; r->e = n & 0xFF; r->h = p >> 8; r->l = p & 0xFF;
	r->cyc = cyc;
}

static void drum_mbm(struct drum *r, s32 target)
{
	const u8 *q = z80_ram + 0x23, *bank = z.bankp;
	if (q[0] != 0x3A || q[1] || q[2] != 0x40 || q[3] != 0xE6 || q[4] != 2 || q[13] != 6 || q[17] != 0x3A || q[24] != 0x3A || q[31] != 0x7A || q[35] != 6 || q[36] != 0x2A
		|| q[37] != 0x4E || q[39] != 0x3A || q[42] != 0xE6 || q[43] != 0x80 || q[55] != 0xC3 || z80_ram[0x1FFF] | z80_ram[0x1FF8] || z.irq) return;
	u32 n = r->d << 8 | r->e, p = r->h << 8 | r->l, x = 0, m = 0;
	s32 cyc = r->cyc, t = snd_timer_next(T68(cyc)), dj = DJ(q[14] ? q[14] : 256), len = 205 + dj;
	if (t < 0x7000000) { t = TZ(t) - 15; if (t + len - 13 < target) target = t + len - 13; }
	while (n > 1 && cyc + len <= target) {
		x = ROM8(p);
		snd_dac_write(T68(cyc + 189 + dj), x);
		p = (u16)(p + 1); n--; cyc += len; m = 1;
	}
	if (!m) return;
	r->a = x; r->f = szp[0] | HF; r->b = 0x2A; r->c = x;
	r->d = n >> 8; r->e = n & 0xFF; r->h = p >> 8; r->l = p & 0xFF;
	r->cyc = cyc;
}
#define DRUM(call) do { struct drum r_ = {a, f, b, c, d, e, h, l, cyc}; call; a = r_.a; f = r_.f; b = r_.b; c = r_.c; d = r_.d; e = r_.e; h = r_.h; l = r_.l; cyc = r_.cyc; } while (0)

static void run(s32 target)
{
	u32 a = z.a, f = z.f, b = z.b, c = z.c, d = z.d, e = z.e, h = z.h, l = z.l;
	u32 pc = z.pc, sp = z.sp;
	s32 cyc = z.cyc;
	u32 n = 0;

	while (cyc < target) {
		if (z.irq) {
			if (cyc > z.irq_end) {
#ifdef YMLOG
				host_z80lost(pc, z.iff1, 2);
#endif
				z.irq = 0;
			}
			else if (z.iff1 && !z.ei) {
				z.irq = 0; z.iff1 = z.iff2 = 0;
				if (z.halt) { z.halt = 0; pc = (u16)(pc + 1); }
				PUSH(pc);
				if (z.im == 2) pc = RD16(z.i << 8 | 0xFF), cyc += 19;
				else pc = 0x38, cyc += 13;
			}
		}
		z.ei = 0;
		if (z.halt) { s32 k = target; if (z.irq && z.iff1) k = cyc + 4; else if (z.irq && z.irq_end < k) k = z.irq_end + 1; cyc = k > cyc ? k : cyc + 4; continue; }
#ifdef YMLOG
		{ extern u32 z80_hist[65536]; z80_hist[pc]++; }
#endif
		u32 op = FE();
		n++;
#define ALU8(base, F) \
		case base+0: cyc += 4; F(b); break; case base+1: cyc += 4; F(c); break; case base+2: cyc += 4; F(d); break; case base+3: cyc += 4; F(e); break; \
		case base+4: cyc += 4; F(h); break; case base+5: cyc += 4; F(l); break; case base+6: cyc += 7; { u32 t = RD(HL); F(t); } break; case base+7: cyc += 4; F(a); break;
#define FSUB(v) SUBF(v, 0, 0)
#define FSBC(v) SUBF(v, f & CF, 0)
#define FCP(v) SUBF(v, 0, 1)
#define LDR(base, R) \
		case base+0: cyc += 4; R = b; break; case base+1: cyc += 4; R = c; break; case base+2: cyc += 4; R = d; break; case base+3: cyc += 4; R = e; break; \
		case base+4: cyc += 4; R = h; break; case base+5: cyc += 4; R = l; break; case base+6: cyc += 7; R = RD(HL); break; case base+7: cyc += 4; R = a; break;
#define JR(cc) do { s32 o_ = (s8)FE(); if (cc) { pc = (u16)(pc + o_); cyc += 12; } else cyc += 7; } while (0)
#define JP(cc) do { u32 t_ = FE16(); cyc += 10; if (cc) pc = t_; } while (0)
#define CALL(cc) do { u32 t_ = FE16(); if (cc) { cyc += 17; PUSH(pc); pc = t_; } else cyc += 10; } while (0)
#define RET(cc) do { if (cc) { cyc += 11; pc = POP(); } else cyc += 5; } while (0)
		switch (op) {
		case 0x00: cyc += 4; break;
		case 0x01: cyc += 10; { u32 t = FE16(); SETBC(t); } break;
		case 0x02: cyc += 7; WR(BC, a); break;
		case 0x03: cyc += 6; SETBC(BC + 1); break;
		case 0x04: cyc += 4; INC8(b); break;
		case 0x05: cyc += 4; DEC8(b); break;
		case 0x06: cyc += 7; b = FE(); break;
		case 0x07: cyc += 4; a = (u8)(a << 1 | a >> 7); f = (f & (SF | ZF | PF)) | (a & (CF | XF | YF)); break;
		case 0x08: { u32 t = a; a = z.a2; z.a2 = t; t = f; f = z.f2; z.f2 = t; cyc += 4; } break;
		case 0x09: cyc += 11; { u32 t = ADD16(HL, BC); SETHL(t); } break;
		case 0x0A: cyc += 7; a = RD(BC); break;
		case 0x0B: cyc += 6; SETBC(BC - 1); break;
		case 0x0C: cyc += 4; INC8(c); break;
		case 0x0D: cyc += 4; DEC8(c); break;
		case 0x0E: cyc += 7; c = FE(); break;
		case 0x0F: cyc += 4; f = (f & (SF | ZF | PF)) | (a & CF); a = (u8)(a >> 1 | a << 7); f |= a & (XF | YF); break;
		case 0x10: {
			s32 o = (s8)FE();
			if (o == -2) {          /* djnz to itself: a pure delay */
				s32 k = b ? b : 256;
				if (z.irq) {            /* must stay interruptible */
					b = (u8)(k - 1);
					if (b) { pc = (u16)(pc - 2); cyc += 13; } else cyc += 8;
				} else if (cyc + (k - 1) * 13 >= target) {
					s32 j = (target - cyc + 12) / 13;
					if (j >= k) j = k - 1;
					if (j < 1) { if (k == 1) { b = 0; cyc += 8; break; } j = 1; }
					b = k - j; cyc += j * 13; pc = (u16)(pc - 2);
				} else {
					cyc += (k - 1) * 13 + 8;
					b = 0;
				}
				break;
			}
			b = (u8)(b - 1);
			if (b) { pc = (u16)(pc + o); cyc += 13; } else cyc += 8;
		} break;
		case 0x11: cyc += 10; { u32 t = FE16(); SETDE(t); } break;
		case 0x12: cyc += 7; WR(DE, a); break;
		case 0x13: cyc += 6; SETDE(DE + 1); break;
		case 0x14: cyc += 4; INC8(d); break;
		case 0x15: cyc += 4; DEC8(d); break;
		case 0x16: cyc += 7; d = FE(); break;
		case 0x17: cyc += 4; { u32 t = a >> 7; a = (u8)(a << 1 | (f & CF)); f = (f & (SF | ZF | PF)) | t | (a & (XF | YF)); } break;
		case 0x18: { s32 o = (s8)FE(); pc = (u16)(pc + o); cyc += 12; if (o == -2) cyc = target > cyc ? target : cyc; } break;
		case 0x19: cyc += 11; { u32 t = ADD16(HL, DE); SETHL(t); } break;
		case 0x1A: cyc += 7; a = RD(DE); break;
		case 0x1B: cyc += 6; SETDE(DE - 1); break;
		case 0x1C: cyc += 4; INC8(e); break;
		case 0x1D: cyc += 4; DEC8(e); break;
		case 0x1E: cyc += 7; e = FE(); break;
		case 0x1F: cyc += 4; { u32 t = a & 1; a = a >> 1 | (f & CF) << 7; f = (f & (SF | ZF | PF)) | t | (a & (XF | YF)); } break;
		case 0x20: JR(!(f & ZF)); break;
		case 0x21: cyc += 10; { u32 t = FE16(); SETHL(t); } break;
		case 0x22: cyc += 16; { u32 t = FE16(); WR16(t, HL); } break;
		case 0x23: cyc += 6; SETHL(HL + 1); break;
		case 0x24: cyc += 4; INC8(h); break;
		case 0x25: cyc += 4; DEC8(h); break;
		case 0x26: cyc += 7; h = FE(); break;
		case 0x27: cyc += 4; {
			u32 t = a, k = 0;
			if ((f & HF) || (a & 15) > 9) k = 6;
			if ((f & CF) || a > 0x99) k |= 0x60;
			a = (u8)(f & NF ? a - k : a + k);
			f = (f & (CF | NF)) | (t > 0x99) | ((t ^ a) & HF) | szp[a];
		} break;
		case 0x28: {
			s32 o = (s8)FE();
			if (f & ZF) {
				pc = (u16)(pc + o); cyc += 12;
				if (o < 0 && !z.irq && !z80_noskip) { s32 k = idle(pc, o, cyc, target); if (k) { cyc += k; if (o == -35) { b = 0; if (z80_ram[0x1FF8]) { h = 0xC0; l = 0; z80_ram[(sp - 1) & 0x1FFF] = 0; z80_ram[(sp - 2) & 0x1FFF] = 0x42; } } } }
			} else cyc += 7;
		} break;
		case 0x29: cyc += 11; { u32 t = ADD16(HL, HL); SETHL(t); } break;
		case 0x2A: cyc += 16; { u32 t = FE16(); t = RD16(t); SETHL(t); } break;
		case 0x2B: cyc += 6; SETHL(HL - 1); break;
		case 0x2C: cyc += 4; INC8(l); break;
		case 0x2D: cyc += 4; DEC8(l); break;
		case 0x2E: cyc += 7; l = FE(); break;
		case 0x2F: cyc += 4; a ^= 0xFF; f = (f & (SF | ZF | PF | CF)) | HF | NF | (a & (XF | YF)); break;
		case 0x30: JR(!(f & CF)); break;
		case 0x31: cyc += 10; sp = FE16(); break;
		case 0x32: cyc += 13; { u32 t = FE16(); WR(t, a); } break;
		case 0x33: cyc += 6; sp = (u16)(sp + 1); break;
		case 0x34: cyc += 11; { u32 t = RD(HL); INC8(t); WR(HL, t); } break;
		case 0x35: cyc += 11; { u32 t = RD(HL); DEC8(t); WR(HL, t); } break;
		case 0x36: cyc += 10; { u32 t = FE(); WR(HL, t); } break;
		case 0x37: cyc += 4; f = (f & (SF | ZF | PF)) | CF | (a & (XF | YF)); break;
		case 0x38: JR(f & CF); break;
		case 0x39: cyc += 11; { u32 t = ADD16(HL, sp); SETHL(t); } break;
		case 0x3A: cyc += 13; { u32 t = FE16(); a = RD(t); } break;
		case 0x3B: cyc += 6; sp = (u16)(sp - 1); break;
		case 0x3C: cyc += 4; INC8(a); break;
		case 0x3D: cyc += 4; DEC8(a); break;
		case 0x3E: cyc += 7; a = FE(); break;
		case 0x3F: cyc += 4; f = (f & (SF | ZF | PF)) | (f & CF ? HF : CF) | (a & (XF | YF)); break;
		LDR(0x40, b) LDR(0x48, c) LDR(0x50, d) LDR(0x58, e) LDR(0x60, h) LDR(0x68, l) LDR(0x78, a)
		case 0x70: cyc += 7; WR(HL, b); break;
		case 0x71: cyc += 7; WR(HL, c); break;
		case 0x72: cyc += 7; WR(HL, d); break;
		case 0x73: cyc += 7; WR(HL, e); break;
		case 0x74: cyc += 7; WR(HL, h); break;
		case 0x75: cyc += 7; WR(HL, l); break;
		case 0x76: cyc += 4; pc = (u16)(pc - 1); z.halt = 1; break;
		case 0x77: cyc += 7; WR(HL, a); break;
		ALU8(0x80, ADD) ALU8(0x88, ADC) ALU8(0x90, FSUB) ALU8(0x98, FSBC) ALU8(0xA0, AND) ALU8(0xA8, XOR) ALU8(0xB0, OR) ALU8(0xB8, FCP)
		case 0xC0: RET(!(f & ZF)); break;
		case 0xC1: cyc += 10; { u32 t = POP(); SETBC(t); } break;
		case 0xC2: {
			u32 t = FE16();
			cyc += 10;
			if (!(f & ZF)) { pc = t; if (t == 0x77 && !z80_noskip) DRUM(drum_s1(&r_, target)); }
		} break;
		case 0xC3: cyc += 10; { u32 t = FE16(); if (t == (u16)(pc - 3) && !z.irq) cyc = target > cyc ? target : cyc; pc = t;
			if (!z80_noskip) { if (t == 0x174) DRUM(drum_s2(&r_, target, sp)); else if (t == 0x23) DRUM(drum_mbm(&r_, target)); } } break;
		case 0xC4: CALL(!(f & ZF)); break;
		case 0xC5: cyc += 11; PUSH(BC); break;
		case 0xC6: cyc += 7; { u32 t = FE(); ADD(t); } break;
		case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF: cyc += 11; PUSH(pc); pc = op & 0x38; break;
		case 0xC8: RET(f & ZF); break;
		case 0xC9: cyc += 10; pc = POP(); break;
		case 0xCA: JP(f & ZF); break;
		case 0xCB: {
			u32 o2 = FE(); u8 ff = f; u32 v;
			switch (o2 & 7) {
			case 0: v = b; break; case 1: v = c; break; case 2: v = d; break; case 3: v = e; break;
			case 4: v = h; break; case 5: v = l; break; case 6: v = RD(HL); break; default: v = a;
			}
			v = cbop(o2, v, &ff); f = ff;
			cyc += 8;
			if ((o2 >> 6) == 1) { if ((o2 & 7) == 6) cyc += 4; break; }
			switch (o2 & 7) {
			case 0: b = v; break; case 1: c = v; break; case 2: d = v; break; case 3: e = v; break;
			case 4: h = v; break; case 5: l = v; break; case 6: cyc += 7; WR(HL, v); break; default: a = v;
			}
		} break;
		case 0xCC: CALL(f & ZF); break;
		case 0xCD: CALL(1); break;
		case 0xCE: cyc += 7; { u32 t = FE(); ADC(t); } break;
		case 0xD0: RET(!(f & CF)); break;
		case 0xD1: cyc += 10; { u32 t = POP(); SETDE(t); } break;
		case 0xD2: JP(!(f & CF)); break;
		case 0xD3: cyc += 11; FE(); break;
		case 0xD4: CALL(!(f & CF)); break;
		case 0xD5: cyc += 11; PUSH(DE); break;
		case 0xD6: cyc += 7; { u32 t = FE(); FSUB(t); } break;
		case 0xD8: RET(f & CF); break;
		case 0xD9: { u32 t;
			t = b; b = z.b2; z.b2 = t; t = c; c = z.c2; z.c2 = t; t = d; d = z.d2; z.d2 = t; t = e; e = z.e2; z.e2 = t;
			t = h; h = z.h2; z.h2 = t; t = l; l = z.l2; z.l2 = t; cyc += 4; } break;
		case 0xDA: JP(f & CF); break;
		case 0xDB: cyc += 11; FE(); a = 0xFF; break;
		case 0xDC: CALL(f & CF); break;
		case 0xDE: cyc += 7; { u32 t = FE(); FSBC(t); } break;
		case 0xE0: RET(!(f & PF)); break;
		case 0xE1: cyc += 10; { u32 t = POP(); SETHL(t); } break;
		case 0xE2: JP(!(f & PF)); break;
		case 0xE3: cyc += 19; { u32 t = RD16(sp); WR16(sp, HL); SETHL(t); } break;
		case 0xE4: CALL(!(f & PF)); break;
		case 0xE5: cyc += 11; PUSH(HL); break;
		case 0xE6: cyc += 7; { u32 t = FE(); AND(t); } break;
		case 0xE8: RET(f & PF); break;
		case 0xE9: cyc += 4; pc = HL; break;
		case 0xEA: JP(f & PF); break;
		case 0xEB: { u32 t = d; d = h; h = t; t = e; e = l; l = t; cyc += 4; } break;
		case 0xEC: CALL(f & PF); break;
		case 0xEE: cyc += 7; { u32 t = FE(); XOR(t); } break;
		case 0xF0: RET(!(f & SF)); break;
		case 0xF1: cyc += 10; { u32 t = POP(); a = t >> 8; f = t & 0xFF; } break;
		case 0xF2: {
			u32 t = FE16();
			cyc += 10;
			if (!(f & SF)) {        /* ld a,(hl); or a; jp p */
				if (t == pc - 5 && z80_ram[t & 0x1FFF] == 0x7E && z80_ram[(t + 1) & 0x1FFF] == 0xB7 && HL < 0x4000 && !z.irq && !z80_noskip) {
					u32 v = z80_ram[HL & 0x1FFF];
					s32 k = target - cyc - 1;
					if (v < 0x80 && k >= 21) { cyc += k - k % 21; a = v; f = szp[v]; }
				}
				pc = t;
			}
		} break;
		case 0xF3: cyc += 4; z.iff1 = z.iff2 = 0; break;
		case 0xF4: CALL(!(f & SF)); break;
		case 0xF5: cyc += 11; PUSH(a << 8 | f); break;
		case 0xF6: cyc += 7; { u32 t = FE(); OR(t); } break;
		case 0xF8: RET(f & SF); break;
		case 0xF9: cyc += 6; sp = HL; break;
		case 0xFA: JP(f & SF); break;
		case 0xFB: cyc += 4; z.iff1 = z.iff2 = 1; z.ei = 1; break;
		case 0xFC: CALL(f & SF); break;
		case 0xFE: cyc += 7; { u32 t = FE(); FCP(t); } break;

		case 0xED: {
			u32 o2 = FE();
			switch (o2) {
			case 0x42: case 0x52: case 0x62: case 0x72: case 0x4A: case 0x5A: case 0x6A: case 0x7A: {
				u32 y = (o2 >> 4 & 3) == 0 ? BC : (o2 >> 4 & 3) == 1 ? DE : (o2 >> 4 & 3) == 2 ? HL : sp, x = HL, r;
				cyc += 15;
				if (o2 & 8) {
					r = x + y + (f & CF);
					f = (r >> 16 & CF) | ((x ^ y ^ r) >> 8 & HF) | ((~(x ^ y) & (x ^ r)) >> 13 & PF);
				} else {
					r = x - y - (f & CF);
					f = (r >> 16 & CF) | NF | ((x ^ y ^ r) >> 8 & HF) | (((x ^ y) & (x ^ r)) >> 13 & PF);
				}
				f |= (r >> 8 & (SF | XF | YF)) | ((u16)r ? 0 : ZF);
				SETHL(r);
			} break;
			case 0x43: cyc += 20; { u32 t = FE16(); WR16(t, BC); } break;
			case 0x53: cyc += 20; { u32 t = FE16(); WR16(t, DE); } break;
			case 0x63: cyc += 20; { u32 t = FE16(); WR16(t, HL); } break;
			case 0x73: cyc += 20; { u32 t = FE16(); WR16(t, sp); } break;
			case 0x4B: cyc += 20; { u32 t = FE16(); t = RD16(t); SETBC(t); } break;
			case 0x5B: cyc += 20; { u32 t = FE16(); t = RD16(t); SETDE(t); } break;
			case 0x6B: cyc += 20; { u32 t = FE16(); t = RD16(t); SETHL(t); } break;
			case 0x7B: cyc += 20; { u32 t = FE16(); sp = RD16(t); } break;
			case 0x44: case 0x4C: case 0x54: case 0x5C: case 0x64: case 0x6C: case 0x74: case 0x7C: { u32 t = a; a = 0; FSUB(t); cyc += 8; } break;
			case 0x45: case 0x55: case 0x5D: case 0x65: case 0x6D: case 0x75: case 0x7D: case 0x4D: cyc += 14; z.iff1 = z.iff2; pc = POP(); break;
			case 0x46: case 0x4E: case 0x66: case 0x6E: cyc += 8; z.im = 0; break;
			case 0x56: case 0x76: cyc += 8; z.im = 1; break;
			case 0x5E: case 0x7E: cyc += 8; z.im = 2; break;
			case 0x47: cyc += 9; z.i = a; break;
			case 0x4F: cyc += 9; z.r = a; break;
			case 0x57: cyc += 9; a = z.i; f = (f & CF) | sz_[a] | (z.iff2 ? PF : 0); break;
			case 0x5F: cyc += 9; a = (u8)(cyc >> 2); f = (f & CF) | sz_[a] | (z.iff2 ? PF : 0); break;
			case 0x67: cyc += 18; { u32 t = RD(HL); WR(HL, (a << 4 | t >> 4) & 0xFF); a = (a & 0xF0) | (t & 15); f = (f & CF) | szp[a]; } break;
			case 0x6F: cyc += 18; { u32 t = RD(HL); WR(HL, (t << 4 | (a & 15)) & 0xFF); a = (a & 0xF0) | t >> 4; f = (f & CF) | szp[a]; } break;
			case 0xA0: case 0xB0: case 0xA8: case 0xB8: {
				u32 hl = HL, de = DE, bc = BC, t, inc = o2 & 8 ? 0xFFFF : 1;
				do {
					t = RD(hl); WR(de, t);
					hl = (u16)(hl + inc); de = (u16)(de + inc); bc = (u16)(bc - 1);
					cyc += bc && (o2 & 0x10) ? 21 : 16;
				} while (bc && (o2 & 0x10) && cyc < target);
				if (bc && (o2 & 0x10)) pc = (u16)(pc - 2);
				t += a;
				f = (f & (SF | ZF | CF)) | (bc ? PF : 0) | (t & XF) | (t << 4 & YF);
				SETHL(hl); SETDE(de); SETBC(bc);
			} break;
			case 0xA1: case 0xB1: case 0xA9: case 0xB9: {
				u32 t = RD(HL), r = (a - t) & 0xFF, bc = (u16)(BC - 1);
				SETHL(HL + (o2 & 8 ? 0xFFFF : 1)); SETBC(bc);
				f = (f & CF) | NF | (sz_[r] & (SF | ZF)) | ((a ^ t ^ r) & HF) | (bc ? PF : 0);
				cyc += 16;
				if (o2 & 0x10 && bc && r) { pc = (u16)(pc - 2); cyc += 5; }
			} break;
			default: cyc += 8;
			}
		} break;

		case 0xDD: case 0xFD: {
			u32 ix = op == 0xDD ? z.ix : z.iy;
			u32 o2 = FE();
#define IXD() (u16)(ix + (s8)FE())
#define ALUX(base, F) case base+4: cyc += 8; F((ix >> 8)); break; case base+5: cyc += 8; F((ix & 0xFF)); break; case base+6: cyc += 19; { u32 q = IXD(); u32 t = RD(q); F(t); } break;
#define LDX(base, R) case base+4: cyc += 8; R = ix >> 8; break; case base+5: cyc += 8; R = ix & 0xFF; break; case base+6: cyc += 19; { u32 q = IXD(); R = RD(q); } break;
			switch (o2) {
			case 0x09: cyc += 15; ix = ADD16(ix, BC); break;
			case 0x19: cyc += 15; ix = ADD16(ix, DE); break;
			case 0x29: cyc += 15; ix = ADD16(ix, ix); break;
			case 0x39: cyc += 15; ix = ADD16(ix, sp); break;
			case 0x21: cyc += 14; ix = FE16(); break;
			case 0x22: cyc += 20; { u32 t = FE16(); WR16(t, ix); } break;
			case 0x2A: cyc += 20; { u32 t = FE16(); ix = RD16(t); } break;
			case 0x23: cyc += 10; ix = (u16)(ix + 1); break;
			case 0x2B: cyc += 10; ix = (u16)(ix - 1); break;
			case 0x24: cyc += 8; { u32 t = ix >> 8; INC8(t); ix = (ix & 0xFF) | t << 8; } break;
			case 0x25: cyc += 8; { u32 t = ix >> 8; DEC8(t); ix = (ix & 0xFF) | t << 8; } break;
			case 0x26: cyc += 11; ix = (ix & 0xFF) | FE() << 8; break;
			case 0x2C: cyc += 8; { u32 t = ix & 0xFF; INC8(t); ix = (ix & 0xFF00) | t; } break;
			case 0x2D: cyc += 8; { u32 t = ix & 0xFF; DEC8(t); ix = (ix & 0xFF00) | t; } break;
			case 0x2E: cyc += 11; ix = (ix & 0xFF00) | FE(); break;
			case 0x34: cyc += 23; { u32 q = IXD(); u32 t = RD(q); INC8(t); WR(q, t); } break;
			case 0x35: cyc += 23; { u32 q = IXD(); u32 t = RD(q); DEC8(t); WR(q, t); } break;
			case 0x36: cyc += 19; { u32 q = IXD(); u32 t = FE(); WR(q, t); } break;
			LDX(0x40, b) LDX(0x48, c) LDX(0x50, d) LDX(0x58, e) LDX(0x78, a)
			case 0x66: cyc += 19; { u32 q = IXD(); h = RD(q); } break;
			case 0x6E: cyc += 19; { u32 q = IXD(); l = RD(q); } break;
			case 0x60: cyc += 8; ix = (ix & 0xFF) | b << 8; break; case 0x61: cyc += 8; ix = (ix & 0xFF) | c << 8; break;
			case 0x62: cyc += 8; ix = (ix & 0xFF) | d << 8; break; case 0x63: cyc += 8; ix = (ix & 0xFF) | e << 8; break;
			case 0x64: cyc += 8; break; case 0x65: cyc += 8; ix = (ix & 0xFF) | (ix & 0xFF) << 8; break;
			case 0x67: cyc += 8; ix = (ix & 0xFF) | a << 8; break;
			case 0x68: cyc += 8; ix = (ix & 0xFF00) | b; break; case 0x69: cyc += 8; ix = (ix & 0xFF00) | c; break;
			case 0x6A: cyc += 8; ix = (ix & 0xFF00) | d; break; case 0x6B: cyc += 8; ix = (ix & 0xFF00) | e; break;
			case 0x6C: cyc += 8; ix = (ix & 0xFF00) | ix >> 8; break; case 0x6D: cyc += 8; break;
			case 0x6F: cyc += 8; ix = (ix & 0xFF00) | a; break;
			case 0x70: cyc += 19; { u32 q = IXD(); WR(q, b); } break;
			case 0x71: cyc += 19; { u32 q = IXD(); WR(q, c); } break;
			case 0x72: cyc += 19; { u32 q = IXD(); WR(q, d); } break;
			case 0x73: cyc += 19; { u32 q = IXD(); WR(q, e); } break;
			case 0x74: cyc += 19; { u32 q = IXD(); WR(q, h); } break;
			case 0x75: cyc += 19; { u32 q = IXD(); WR(q, l); } break;
			case 0x77: cyc += 19; { u32 q = IXD(); WR(q, a); } break;
			ALUX(0x80, ADD) ALUX(0x88, ADC) ALUX(0x90, FSUB) ALUX(0x98, FSBC) ALUX(0xA0, AND) ALUX(0xA8, XOR) ALUX(0xB0, OR) ALUX(0xB8, FCP)
			case 0xE1: cyc += 14; ix = POP(); break;
			case 0xE3: cyc += 23; { u32 t = RD16(sp); WR16(sp, ix); ix = t; } break;
			case 0xE5: cyc += 15; PUSH(ix); break;
			case 0xE9: cyc += 8; pc = ix; break;
			case 0xF9: cyc += 10; sp = ix; break;
			case 0xCB: {
				u32 q = IXD(), o3 = FE(), v = RD(q); u8 ff = f;
				v = cbop(o3, v, &ff); f = ff;
				if ((o3 >> 6) == 1) { cyc += 20; break; }
				cyc += 23; WR(q, v);
				switch (o3 & 7) { case 0: b = v; break; case 1: c = v; break; case 2: d = v; break; case 3: e = v; break; case 4: h = v; break; case 5: l = v; break; case 7: a = v; break; }
			} break;
			default: cyc += 4; pc = (u16)(pc - 1); break;       /* prefix without effect */
			}
			if (op == 0xDD) z.ix = ix; else z.iy = ix;
		} break;
		}
	}
	z.a = a; z.f = f; z.b = b; z.c = c; z.d = d; z.e = e; z.h = h; z.l = l;
	z.pc = pc; z.sp = sp; z.cyc = cyc;
	z80_icount += n;
}

void z80_reset(void)
{
	if (!tab_ok) tables();
	z.pc = 0; z.iff1 = z.iff2 = z.im = z.halt = z.ei = z.irq = 0;
	z.sp = 0xFFFF; z.a = z.f = 0xFF; z.i = z.r = 0;
	z.ix = z.iy = 0xFFFF;
	if (!z.bankp) z.bankp = platform_rom_ptr(0);
}

void z80_sync(s32 t68)
{
	s32 t = TZ(t68);
	if (z.running) { if (z.cyc < t) run(t); }
	else if (z.cyc < t) z.cyc = t;
}

void z80_set_running(u32 r, s32 t68)
{
	z.running = r;
	if (r && z.cyc < TZ(t68)) z.cyc = TZ(t68);
}

void z80_irq(void)
{
	z.irq = 1;
	z.irq_end = z.cyc + 228;
	if (z.irq_end < TZ((s32)224 * LINE_CYC) + 228) z.irq_end = TZ((s32)224 * LINE_CYC) + 228;
}

void z80_rebase(s32 total68)
{
	z.cyc -= TZ(total68);
#ifdef YMLOG
	if (z.irq) host_z80lost(z.pc, z.iff1, z.running);
#endif
	z.irq = 0;
}

u32 z80_pc(void) { return z.pc; }

#ifndef N64
/* forgets everything, for a second run in the same program */
void z80_power_on(void)
{
	memset(&z, 0, sizeof z);
	memset(z80_ram, 0, sizeof z80_ram);
	z80_icount = 0;
}
#endif
