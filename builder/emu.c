/* Runs a game for a moment, to take sounds and pictures from it. The machine is the one of the Nintendo 64 version (../src); an
 * interpreter runs the 68000's program here. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/m68k_rt.h"
#include "../src/machine.h"
#include "../src/vdp.h"
#include "../src/z80.h"
#include "../src/snd.h"
#include "emu.h"

u8 m68k_ram[0x10000];
const u8 *m68k_rom; u32 m68k_romsize;
u32 host_lo, host_hi = 0x400000;
int host_trace_on;
void render_soft(u32 *out);
extern u8 interp_cycles[65536];

/* no translated code: the interpreter runs everything */
const struct code_bank code_banks[1] = {{0}};
const int ncode_banks = 0;
const u32 loop_heads[1] = {0};
const int nloop_heads = 0;

static struct {
	struct emu_result *r;
	const struct emu_step *step;
	int frames, room;
	void (*tick)(void *, int); void *ctx;
	char why[120];
} e;

/* The machine runs for ever: this is the way out of it. (Not __builtin_setjmp: with clang it damages registers on 64 bit Windows.) */
#ifdef _WIN64
#undef setjmp
#define setjmp(b) _setjmp(b, NULL)              /* NULL: longjmp just goes back and does not look at the functions in between */
#endif
static jmp_buf back;                            /* where to go on when it is over */
static void __attribute__((noreturn)) leave(void) { longjmp(back, 1); }

/* what the machine expects from the program around it */
const u8 *platform_rom_ptr(u32 a) { return a < m68k_romsize ? m68k_rom + a : 0; }
void host_cross(u32 a) { (void)a; }
void host_topbyte(u32 a) { (void)a; }
u32 host_bad(u32 a, const char *w) { (void)a; (void)w; return 0; }
void host_stray(u32 a) { (void)a; }
void host_trace(u32 pc) { (void)pc; }
void host_missed(u32 pc) { (void)pc; }
void host_group(u32 pc) { (void)pc; }
void host_z80lost(u32 pc, u32 iff, u32 run) { (void)pc; (void)iff; (void)run; }
void ymlog(s32 t, u32 r, u32 v) { (void)t; (void)r; (void)v; }
void platform_wait(void) {}
void machine_fault(const char *what, u32 pc)
{
	snprintf(e.why, sizeof e.why, "The game stopped with an error (%s at %06X). Please report this.", what, (unsigned)pc);
	leave();
}

void platform_audio(const s16 *s, int n)
{
	struct emu_result *r = e.r;
	if (r->samples + n > e.room) return;
	memcpy(r->sound + r->samples * 2, s, n * 4);
	r->samples += n;
}

void platform_draw(void)
{
	static u32 fb[320 * 480];
	int f = machine_frame;
	if (e.tick && f % 64 == 0) e.tick(e.ctx, f * 100 / e.frames);
	for (; e.step->kind && e.step->frame <= f; e.step++) {
		u32 a = e.step->a & 0xFFFF, b = e.step->b;
		switch (e.step->kind) {
		case 'K': pad_state[0] = a; pad_state[1] = b; break;
		case 'W': m68k_ram[a] = b >> 8; m68k_ram[a + 1] = b; break;
		case 'B': m68k_ram[a] = b; break;
		case 'Z': z80_ram[a & 0x1FFF] = b; break;
		case 'P':
			render_soft(fb);
			memcpy(e.r->picture, fb, sizeof e.r->picture);
			break;
		}
	}
	if (f >= e.frames) leave();
}

static void __attribute__((noinline)) go(void) { if (!setjmp(back)) machine_enter(); }

const char *emu_run(struct emu_result *r, const u8 *rom, u32 size, int game, int frames, const struct emu_step *steps, void (*tick)(void *ctx, int percent), void *ctx)
{
	memset(&e, 0, sizeof e);
	e.r = r; e.step = steps; e.frames = frames; e.tick = tick; e.ctx = ctx;
	e.room = frames * SND_MAXSAMP;
	r->samples = 0; r->rate = 7670454 / SND_DIV;
	r->sound = malloc((size_t)e.room * 4);
	if (!r->sound) return "There is not enough memory.";
	m68k_rom = rom; m68k_romsize = size;
	memset(interp_cycles, 10, 65536);               /* ten cycles for every instruction, as on the console */
	machine_is_pal = 0;
	machine_power_on();
	machine_start(game);
	go();
	return e.why[0] ? e.why : NULL;
}
