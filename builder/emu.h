/* Runs a game for a moment, to take sounds and pictures from it */
#ifndef EMU_H
#define EMU_H
#include "../src/types.h"

struct emu_step { int frame; char kind; u32 a, b; };    /* 'K' keys, 'W' word to memory, 'B' byte to memory, 'Z' byte to the sound program's memory,
                                                         * 'P' keep the picture; 0: the end */

struct emu_result {
	s16 *sound; int samples;                /* stereo */
	double rate;
	u32 picture[320 * 224];
};

enum { KEY_UP = 1, KEY_DOWN = 2, KEY_LEFT = 4, KEY_RIGHT = 8, KEY_B = 16, KEY_C = 32, KEY_A = 64, KEY_START = 128 };

/* rom: as on the cartridge "Sonic Compilation"; game: see ../src/machine.h. NULL or what went wrong */
const char *emu_run(struct emu_result *r, const u8 *rom, u32 size, int game, int frames, const struct emu_step *steps, void (*tick)(void *ctx, int percent), void *ctx);
#endif
