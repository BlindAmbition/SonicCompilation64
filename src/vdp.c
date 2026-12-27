#include "m68k_rt.h"
#include "machine.h"
#include "vdp.h"

struct vdp_state vdp;
u8 vdp_vram[0x10000] __attribute__((aligned(64)));
u32 vdp_dirty[64];
struct vdp_seg vdp_seg[VDP_MAXSEG];

#define VW(a) (*(u16 *)(vdp_vram + (a)))
#ifdef N64
#define BE16(x) (x)
#else
#define BE16(x) __builtin_bswap16(x)
#endif

static void seg_save(u32 y0, u32 y1)
{
	if (vdp.nseg >= VDP_MAXSEG) return;
	struct vdp_seg *s = &vdp_seg[vdp.nseg++];
	s->y0 = y0; s->y1 = y1; s->sat = 0;
	for (int i = 0; i < 24; i++) s->reg[i] = vdp.reg[i];
	for (int i = 0; i < 64; i++) s->cram[i] = vdp.cram[i];
	for (int i = 0; i < 40; i++) s->vsram[i] = vdp.vsram[i];
}

/* something visible is about to change: split the frame if the beam is on screen */
static void touch(void)
{
	if (!vdp.active) return;
	u32 y = machine_line() + 1;
	if (y > vdp_lines()) y = vdp_lines();
	if (y > vdp.seg_y) {
		seg_save(vdp.seg_y, y);
		vdp.seg_y = y;
	}
}

/* the sprite table is replaced while the beam is on screen (split screen):
 * keep the old one for the lines above */
#define NSAT 4
static u8 satpool[NSAT][640] __attribute__((aligned(16)));
static u32 nsat;

static void __attribute__((noinline)) touch_sat_(void)
{
	u32 i;
	touch();
	for (i = 0; i < vdp.nseg; i++) if (!vdp_seg[i].sat) break;
	if (i == vdp.nseg || nsat == NSAT) return;
	u32 *d = (u32 *)satpool[nsat], *q = (u32 *)(vdp_vram + vdp_sat(vdp_seg[i].reg));
	for (int k = 0; k < 160; k++) d[k] = q[k];
	for (; i < vdp.nseg; i++) if (!vdp_seg[i].sat) vdp_seg[i].sat = satpool[nsat];
	nsat++;
}
static inline void touch_vram(u32 a, u32 len)
{
	if (vdp.active) {
		u32 s = vdp_sat(vdp.reg);
		if (a < s + 640 && a + len > s) touch_sat_();
	}
}

void vdp_frame_begin(void)
{
	nsat = 0;
	vdp.nseg = 0;
	vdp.seg_y = 0;
	vdp.active = 1;
}

void vdp_frame_close(void)
{
	if (vdp.seg_y < vdp_lines()) seg_save(vdp.seg_y, vdp_lines());
	vdp.active = 0;
}

void vdp_reset(void)
{
	for (int i = 0; i < 32; i++) vdp.reg[i] = 0;
	vdp.reg[1] = 4;
	vdp.reg[15] = 2;
	for (int i = 0; i < 64; i++) vdp.cram[i] = 0;
	for (int i = 0; i < 40; i++) vdp.vsram[i] = 0;
	for (int i = 0; i < 0x10000 / 4; i++) ((u32 *)vdp_vram)[i] = 0;
	for (int i = 0; i < 64; i++) vdp_dirty[i] = ~0u;
	vdp.addr = vdp.code = vdp.pending = vdp.fill = vdp.status = 0;
}

u32 vdp_status(void)
{
	u32 s = 0x3400;
	vdp.pending = 0;
	if (!vdp.active || !(vdp.reg[1] & 0x40)) s |= 8;
	if (machine_vint_pending()) s |= 0x80;
	if (machine_hblank()) s |= 4;
	s |= 0x200 | machine_pal();
	return s;
}

u32 vdp_hv(void)
{
	u32 v = machine_line(), h = machine_hpos();
	if (machine_pal()) { if (v > 0x102) v -= 0x39; } else if (v > 0xEA) v -= 6;
	return (v & 0xFF) << 8 | (h & 0xFF);
}

static inline void vram_w(u32 a, u32 v)
{
	a &= 0xFFFF;
	if (a & 1) v = (v >> 8 | v << 8) & 0xFFFF;
	VW(a & 0xFFFE) = BE16(v);
	vdp_dirty[a >> 10] |= 1u << (a >> 5 & 31);
}

static void vram_b(u32 a, u32 v)
{
	a &= 0xFFFF;
	vdp_vram[a] = v;
	vdp_dirty[a >> 10] |= 1u << (a >> 5 & 31);
}

static void store(u32 v)
{
	u32 a = vdp.addr;
	switch (vdp.code & 15) {
	case 1: touch_vram(a, 2); vram_w(a, v); break;
	case 3: a = a >> 1 & 63; v &= 0xEEE; if (vdp.cram[a] != v) { touch(); vdp.cram[a] = v; } break;
	case 5: a = a >> 1 & 63; v &= 0x7FF; if (a < 40 && vdp.vsram[a] != v) { touch(); vdp.vsram[a] = v; } break;
	}
	vdp.addr = (vdp.addr + vdp.reg[15]) & 0xFFFF;
}

/* DMA from the 68000 bus */
static void dma_68k(void)
{
	u32 len = vdp.reg[19] | vdp.reg[20] << 8;
	u32 src = (vdp.reg[21] | vdp.reg[22] << 8 | (vdp.reg[23] & 0x7F) << 16) << 1;
	u32 inc = vdp.reg[15];
	if (!len) len = 0x10000;
	u32 n = len;
	u32 bank = src & 0xFE0000;
	int io = src >= 0x400000 && src < 0xE00000;
	if (io) { machine_dma(len, vdp.code & 15); goto out; }
	if ((vdp.code & 15) == 1 && inc == 2 && !(vdp.addr & 1)) {
		u32 a = vdp.addr;
		while (n) {
			/* run to the end of the VRAM or of the 128K source window */
			u32 k = (0x10000 - a) >> 1, k2 = (0x20000 - (src & 0x1FFFF)) >> 1;
			if (k > n) k = n;
			if (k > k2) k = k2;
			touch_vram(a, k * 2);
			for (u32 p = a >> 5; p <= (a + k * 2 - 1) >> 5; p++) vdp_dirty[p >> 5] |= 1u << (p & 31);
#ifdef N64
			u32 s = src >= 0xE00000 ? 0xFFFF0000 | (src & 0xFFFF) : src;
			u16 *d = &VW(a);
			u32 c = k;
			if (!((s ^ a) & 2)) {
				if (s & 2) { *d++ = rw(s); s += 2; c--; }
				u32 *d4 = (u32 *)d;
				while (c >= 8) {
					u32 v0 = rl4(s), v1 = rl4(s + 4), v2 = rl4(s + 8), v3 = rl4(s + 12);
					d4[0] = v0; d4[1] = v1; d4[2] = v2; d4[3] = v3;
					d4 += 4; s += 16; c -= 8;
				}
				d = (u16 *)d4;
			}
			while (c--) { *d++ = rw(s); s += 2; }
#else
			for (u32 i = 0; i < k; i++) VW(a + i * 2) = BE16(rw(src + i * 2));
#endif
			a = (a + k * 2) & 0xFFFF;
			src = bank | ((src + k * 2) & 0x1FFFF);
			n -= k;
		}
		vdp.addr = a;
	} else {
		while (n--) {
			store(rw(src >= 0xE00000 ? 0xFFFF0000 | (src & 0xFFFF) : src));
			src = bank | ((src + 2) & 0x1FFFF);
		}
	}
	machine_dma(len, vdp.code & 15);
out:
	src >>= 1;
	vdp.reg[21] = src; vdp.reg[22] = src >> 8;
	vdp.reg[19] = vdp.reg[20] = 0;
}

static void dma_copy(void)
{
	u32 len = vdp.reg[19] | vdp.reg[20] << 8;
	u32 src = vdp.reg[21] | vdp.reg[22] << 8;
	if (!len) len = 0x10000;
	while (len--) {
		vram_b(vdp.addr, vdp_vram[src & 0xFFFF]);
		src++;
		vdp.addr = (vdp.addr + vdp.reg[15]) & 0xFFFF;
	}
	vdp.reg[21] = src; vdp.reg[22] = src >> 8;
	vdp.reg[19] = vdp.reg[20] = 0;
}

static void reg_w(u32 r, u32 v)
{
	if (r >= 24 || vdp.reg[r] == v) return;
	/* registers that do not influence the picture never split it */
	if (r != 15 && r != 10 && r < 19) touch();
	u32 old = vdp.reg[r];
	vdp.reg[r] = v;
	if (r == 0 && (v & ~old & 0x10)) machine_hint_changed();
	if (r == 1 && (v & ~old & 0x20)) machine_irq_poke();
	if (r == 10) machine_hint_changed();
}

void vdp_ctrl_w(u32 v)
{
	v &= 0xFFFF;
	if (!vdp.pending) {
		if ((v & 0xC000) == 0x8000) { reg_w(v >> 8 & 31, v & 0xFF); return; }
		vdp.addr = (vdp.addr & 0xC000) | (v & 0x3FFF);
		vdp.code = (vdp.code & 0x3C) | v >> 14;
		vdp.pending = 1;
		return;
	}
	vdp.pending = 0;
	vdp.addr = (vdp.addr & 0x3FFF) | (v & 3) << 14;
	vdp.code = (vdp.code & 3) | (v >> 2 & 0x3C);
	if (vdp.code & 0x20 && vdp.reg[1] & 0x10) {
		switch (vdp.reg[23] >> 6) {
		case 2: vdp.fill = 1; break;
		case 3: dma_copy(); break;
		default: dma_68k();
		}
	}
}

void vdp_data_w(u32 v)
{
	v &= 0xFFFF;
	vdp.pending = 0;
	if (vdp.fill) {
		u32 len = vdp.reg[19] | vdp.reg[20] << 8;
		if (!len) len = 0x10000;
		vdp.fill = 0;
		if ((vdp.code & 15) == 1) {
			u32 a = vdp.addr, inc = vdp.reg[15], b = v >> 8;
			vram_w(a, v);
			while (len--) { vram_b(a ^ 1, b); a = (a + inc) & 0xFFFF; }
			vdp.addr = a;
		} else {
			while (len--) store(v);
		}
		vdp.reg[19] = vdp.reg[20] = 0;
		return;
	}
	store(v);
}

u32 vdp_data_r(void)
{
	u32 a = vdp.addr, v = 0;
	vdp.pending = 0;
	switch (vdp.code & 15) {
	case 0: v = BE16(VW(a & 0xFFFE)); break;
	case 8: v = vdp.cram[a >> 1 & 63]; break;
	case 4: a = a >> 1 & 63; v = a < 40 ? vdp.vsram[a] : 0; break;
	}
	vdp.addr = (vdp.addr + vdp.reg[15]) & 0xFFFF;
	return v;
}
