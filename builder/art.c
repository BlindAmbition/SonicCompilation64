/* Pictures for the opening, the game select screen and the pause screen. Most are made from Sonic 2's own art. */
#include <stdlib.h>
#include <string.h>
#include "art.h"
#include "font8x8.h"

#define BACK_CG 0x7CD2C
#define BACK_MAP 0x7CB80
#define SMALL_CG 0x7C43A
#define CARD_CG1 0x7D22C
#define CARD_CG2 0x7D58A

/* ------------------------------------------------------------ the games' own ways of packing pictures */
struct bits { const u8 *p; u32 v; int n; };
static u32 get(struct bits *b, int n)
{
	while (b->n < n) { b->v = b->v << 8 | *b->p++; b->n += 8; }
	b->n -= n;
	return b->v >> b->n & ((1u << n) - 1);
}

/* patterns: 64 colour numbers for every one */
static u8 *nemesis(const u8 *d)
{
	u32 head = d[0] << 8 | d[1], want = (head & 0x7FFF) * 64, out = 0;
	struct { u8 pal, run; } code[9][256];
	memset(code, 0, sizeof code);
	d += 2;
	for (int pal = 0; *d != 0xFF; ) {
		if (*d & 0x80) pal = *d++ & 15;
		else { if ((d[0] & 15) <= 8) { code[d[0] & 15][d[1]].pal = pal; code[d[0] & 15][d[1]].run = (d[0] >> 4) + 1; } d += 2; }
	}
	struct bits b = {d + 1, 0, 0};
	u8 *px = malloc(want + 16);
	if (!px || !want || want > 0x20000) { free(px); return NULL; }
	while (out < want) {
		u32 v = 0, run = 0, c = 0;
		for (int n = 1; !run; n++) {
			if (n > 8) { free(px); return NULL; }
			v = v << 1 | get(&b, 1);
			if (n == 6 && v == 0x3F) { run = get(&b, 3) + 1; c = get(&b, 4); }
			else if (code[n][v].run) { run = code[n][v].run; c = code[n][v].pal; }
		}
		while (run-- && out < want) px[out++] = c;
	}
	if (head & 0x8000) for (u32 i = 8; i < want; i++) px[i] ^= px[i - 8];   /* every line is stored as the difference to the one above */
	return px;
}

/* a table of cells */
static u32 cell(struct bits *b, int size, int flags, u32 base)
{
	u32 v = base;
	if (flags & 16 && get(b, 1)) v += 0x8000;
	if (flags & 8 && get(b, 1)) v += 0x4000;
	if (flags & 4 && get(b, 1)) v += 0x2000;
	if (flags & 2 && get(b, 1)) v += 0x1000;
	if (flags & 1 && get(b, 1)) v += 0x800;
	return v + get(b, size);
}
static int enigma(const u8 *d, u32 base, u16 *out, int room)
{
	int size = d[0], flags = d[1], n = 0;
	u32 inc = (d[2] << 8 | d[3]) + base, lit = (d[4] << 8 | d[5]) + base;
	struct bits b = {d + 6, 0, 0};
	while (n < room) {
		if (!get(&b, 1)) {
			int up = !get(&b, 1), k = get(&b, 4) + 1;
			while (k-- && n < room) out[n++] = up ? inc++ : lit;
			continue;
		}
		int kind = get(&b, 2), k = get(&b, 4) + 1;
		if (kind == 3) {
			if (k == 16) break;
			while (k-- && n < room) out[n++] = cell(&b, size, flags, base);
		} else {
			u32 v = cell(&b, size, flags, base);
			static const int step[3] = {0, 1, -1};
			for (int i = 0; i < k && n < room; i++) out[n++] = v + step[kind] * i;
		}
	}
	return n;
}

static int pic(struct pic8 *p, int w, int h) { memset(p, 0, sizeof *p); p->w = w; p->h = h; p->px = calloc(w, h); return p->px != 0; }
static void colour(struct pic8 *p, int i, int r, int g, int b, int a) { u8 *q = p->pal[i]; q[0] = r; q[1] = g; q[2] = b; q[3] = a; if (p->ncol <= i) p->ncol = i + 1; }

/* ------------------------------------------------------------ the background of the options screen: SONIC, two steps in between, MILES */
int art_back(struct pic8 *p, const u8 *rom, int n)
{
	u16 cells[28 * 40];
	if (enigma(rom + BACK_MAP, 0x6000, cells, 28 * 40) < 28 * 40 || !pic(p, 320, 224)) return 0;
	for (int i = 0; i < 28 * 40; i++) {
		int w = cells[i], t = w & 0x7FF;
		if (!t) continue;
		const u8 *q = rom + BACK_CG + (t - 1 + n * 10) * 32;
		for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
			int u = w & 0x800 ? 7 - x : x, v = w & 0x1000 ? 7 - y : y, b = q[v * 4 + u / 2];
			p->px[(i / 40 * 8 + y) * 320 + i % 40 * 8 + x] = u & 1 ? b & 15 : b >> 4;
		}
	}
	for (int i = 0; i < 16; i++) colour(p, i, 0, 0, 0, 255);
	colour(p, 0, 0, 36, 218, 255); colour(p, 2, 0, 0, 109, 255); colour(p, 4, 0, 0, 182, 255);
	return 1;
}

/* ------------------------------------------------------------ golden words in the letters of the title cards, twice as large */
struct letter { char c; u8 set, first, width, drop[2]; };       /* first pattern, width in patterns; columns to leave out in the long word */
static const struct letter letters[] = {{'A', 1, 0x00, 2}, {'C', 1, 0x08, 2, {9}}, {'D', 1, 0x0C, 2}, {'G', 1, 0x14, 2}, {'I', 1, 0x1C, 1}, {'L', 1, 0x26, 2, {10, 11}}, {'M', 1, 0x2A, 3, {8, 15}},
	{'P', 1, 0x30, 2, {9}}, {'R', 1, 0x38, 2}, {'S', 1, 0x3C, 2}, {'T', 1, 0x40, 2, {12}}, {'U', 1, 0x44, 2}, {'E', 0, 0, 2}, {'N', 0, 4, 2}, {'O', 0, 8, 2, {9}}};

#define ROOM 256
struct line { int w; u8 px[16][ROOM]; };

static int letter(struct line *g, u8 *const set[2], char ch, int narrow)
{
	const struct letter *l = 0;
	for (size_t i = 0; i < sizeof letters / sizeof *letters; i++) if (letters[i].c == ch) l = &letters[i];
	if (!l) return 0;
	int x0 = 99, x1 = -1;
	u8 t[16][24];
	for (int y = 0; y < 16; y++) for (int x = 0; x < l->width * 8; x++) {
		t[y][x] = set[l->set][(l->first + x / 8 * 2 + y / 8) * 64 + y % 8 * 8 + x % 8];
		if (t[y][x]) { if (x < x0) x0 = x; if (x > x1) x1 = x; }
	}
	g->w = 0;
	for (int x = x0; x <= x1; x++) {
		if (narrow && x - x0 && (x - x0 == l->drop[0] || x - x0 == l->drop[1])) continue;
		for (int y = 0; y < 16; y++) g->px[y][g->w] = ch == 'A' && t[y][x] == 8 ? 6 : t[y][x];         /* its thin stroke is dithered, which shows at twice the size */
		g->w++;
	}
	return 1;
}
static int face(const u8 *r, int w, int last) { int k = -1; for (int x = 0; x < w; x++) if (r[x] > 1) { k = x; if (!last) break; } return k; }

/* The letters stand as close as their shapes allow: so many pixels remain between them, where the shadow is seen. A letter's
 * shadow never covers its neighbour. */
static int word(struct line *o, u8 *const set[2], const char *s, int narrow, int apart)
{
	struct line a, b, *g = &a, *last = 0;
	int x = 0;
	memset(o, 0, sizeof *o);
	for (; *s; s++) {
		if (*s == ' ') { x += last ? last->w + 9 : 9; last = 0; continue; }
		if (!letter(g, set, *s, narrow)) return 0;
		if (last) {
			int far = -999;
			for (int y = 0; y < 16; y++) for (int j = y ? y - 1 : 0; j < 16 && j < y + 2; j++) {
				int e = face(last->px[y], last->w, 1), f = face(g->px[j], g->w, 0);
				if (e >= 0 && f >= 0 && e + 1 + apart - f > far) far = e + 1 + apart - f;
			}
			x += far;
		}
		if (x < 0 || x + g->w > ROOM) return 0;
		for (int y = 0; y < 16; y++) for (int i = 0; i < g->w; i++) {
			int v = g->px[y][i];
			if (v && !(o->px[y][x + i] && v == 1)) o->px[y][x + i] = v;
		}
		if (x + g->w > o->w) o->w = x + g->w;
		last = g; g = g == &a ? &b : &a;
	}
	return 1;
}

int art_gold(struct pic8 *p, const u8 *rom, const char *const *words, int nwords, int apart)
{
	u8 *set[2] = {nemesis(rom + CARD_CG1), nemesis(rom + CARD_CG2)};
	static struct line l[2];
	int ok = set[0] && set[1], wide = 0;
	for (int i = 0; ok && i < nwords; i++) { ok = word(&l[i], set, words[i], !strcmp(words[i], "COMPILATION"), apart); if (l[i].w > wide) wide = l[i].w; }
	free(set[0]); free(set[1]);
	const int gap = 6, m = 2;
	if (!ok || !pic(p, (wide * 2 + 4 + 1) & ~1, 32 * nwords + gap * (nwords - 1) + m * 2)) return 0;
	for (int n = 0; n < nwords; n++) {
		int x0 = (p->w - l[n].w * 2) / 2, y0 = m + n * (32 + gap);
		#define AT(y, x) ((unsigned)(y) < 16 && (unsigned)(x) < (unsigned)l[n].w ? l[n].px[y][x] : 0)
		for (int y = 0; y < 16; y++) for (int x = 0; x < l[n].w; x++) {
			/* twice the size with smooth diagonals (the EPX rule) */
			int c = AT(y, x), u = AT(y - 1, x), r = AT(y, x + 1), f = AT(y, x - 1), d = AT(y + 1, x);
			int q[4] = {f == u && f != d && u != r ? u : c, u == r && u != f && r != d ? r : c, d == f && d != r && f != u ? f : c, r == d && r != u && d != f ? d : c};
			for (int k = 0; k < 4; k++) if (q[k]) {
				int yy = y * 2 + k / 2;
				p->px[(y0 + yy) * p->w + x0 + x * 2 + k % 2] = q[k] == 1 ? 1 : 3 + yy * 3 + (q[k] == 6 ? 0 : q[k] == 7 ? 1 : 2);
			}
		}
	}
	/* the outline */
	u8 *was = malloc((size_t)p->w * p->h);
	if (!was) return 0;
	memcpy(was, p->px, (size_t)p->w * p->h);
	for (int y = 0; y < p->h; y++) for (int x = 0; x < p->w; x++) if (!was[y * p->w + x]) {
		int near = 0;
		for (int j = y ? y - 1 : 0; j < p->h && j < y + 2; j++) for (int i = x ? x - 1 : 0; i < p->w && i < x + 2; i++) near |= was[j * p->w + i] > 0;
		if (near) p->px[y * p->w + x] = 2;
	}
	free(was);
	colour(p, 0, 0, 0, 0, 0); colour(p, 1, 0, 0, 0, 255); colour(p, 2, 0, 0, 40, 255);
	static const double stop[3] = {0, .45, 1}, gold[3][3] = {{255, 255, 200}, {255, 236, 60}, {255, 150, 0}}, shade[3] = {1, .9, .78};
	for (int y = 0; y < 32; y++) {
		double t = y / 31., c[3] = {0};
		for (int k = 0; k < 2; k++) if (stop[k] <= t && t <= stop[k + 1])
			for (int i = 0; i < 3; i++) c[i] = gold[k][i] + (gold[k + 1][i] - gold[k][i]) * (t - stop[k]) / (stop[k + 1] - stop[k]);
		for (int k = 0; k < 3; k++) colour(p, 3 + y * 3 + k, (int)(c[0] * shade[k]), (int)(c[1] * shade[k]), (int)(c[2] * shade[k]), 255);
	}
	return 1;
}

/* ------------------------------------------------------------ small lines */
int art_push(struct pic8 *p, const u8 *rom)
{
	static const char text[] = "PUSH START";
	u8 *font = nemesis(rom + SMALL_CG);
	if (!font || !pic(p, 80, 8)) { free(font); return 0; }
	for (int i = 0; i < 10; i++) if (text[i] != ' ')
		for (int y = 0; y < 8; y++) memcpy(p->px + y * 80 + i * 8, font + (14 + text[i] - 'A') * 64 + y * 8, 8);
	free(font);
	for (int i = 0; i < 16; i++) colour(p, i, 0, 0, 0, i ? 255 : 0);
	colour(p, 6, 255, 255, 255, 255); colour(p, 7, 182, 182, 182, 255);
	return 1;
}

/* ------------------------------------------------------------ the port's own letters and background */
int art_letter(u8 px[9][9], int ch)
{
	int w = 0;
	memset(px, 0, 81);
	if (ch < 32 || ch > 126) return 0;
	const unsigned char *g = font8x8[ch - 32];
	for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (g[y] >> x & 1) px[y + 1][x + 1] = 1;
	for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (g[y] >> x & 1) { px[y][x] = 2; if (x >= w) w = x + 1; }
	return w;
}

/* letters stand closely, the shadow is the gap between them */
static int label_width(const char *t) { u8 g[9][9]; int w = 0; for (; *t; t++) w += *t == ' ' ? 5 : art_letter(g, *t) + 1; return w; }

int art_labels(struct pic8 *p, int w, int h, const struct label *l, int n)
{
	if (!pic(p, w, h)) return 0;
	for (; n--; l++) {
		int x = l->x < 0 ? w + l->x - label_width(l->text) : l->x ? l->x : (w - label_width(l->text)) / 2;
		for (const char *t = l->text; *t; t++) {
			u8 g[9][9];
			int k = art_letter(g, *t), x0 = 0;
			if (*t == ' ') { x += 5; continue; }
			while (x0 < 8 && !g[0][x0] && !g[1][x0] && !g[2][x0] && !g[3][x0] && !g[4][x0] && !g[5][x0] && !g[6][x0] && !g[7][x0]) x0++;
			for (int j = 0; j < 9; j++) for (int i = x0; i < 9; i++) {
				int u = x + i, v = l->y + j;
				if (!g[j][i] || u < 0 || u >= w || v < 0 || v >= h) continue;
				u8 *q = &p->px[v * w + u];
				if (g[j][i] == 2) *q = l->colour == 'y' ? 3 : 2;
				else if (!*q) *q = 1;
			}
			x += k + 1;
		}
	}
	for (int i = 0; i < 16; i++) colour(p, i, 0, 0, 0, i ? 255 : 0);
	colour(p, 2, 255, 255, 255, 255); colour(p, 3, 255, 219, 0, 255);
	return 1;
}

int art_label(struct pic8 *p, char c, const char *text)
{
	int w = (label_width(text) + 1 + 7) & ~7;
	return art_labels(p, w, 9, &(struct label){0, 0, c, text}, 1);
}

const u8 diamond_colours[6][3] = {{10, 22, 96}, {16, 34, 130}, {24, 48, 164}, {34, 66, 198}, {46, 86, 226}, {70, 112, 244}};
int diamond(int x, int y)
{
	int u = (x + y) & 31, v = (x - y) & 31, e = u < v ? u : v;
	if (31 - u < e) e = 31 - u;
	if (31 - v < e) e = 31 - v;
	if (!u || !v) return 0;
	if (u == 1 || v == 1) return 4;
	if (u == 31 || v == 31) return 1;
	return e < 5 ? 3 : e == 8 ? 1 : 2;
}
int art_diamond(struct pic8 *p)
{
	if (!pic(p, DIAMOND, DIAMOND)) return 0;
	for (int y = 0; y < DIAMOND; y++) for (int x = 0; x < DIAMOND; x++) p->px[y * DIAMOND + x] = diamond(x, y);
	for (int i = 0; i < 16; i++) colour(p, i, diamond_colours[i % 6][0], diamond_colours[i % 6][1], diamond_colours[i % 6][2], 255);
	return 1;
}

u8 *art_part(const u32 *s, int x0, int y0, int w, int h, int ow, int oh)
{
	static const u8 bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
	u8 *o = malloc((size_t)ow * oh * 4);
	double kx = (double)w / ow, ky = (double)h / oh;
	if (o) for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) {
		double ax = x0 + i * kx, bx = ax + kx, ay = y0 + j * ky, by = ay + ky, t[3] = {0}, n = 0;
		for (int y = (int)ay; y < 224 && y < by; y++) for (int x = (int)ax; x < 320 && x < bx; x++) {
			double f = ((by < y + 1 ? by : y + 1) - (ay > y ? ay : y)) * ((bx < x + 1 ? bx : x + 1) - (ax > x ? ax : x));
			for (int c = 0; c < 3; c++) t[c] += (s[y * 320 + x] >> (16 - c * 8) & 255) * f;
			n += f;
		}
		for (int c = 0; c < 3; c++) {                           /* the console has only 32 steps: spread the difference */
			int v = (int)(t[c] / n * 31 / 255 + bayer[j & 3][i & 3] / 16. * .9 + .05);
			o[(j * ow + i) * 4 + c] = (v > 31 ? 31 : v) << 3;
		}
		o[(j * ow + i) * 4 + 3] = 255;
	}
	return o;
}
