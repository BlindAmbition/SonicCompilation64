/* Line-accurate software VDP renderer for the PC test build. */
#include "../src/types.h"
#include "../src/vdp.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static u16 be16(u32 a) { a &= 0xFFFE; return vdp_vram[a] << 8 | vdp_vram[a + 1]; }

static u32 rgb(u16 c, int mode)         /* mode 0 normal 1 shadow 2 highlight */
{
	int r = c >> 1 & 7, g = c >> 5 & 7, b = c >> 9 & 7;
	r = r * 2; g = g * 2; b = b * 2;
	if (mode == 1) { r >>= 1; g >>= 1; b >>= 1; }
	if (mode == 2) { r = (r >> 1) + 7; g = (g >> 1) + 7; b = (b >> 1) + 7; }
#define C8(x) ((x) * 255 / 14)
	return C8(r) << 16 | C8(g) << 8 | C8(b);
}

/* one pixel of a plane: returns pal<<4|col | prio<<6 */
static u32 plane_px(const u8 *reg, u32 nt, u32 x, u32 y, int im2)
{
	static const u16 dim[4] = {32, 64, 64, 128};
	u32 w = dim[reg[16] & 3], h = dim[reg[16] >> 4 & 3];
	u32 th = im2 ? 16 : 8;
	x &= w * 8 - 1; y &= h * th - 1;
	u16 e = be16(nt + ((y / th * w + (x >> 3)) & 0xFFF) * 2);
	u32 fx = x & 7, fy = y & (th - 1);
	if (e & 0x800) fx ^= 7;
	if (e & 0x1000) fy ^= th - 1;
	u32 a = (im2 ? (e & 0x3FF) << 6 : (e & 0x7FF) << 5) + fy * 4 + (fx >> 1);
	u32 c = vdp_vram[a & 0xFFFF]; c = fx & 1 ? c & 15 : c >> 4;
	return c | (e >> 13 & 3) << 4 | (e >> 15) << 6;
}

static u32 win_px(const u8 *reg, u32 x, u32 y, int im2)
{
	u32 h40 = reg[12] & 1, w = h40 ? 64 : 32, nt = (reg[3] & (h40 ? 0x3C : 0x3E)) << 10, th = im2 ? 16 : 8;
	u16 e = be16(nt + (y / th * w + (x >> 3)) * 2);
	u32 fx = x & 7, fy = y & (th - 1);
	if (e & 0x800) fx ^= 7;
	if (e & 0x1000) fy ^= th - 1;
	u32 a = (im2 ? (e & 0x3FF) << 6 : (e & 0x7FF) << 5) + fy * 4 + (fx >> 1);
	u32 c = vdp_vram[a & 0xFFFF]; c = fx & 1 ? c & 15 : c >> 4;
	return c | (e >> 13 & 3) << 4 | (e >> 15) << 6;
}

int shs[8];
int soft_h; int priostat[2];
int soft_w;
/* out: 320 x 480 max */
void render_soft(u32 *out)
{
	int im2 = 0, lines = vdp_lines();
	if (vdp.nseg) im2 = (vdp_seg[0].reg[12] & 6) == 6;
	soft_h = lines << im2;
	soft_w = 320;
	for (u32 si = 0; si < vdp.nseg; si++) {
		struct vdp_seg *s = &vdp_seg[si];
		const u8 *reg = s->reg;
		int h40 = reg[12] & 1, W = h40 ? 320 : 256, xo = (320 - W) / 2, sh = reg[12] & 8;
		for (int ly = s->y0 << im2; ly < s->y1 << im2; ly++) {
			int y = ly >> im2;
			u32 *o = out + ly * 320;
			u32 bg = rgb(s->cram[reg[7] & 63], 0);
			for (int x = 0; x < 320; x++) o[x] = h40 ? bg : 0;
			if (!(reg[1] & 0x40)) { for (int x = 0; x < W; x++) o[xo + x] = bg; continue; }
			/* scroll */
			u32 hs = (reg[13] & 0x3F) << 10;
			switch (reg[11] & 3) { case 0: break; case 1: hs += (y & 7) * 4; break; case 2: hs += (y & ~7) * 4; break; case 3: hs += y * 4; }
			int ha = be16(hs) & 0x3FF, hb = be16(hs + 2) & 0x3FF;
			u32 nta = (reg[2] & 0x38) << 10, ntb = (reg[4] & 7) << 13;
			/* window */
			int wx0 = 0, wx1 = 0, wy = (reg[18] & 31) * 8, full = reg[18] & 0x80 ? y >= wy : y < wy;
			if (full) { wx0 = 0; wx1 = W; }
			else { int wx = (reg[17] & 31) * 16; if (reg[17] & 0x80) { wx0 = wx; wx1 = W; } else { wx0 = 0; wx1 = wx; } if (wx1 > W) wx1 = W; }
			/* sprites */
			static u8 sp[512]; memset(sp, 0, sizeof sp);
			static u8 hit[512]; memset(hit, 0, sizeof hit);
			static u8 spH[512], spL[512]; memset(spH, 0, sizeof spH); memset(spL, 0, sizeof spL);
			const u8 *sat = s->sat ? s->sat : vdp_vram + vdp_sat(reg);
#define SW(o) (sat[o] << 8 | sat[(o) + 1])
			int maxs = h40 ? 80 : 64, maxl = h40 ? 20 : 16, maxp = W, n = 0, link = 0, cnt = 0, px = 0, masked = 0, seen = 0;
			while (cnt < maxs) {
				u32 a = link * 8;
				int sy = (SW(a) & (im2 ? 0x3FF : 0x1FF)) - (128 << im2), sz = sat[a + 2], w = (sz >> 2 & 3) + 1, h = (sz & 3) + 1;
				int hh = h * 8 << im2;
				if (ly >= sy && ly < sy + hh) {
					if (++n > maxl) break;
					u16 e = SW(a + 4); int sx = SW(a + 6) & 0x1FF;
					if (sx == 0 && seen) masked = 1;
					if (sx) seen = 1;
					int row = ly - sy; if (e & 0x1000) row = hh - 1 - row;
					for (int c = 0; c < w * 8; c++) {
						if (px++ >= maxp) { masked = 2; break; }
						if (masked) continue;
						int X = sx - 128 + c; if (X < 0 || X >= W) continue;
						int cx = e & 0x800 ? w * 8 - 1 - c : c;
						u32 t = (im2 ? (e & 0x3FF) << 6 : (e & 0x7FF) << 5) + (cx >> 3) * (h * (32 << im2)) + row * 4 + ((cx & 7) >> 1);
						u32 v = vdp_vram[t & 0xFFFF]; v = cx & 1 ? v & 15 : v >> 4;
						if (v && e & 0x8000 && !spH[X]) spH[X] = v | (e >> 13 & 3) << 4 | 0x40;
						if (v && !(e & 0x8000) && !spL[X]) spL[X] = v | (e >> 13 & 3) << 4;
						if (v && !hit[X]) { hit[X] = 1; sp[X] = v | (e >> 13 & 3) << 4 | (e >> 15) << 6; }
					}
					if (masked == 2) break;
				}
				link = sat[a + 3] & 0x7F;
				cnt++;
				if (!link || link >= maxs) break;
			}
			for (int x = 0; x < W; x++) {
				int va, vb;
				if (reg[11] & 4) { int col = x >> 4; va = s->vsram[(col * 2) % 40]; vb = s->vsram[(col * 2 + 1) % 40]; }
				else { va = s->vsram[0]; vb = s->vsram[1]; }
				u32 A, B = plane_px(reg, ntb, x - hb, ly + vb, im2);
				if (x >= wx0 && x < wx1) A = win_px(reg, x, ly, im2);
				else A = plane_px(reg, nta, x - ha, ly + va, im2);
				u32 S = sp[x];
				if (reg[0] & 0x20 && x < 8) { o[xo + x] = bg; continue; }
				u32 pick = 0x100; int shade = 0;
				int sprt = 0;
				if (S && S & 0x40) pick = S, sprt = 1;
				else if (A & 0x40 && A & 15) pick = A;
				else if (B & 0x40 && B & 15) pick = B;
				else if (S) pick = S, sprt = 1;
				else if (A & 15) pick = A;
				else if (B & 15) pick = B;
				if (sh) {
					extern int shs[8]; shs[0]++; if (A & 0x40 || B & 0x40) shs[1]++; if (sprt) { shs[2]++; if ((pick & 0x3F) == 0x3E) shs[3]++; if ((pick & 0x3F) == 0x3F) shs[4]++; if ((pick & 15) == 14 && (pick & 0x30) != 0x30) shs[5]++; if (!(pick & 0x40)) shs[6]++; } if ((A & 0x40) != (B & 0x40)) shs[7]++;
					shade = (A & 0x40 || B & 0x40) ? 0 : 1;
					if (sprt) {
						u32 c = pick & 0x3F;
						if (c == 0x3E || c == 0x3F) {
							u32 q = 0x100;
							if (A & 0x40 && A & 15) q = A; else if (B & 0x40 && B & 15) q = B; else if (A & 15) q = A; else if (B & 15) q = B;
							if (c == 0x3F) shade = 1; else shade = shade ? 0 : 2;
							pick = q;
						} else if ((c & 15) == 14 || pick & 0x40) shade = 0;
					}
				}
				u32 ci = pick == 0x100 ? reg[7] & 63 : pick & 63;
				if (spH[x] && spL[x] && S && !(S & 0x40)) { extern int priostat[2]; priostat[0]++; if (s->cram[ci] != s->cram[spH[x] & 63]) priostat[1]++; }   /* PRIOSTAT: a low sprite in front of a high one */
				{ static int dx = -2, dy; if (dx == -2) { const char *e = getenv("PXDBG"); dx = -1; if (e) sscanf(e, "%d,%d", &dx, &dy); } if (x == dx && y == dy) fprintf(stderr, "px %d,%d A %02X B %02X S %02X pick %X shade %d ci %X cram %04X\n", x, y, A, B, S, pick, shade, ci, s->cram[ci]); }
				o[xo + x] = rgb(s->cram[ci], shade);
			}
		}
	}
}
