/* Pictures that are made from the games' own graphics */
#ifndef ART_H
#define ART_H
#include "sprite.h"

/* rom: the patched image of the cartridge. The caller frees px. They return 0 if the data in the ROM is not as expected. */
int art_back(struct pic8 *p, const u8 *rom, int n);             /* background of the title screen, 4 phases */
int art_gold(struct pic8 *p, const u8 *rom, const char *const *words, int nwords, int apart);   /* the letters of Sonic 2's title cards */
int art_push(struct pic8 *p, const u8 *rom);

/* the port's own small letters, and the background of the game select screen */
struct label { int x, y; char colour; const char *text; };      /* colour: 'w'hite or 'y'ellow; x < 0: ends -x pixels before the right edge; 0: in the middle */
int art_labels(struct pic8 *p, int w, int h, const struct label *l, int n);
int art_label(struct pic8 *p, char colour, const char *text);   /* one line, as large as it has to be */
int art_letter(u8 px[9][9], int ch);                            /* 1: shadow, 2: letter; its width without the shadow */
#define DIAMOND 32                                              /* the pattern repeats after so many pixels */
int art_diamond(struct pic8 *p);
extern const u8 diamond_colours[6][3];
int diamond(int x, int y);                                      /* one pixel: number of its colour */
u8 *art_part(const u32 *screen, int x, int y, int w, int h, int ow, int oh);    /* a part of a screen, reduced, RGBA */

/* the screen with the controls as 320 x 224 pixels RGBA. pad: a picture of the controller (RGBA) or NULL */
struct rgba { int w, h; u8 *px; };
u8 *art_controls(const u8 *rom, const struct rgba *pad);
#endif
