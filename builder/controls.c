/* The screen that explains the buttons. The symbols of the buttons are drawn here, and so is the controller, unless there is a
 * picture of it. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "art.h"

#define W 320
#define H 224
typedef struct { double r, g, b; } col;
typedef struct { double cx, cy, r; col c; int shaded; } paint;
#define C3(r, g, b) ((col){r, g, b})
#define FLAT(c) ((paint){0, 0, 0, c, 0})

static col px[W * H];

static void blend(int x, int y, col c, double a)
{
	if (a <= 0 || x < 0 || x >= W || y < 0 || y >= H) return;
	col *o = &px[y * W + x];
	o->r = (int)(o->r + (c.r - o->r) * a + .5);
	o->g = (int)(o->g + (c.g - o->g) * a + .5);
	o->b = (int)(o->b + (c.b - o->b) * a + .5);
}

/* a little lighter at the upper left */
static col colour(const paint *p, double x, double y)
{
	if (!p->shaded) return p->c;
	if (p->shaded == 2) { double d = (y - p->cy) / p->r * 46; return C3((int)(206 - d), (int)(208 - d), (int)(216 - d)); }
	double a = x - p->cx + p->r * .45, b = y - p->cy + p->r * .45, k = 1 - sqrt(a * a + b * b) / (p->r * 1.3);
	k = (k > 0 ? k : 0) * .55;
	return C3((int)(p->c.r + (255 - p->c.r) * k), (int)(p->c.g + (255 - p->c.g) * k), (int)(p->c.b + (255 - p->c.b) * k));
}

/* anti-aliased shapes: 4 x 4 points are looked at in every pixel */
struct form { int kind; double a, b, c, d, e, f; };             /* 0: disc x y r; 1: box x0 y0 x1 y1 r; 2: bar xa ya xb yb ra rb */
static int inside(const struct form *s, double x, double y)
{
	if (s->kind == 0) return (x - s->a) * (x - s->a) + (y - s->b) * (y - s->b) <= s->c * s->c;
	if (s->kind == 1) {
		double r = s->e, dx = fmax(fmax(s->a + r - x, x - s->c + r), 0), dy = fmax(fmax(s->b + r - y, y - s->d + r), 0);
		return s->a <= x && x <= s->c && s->b <= y && y <= s->d && dx * dx + dy * dy <= r * r;
	}
	double dx = s->c - s->a, dy = s->d - s->b, t = fmax(0, fmin(1, ((x - s->a) * dx + (y - s->b) * dy) / (dx * dx + dy * dy))), r = s->e + (s->f - s->e) * t;
	double u = x - s->a - t * dx, v = y - s->b - t * dy;
	return u * u + v * v <= r * r;
}
static void shape(double x0, double y0, double x1, double y1, struct form s, paint p)
{
	for (int y = (int)y0; y <= (int)y1; y++) for (int x = (int)x0; x <= (int)x1; x++) {
		int k = 0;
		for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) k += inside(&s, x + (i + .5) / 4, y + (j + .5) / 4);
		if (k) blend(x, y, colour(&p, x + .5, y + .5), k / 16.);
	}
}
static void disc(double x, double y, double r, paint p) { shape(x - r, y - r, x + r, y + r, (struct form){0, x, y, r, 0, 0, 0}, p); }
static void box(double x0, double y0, double x1, double y1, double r, col c) { shape(x0, y0, x1, y1, (struct form){1, x0, y0, x1, y1, r, 0}, FLAT(c)); }
static void bar(double xa, double ya, double xb, double yb, double ra, double rb, paint p)
{
	double m = fmax(ra, rb);
	shape(fmin(xa, xb) - m, fmin(ya, yb) - m, fmax(xa, xb) + m, fmax(ya, yb) + m, (struct form){2, xa, ya, xb, yb, ra, rb}, p);
}
static void panel(int x0, int y0, int x1, int y1)
{
	struct form s = {1, x0, y0, x1, y1, 5, 0};
	for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (inside(&s, x + .5, y + .5)) blend(x, y, C3(0, 0, 24), .62);
}

/* ------------------------------------------------------------ letters */
static const col yellow = {255, 219, 0}, white = {255, 255, 255};
static int letter(int x, int y, int ch, col c)
{
	u8 g[9][9];
	int w = art_letter(g, ch);
	for (int j = 0; j < 9; j++) for (int i = 0; i < 9; i++) if (g[j][i]) blend(x + i, y + j, g[j][i] == 1 ? C3(0, 0, 0) : c, 1);
	return w;
}
static void text(int x, int y, const char *s, col c) { for (; *s; s++, x += 8) if (*s != ' ') letter(x, y, *s, c); }
/* the same with less room between the letters */
static void narrow(int x, int y, const char *s, col c) { for (; *s; s++) x += *s == ' ' ? 5 : letter(x, y, *s, c) + 1; }

/* ------------------------------------------------------------ button symbols, 13 pixels high */
#define WHITE C3(255, 255, 255)
#define DARK C3(20, 20, 28)
#define BLUE C3(38, 84, 214)
#define GREEN C3(0, 146, 70)
#define YELLOW C3(246, 190, 20)
#define RED C3(214, 34, 34)
#define GREY C3(92, 94, 104)
#define LIGHT C3(176, 178, 188)
#define SHADED(c, x, y, r) ((paint){x, y, r, c, 1})

static int glyph(int x, int y, char g, col c)
{
	static const struct { char c; const char *row[7]; } t[] = {
		{'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}}, {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
		{'C', {".####", "#....", "#....", "#....", "#....", "#....", ".####"}}, {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
		{'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}}, {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
		{'S', {".###", "#...", "#...", ".##.", "...#", "...#", "###."}}, {'T', {"###", ".#.", ".#.", ".#.", ".#.", ".#.", ".#."}},
		{'a', {".##.", "#..#", "#..#", "####", "#..#", "#..#", "#..#"}}, {'r', {"###.", "#..#", "#..#", "###.", "#.#.", "#..#", "#..#"}}};
	for (size_t k = 0; k < sizeof t / sizeof *t; k++) if (t[k].c == g) {
		for (int j = 0; j < 7; j++) for (int i = 0; t[k].row[j][i]; i++) if (t[k].row[j][i] == '#') blend(x + i, y + j, c, 1);
		return x + (int)strlen(t[k].row[0]) + 1;
	}
	return x;
}

/* draws a symbol with its upper left corner at x, y and returns the x after it.
 * A B C Z L R: buttons; a b c: those of the Mega Drive; S: Start; P: directions, D: down; J: stick; + */
static int button(int x, int y, char n)
{
	double mx = x + 6.5, my = y + 6.5;
	switch (n) {
	case 'A': case 'B': case 'C':
		disc(mx, my, 6.9, FLAT(DARK));
		disc(mx, my, 5.9, SHADED(n == 'A' ? BLUE : n == 'B' ? GREEN : YELLOW, mx, my, 6));
		glyph(x + 4, y + 3, n, n == 'C' ? DARK : WHITE);
		return x + 13;
	case 'a': case 'b': case 'c':                           /* the Mega Drive's buttons: black */
		disc(mx, my, 6.9, FLAT(C3(168, 170, 182)));
		disc(mx, my, 5.9, SHADED(C3(14, 14, 18), mx, my, 5));
		glyph(x + 4, y + 3, n - 32, WHITE);
		return x + 13;
	case 'Z': case 'L': case 'R':
		box(x, y, x + 13, y + 13, 3.5, DARK);
		box(x + 1, y + 1, x + 12, y + 12, 2.8, GREY);
		box(x + 2, y + 1.4, x + 11, y + 3, .8, C3(150, 152, 162));
		glyph(x + 4, y + 3, n, WHITE);
		return x + 13;
	case 'S':
		box(x, y + .5, x + 27, y + 12.5, 5.9, DARK);
		box(x + 1, y + 1.5, x + 26, y + 11.5, 4.9, RED);
		box(x + 4, y + 2, x + 23, y + 3, .5, C3(240, 120, 120));
		{ int g = x + 3; for (const char *k = "STarT"; *k; k++) g = glyph(g, y + 3, *k, WHITE); }
		return x + 27;
	case 'P': case 'D':
		for (int d = 0; d < 2; d++) {
			box(x + 4 + d, y + d, x + 9 - d, y + 13 - d, 1.2, d ? GREY : DARK);
			box(x + d, y + 4 + d, x + 13 - d, y + 9 - d, 1.2, d ? GREY : DARK);
		}
		box(x + 5, y + 5, x + 8, y + 8, .1, GREY);
		if (n == 'D') box(x + 5, y + 7.5, x + 8, y + 12, .8, C3(255, 236, 90));
		return x + 13;
	case 'J':
		disc(mx, my, 6.9, FLAT(DARK));
		disc(mx, my, 5.9, FLAT(GREY));
		disc(mx, my, 3.9, FLAT(DARK));
		disc(mx, my, 3.2, SHADED(LIGHT, mx, my, 3.4));
		return x + 13;
	case '+':
		for (int i = 0; i < 5; i++) { blend(x + 2 + i, y + 7, DARK, 1); blend(x + 4, y + 5 + i, DARK, 1); }
		for (int i = 0; i < 5; i++) { blend(x + 1 + i, y + 6, WHITE, 1); blend(x + 3, y + 4 + i, WHITE, 1); }
		return x + 8;
	}
	return x;
}

/* ------------------------------------------------------------ the controller: a plain drawing that shows where the buttons are */
static void diagram(double x, double y)
{
	#define X(v) (x + (v))
	#define Y(v) (y + (v))
	for (int i = 0; i < 2; i++) {                           /* L and R */
		int a = i ? 88 : 14, b = i ? 118 : 44;
		box(X(a), Y(7), X(b), Y(24), 6, DARK);
		box(X(a + 1.3), Y(8.3), X(b - 1.3), Y(24), 5, GREY);
	}
	for (int i = 0; i < 2; i++) {
		double g = i ? 0 : 1.4;
		paint p = i ? (paint){0, y, 100, DARK, 2} : FLAT(DARK);
		bar(X(24), Y(34), X(17), Y(84), 19 + g, 11.5 + g, p);
		bar(X(108), Y(34), X(115), Y(84), 19 + g, 11.5 + g, p);
		bar(X(66), Y(40), X(66), Y(88), 17 + g, 11 + g, p);
		bar(X(26), Y(33), X(106), Y(33), 20 + g, 20 + g, p);
	}
	for (int i = 0; i < 2; i++) {                           /* directions */
		double d = i * 1.1;
		box(X(21.5 + d), Y(20 + d), X(30.5 - d), Y(47 - d), 1.8, i ? C3(70, 72, 82) : DARK);
		box(X(12.5 + d), Y(29 + d), X(39.5 - d), Y(38 - d), 1.8, i ? C3(70, 72, 82) : DARK);
	}
	box(X(22.6), Y(30.1), X(29.4), Y(36.9), .2, C3(70, 72, 82));
	disc(X(66), Y(33), 5.6, FLAT(DARK));                    /* Start and the stick */
	disc(X(66), Y(33), 4.5, SHADED(RED, X(66), Y(33), 4.6));
	disc(X(66), Y(57), 11.5, FLAT(DARK));
	disc(X(66), Y(57), 10.2, FLAT(C3(128, 130, 140)));
	disc(X(66), Y(57), 6.8, FLAT(DARK));
	disc(X(66), Y(57), 5.7, SHADED(LIGHT, X(66), Y(57), 6));
	const struct { double x, y, r; col c; } b[6] = {{94, 34, 5.6, GREEN}, {102, 44, 5.6, BLUE}, {110, 19.5, 3.9, YELLOW}, {103, 26.5, 3.9, YELLOW}, {117, 26.5, 3.9, YELLOW}, {110, 33.5, 3.9, YELLOW}};
	for (int i = 0; i < 6; i++) {
		disc(X(b[i].x), Y(b[i].y), b[i].r + 1, FLAT(DARK));
		disc(X(b[i].x), Y(b[i].y), b[i].r, SHADED(b[i].c, X(b[i].x), Y(b[i].y), b[i].r));
	}
}

/* a picture, reduced to fit */
static void photo(const struct rgba *p, double x, double y, double w, double h)
{
	int x0 = p->w, x1 = 0, y0 = p->h, y1 = 0;
	for (int v = 0; v < p->h; v++) for (int u = 0; u < p->w; u++) if (p->px[((size_t)v * p->w + u) * 4 + 3] > 20) {
		if (u < x0) x0 = u;
		if (u >= x1) x1 = u + 1;
		if (v < y0) y0 = v;
		if (v >= y1) y1 = v + 1;
	}
	if (x0 >= x1) return;
	double k = fmax((x1 - x0) / w, (y1 - y0) / h);
	int ow = (int)((x1 - x0) / k), oh = (int)((y1 - y0) / k), ox = (int)x + ((int)w - ow) / 2, oy = (int)y + ((int)h - oh) / 2;
	for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) {
		double ax = x0 + i * k, bx = x0 + (i + 1) * k, ay = y0 + j * k, by = y0 + (j + 1) * k, t[5] = {0};
		for (int v = (int)ay; v < p->h && v < (int)by + 1; v++) {
			double fy = fmin(by, v + 1) - fmax(ay, v);
			for (int u = (int)ax; u < p->w && u < (int)bx + 1; u++) {
				double f = fy * (fmin(bx, u + 1) - fmax(ax, u));
				const u8 *q = p->px + ((size_t)v * p->w + u) * 4;
				double a = f * q[3] / 255;
				for (int c = 0; c < 3; c++) t[c] += q[c] * a;
				t[3] += a;
				t[4] += f;
			}
		}
		if (t[3] > 0) blend(ox + i, oy + j, C3(t[0] / t[3], t[1] / t[3], t[2] / t[3]), t[3] / t[4]);
	}
}

/* ------------------------------------------------------------ the screen */
static void line(int x, int y, const char *buttons, const char *what)
{
	for (; *buttons; buttons++) x = button(x, y, *buttons) + (*buttons == '+' ? 0 : 2);
	text(x + 4, y + 3, what, white);
}

u8 *art_controls(const u8 *rom, const struct rgba *pad)
{
	static const char *const word[] = {"CONTROLS"};
	struct pic8 p;
	if (!art_gold(&p, rom, word, 1, 2)) return NULL;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { const u8 *c = diamond_colours[diamond(x, y)]; px[y * W + x] = C3(c[0], c[1], c[2]); }
	for (int y = 0; y < p.h / 2; y++) for (int x = 0; x < p.w / 2; x++) {           /* golden letters, at their normal size */
		double t[3] = {0}, n = 0;
		for (int k = 0; k < 4; k++) { const u8 *c = p.pal[p.px[(y * 2 + k / 2) * p.w + x * 2 + k % 2]]; if (c[3]) { t[0] += c[0]; t[1] += c[1]; t[2] += c[2]; n++; } }
		if (n) blend((W - p.w / 2) / 2 + x, 9 + y, C3(t[0] / n, t[1] / n, t[2] / n), n / 4);
	}
	free(p.px);
	panel(6, 32, 142, 135);
	if (pad) photo(pad, 9, 34, 130, 99);
	else diagram(8, 28);
	panel(6, 139, 142, 201);
	text(13, 144, "ALL GAMES", yellow);
	line(13, 153, "JP", "MOVE");
	line(13, 167, "S", "PAUSE");
	line(13, 183, "L+R+A", "");
	narrow(80, 181, "MENU", white);
	narrow(79, 190, "IN PAUSE", white);
	int x = 150;
	panel(146, 32, 314, 89);
	text(x, 37, "SONIC THE HEDGEHOG", yellow);
	text(x, 47, "SONIC THE HEDGEHOG 2", yellow);
	line(x, 58, "ABCZ", "JUMP");
	line(x, 73, "D+A", "SPIN DASH");
	panel(146, 93, 314, 156);
	text(x, 98, "MEAN BEAN MACHINE", yellow);
	line(x, 109, "A", "TURN LEFT");
	line(x, 124, "BCZ", "TURN RIGHT");
	line(x, 139, "D", "DROP FASTER");
	/* which button stands for which one of the Mega Drive */
	panel(146, 160, 314, 201);
	text(x, 169, "MEGA DRIVE", yellow);
	text(x, 185, "NINTENDO 64", yellow);
	static const struct { int x; char md; const char *n64; } t[3] = {{243, 'a', "B"}, {263, 'b', "A"}, {283, 'c', "CZ"}};
	for (int i = 0; i < 3; i++) {
		x = t[i].x;
		button(x + 7 * ((int)strlen(t[i].n64) - 1), 166, t[i].md);
		for (const char *b = t[i].n64; *b; b++) x = button(x, 182, *b) + 1;
	}
	text(84, 209, "BACK - START BUTTON", yellow);
	u8 *out = malloc(W * H * 4);
	if (out) for (int i = 0; i < W * H; i++) { out[i * 4] = (u8)px[i].r; out[i * 4 + 1] = (u8)px[i].g; out[i * 4 + 2] = (u8)px[i].b; out[i * 4 + 3] = 255; }
	return out;
}
