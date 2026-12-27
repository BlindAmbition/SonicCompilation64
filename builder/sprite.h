/* Libdragon's sprite files, as mksprite writes them (without compression) */
#ifndef SPRITE_H
#define SPRITE_H
#include "../src/types.h"

typedef struct { unsigned char *p; size_t n; } blob;

struct pic8 {                           /* a picture with a palette */
	int w, h, ncol;
	u8 *px;                         /* one byte per pixel */
	u8 pal[256][4];                 /* red, green, blue, alpha */
};

blob sprite_ci(const struct pic8 *p, int bits);                 /* 4 or 8 bits per pixel */
blob sprite_rgba16(const u8 *rgba, int w, int h);
#endif
