/* The opening, once after power on: console logo, "Sonic Team presents", title screen.
 * No game is loaded yet, so its cartridge memory holds the pictures. All times are in fields, 60 a second. */
#include <libdragon.h>
#include "../types.h"
#include "../pcm.h"
#include "intro.h"

#define TOP 8                                   /* the games' 224 lines sit in the middle of the 240 */
#define BLACK_IN 45                             /* gives the TV time to find the picture */

/* the logo moves as in Super Smash Bros.: up from the bottom, slower and slower, out of the dark */
#define SLIDE 16
#define HOLD 24
#define FADE 10
#define LOGO_X 96
#define LOGO_Y 65
#define LOGO_WAY 155                            /* how far below its place it starts */

enum { LOGO, TEAM, BACK0, BACK1, BACK2, BACK3, NAME, PUSH, CREDIT, NPIC };
static const char *const files[NPIC] = {"n64logo.sprite", "sonicteam.sprite", "back0.sprite", "back1.sprite", "back2.sprite", "back3.sprite", "name.sprite", "push.sprite", "credit.sprite"};
static sprite_t *pic[NPIC];

/* bright: 0 (black) to 255 */
static void mode(int bright, rdpq_filter_t filter)
{
	rdpq_set_mode_standard();
	rdpq_mode_combiner(RDPQ_COMBINER1((TEX0, 0, PRIM, 0), (0, 0, 0, TEX0)));
	rdpq_mode_alphacompare(1);
	rdpq_mode_dithering(bright == 255 ? DITHER_NONE_NONE : DITHER_BAYER_NONE);   /* never the alpha: the empty pixels must stay empty */
	rdpq_mode_filter(filter);
	rdpq_set_prim_color(RGBA32(bright, bright, bright, 255));
}

static void draw(sprite_t *s, float x, float y, int bright, float scale)
{
	mode(bright, scale == 1 ? FILTER_POINT : FILTER_BILINEAR);
	if (scale == 1) rdpq_sprite_blit(s, x, y, NULL);
	else rdpq_sprite_blit(s, x, y, &(rdpq_blitparms_t){.cx = s->width / 2, .cy = s->height / 2, .scale_x = scale, .scale_y = scale, .filtering = true});
}

static void dark(int fields) { while (fields--) scene_end(scene_begin()); }

static void picture(sprite_t *s, float x, float y, int bright)
{
	void *fb = scene_begin();
	if (bright > 0) draw(s, x, y, bright, 1);
	scene_end(fb);
}

static void logo(void)
{
	for (int t = 0; t < SLIDE + HOLD + FADE; t++) {
		int left = t < SLIDE ? SLIDE - t : 0, out = t - SLIDE - HOLD;
		int bright = t < SLIDE ? t * 255 / SLIDE : out > 0 ? 255 - out * 255 / FADE : 255;
		picture(pic[LOGO], LOGO_X, LOGO_Y + LOGO_WAY * left * left / (float)(SLIDE * SLIDE), bright);
	}
}

static void team(void)
{
	for (int t = 1; t <= 60; t++) picture(pic[TEAM], 0, TOP, t * 255 / 60);
	pcm_effect(dfs_rom_addr("ring.pcm"), 256);
	for (int t = 0; t < 30; t++) picture(pic[TEAM], 0, TOP, 255);
	for (int t = 59; t >= 0; t--) picture(pic[TEAM], 0, TOP, t * 255 / 60);
}

/* the words in the background change exactly as on Sonic 2's options screen */
static sprite_t *background(u32 t)
{
	static const struct { u8 pic, fields; } step[6] = {{0, 200}, {1, 6}, {2, 6}, {3, 200}, {2, 6}, {1, 6}};
	t %= 424;
	int i = 0;
	while (t >= step[i].fields) t -= step[i++].fields;
	return pic[BACK0 + step[i].pic];
}

/* In the game this background stands still. Here it also drifts to the left; its pattern repeats after every word, so
 * the strip that opens up on the right is filled from further left in the same picture. */
#define WORD 48
#define DRIFT 128                               /* pixels in 256 fields; 0: stands still, as in the game */
static void backdrop(u32 t, int bright)
{
	sprite_t *s = background(t);
	int x = (t * DRIFT >> 8) % WORD;
	mode(bright, FILTER_POINT);
	rdpq_sprite_blit(s, 0, TOP, &(rdpq_blitparms_t){.s0 = x, .width = 320 - x});
	if (x) rdpq_sprite_blit(s, 320 - x, TOP, &(rdpq_blitparms_t){.s0 = 320 - 6 * WORD, .width = x});
}

static void title(void)
{
	u32 out = 0;
	pcm_play(PCM_MUSIC, dfs_rom_addr("title.pcm"), 256);
	for (u32 t = 0; out < 32; t++) {
		void *fb = scene_begin();
		int bright = out ? 255 - out * 8 : 255;
		if (!out && joypad_get_buttons_pressed(JOYPAD_PORT_1).start) { out = 1; accept_sound(); pcm_fade(PCM_MUSIC, 32 * 444); }
		else if (out) out++;
		backdrop(t, bright);
		/* the name pops up: a little too large for a moment, then its real size */
		float s = t < 9 ? (t + 1) * .1181f : t < 17 ? 1.0629f - (t - 8) * .00786f : 1;
		sprite_t *n = pic[NAME];
		if (s == 1) draw(n, (320 - n->width) / 2, 120 - n->height / 2, bright, 1);
		else draw(n, 160, 120, bright, s);
		if (t >= 30 && (t - 30) % 60 < 40) draw(pic[PUSH], 120, TOP + 176, bright, 1);
		draw(pic[CREDIT], (320 - pic[CREDIT]->width) / 2, TOP + 212, bright, 1);
		scene_end(fb);
	}
	pcm_stop(PCM_MUSIC);
}

void intro_run(void *scratch, u32 size)
{
	u8 *p = scratch;
	for (int i = 0; i < NPIC; i++) {
		int f = dfs_open(files[i]);
		pic[i] = NULL;
		if (f < 0 && i <= TEAM) continue;       /* built without this picture: its scene is left out */
		dfs_close(f);
		u32 n = load_file(p, files[i], size);
		pic[i] = sprite_load_buf(p, n);
		n = (n + 63) & ~63;
		p += n; size -= n;
	}
	dark(BLACK_IN);
	if (pic[LOGO]) { logo(); dark(30); }
	if (pic[TEAM]) { team(); dark(10); }
	title();
	dark(3);                                /* all three buffers black before the memory is used again */
	rspq_wait();
	for (int i = 0; i < NPIC; i++) if (pic[i]) sprite_free(pic[i]);
}

/* The screen with the controls fades in over the game select screen, and out again when Start or B is pressed. */
void controls_run(void *scratch, u32 size, void (*behind)(void *fb))
{
	int f = dfs_open("controls.sprite");
	if (f < 0) return;
	dfs_close(f);
	sprite_t *s = sprite_load_buf(scratch, load_file(scratch, "controls.sprite", size));
	pcm_effect(dfs_rom_addr("points.pcm"), 256);
	for (int a = 0, way = 32; a >= 0; ) {
		void *fb = scene_begin();
		joypad_buttons_t b = joypad_get_buttons_pressed(JOYPAD_PORT_1), c = joypad_get_buttons_pressed(JOYPAD_PORT_2);
		if (a > 255 && (b.start || b.b || c.start || c.b)) { way = -32; pcm_effect(dfs_rom_addr("points.pcm"), 256); }
		if (a <= 255) {
			behind(fb);                     /* writes its own commands: rdpq has to be told that the chip is busy */
			rdpq_sync_pipe(); rdpq_sync_tile(); rdpq_sync_load();
			rdpq_set_scissor(0, 0, 320, 240);
		}
		rdpq_set_mode_standard();
		rdpq_mode_combiner(RDPQ_COMBINER_TEX);
		if (a <= 255) {
			rdpq_set_fog_color(RGBA32(0, 0, 0, a));
			rdpq_mode_blender(RDPQ_BLENDER((IN_RGB, FOG_ALPHA, MEMORY_RGB, INV_MUX_ALPHA)));
		}
		rdpq_sprite_blit(s, 0, TOP, NULL);
		scene_end(fb);
		if (way < 0 || a <= 255) a += way;
	}
	rspq_wait();
	sprite_free(s);
}
