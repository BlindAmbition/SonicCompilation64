/* Libdragon's sprite files, as mksprite writes them (without compression) */
#include <stdlib.h>
#include <string.h>
#include "sprite.h"

static u8 *put16(u8 *p, u32 v) { *p++ = v >> 8; *p++ = v; return p; }
static u32 rgba5551(const u8 *c) { return (c[0] >> 3) << 11 | (c[1] >> 3) << 6 | (c[2] >> 3) << 1 | (c[3] >= 128); }

/* header, pixels, then a second header with things that are not used here, then the palette */
static blob file(int w, int h, int format, size_t pixels, int ncol, u8 **px, u8 **pal)
{
	size_t ext = (8 + pixels + 7) & ~(size_t)7, end = ext + 128;
	blob b = {calloc(1, end + ((size_t)ncol * 2 + 7) / 8 * 8), end + ((size_t)ncol * 2 + 7) / 8 * 8};
	if (!b.p) return b;
	u8 *p = b.p, *e = b.p + ext;
	put16(p, w); put16(p + 2, h);
	p[5] = format | 0x80;                                   /* "has a second header" */
	p[6] = w / 16 ? w / 16 : 1; p[7] = h / 16 ? h / 16 : 1;
	put16(e, 124); put16(e + 2, 4);                         /* size, version */
	if (ncol) { put16(e + 4, end >> 16); put16(e + 6, end & 0xFFFF); }
	static const u8 parms[60] = {[4] = 0x3F, 0x80, [16] = 0x3F, 0x80, [28] = 0x45, [32] = 0xFF, 0xFF, [40] = 0x45, [44] = 0xFF, 0xFF};
	memcpy(e + 68, parms, sizeof parms);                    /* how to repeat and scale: as it is */
	int line = format == 2 ? w * 2 : format == 8 ? (w + 1) / 2 : w;
	if ((line + 7) / 8 * 8 * h <= (ncol ? 2048 : 4096)) e[65] = 0x20;       /* fits into the texture memory as a whole */
	*px = b.p + 8; *pal = b.p + end;
	return b;
}

blob sprite_ci(const struct pic8 *s, int bits)
{
	u8 *p, *pal;
	size_t line = bits == 4 ? (s->w + 1) / 2 : s->w;
	blob b = file(s->w, s->h, bits == 4 ? 8 : 9, line * s->h, s->ncol, &p, &pal);
	if (!b.p) return b;
	if (bits == 8) memcpy(p, s->px, line * s->h);
	else for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x += 2) {
		const u8 *q = s->px + (size_t)y * s->w + x;
		*p++ = q[0] << 4 | (x + 1 < s->w ? q[1] : 0);
	}
	for (int i = 0; i < s->ncol; i++) pal = put16(pal, rgba5551(s->pal[i]));
	return b;
}

blob sprite_rgba16(const u8 *c, int w, int h)
{
	u8 *p, *pal;
	blob b = file(w, h, 2, (size_t)w * h * 2, 0, &p, &pal);
	if (b.p) for (size_t i = 0; i < (size_t)w * h; i++) p = put16(p, rgba5551(c + i * 4));
	return b;
}
