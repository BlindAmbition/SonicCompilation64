/* VDP picture on the N64 graphics chip.
 *
 * Each scroll plane is kept as an 8 bit texture in RDRAM (priority, palette
 * line and colour in every byte). Only cells whose name table entry or
 * pattern changed are redrawn by the CPU. The RDP then puts the frame
 * together from horizontal strips of the planes and from sprites, using the
 * palette lookup of the texture unit: loading a palette in which one priority
 * is transparent separates the layers without a second copy of the data.
 *
 * Order of layers: B low (with the backdrop), A low, sprites low, B high,
 * A high, sprites high. Lines with a different palette or VDP setup are
 * drawn as separate bands. */
#include <libdragon.h>
#include "../types.h"
#include "../vdp.h"
#include "render.h"

#define YOFS 8                          /* 224 lines centred in 240 */
#define UNC(p) ((void *)((u32)(p) | 0x20000000))
#define PHYS(p) ((u32)(p) & 0x1FFFFFFF)

/* ------------------------------------------------------------ plane textures
 * A pool of 512 x 256 textures. A plane that is taller or wider than that
 * takes two of them, one after the other. The planes of the split screen mode
 * are stored modulo the texture size instead, which is enough because only the
 * part in view is kept up to date. */
#define NTEX 4
#define TW 512
struct ptex {
	u32 id;                         /* name table address and flavour */
	u32 nt, w, h, im2;              /* in cells; im2: 8x16 cells */
	u32 wide;                       /* 128 cells: the right half is in the second texture */
	u32 rows;                       /* rows the texture holds (power of two) */
	u32 used;                       /* frame of last use */
	u64 dirty;                      /* name table rows that were written */
	u32 stamp[64];
	u16 c0[64], cn[64];             /* columns known to be good */
	u8 prio[64];                    /* bit 0: high priority cells in view, bit 1: low priority ones */
	u8 *tex;
	u32 *key;
};
static u8 tex_mem[NTEX][TW * 256] __attribute__((aligned(64)));
static u32 key_mem[NTEX][32 * 64];
static struct ptex ptex[NTEX];
static u16 patver[0x800];
static u32 patused[64];
static u32 epoch = 1, frame_no;

u32 render_cells;                       /* statistics */

static inline u64 spread(u32 w)
{
	u64 x = w;
	x = (x | x << 16) & 0x0000FFFF0000FFFFull;
	x = (x | x << 8) & 0x00FF00FF00FF00FFull;
	x = (x | x << 4) & 0x0F0F0F0F0F0F0F0Full;
	return x;
}
static inline u32 nibrev(u32 w)
{
	w = w >> 16 | w << 16;
	w = (w >> 8 & 0x00FF00FF) | (w & 0x00FF00FF) << 8;
	return (w >> 4 & 0x0F0F0F0F) | (w & 0x0F0F0F0F) << 4;
}

static void draw_cell(u64 *d, u32 pitch8, u32 e, u32 im2)
{
	u64 at = (u64)((e >> 9) & 0x70) * 0x0101010101010101ull;
	u32 n = im2 ? 16 : 8;
	const u32 *s = (const u32 *)(vdp_vram + (im2 ? (e & 0x3FF) << 6 : (e & 0x7FF) << 5));
	s32 st = 1;
	if (e & 0x1000) { s += n - 1; st = -1; }
	if (e & 0x800) do { *d = spread(nibrev(*s)) | at; s += st; d += pitch8; } while (--n);
	else do { *d = spread(*s) | at; s += st; d += pitch8; } while (--n);
}

static void scan_row(struct ptex *t, u32 r, u32 c0, u32 n)
{
	u32 w = t->w, im2 = t->im2, pr = 0, tr = r & (t->rows - 1), wide = t->wide;
	const u16 *nt = (const u16 *)(vdp_vram + ((t->nt + r * w * 2) & 0xFFFF));
	u32 *k = t->key + tr * 64;
	u64 *d = UNC(t->tex + tr * (im2 ? 16 : 8) * TW);
	for (u32 i = 0; i < n; i++) {
		u32 c = (c0 + i) & (w - 1), x = c & 63, e = nt[c], v;
		if (im2) v = patver[(e & 0x3FF) * 2] + patver[(e & 0x3FF) * 2 + 1]; else v = patver[e & 0x7FF];
		v = v << 16 | e;
		pr |= e & 0x8000 ? 1 : 2;
		u32 far = wide && c > 63;
		if (k[x + (far ? 32 * 64 : 0)] != v) {
			u32 q = im2 ? (e & 0x3FF) * 2 : e & 0x7FF;
			k[x + (far ? 32 * 64 : 0)] = v;
			patused[q >> 5] |= (im2 ? 3u : 1u) << (q & 31);
			draw_cell(d + x + (far ? TW * 256 / 8 : 0), TW / 8, e, im2);
			render_cells++;
		}
	}
	t->prio[r] = pr;
	t->stamp[r] = epoch;
	t->c0[r] = c0; t->cn[r] = n;
	t->dirty &= ~(1ull << r);
}

/* digest the list of written VRAM blocks */
static void take_dirty(void)
{
	u32 bump = 0;
	for (u32 w = 0; w < 64; w++) {
		u32 d = vdp_dirty[w];
		if (!d) continue;
		vdp_dirty[w] = 0;
		if (d & patused[w]) bump = 1;
		do {
			u32 b = __builtin_ctz(d), q = w * 32 + b;
			d &= d - 1;
			patver[q]++;
			for (struct ptex *t = ptex; t < ptex + NTEX; t++) {
				u32 o = q * 32 - t->nt;
				if (o < t->w * t->h * 2) t->dirty |= 1ull << (o / (t->w * 2));
			}
		} while (d);
	}
	if (bump) epoch++;
}

/* texture that holds a plane; flavour separates two views of the same table */
static struct ptex *get_tex(u32 nt, u32 w, u32 h, u32 im2, u32 flavour)
{
	u32 wide = w == 128 && !im2, tall = h > 32 && !im2, two = tall | wide, id = nt | w | h << 20 | im2 << 28 | flavour << 29 | 1;
	struct ptex *best = 0;
	for (struct ptex *t = ptex; t < ptex + NTEX; t++) if (t->id == id) { best = t; goto got; }
	for (u32 i = 0; i < NTEX; i += two ? 2 : 1) {
		struct ptex *t = &ptex[i];
		if (t->used == frame_no || (two && ptex[i + 1].used == frame_no)) continue;
		if (!best || t->used < best->used) best = t;
	}
	if (!best) best = &ptex[two ? 2 : 3];
	best->id = id;
	best->nt = nt; best->w = w; best->h = h; best->im2 = im2; best->wide = wide;
	best->rows = im2 ? 16 : tall ? 64 : 32;
	best->tex = tex_mem[best - ptex]; best->key = key_mem[best - ptex];
	best->dirty = ~0ull;
	for (u32 i = 0; i < 64; i++) best->stamp[i] = 0;
	if (two) { best[1].id = 0; best[1].w = 0; best[1].wide = 0; best[1].rows = 32; }
	else if (best - ptex & 1 && (best[-1].rows == 64 || best[-1].wide)) best[-1].id = 0;
got:
	best->used = frame_no;
	if (two) best[1].used = frame_no;
	return best;
}

static inline void need_row(struct ptex *t, u32 r, u32 c0, u32 n)
{
	if (n > 64 && !t->wide) n = 64;
	if (n > t->w) n = t->w;
	if (t->stamp[r] == epoch && !(t->dirty >> r & 1)) {
		if (t->cn[r] >= t->w || ((c0 - t->c0[r]) & (t->w - 1)) + n <= t->cn[r]) return;
	}
	scan_row(t, r, c0, n);
}

/* ------------------------------------------------------------ RDP commands */
#define RDP_WORDS 14000
static u64 rdp_buf[RDP_WORDS] __attribute__((aligned(16)));
static u8 pool_mem[0xE000] __attribute__((aligned(64)));      /* palettes and sprite patterns of the frame */
static u64 *P, *Pend, *sent;
/* the graphics chip gets the list in parts and starts while the rest is still being written */
static void send(s32 at_least)
{
	if (P - sent < at_least) return;
	render_send(sent, (u8 *)P - (u8 *)sent);
	sent = P;
}
static u8 *pool, *pool_end;

#define C(op) ((u64)(op) << 56)
#define SYNC_PIPE() (*P++ = C(0x27))
#define SYNC_TILE() (*P++ = C(0x28))
#define SYNC_LOAD() (*P++ = C(0x26))
#define F2(x) ((u64)((x) << 2 & 0xFFF))

#define FMT_CI 2ull
static inline void set_tile(u32 t, u32 size, u32 line, u32 tmem, u32 pal)
{
	*P++ = C(0x35) | FMT_CI << 53 | (u64)size << 51 | (u64)line << 41 | (u64)tmem << 32 | (u64)t << 24 | (u64)pal << 20 | 1 << 19 | 1 << 9;     /* clamped */
}
static inline void set_teximg(u32 size, u32 w, u32 phys) { *P++ = C(0x3D) | FMT_CI << 53 | (u64)size << 51 | (u64)(w - 1) << 32 | phys; }
static inline void load_tile(u32 t, u32 s0, u32 t0, u32 s1, u32 t1) { *P++ = C(0x34) | F2(s0) << 44 | F2(t0) << 32 | (u64)t << 24 | F2(s1) << 12 | F2(t1); }
static inline void tile_size(u32 t, u32 s0, u32 t0, u32 s1, u32 t1) { *P++ = C(0x32) | F2(s0) << 44 | F2(t0) << 32 | (u64)t << 24 | F2(s1) << 12 | F2(t1); }
static inline void tex_rect(u32 t, u32 x0, u32 y0, u32 x1, u32 y1, s32 s, s32 tt, s32 dsdx, s32 dtdy)
{
	*P++ = C(0x24) | F2(x1) << 44 | F2(y1) << 32 | (u64)t << 24 | F2(x0) << 12 | F2(y0);
	*P++ = (u64)(s & 0xFFFF) << 48 | (u64)(tt & 0xFFFF) << 32 | (u64)(dsdx & 0xFFFF) << 16 | (u64)(dtdy & 0xFFFF);
}

/* other modes */
#define OM_COPY  (C(0x2F) | 2ull << 52 | 1ull << 47 | 3ull << 38 | 3ull << 36)
#define OM_COPYT (OM_COPY | 1)
#define OM_SPR   (C(0x2F) | 1ull << 47 | 1ull << 43 | 1ull << 42 | 3ull << 38 | 3ull << 36 | 1)
#define OM_SHAD  (C(0x2F) | 1ull << 47 | 1ull << 43 | 1ull << 42 | 3ull << 38 | 3ull << 36 | 1ull << 26 | 1ull << 24 | 1ull << 22 | 1ull << 20 | 1ull << 14 | 1ull << 6 | 1)
#define OM_FILT  (OM_SPR | 1ull << 45)
#define OM_FILL  (C(0x2F) | 3ull << 52 | 3ull << 38 | 3ull << 36)
/* combiner: (0-0)*0+TEX0 for colour and alpha, and the same with black colour */
#define CC(rgb, a) (C(0x3C) | 8ull << 52 | 16ull << 47 | 7ull << 44 | 7ull << 41 | 8ull << 37 | 16ull << 32 | \
	8ull << 28 | 8ull << 24 | 7ull << 21 | 7ull << 18 | (u64)(rgb) << 15 | 7ull << 12 | (u64)(a) << 9 | (u64)(rgb) << 6 | 7ull << 3 | (u64)(a))
#define CC_TEX CC(1, 1)
#define CC_BLACK CC(7, 1)
#define CC_WHITE CC(6, 1)

static u32 tilen;                       /* tile descriptors are used in turn so that they need no waiting */

static const u8 lev5[8] = {0, 4, 9, 13, 18, 22, 27, 31};
static inline u32 col16(u32 c) { return lev5[c >> 1 & 7] << 11 | lev5[c >> 5 & 7] << 6 | lev5[c >> 9 & 7] << 1 | 1; }
static inline u32 dim16(u32 c) { return (c >> 1 & 0x7BDE) | 1; }     /* half brightness */

static u16 *pool_get(u32 bytes)
{
	u8 *r = pool;
	pool += (bytes + 15) & ~15;
	return (u16 *)r;
}

static void load_tlut(const u16 *t, u32 n, u32 at)
{
	SYNC_LOAD();
	SYNC_TILE();
	SYNC_PIPE();
	*P++ = C(0x3D) | 2ull << 51 | (u64)(n - 1) << 32 | PHYS(t);
	*P++ = C(0x35) | (u64)(0x100 + at) << 32 | 7ull << 24;
	*P++ = C(0x30) | 7ull << 24 | F2(n - 1) << 12;
	SYNC_LOAD();
	SYNC_TILE();
}

/* ------------------------------------------------------------ planes */
static s16 lhs[2][240], lvs[2][240];
static u32 scrw;                        /* 320 or 256 */

static struct ptex *pt[2];              /* textures of planes A and B in the current band */
static u32 strip_far;                   /* the right half of a wide plane is selected */

static void strip_setup(u32 p)
{
	SYNC_PIPE();
	SYNC_TILE();
	set_teximg(1, TW, PHYS(pt[p]->tex));
	for (u32 i = 0; i < 7; i++) set_tile(i, 1, scrw / 8, 0, 0);
	tilen = 0;
	strip_far = 0;
}

static inline u32 next_tile(void)
{
	u32 t = tilen++;
	if (tilen == 7) tilen = 0;
	if (!t) SYNC_TILE();
	return t;
}

/* lines [y, y+n) of a plane, texture row ty, scrolled so that screen x = 0 shows texel sx */
static void strip(u32 p, u32 y, u32 n, u32 sx, u32 ty)
{
	u32 pw = pt[p]->w < 64 ? 256 : TW, x = 0, wide = pt[p]->wide, far = wide && sx & TW;
	if (P > Pend) return;
	sx &= pw - 1;
	while (x < scrw) {
		u32 w = pw - sx;
		if (w > scrw - x) w = scrw - x;
		if (far != strip_far) { SYNC_PIPE(); set_teximg(1, TW, PHYS(pt[p]->tex) + (far ? TW * 256 : 0)); strip_far = far; }
		u32 t = next_tile();
		SYNC_LOAD();
		load_tile(t, sx, ty, sx + w - 1, ty + n - 1);
		tex_rect(t, x, y + YOFS, x + w - 1, y + n - 1 + YOFS, sx << 5, ty << 5, 4 << 10, 1 << 10);
		x += w;
		sx = 0;
		far = wide && !far;
	}
}

/* the double resolution mode of the split screen game: two texture lines per screen line, averaged by the texture filter */
static void strip2(u32 p, u32 y, u32 n, u32 sx, u32 ty)
{
	u32 pw = pt[p]->w < 64 ? 256 : TW, x = 0;
	if (P > Pend) return;
	sx &= pw - 1;
	while (x < scrw) {
		u32 w = pw - sx;
		if (w > scrw - x) w = scrw - x;
		u32 t = next_tile();
		SYNC_LOAD();
		load_tile(t, sx, ty, sx + w - 1, ty + n * 2 - 1);
		tex_rect(t, x, y + YOFS, x + w, y + n + YOFS, sx << 5, (ty << 5) + 16, 1 << 10, 2 << 10);
		x += w;
		sx = 0;
	}
}

static void plane_pass(u32 p, u32 y0, u32 y1, u32 want)
{
	const struct ptex *t = pt[p];
	u32 im2 = t->im2, sh = im2 ? 4 : 3, hm = (t->h << sh) - 1, wm = t->w * 8 - 1;
	u32 tm_ = (t->rows << sh) - 1, maxn = 2048 / scrw;
	if (im2) maxn /= 2;
	u32 y = y0;
	const s16 *hs = lhs[p], *vs = lvs[p];
	while (y < y1) {
		s32 h = hs[y], v = vs[y];
		u32 n = 1, ty = im2 ? (y * 2 + v) & hm : (y + v) & hm;
		u32 lim = tm_ + 1 - (ty & tm_);         /* up to the end of the texture */
		if (im2) lim >>= 1;
		if (lim > maxn) lim = maxn;
		if (!lim) lim = 1;
		if (lim > y1 - y) lim = y1 - y;
		while (n < lim && hs[y + n] == h && vs[y + n] == v) n++;
		u32 r = ty >> sh, e = ((ty + (im2 ? n * 2 : n) - 1) & hm) >> sh, pr = t->prio[r] | t->prio[e];
		if (pr & want) {
			if (im2) strip2(p, y, n, -h & wm, ty & tm_); else strip(p, y, n, -h & wm, ty & tm_);
		}
		y += n;
	}
}

/* every two cells wide column has its own vertical position */
static void plane_columns(u32 p, u32 y0, u32 y1, const u16 *vsram)
{
	const struct ptex *tx = pt[p];
	u32 hm = tx->rows * 8 - 1, pw = tx->w < 64 ? 256 : TW;
	SYNC_TILE();
	for (u32 i = 0; i < 7; i++) set_tile(i, 1, 2, 0, 0);
	for (u32 c = 0; c < scrw / 16; c++) {
		u32 v = vsram[c * 2 + p], y = y0;
		while (y < y1 && P < Pend) {
			u32 ty = (y + v) & hm, n = hm + 1 - ty, h = lhs[p][y];
			if (n > 120) n = 120;
			if (n > y1 - y) n = y1 - y;
			for (u32 k = 1; k < n; k++) if (lhs[p][y + k] != (s16)h) { n = k; break; }
			u32 sx = (c * 16 - h) & (pw - 1), x = c * 16, w = 16;
			while (w) {
				u32 k = pw - sx;
				if (k > w) k = w;
				u32 t = next_tile();
				SYNC_LOAD();
				load_tile(t, sx, ty, sx + k - 1, ty + n - 1);
				tex_rect(t, x, y + YOFS, x + k - 1, y + n - 1 + YOFS, sx << 5, ty << 5, 4 << 10, 1 << 10);
				x += k; w -= k; sx = 0;
			}
			y += n;
		}
	}
	SYNC_TILE();
	for (u32 i = 0; i < 7; i++) set_tile(i, 1, scrw / 8, 0, 0);
	tilen = 0;
}

/* bring everything of a plane that lines y0..y1 show up to date */
static void plane_update(struct ptex *t, u32 p, u32 y0, u32 y1)
{
	u32 im2 = t->im2, sh = im2 ? 4 : 3, hm = (t->h << sh) - 1, cm = t->w - 1, half = t->w / 2;
	const s16 *hs = lhs[p], *vs = lvs[p];
	u32 y = y0;
	while (y < y1) {
		u32 ty = im2 ? (y * 2 + vs[y]) & hm : (y + vs[y]) & hm, r = ty >> sh;
		/* lines that stay inside this row of cells, and the columns they need */
		s32 lh = hs[y];
		u32 base = (u32)(-lh & (t->w * 8 - 1)) >> 3, k = 0;
		s32 lo = 0, hi = 0;
		do {
			if (hs[y + k] != lh) {
				lh = hs[y + k];
				s32 d = (s32)((((u32)(-lh & (t->w * 8 - 1)) >> 3) - base + half) & cm) - (s32)half;
				if (d < lo) lo = d;
				if (d > hi) hi = d;
			}
			k++;
		} while (y + k < y1 && ((im2 ? ((y + k) * 2 + vs[y + k]) & hm : (y + k + vs[y + k]) & hm) >> sh) == r);
		need_row(t, r, (base + lo) & cm, scrw / 8 + 1 + hi - lo);
		if (im2) need_row(t, (((y + k - 1) * 2 + 1 + vs[y + k - 1]) & hm) >> 4, (base + lo) & cm, scrw / 8 + 1 + hi - lo);
		y += k;
	}
}

/* ------------------------------------------------------------ sprites */
struct spr { s16 x, y; u8 w, h; u16 e; u8 run, nrun; u8 over, pass; };      /* over: hides part of a sprite of the upper layer; pass: layer it is drawn in */
static struct spr spr[80];
static struct { u8 y0, y1, nc; } run[400];       /* visible lines of a sprite and its visible columns */
static u32 nspr, nrun;
static const u8 *spr_sat;
static u32 spr_key;

static u32 pat_key[64];
static u8 *pat_adr[64];
static u8 pat_ops[64];
static u32 spr_ops;                     /* bit 0: the sprite drawn last has pixels of colour 15, bit 1: 14 */

static u32 find_ops(const u64 *q, u32 n)
{
	u64 r0 = 0, r1 = 0;
	while (n--) { u64 v = *q++, m = v & v << 1 & v << 2 & 0x8888888888888888ull; r0 |= m & v << 3; r1 |= m & ~(v << 3); }
	return (r0 != 0) | (r1 != 0) << 1;
}

/* The sprites are put on top of each other before the priority bit decides about the planes: a low priority
 * sprite can hide a high priority one that comes later in the list, and then shows the plane instead.
 * Find the sprites that do. */
static u32 spr_conf;
static struct { s16 x0, x1, y0, y1; u8 idx; } mask[16];
static u32 nmask;
static u8 lace[16];                     /* hiding sprites with holes: cut out of the others pixel by pixel */
static u32 nlace;

static void sprites_order(u32 im2)
{
	static u8 hi[80];
	u32 nh = 0;
	spr_conf = 0;
	for (s32 i = nspr - 1; i >= 0; i--) {
		struct spr *s = &spr[i];
		s->over = 0;
		if (!(s->e & 0x8000)) {
			if (!nh) continue;
			s32 ys = im2 ? s->y >> 1 : s->y, x1 = s->x + s->w * 8, y1 = ys + s->h * 8;
			for (u32 k = 0; k < nh; k++) {
				const struct spr *h = &spr[hi[k]];
				s32 hy = im2 ? h->y >> 1 : h->y;
				if (h->x < x1 && s->x < h->x + h->w * 8 && hy < y1 && ys < hy + h->h * 8) { s->over = 1; break; }
			}
			if (!s->over) continue;
			spr_conf = 1;
		}
		hi[nh++] = i;
	}
}

static void sprites_collect(const u8 *sat8, const u8 *reg, u32 lines)
{
	u32 im2 = (reg[12] & 6) == 6, h40 = reg[12] & 1;
	u32 maxs = h40 ? 80 : 64, maxl = h40 ? 20 : 16, link = 0, cnt = 0, zero = 0;
	const u16 *sat = (const u16 *)sat8;
	nspr = 0; nrun = 0;
	do {
		const u16 *a = sat + link * 4;
		s32 y = im2 ? (s32)((a[0] & 0x3FF) >> 1) - 128 : (s32)(a[0] & 0x1FF) - 128;
		u32 sz = a[1] >> 8, h = (sz & 3) + 1, w = (sz >> 2 & 3) + 1;
		link = a[1] & 0x7F;
		if (y < (s32)lines && y + (s32)h * 8 > 0) {
			struct spr *s = &spr[nspr++];
			s->x = (s32)(a[3] & 0x1FF) - 128;
			s->y = im2 ? (s32)(a[0] & 0x3FF) - 256 : y;
			s->w = w; s->h = h; s->e = a[2];
			if (s->x == -128) zero = 1;
		}
	} while (++cnt < maxs && link && link < maxs);

	sprites_order(im2);
	if (nspr <= 10 && !zero) {      /* the per line limits cannot be reached */
		for (u32 i = 0; i < nspr; i++) {
			struct spr *s = &spr[i];
			s32 y = im2 ? s->y >> 1 : s->y;
			run[i].y0 = y < 0 ? 0 : y;
			run[i].y1 = y + s->h * 8 > (s32)lines ? lines : y + s->h * 8;
			run[i].nc = 4;
			s->run = i; s->nrun = 1;
		}
		nrun = nspr;
		return;
	}
	static u8 lc[240]; static u16 lp[240]; static u8 lf[240];
	for (u32 i = 0; i < lines; i++) lc[i] = lf[i] = 0, lp[i] = 0;
	for (u32 i = 0; i < nspr; i++) {
		struct spr *s = &spr[i];
		s32 y = im2 ? s->y >> 1 : s->y;
		s32 a = y < 0 ? 0 : y, b = y + s->h * 8 > (s32)lines ? (s32)lines : y + s->h * 8;
		u32 open = 0, z = s->x == -128, pw = s->w * 8;    /* open: columns of the run being collected */
		s->run = nrun; s->nrun = 0;
		for (s32 l = a; l < b; l++) {
			u32 vis = 0;
			if (lc[l] < maxl) {
				lc[l]++;
				if (z) { if (lf[l] & 1) lf[l] |= 2; } else lf[l] |= 1;
				if (lp[l] < scrw && !(lf[l] & 2)) vis = lp[l] + pw > scrw ? (scrw - lp[l]) / 8 : s->w;
				lp[l] += pw;
			}
			if (vis != open) {
				if (open) { run[nrun++].y1 = l; s->nrun++; open = 0; }
				if (vis) { if (nrun >= 399) break; run[nrun].y0 = l; run[nrun].nc = vis; open = vis; }
			}
		}
		if (open) { run[nrun++].y1 = b; s->nrun++; }
		if (z) s->nrun = 0;
	}
}

static u32 find_ops_vram(u32 a, u32 n)
{
	u32 r = 0;
	while (n--) { r |= find_ops((const u64 *)(vdp_vram + (a & 0xFFE0)), 4); a += 32; }
	return r;
}
static u32 shadow_mode;

/* copy of a sprite's patterns that the game cannot overwrite while the RDP is reading */
static u8 *pattern(u32 e, u32 cells, u32 im2)
{
	u32 t = im2 ? (e & 0x3FF) << 1 : e & 0x7FF, n = cells << (im2 ? 1 : 0);
	u32 key = t << 8 | n | 0x80000000, h = (t ^ t >> 5) & 63;
	if (pat_key[h] == key) { spr_ops = pat_ops[h]; return pat_adr[h]; }
	if (pool + n * 32 > pool_end) return 0;
	u8 *d = (u8 *)pool_get(n * 32);
	u64 *q = (u64 *)d;
	u32 a = t * 32;
	if (a + n * 32 <= 0x10000) {
		const u64 *s = (const u64 *)(vdp_vram + a);
		for (u32 i = 0; i < n; i++) { u64 v0 = s[0], v1 = s[1], v2 = s[2], v3 = s[3]; q[0] = v0; q[1] = v1; q[2] = v2; q[3] = v3; s += 4; q += 4; }
	} else for (u32 i = 0; i < n * 4; i++) q[i] = *(const u64 *)(vdp_vram + ((a + i * 8) & 0xFFFF));
	pat_key[h] = key; pat_adr[h] = d;
	pat_ops[h] = spr_ops = shadow_mode ? find_ops_vram(a, n) : 0;
	return d;
}

static u32 tm;                          /* next free texture memory word */

/* does a plane show high priority cells in this part of the screen? */
static int region_high(s32 x0, s32 x1, s32 y0, s32 y1)
{
	if (x0 < 0) x0 = 0;
	if (x1 > (s32)scrw) x1 = scrw;
	for (u32 p = 0; p < 2; p++) {
		const struct ptex *t = pt[p];
		u32 im2 = t->im2, sh = im2 ? 4 : 3, hm = (t->h << sh) - 1, cm = t->w - 1;
		for (s32 y = y0; y < y1; y = y + 4 < y1 || y == y1 - 1 ? y + 4 : y1 - 1) {
			u32 r = ((im2 ? y * 2 : y) + lvs[p][y] & hm) >> sh;
			if (!(t->prio[r] & 1)) continue;
			const u16 *nt = (const u16 *)(vdp_vram + ((t->nt + r * t->w * 2) & 0xFFFF));
			for (s32 x = (x0 - lhs[p][y]) >> 3; x <= (x1 - 1 - lhs[p][y]) >> 3; x++) if (nt[x & cm] & 0x8000) return 1;
		}
	}
	return 0;
}

static int solid(const struct spr *s, u32 im2)
{
	u32 a = im2 ? (s->e & 0x3FF) << 6 : (s->e & 0x7FF) << 5, n = s->w * s->h << (im2 ? 4 : 3);
	while (n--) { u32 v = *(const u32 *)(vdp_vram + (a & 0xFFFC)); if ((v - 0x11111111) & ~v & 0x88888888) return 0; a += 4; }
	return 1;
}

/* where no high priority plane is involved the hiding sprite may be drawn in the upper layer, in list order;
 * elsewhere it cuts a hole into the sprites behind it: a rectangle if it is solid, else pixel by pixel */
static void resolve_order(u32 y0, u32 y1, u32 im2, u32 can_lift)
{
	nmask = nlace = 0;
	for (u32 i = 0; i < nspr; i++) spr[i].pass = spr[i].e >> 15;
	if (!spr_conf) return;
	for (u32 i = 0; i < nspr; i++) {
		struct spr *s = &spr[i];
		if (!s->over || !s->nrun) continue;
		s32 a = im2 ? s->y >> 1 : s->y, b = a + s->h * 8;
		if (a < (s32)y0) a = y0;
		if (b > (s32)y1) b = y1;
		if (a >= b || s->x >= (s32)scrw || s->x + s->w * 8 <= 0) continue;
		if (can_lift && !region_high(s->x, s->x + s->w * 8, a, b)) s->pass = 1;
		else if (nmask < 16 && solid(s, im2)) {
			mask[nmask].x0 = s->x; mask[nmask].x1 = s->x + s->w * 8; mask[nmask].y0 = a; mask[nmask].y1 = b;
			mask[nmask++].idx = i;
		} else if (nlace < 16 && !im2) lace[nlace++] = i;
	}
}

/* part of a sprite, without what the masks in front of it cover */
static void part(u32 idx, u32 m, u32 td, s32 x0, s32 y0, s32 x1, s32 y1, s32 s, s32 t, s32 ds, s32 dt)
{
	for (; m < nmask; m++) {
		if (mask[m].idx >= idx) break;
		s32 a = mask[m].x0, b = mask[m].x1, c = mask[m].y0, d = mask[m].y1;
		if (a >= x1 || b <= x0 || c >= y1 || d <= y0) continue;
		if (c > y0) part(idx, m + 1, td, x0, y0, x1, c, s, t, ds, dt); else c = y0;
		if (d < y1) part(idx, m + 1, td, x0, d, x1, y1, s, t + (d - y0) * dt, ds, dt); else d = y1;
		if (a > x0) part(idx, m + 1, td, x0, c, a, d, s, t + (c - y0) * dt, ds, dt);
		if (b < x1) part(idx, m + 1, td, b, c, x1, d, s + (b - x0) * ds, t + (c - y0) * dt, ds, dt);
		return;
	}
	tex_rect(td, x0, y0 + YOFS, x1, y1 + YOFS, s, t, ds << 5, dt << 5);
}

/* Shadow sprites darken what is below them once, however many overlap: pixels that another shadow of this
 * layer has already darkened are taken out of a copy of the pattern. */
static const struct spr *shadow[80];
static u32 nshadow;
static u8 *cut;                         /* pattern to use instead of the sprite's own */

static u32 texel(const struct spr *s, s32 x, s32 y)
{
	x -= s->x;
	if (x < 0 || y < s->y || x >= s->w * 8 || y >= s->y + s->h * 8) return 0;
	u32 k = 0;                              /* does the sprite limit let it be seen on this line? */
	while (k < s->nrun && (y < run[s->run + k].y0 || y >= run[s->run + k].y1)) k++;
	if (k == s->nrun || x >> 3 >= run[s->run + k].nc) return 0;
	y -= s->y;
	if (s->e & 0x800) x = s->w * 8 - 1 - x;
	if (s->e & 0x1000) y = s->h * 8 - 1 - y;
	u32 b = vdp_vram[((s->e & 0x7FF) * 32 + (x >> 3) * s->h * 32 + y * 4 + (x >> 1 & 3)) & 0xFFFF];
	return x & 1 ? b & 15 : b >> 4;
}
/* copy of a sprite's pattern without the pixels that one of the n others in list covers;
 * only15: just the pixels of colour 15 count */
static void cut_pattern(const struct spr *s, const struct spr **list, u32 n, u32 only15)
{
	cut = 0;
	u32 hits = 0, bytes = s->w * s->h * 32;
	for (u32 i = 0; i < n; i++) {
		const struct spr *o = list[i];
		if (o->x < s->x + s->w * 8 && s->x < o->x + o->w * 8 && o->y < s->y + s->h * 8 && s->y < o->y + o->h * 8) hits |= 1 << i;
	}
	if (!hits || pool + bytes > pool_end) return;
	cut = (u8 *)pool_get(bytes);
	for (u32 k = 0; k < bytes; k += 4) {
		u32 v = *(const u32 *)(vdp_vram + ((s->e & 0x7FF) * 32 + k & 0xFFFC)), m;
		if (only15) m = v & v >> 1 & v >> 2 & v >> 3 & 0x11111111; else m = (v | v >> 1 | v >> 2 | v >> 3) & 0x11111111;
		s32 cx = k / 32 / s->h * 8, cy = k / 4 % (s->h * 8);
		for (u32 b = 0; b < 8 && m; b++) {
			if (!(m >> (28 - b * 4) & 1)) continue;
			s32 px = cx + b, py = cy;
			if (s->e & 0x800) px = s->w * 8 - 1 - px;
			if (s->e & 0x1000) py = s->h * 8 - 1 - py;
			for (u32 i = 0; i < n; i++) if (hits >> i & 1) {
				u32 t = texel(list[i], s->x + px, s->y + py);
				if (only15 ? t == 15 : t) { v &= ~(15u << (28 - b * 4)); break; }
			}
		}
		*(u32 *)(cut + k) = v;
	}
}
static void shadow_cut(const struct spr *s)
{
	const struct spr *l[32];
	u32 n = 0;
	for (u32 i = 0; i < nshadow && n < 32; i++) {
		const struct spr *o = shadow[i];
		if (o->x < s->x + s->w * 8 && s->x < o->x + o->w * 8 && o->y < s->y + s->h * 8 && s->y < o->y + o->h * 8) l[n++] = o;
	}
	cut = 0;
	if (n) cut_pattern(s, l, n, 1);
	shadow[nshadow++] = s;
}
static void lace_cut(const struct spr *s)
{
	const struct spr *l[16];
	u32 n = 0;
	for (u32 i = 0; i < nlace; i++) if (&spr[lace[i]] < s) l[n++] = &spr[lace[i]];
	if (n) cut_pattern(s, l, n, 0);
}

static void sprite_draw(const struct spr *s, u32 y0, u32 y1, u32 pal, u32 im2)
{
	u32 rows = s->h * (im2 ? 16 : 8), tot = rows * s->w;
	/* any line of it inside this band? */
	u32 vis = 0;
	for (u32 k = 0; k < s->nrun; k++) if (run[s->run + k].y1 > y0 && run[s->run + k].y0 < y1) vis = 1;
	if (!vis || s->x <= -(s32)s->w * 8 || s->x >= (s32)scrw) return;
	u8 *a = cut ? cut : pattern(s->e, s->w * s->h, im2);
	if (!a) return;
	if (tm + tot > 256) { SYNC_LOAD(); tm = 0; }
	if (tilen >= 6) { SYNC_TILE(); tilen = 0; }
	u32 tl = tilen, td = tilen + 1;
	tilen += 2;
	SYNC_PIPE();
	set_teximg(1, 4, PHYS(a));
	set_tile(tl, 1, 1, tm, 0);
	load_tile(tl, 0, 0, 3, tot - 1);
	set_tile(td, 0, 1, tm, pal);
	tile_size(td, 0, 0, 7, tot - 1);
	tm += tot;
	s32 sy = im2 ? s->y >> 1 : s->y, sub = im2 ? s->y & 1 : 0;
	u32 hf = s->e & 0x800, vf = s->e & 0x1000;
	for (u32 k = 0; k < s->nrun; k++) {
		s32 a0 = run[s->run + k].y0, a1 = run[s->run + k].y1;
		if (a0 < (s32)y0) a0 = y0;
		if (a1 > (s32)y1) a1 = y1;
		if (a0 >= a1) continue;
		s32 ro = a0 - sy;
		for (u32 c = 0; c < s->w && c < run[s->run + k].nc; c++) {
			s32 x = s->x + (s32)c * 8, x0 = x < 0 ? 0 : x, x1 = x + 8 > (s32)scrw ? (s32)scrw : x + 8;
			if (x0 >= x1) continue;
			u32 base = (hf ? s->w - 1 - c : c) * rows;
			s32 ss = hf ? 7 - (x0 - x) : x0 - x, tt, dt;
			s32 top = a0;
			if (im2) {
				s32 rr = ro * 2 - sub;
				if (rr < 0) {           /* half a line above the first row: must not be mixed with the column before it */
					tex_rect(td, x0, a0 + YOFS, x1, a0 + 1 + YOFS, ss * 32, (vf ? (s32)(base + rows - 1) : (s32)base) * 32, hf ? -1 << 10 : 1 << 10, 0);
					if (++top >= a1) continue;
					rr += 2;
				}
				tt = vf ? ((s32)(base + rows - 1) - rr) * 32 - 16 : ((s32)base + rr) * 32 + 16;
				dt = vf ? -2 << 10 : 2 << 10;
			} else {
				tt = (vf ? (s32)(base + rows - 1) - ro : (s32)base + ro) * 32;
				dt = vf ? -1 << 10 : 1 << 10;
			}
			if (nmask) part(s - spr, 0, td, x0, top, x1, a1, ss * 32, tt, hf ? -32 : 32, dt >> 5);
			else tex_rect(td, x0, top + YOFS, x1, a1 + YOFS, ss * 32, tt, hf ? -1 << 10 : 1 << 10, dt);
		}
	}
}

/* ------------------------------------------------------------ frame */
static u16 last_cram[64];
static u32 last_bg, last_sh;
static u16 *tl_b, *tl_lo, *tl_hi, *tl_op;

/* In the split screen mode every pixel is the mean of two lines. Where only one of them is opaque the
 * other half would ideally be what is behind; a neutral tone comes close enough. */
#define HALFTONE (13 << 11 | 13 << 6 | 14 << 1)

static void make_tluts(const u16 *cram, u32 bgi, u32 sh, u32 dim, u32 im2)
{
	u32 bg = col16(cram[bgi]);
	u32 key = bgi | sh << 8 | dim << 9 | 1 << 10 | im2 << 11, z = im2 ? HALFTONE : 0, zz = z << 16 | z;
	if (tl_b && last_bg == key) {
		const u32 *a = (const u32 *)cram, *b = (const u32 *)last_cram;
		u32 i;
		for (i = 0; i < 32; i++) if (a[i] != b[i]) break;
		if (i == 32) return;
	}
	if (tl_b && pool > pool_end) return;
	last_bg = key;
	for (u32 i = 0; i < 64; i++) last_cram[i] = cram[i];
	u32 *b = (u32 *)pool_get(256), *lo = (u32 *)pool_get(256), *hi = (u32 *)pool_get(256);
	u32 bb = bg << 16 | bg;
	for (u32 i = 0; i < 64; i += 2) {
		u32 c0 = col16(cram[i]), c1 = col16(cram[i + 1]);
		u32 v, l;
		if (!(i & 15)) c0 = z;
		v = c0 << 16 | c1;
		if (dim) l = (c0 ? dim16(c0) : 0) << 16 | dim16(c1); else l = v;
		b[i / 2] = i & 15 ? l : bg << 16 | (l & 0xFFFF);
		lo[i / 2] = l;
		hi[i / 2] = zz;
		hi[32 + i / 2] = v;
		lo[32 + i / 2] = zz;
		b[32 + i / 2] = bb;
	}
	tl_b = (u16 *)b; tl_lo = (u16 *)lo; tl_hi = (u16 *)hi;
	if (sh) {
		/* for sprites the last two colours of palette 3 are operators: shadow and highlight */
		tl_op = pool_get(96);
		for (u32 i = 0; i < 16; i++) {
			tl_op[i] = i == 15;
			tl_op[16 + i] = i == 14;
			tl_op[32 + i] = i && i < 14 ? col16(cram[48 + i]) : 0;
		}
	}
	last_sh = sh;
}

static inline int same_setup(const struct vdp_seg *a, const struct vdp_seg *b)
{
	static const u8 rr[] = {0, 2, 3, 4, 5, 7, 11, 12, 13, 16, 17, 18};
	if ((a->reg[1] ^ b->reg[1]) & 0x40 || a->sat != b->sat) return 0;
	for (u32 i = 0; i < sizeof rr; i++) if (a->reg[rr[i]] != b->reg[rr[i]]) return 0;
	const u32 *x = (const u32 *)a->cram, *y = (const u32 *)b->cram;
	for (u32 i = 0; i < 32; i++) if (x[i] != y[i]) return 0;
	return 1;
}

/* Shadow mode darkens everything of the lower layer where the cells of both planes have low priority. */
static void shade_low(u32 y0, u32 y1, const u16 *vs)
{
	/* nearly always one plane is high all over, and nothing is dark */
	for (u32 p = 0; p < 2; p++) {
		const struct ptex *t = pt[p];
		u32 all = 1, hm = t->h * 8 - 1;
		if (vs) { for (u32 r = 0; r < t->h; r++) if (t->prio[r] & 2) all = 0; }
		else for (u32 y = y0; y < y1 && all; y++) if (t->prio[((y + lvs[p][y]) & hm) >> 3] & 2) all = 0;
		if (all) return;
	}
	SYNC_PIPE();
	*P++ = OM_SHAD;
	*P++ = CC(7, 6);
	u32 step = vs ? 16 : scrw;              /* columns with their own vertical position */
	for (u32 xc = 0; xc < scrw; xc += step) {
		u32 y = y0;
		while (y < y1) {
			const u16 *nt[2];
			u32 n = y1 - y, k = 1, xm[2];
			for (u32 p = 0; p < 2; p++) {
				const struct ptex *t = pt[p];
				u32 ty = (y + (vs ? vs[(xc >> 4) * 2 + p] : (u16)lvs[p][y])) & (t->h * 8 - 1);
				if (n > 8 - (ty & 7)) n = 8 - (ty & 7);
				nt[p] = (const u16 *)(vdp_vram + ((t->nt + (ty >> 3) * t->w * 2) & 0xFFFF));
				xm[p] = t->w * 8 - 1;
			}
			while (k < n && lhs[0][y + k] == lhs[0][y] && lhs[1][y + k] == lhs[1][y] && lvs[0][y + k] == lvs[0][y] && lvs[1][y + k] == lvs[1][y]) k++;
			n = k;
			s32 run = -1;
			u32 x = xc, xe = xc + step;
			while (x < xe) {
				u32 a = x - lhs[0][y] & xm[0], b = x - lhs[1][y] & xm[1], d = 8 - (a & 7), e = 8 - (b & 7);
				u32 low = !((nt[0][a >> 3] | nt[1][b >> 3]) & 0x8000);
				if (low && run < 0) run = x;
				if (!low && run >= 0) { *P++ = C(0x36) | F2(x) << 44 | F2(y + n + YOFS) << 32 | F2(run) << 12 | F2(y + YOFS); run = -1; }
				x += d < e ? d : e;
			}
			if (run >= 0) *P++ = C(0x36) | F2(xe) << 44 | F2(y + n + YOFS) << 32 | F2(run) << 12 | F2(y + YOFS);
			if (P > Pend) return;
			y += n;
		}
	}
}

static void band(const struct vdp_seg *s, const struct vdp_seg *se, u32 y0, u32 y1, u32 lines)
{
	const u8 *reg = s->reg;
	u32 im2 = (reg[12] & 6) == 6, sh = reg[12] >> 3 & 1, h40 = reg[12] & 1;
	static const u8 dimw[4] = {32, 64, 64, 128}, dimh[4] = {32, 64, 64, 128};

	*P++ = C(0x2D) | 0ull << 44 | F2(y0 + YOFS) << 32 | F2(scrw) << 12 | F2(y1 + YOFS);
	if (!(reg[1] & 0x40)) {
		u32 bg = col16(s->cram[reg[7] & 63]);
		SYNC_PIPE();
		*P++ = OM_FILL;
		*P++ = C(0x37) | bg << 16 | bg;
		*P++ = C(0x36) | F2(scrw - 1) << 44 | F2(y1 + YOFS - 1) << 32 | F2(y0 + YOFS);
		SYNC_PIPE();
		return;
	}
	u32 w = dimw[reg[16] & 3], h = dimh[reg[16] >> 4 & 3];
	if (w * h > 4096) h = 4096 / w;
	if (h > 64) h = 64;
	u32 half = im2 && y0 >= 100;
	pt[0] = get_tex((reg[2] & 0x38) << 10, w, h, im2, half);
	pt[1] = get_tex((reg[4] & 7) << 13, w, h, im2, half);

	/* scroll values of every line */
	const u16 *ht = (const u16 *)(vdp_vram + ((reg[13] & 0x3F) << 10));
	u32 hmode = reg[11] & 3, colmode = reg[11] & 4;
	const struct vdp_seg *q = s;
	for (u32 y = y0; y < y1; y++) {
		while (y >= q->y1 && q < se) q++;
		u32 k = hmode == 3 ? y : hmode == 2 ? y & ~7 : hmode == 1 ? y & 7 : 0;
		lhs[0][y] = ht[k * 2] & 0x3FF; lhs[1][y] = ht[k * 2 + 1] & 0x3FF;
		lvs[0][y] = q->vsram[0]; lvs[1][y] = q->vsram[1];
	}
	if (colmode) {
		/* all columns alike is just an ordinary scroll */
		u32 i;
		for (i = 2; i < scrw / 8; i++) if (s->vsram[i] != s->vsram[i & 1]) break;
		if (i == scrw / 8) colmode = 0;
	}

	for (u32 p = 0; p < 2; p++) {
		if (colmode) for (u32 r = 0; r < pt[p]->h; r++) need_row(pt[p], r, 0, 64);
		else plane_update(pt[p], p, y0, y1);
	}

	/* shadow mode darkens low priority cells unless the other plane is high there */
	u32 dim = 0;
	if (sh) {
		u32 any[2] = {0, 0};
		for (u32 p = 0; p < 2; p++) for (u32 y = y0; y < y1; y += 8) any[p] |= pt[p]->prio[((y + lvs[p][y]) & (pt[p]->h * 8 - 1)) >> 3];
		dim = !((any[0] | any[1]) & 1);
	}
	make_tluts(s->cram, reg[7] & 63, sh, dim, im2);
	*P++ = C(0x39) | (im2 ? 0x60 : 0xFF);           /* alpha compare threshold */
	shadow_mode = sh;

	/* sprites of the frame, collected once per table */
	const u8 *sat = s->sat ? s->sat : vdp_vram + vdp_sat(reg);
	u32 key = (reg[12] & 0x87) << 8 | reg[5] | 0x10000;
	if (spr_sat != sat || spr_key != key) { sprites_collect(sat, reg, lines); spr_sat = sat; spr_key = key; }
	u32 lo = 0, hi = 0;
	resolve_order(y0, y1, im2, !colmode && !(sh && dim));
	for (u32 i = 0; i < nspr; i++) if (spr[i].pass) hi = 1; else lo = 1;

	/* ---- low priority */
	load_tlut(tl_b, 128, 0);
	strip_setup(1);
	*P++ = im2 ? OM_FILT & ~1ull : OM_COPY;
	*P++ = CC_TEX;
	if (colmode) plane_columns(1, y0, y1, s->vsram); else plane_pass(1, y0, y1, 3);
	send(64);
	load_tlut(tl_lo, 128, 0);
	strip_setup(0);
	*P++ = im2 ? OM_FILT : OM_COPYT;
	if (colmode) plane_columns(0, y0, y1, s->vsram); else plane_pass(0, y0, y1, 2);
	send(64);
	for (u32 pr = 0; pr < 2; pr++) {
		if (pr) {
			if (sh && !dim) shade_low(y0, y1, colmode ? s->vsram : 0);
			load_tlut(tl_hi, 128, 0);
			*P++ = im2 ? OM_FILT : OM_COPYT;
			for (s32 p = 1; p >= 0; p--) {
				strip_setup(p);
				if (colmode) plane_columns(p, y0, y1, s->vsram); else plane_pass(p, y0, y1, 1);
			}
		}
		if (!(pr ? hi : lo)) continue;
		if (sh) load_tlut(tl_op, 48, 128);
		SYNC_PIPE(); SYNC_TILE(); SYNC_LOAD();
		*P++ = im2 ? OM_FILT : OM_SPR;
		*P++ = CC_TEX;
		tilen = 0; tm = 0; nshadow = 0;
		for (s32 i = nspr - 1; i >= 0; i--) {
			const struct spr *k = &spr[i];
			if (k->pass != pr) continue;
			if (P > Pend) break;
			u32 pal = k->e >> 13 & 3;
			if (pr && nlace) lace_cut(k);
			sprite_draw(k, y0, y1, sh && pal == 3 ? 10 : pal + pr * 4, im2);
			cut = 0;
			if (!sh || pal != 3) continue;
			if (!spr_ops) continue;
			for (u32 op = 0; op < 2; op++) {
				if (!(spr_ops >> op & 1)) continue;
				SYNC_PIPE();
				*P++ = OM_SHAD;
				*P++ = op ? CC_WHITE : CC_BLACK;
				if (!op) shadow_cut(k);
				sprite_draw(k, y0, y1, 8 + op, im2);
				cut = 0;
			}
			SYNC_PIPE();
			*P++ = OM_SPR;
			*P++ = CC_TEX;
		}
	}
	(void)h40;
}

void render_reset(void)
{
	for (u32 i = 0; i < NTEX; i++) {
		ptex[i].id = 0; ptex[i].w = 0; ptex[i].h = 0; ptex[i].used = 0;
		for (u32 k = 0; k < 32 * 64; k++) key_mem[i][k] = ~0u;
	}
	for (u32 i = 0; i < 64; i++) { patused[i] = 0; vdp_dirty[i] = ~0u; }
	epoch++;
}

/* builds the display list of the finished frame; returns its size in bytes */
u32 render_build(u32 fb_phys, u32 fb_width)
{
	frame_no++;
	P = UNC(rdp_buf);
	Pend = P + RDP_WORDS - 600;
	sent = P;
	pool = UNC(pool_mem);
	pool_end = pool + sizeof pool_mem - 1024;
	tl_b = 0;
	spr_sat = 0;
	for (u32 i = 0; i < 64; i++) pat_key[i] = 0;
	render_cells = 0;

	u32 lines = vdp_lines();
	scrw = vdp.nseg && vdp_seg[0].reg[12] & 1 ? 320 : 256;
	for (u32 i = 0; i < vdp.nseg; i++) if (vdp_seg[i].reg[1] & 0x40) { scrw = vdp_seg[i].reg[12] & 1 ? 320 : 256; break; }
	u32 width = scrw;
	if (lines > 224) lines = 224;

	SYNC_PIPE();
	*P++ = C(0x3F) | 2ull << 51 | (u64)(fb_width - 1) << 32 | fb_phys;
	*P++ = C(0x2D) | F2(fb_width) << 12 | F2(240);
	*P++ = C(0x38) | 0x80;                          /* half opacity for shadows */
	/* black borders */
	*P++ = OM_FILL;
	*P++ = C(0x37) | 0x00010001;
	*P++ = C(0x36) | F2(fb_width - 1) << 44 | F2(YOFS - 1) << 32;
	*P++ = C(0x36) | F2(fb_width - 1) << 44 | F2(239) << 32 | F2(YOFS + 224);
	SYNC_PIPE();

	take_dirty();
	u32 i = 0;
	while (i < vdp.nseg) {
		u32 j = i + 1;
		while (j < vdp.nseg && same_setup(&vdp_seg[i], &vdp_seg[j])) j++;
		u32 y0 = vdp_seg[i].y0, y1 = vdp_seg[j - 1].y1;
		if (y1 > lines) y1 = lines;
		if (y0 < y1 && P < Pend) band(&vdp_seg[i], &vdp_seg[j - 1], y0, y1, lines);
		i = j;
	}
#ifdef TEST
	static u32 mp, mq;
	u32 np = P - (u64 *)UNC(rdp_buf), nq = pool - (u8 *)UNC(pool_mem);
	if (np > mp + 200 || nq > mq + 1000) { if (np > mp) mp = np; if (nq > mq) mq = nq; debugf("display list %lu of %u, pool %lu of %u\n", mp, RDP_WORDS, mq, sizeof pool_mem); }
#endif
	send(1);
	return width;
}
