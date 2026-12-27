/* Test builds only: draws the frame in software, straight from the state of the video chip, and counts the
 * pixels where the picture made by the RDP is different. (Also compiled into the PC test build, where it is
 * itself compared with the reference renderer.) */
#if defined(TEST) || !defined(N64)
#include "../types.h"
#include "../vdp.h"
#include <string.h>

static u8 la[352], lb[352], lt[352], ls[512];
u32 check_x, check_y;                   /* first difference */

/* one line of a table of cells; h4: the row wraps after 0x1000 entries */
static void cells(u8 *o, u32 nt, u32 w, u32 sx, u32 y, u32 im2, u32 W)
{
	u32 sh = im2 ? 4 : 3, row = (y >> sh) * w, fy = y & ((1 << sh) - 1), c = sx >> 3;
	u8 *d = o + 16 - (sx & 7), *e = o + 16 + W;
	for (; d < e; d += 8, c++) {
		const u8 *p = vdp_vram + ((nt + ((row + (c & (w - 1))) & 0xFFF) * 2) & 0xFFFF);
		u32 n = p[0] << 8 | p[1], f = n & 0x1000 ? (1 << sh) - 1 - fy : fy;
		const u8 *q = vdp_vram + (((im2 ? (n & 0x3FF) << 6 : (n & 0x7FF) << 5) + f * 4) & 0xFFFF);
		u32 a = (n >> 13 & 3) << 4 | (n >> 15) << 6;
		if (n & 0x800) for (u32 i = 0; i < 4; i++) { u32 v = q[3 - i]; d[i * 2] = a | (v & 15); d[i * 2 + 1] = a | v >> 4; }
		else for (u32 i = 0; i < 4; i++) { u32 v = q[i]; d[i * 2] = a | v >> 4; d[i * 2 + 1] = a | (v & 15); }
	}
}

static void sprites(const struct vdp_seg *s, u32 ly, u32 im2, u32 W)
{
	const u8 *sat = s->sat ? s->sat : vdp_vram + vdp_sat(s->reg);
	u32 maxs = W == 320 ? 80 : 64, maxl = W == 320 ? 20 : 16, n = 0, px = 0, link = 0;
	int masked = 0, seen = 0;
	memset(ls, 0, W);
#define SW(o) (sat[o] << 8 | sat[(o) + 1])
	for (u32 cnt = 0; cnt < maxs; cnt++) {
		u32 a = link * 8;
		int row = (int)ly - ((int)(SW(a) & (im2 ? 0x3FF : 0x1FF)) - (128 << im2));
		u32 sz = sat[a + 2], w = (sz >> 2 & 3) + 1, h = (sz & 3) + 1, hh = h * 8 << im2;
		if (row >= 0 && row < (int)hh) {
			if (++n > maxl) return;
			u32 e = SW(a + 4); int sx = SW(a + 6) & 0x1FF;
			if (!sx && seen) masked = 1;
			if (sx) seen = 1;
			if (e & 0x1000) row = hh - 1 - row;
			u32 at = (e >> 13 & 3) << 4 | (e >> 15) << 6 | 0x80;
			for (u32 c = 0; c < w * 8; c++) {
				if (px++ >= W) return;
				int X = sx - 128 + (int)c;
				if (masked || X < 0 || X >= (int)W || ls[X]) continue;
				u32 cx = e & 0x800 ? w * 8 - 1 - c : c;
				u32 t = (im2 ? (e & 0x3FF) << 6 : (e & 0x7FF) << 5) + (cx >> 3) * (h * (32 << im2)) + row * 4 + ((cx & 7) >> 1);
				u32 v = vdp_vram[t & 0xFFFF]; v = cx & 1 ? v & 15 : v >> 4;
				if (v) ls[X] = v | at;
			}
		}
		link = sat[a + 3] & 0x7F;
		if (!link || link >= maxs) return;
	}
}

static u32 c5(u32 v, u32 mode)          /* 0-7 to five bits, as the reference renderer rounds it */
{
	v *= 2;
	if (mode == 1) v >>= 1;
	if (mode == 2) v = (v >> 1) + 7;
	return (v * 255 / 14 * 31 + 127) / 255;
}
static u32 colour(u32 c, u32 mode) { return c5(c >> 1 & 7, mode) << 11 | c5(c >> 5 & 7, mode) << 6 | c5(c >> 9 & 7, mode) << 1; }

static int far(u32 a, u32 b)            /* more than one step apart in some channel */
{
	int r = (int)(a >> 11 & 31) - (int)(b >> 11 & 31), g = (int)(a >> 6 & 31) - (int)(b >> 6 & 31), l = (int)(a >> 1 & 31) - (int)(b >> 1 & 31);
	return r > 1 || r < -1 || g > 1 || g < -1 || l > 1 || l < -1;
}

/* fb: 320 pixels a line, 16 bit; line 0 of the picture is line yofs. Returns the number of wrong pixels, or -1 for the
 * double resolution mode, which the N64 build blends on purpose. */
int check_picture(const u16 *fb, u32 yofs)
{
	int bad = 0;
	for (u32 si = 0; si < vdp.nseg; si++) {
		const struct vdp_seg *s = &vdp_seg[si];
		const u8 *reg = s->reg;
		if ((reg[12] & 6) == 6) return -1;
		u32 W = reg[12] & 1 ? 320 : 256, sh = reg[12] & 8;
		static const u16 dim[4] = {32, 64, 64, 128};
		u32 w = dim[reg[16] & 3], h = dim[reg[16] >> 4 & 3], hm = h * 8 - 1, wm = w * 8 - 1;
		u16 pal[3][64];
		for (u32 i = 0; i < 64; i++) for (u32 m = 0; m < (sh ? 3 : 1); m++) pal[m][i] = colour(s->cram[i], m);
		for (u32 y = s->y0; y < s->y1 && y < 224; y++) {
			const u16 *f = fb + (y + yofs) * 320;
			u32 bgc = reg[7] & 63, bg = pal[0][bgc];
			if (!(reg[1] & 0x40)) {
				for (u32 x = 0; x < W; x++) if (far(f[x], bg)) { if (!bad++) { check_x = x; check_y = y; } }
				continue;
			}
			u32 hs = (reg[13] & 0x3F) << 10;
			switch (reg[11] & 3) { case 1: hs += (y & 7) * 4; break; case 2: hs += (y & ~7) * 4; break; case 3: hs += y * 4; }
			const u8 *hp = vdp_vram + (hs & 0xFFFF);
			u32 ha = hp[0] << 8 | hp[1], hb = hp[2] << 8 | hp[3], nta = (reg[2] & 0x38) << 10, ntb = (reg[4] & 7) << 13;
			if (reg[11] & 4) {
				for (u32 c = 0; c < W / 16; c++) {
					cells(lt, nta, w, -ha & wm, (y + s->vsram[c * 2]) & hm, 0, W); memcpy(la + 16 + c * 16, lt + 16 + c * 16, 16);
					cells(lt, ntb, w, -hb & wm, (y + s->vsram[c * 2 + 1]) & hm, 0, W); memcpy(lb + 16 + c * 16, lt + 16 + c * 16, 16);
				}
			} else {
				cells(la, nta, w, -ha & wm, (y + s->vsram[0]) & hm, 0, W);
				cells(lb, ntb, w, -hb & wm, (y + s->vsram[1]) & hm, 0, W);
			}
			u32 wx0 = 0, wx1 = 0, wy = (reg[18] & 31) * 8;
			if (reg[18] & 0x80 ? y >= wy : y < wy) wx1 = W;
			else { u32 wx = (reg[17] & 31) * 16; if (reg[17] & 0x80) { wx0 = wx; wx1 = W; } else wx1 = wx; if (wx1 > W) wx1 = W; }
			if (wx0 < wx1) { cells(lt, (reg[3] & (W == 320 ? 0x3C : 0x3E)) << 10, W == 320 ? 64 : 32, 0, y, 0, W); memcpy(la + 16 + wx0, lt + 16 + wx0, wx1 - wx0); }
			sprites(s, y, 0, W);
			for (u32 x = 0; x < W; x++) {
				u32 A = la[16 + x], B = lb[16 + x], S = ls[x], m = 0, spr = 0;
				u32 hq = A & 0x40 && A & 15 ? A : B & 0x40 && B & 15 ? B : 0;
				u32 q = hq ? hq : A & 15 ? A : B & 15 ? B : bgc, c = q;          /* what the planes show */
				if (S && (S & 0x40 || !hq)) { c = S; spr = 1; }
				if (sh) {
					m = (A | B) & 0x40 ? 0 : 1;
					if (spr) {
						u32 k = S & 0x3F;
						if (k == 0x3F) { c = q; m = 1; }
						else if (k == 0x3E) { c = q; m = m ? 0 : 2; }
						else if ((k & 15) == 14 || S & 0x40) m = 0;
					}
				}
				u32 v = reg[0] & 0x20 && x < 8 ? bg : pal[m][c & 63];
				if (((f[x] ^ v) & 0xFFFE) && far(f[x], v)) { if (!bad++) { check_x = x; check_y = y; } }
			}
		}
	}
	return bad;
}
#endif
