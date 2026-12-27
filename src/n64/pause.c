/* A paused game gets darker and says how to go on. The game itself knows nothing about this: its picture is drawn as usual, then
 * this goes on top. */
#include <libdragon.h>
#include "../types.h"
#include "../vdp.h"
#include "intro.h"
#include "pause.h"

extern u8 m68k_ram[0x10000];

#define TOP 8                                   /* the games' 224 lines sit in the middle of the 240 */
#define STEPS 8                                 /* fields until it has its full darkness */
#define EDGE 12

enum { PAUSED, TOMENU, RESUME, NPIC };
static const char *const files[NPIC] = {"paused.sprite", "tomenu.sprite", "resume.sprite"};
static u8 art[0x2800] __attribute__((aligned(16)));
static sprite_t *pic[NPIC];
static int step, on;                            /* how dark it is; is the game paused? */

/* The two Sonic games stop everything (in a level or a special stage). In Mean Bean Machine each player has a flag of his own:
 * 7F while he plays, FF while he is paused, 0 if he does not take part. The screen is for the time when nobody plays. */
static int paused(int game)
{
	const u8 *r = m68k_ram;
	if (game == PAUSE_SONIC) return (r[0xF600] == 0x0C || r[0xF600] == 0x10) && (r[0xF63A] | r[0xF63B]);
	u32 a = r[0x0144], b = r[0x0145];
	return (a == 0xFF || b == 0xFF) && (!a || a == 0xFF) && (!b || b == 0xFF);
}

/* Mean Bean Machine writes a small red and a small blue "PAUSED" on the empty boards, which would shine through the big one:
 * six letters each, made of sprites, in a line of their own. This leaves them out of the picture, not out of the game. */
static void hide_signs(void)
{
	static u16 table[320] __attribute__((aligned(16)));
	int copied = 0;
	for (u32 i = 0; i < vdp.nseg; i++) {
		const u16 *from = (const u16 *)vdp_seg[i].sat;
		if (from == table) continue;
		if (!from) {
			from = (const u16 *)(vdp_vram + vdp_sat(vdp_seg[i].reg));
			vdp_seg[i].sat = (const u8 *)table;
		}
		if (copied++) continue;
		for (int k = 0; k < 320; k += 4) {
			u32 y = from[k], size = from[k + 1] >> 8, letter = ((from[k + 2] & 0x7FF) - 0x516) / 2;
			table[k] = y == 0xDC && !(size & ~1) && letter < 26 ? 0 : y;
			table[k + 1] = from[k + 1]; table[k + 2] = from[k + 2]; table[k + 3] = from[k + 3];
		}
	}
}

int pause_step(int game)
{
	on = paused(game);
	if (on) { if (step < STEPS) step++; }
	else if (step) step = step > 2 ? step - 2 : 0;
	if (step && game == PAUSE_BEAN) hide_signs();
	return step;
}

int pause_shows(void) { return on && step; }
void pause_reset(void) { on = step = 0; }

void pause_load(void)
{
	u8 *p = art;
	for (int i = 0; i < NPIC; i++) {
		u32 n = load_file(p, files[i], art + sizeof art - p);
		pic[i] = sprite_load_buf(p, n);
		p += (n + 15) & ~15;
	}
}

static void put(int i, int x, int y) { rdpq_sprite_blit(pic[i], x, y, NULL); }

void pause_draw(int width)
{
	/* the picture was drawn with commands of its own: rdpq has to be told that the chip is busy */
	rdpq_sync_pipe(); rdpq_sync_tile(); rdpq_sync_load();
	rdpq_set_scissor(0, 0, width, 240);
	rdpq_set_mode_standard();
	rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
	rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
	rdpq_set_prim_color(RGBA32(0, 0, 0, 128 * step / STEPS));
	rdpq_fill_rectangle(0, TOP, width, TOP + 224);
	rdpq_set_mode_standard();
	rdpq_mode_combiner(RDPQ_COMBINER_TEX_FLAT);
	rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
	rdpq_set_prim_color(RGBA32(255, 255, 255, 255 * step / STEPS));
	put(PAUSED, (width - pic[PAUSED]->width) / 2, TOP + 112 - pic[PAUSED]->height / 2);
	put(TOMENU, EDGE, TOP + 213);
	put(RESUME, width - EDGE - pic[RESUME]->width, TOP + 213);
}
