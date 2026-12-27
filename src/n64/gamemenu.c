/* The game select screen: three pictures in a row, the chosen one in the middle, as on the cartridge "Sonic Compilation". There it is a
 * program for the Mega Drive; this one is the port's own. The pictures are the title screens of the games. */
#include <libdragon.h>
#include "../types.h"
#include "../machine.h"
#include "../pcm.h"
#include "intro.h"
#include "gamemenu.h"

#define TOP 8                                   /* 224 lines in the middle of the 240, as in the games */
#define SLIDE 14                                /* fields that the pictures need to move on by one */
#define WAY 112                                 /* pixels from one picture to the next */
#define FAR 160                                 /* how bright the pictures at the sides are */
#define MIDDLE (TOP + 104)

enum { BACK, HEAD, PRESS, HINT, NAMES, PICS = NAMES + NGAME, NPIC = PICS + NGAME };
static const char *const files[NPIC] = {"menuback.sprite", "menuhead.sprite", "menupress.sprite", "menuhint.sprite",
	"menuname0.sprite", "menuname1.sprite", "menuname2.sprite", "menupic0.sprite", "menupic1.sprite", "menupic2.sprite"};
static sprite_t *pic[NPIC];
static u32 clock_;                              /* fields since the screen appeared */
static float at;                                /* the game in the middle; between two numbers while the pictures move */
static int chosen, light;                       /* 0 to 255 */

static void look(int bright, rdpq_filter_t filter)
{
	rdpq_set_mode_standard();
	rdpq_mode_combiner(RDPQ_COMBINER1((TEX0, 0, PRIM, 0), (0, 0, 0, TEX0)));
	rdpq_mode_alphacompare(1);
	rdpq_mode_dithering(bright == 255 ? DITHER_NONE_NONE : DITHER_BAYER_NONE);
	rdpq_mode_filter(filter);
	rdpq_set_prim_color(RGBA32(bright, bright, bright, 255));
}
static void put(int i, int x, int y) { look(light, FILTER_POINT); rdpq_sprite_blit(pic[i], x, y, NULL); }

static void shade(int x0, int y0, int x1, int y1)
{
	rdpq_set_mode_standard();
	rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
	rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
	rdpq_set_prim_color(RGBA32(0, 0, 24, 150));
	rdpq_fill_rectangle(x0, y0, x1, y1);
}

/* where a game stands: 0 in the middle, -1 left, 1 right; the row is a ring */
static float place(int game)
{
	float d = game - at;
	while (d > 1.5f) d -= 3;
	while (d < -1.5f) d += 3;
	return d;
}

static void picture(int game)
{
	float d = place(game), a = d < 0 ? -d : d, k = a < 1 ? a : 1;
	float size = 1 - .375f * k;
	int bright = a <= 1 ? 255 - (255 - FAR) * k : FAR * (3 - 2 * a);        /* it goes out on one side and comes back on the other */
	sprite_t *s = pic[PICS + game];
	if (bright <= 0) return;
	float x = 160 + d * WAY, w = s->width * size / 2, h = s->height * size / 2;
	int edge = k < .5f ? 255 - 220 * k * 2 : 35;                            /* a white frame around the one in the middle */
	rdpq_set_mode_standard();
	rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
	edge = edge * light / 255;
	rdpq_set_prim_color(RGBA32(edge, edge, edge, 255));
	rdpq_fill_rectangle(x - w - 2, MIDDLE - h - 2, x + w + 2, MIDDLE + h + 2);
	look(bright * light / 255, size == 1 ? FILTER_POINT : FILTER_BILINEAR);
	rdpq_sprite_blit(s, x - w, MIDDLE - h, &(rdpq_blitparms_t){.scale_x = size, .scale_y = size});
}

static void screen(void *fb)
{
	(void)fb;
	/* the pattern drifts slowly */
	int o = clock_ / 6 % 32;
	look(light, FILTER_POINT);
	rdpq_sprite_upload(TILE0, pic[BACK], &(rdpq_texparms_t){.s.repeats = REPEAT_INFINITE, .t.repeats = REPEAT_INFINITE});
	rdpq_texture_rectangle(TILE0, 0, TOP, 320, TOP + 224, o, o);
	shade(0, TOP + 32, 320, TOP + 54);
	shade(0, TOP + 184, 320, TOP + 214);
	put(HEAD, (320 - pic[HEAD]->width) / 2, TOP + 9);
	for (int i = 0; i < NGAME; i++) if (place(i) > .5f || place(i) < -.5f) picture(i);
	for (int i = 0; i < NGAME; i++) if (place(i) <= .5f && place(i) >= -.5f) picture(i);
	sprite_t *n = pic[NAMES + chosen];
	put(NAMES + chosen, (320 - n->width) / 2, TOP + 43 - n->height / 2);
	if (clock_ % 60 < 40) put(PRESS, (320 - pic[PRESS]->width) / 2, TOP + 164);
	put(HINT, 0, TOP + 188);
}

/* directions and buttons of both controllers, only when they are newly pressed */
enum { K_LEFT = 1, K_RIGHT = 2, K_PLAY = 4, K_HELP = 8 };
static int keys(void)
{
	static int held = -1;
	int now = 0;
	if (!clock_) held = -1;                         /* whatever is down when the screen appears does not count */
	for (joypad_port_t p = JOYPAD_PORT_1; p <= JOYPAD_PORT_2; p++) {
		joypad_inputs_t in = joypad_get_inputs(p);
		if (in.btn.d_left || in.stick_x < -40) now |= K_LEFT;
		if (in.btn.d_right || in.stick_x > 40) now |= K_RIGHT;
		if (in.btn.a) now |= K_PLAY;
		if (in.btn.start) now |= K_HELP;
	}
	int new = now & ~held;
	held = now;
	return new;
}

int gamemenu_run(void *scratch, u32 size, int first)
{
	u8 *p = scratch;
	for (int i = 0; i < NPIC; i++) {
		u32 n = load_file(p, files[i], size);
		pic[i] = sprite_load_buf(p, n);
		n = (n + 63) & ~63;
		p += n; size -= n;
	}
	chosen = first; at = first; clock_ = 0; light = 0;
	pcm_play(PCM_MUSIC, dfs_rom_addr("menu.pcm"), 256);
	float from = first; int moving = 0, step = 0;
	for (int out = 0; out < 60; clock_++) {
		void *fb = scene_begin();
		int k = keys();
		if (out) out++;
		else if (k & K_PLAY) {
			out = 1;
			pcm_effect(dfs_rom_addr("stage.pcm"), 256);
			pcm_fade(PCM_MUSIC, 60 * 444);
		} else if (k & K_HELP && light == 255 && !moving) {
			scene_end(fb);
			controls_run(p, size, screen);
			continue;
		} else if (!moving && (k & (K_LEFT | K_RIGHT))) {
			step = k & K_RIGHT ? 1 : -1;
			from = at; moving = SLIDE;
			chosen = (chosen + step + NGAME) % NGAME;
			pcm_effect(dfs_rom_addr("points.pcm"), 256);
		}
		if (moving) {
			float t = --moving / (float)SLIDE;
			at = moving ? from + step * (1 - t * t) : chosen;
		}
		light = out ? out < 28 ? 255 : 255 - (out - 28) * 8 : clock_ < 16 ? clock_ * 16 : 255;
		if (light < 0) light = 0;
		screen(fb);
		scene_end(fb);
	}
	pcm_stop(PCM_MUSIC);
	light = 0;
	for (int i = 0; i < 3; i++) scene_end(scene_begin());           /* all buffers black before the memory is used again */
	rspq_wait();
	for (int i = 0; i < NPIC; i++) sprite_free(pic[i]);
	return chosen;
}
