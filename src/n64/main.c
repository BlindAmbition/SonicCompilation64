/* Sonic Compilation for Nintendo 64: platform layer on top of Libdragon. */
#include <libdragon.h>
#include <malloc.h>
#include <string.h>
#include "../m68k_rt.h"
#include "../machine.h"
#include "../vdp.h"
#include "../z80.h"
#include "../snd.h"
#include "../pcm.h"
#include "render.h"
#include "ovl.h"
#include "ovlsize.h"
#include "replay.h"
#include "intro.h"
#include "pause.h"
#include "gamemenu.h"

#define UNC(p) ((void *)((u32)(p) | 0x20000000))
#define PHYS(p) ((u32)(p) & 0x1FFFFFFF)

/* ------------------------------------------------------------ memory */
u8 m68k_ram[0x10000] __attribute__((aligned(0x10000)));
static u8 rom_main[0x100000] __attribute__((aligned(0x10000)));         /* the running game's part of the cartridge */
static u8 rom_low[0x10000] __attribute__((aligned(0x10000)));           /* the cartridge's first 64K */
#define ROM_EXT (rom_main + 0x80000)                                    /* Sonic 1 only fills half of it: room for the Spin Dash at $290000 */
u8 ovl_space[OVL_SIZE] __attribute__((aligned(64)));                    /* translated code of the running game */
static u32 rom_lo, rom_hi, ext_on;
u32 tlb_lut[128][2] __attribute__((aligned(16)));

extern char tlb_refill_start[], tlb_refill_end[];

static void tlb_set(int idx, u32 va, u32 lo0, u32 lo1)
{
	C0_WRITE_INDEX(idx);
	C0_WRITE_ENTRYHI(va & ~0x1FFFFu);
	C0_WRITE_ENTRYLO0(lo0);
	C0_WRITE_ENTRYLO1(lo1);
	C0_WRITE_PAGEMASK(0x1E000);
	C0_TLBWI();
}
/* cached, valid, global; the cartridge is read-only */
#define PTE_RO(p) (PHYS(p) >> 6 | 3 << 3 | 1 << 1 | 1)
#define PTE(p) (PTE_RO(p) | 1 << 2)

static void map_memory(void)
{
	disable_interrupts();
	memset(tlb_lut, 0, sizeof tlb_lut);
	for (int i = 0x70; i < 0x80; i++) tlb_lut[i][0] = tlb_lut[i][1] = PTE(m68k_ram);
	for (u32 a = rom_lo; a < rom_hi; a += 0x20000) { tlb_lut[a >> 17][0] = PTE_RO(rom_main + (a - rom_lo)); tlb_lut[a >> 17][1] = PTE_RO(rom_main + (a - rom_lo) + 0x10000); }
	/* everything else reads as the cartridge's first 64K: the games follow null pointers now and then */
	for (int i = 0; i < 0x70; i++) if (!tlb_lut[i][0]) tlb_lut[i][0] = tlb_lut[i][1] = PTE_RO(rom_low);
	if (ext_on) tlb_lut[0x280000 >> 17][1] = PTE_RO(ROM_EXT);
	data_cache_hit_writeback(tlb_lut, sizeof tlb_lut);
	int n = 0;
	tlb_set(n++, 0xFFFE0000, PTE(m68k_ram), PTE(m68k_ram));
	tlb_set(n++, 0x00FE0000, PTE(m68k_ram), PTE(m68k_ram));
	for (u32 a = rom_lo; a < rom_hi; a += 0x20000) tlb_set(n++, a, tlb_lut[a >> 17][0], tlb_lut[a >> 17][1]);
	C0_WRITE_WIRED(n);
	for (; n < 32; n++) tlb_set(n, 0x80000000 + n * 0x40000, 0, 0);
	/* install the refill handler over Libdragon's jumps at the two refill vectors (32 and 64 bit addressing) */
	for (u32 v = 0x80000000; v <= 0x80000080; v += 0x80) {
		memcpy((void *)v, tlb_refill_start, tlb_refill_end - tlb_refill_start);
		data_cache_hit_writeback((void *)v, 128);
		inst_cache_hit_invalidate((void *)v, 128);
	}
	enable_interrupts();
}

/* The games also write to the cartridge now and then (the Mystic Cave boss does), which has no effect on a Mega Drive.
 * Most of those writes are caught in iowb(); the others end up here, because the pages are read-only. The store is
 * skipped; if it sits in the delay slot of a jump or branch, that has to be carried out as well. */
static void on_exception(exception_t *e)
{
	reg_block_t *r = e->regs;
	if (e->type != EXCEPTION_TYPE_CRITICAL || e->code != EXCEPTION_CODE_TLB_MODIFICATION) { exception_default_handler(e); return; }
#ifdef TEST
	debugf("stray write to %08lX at %08lX\n", C0_BADVADDR(), r->epc);
#endif
	u32 pc = r->epc;
	if (!(r->cr & C0_CAUSE_BD)) { r->epc = pc + 4; return; }
	u32 op = *(u32 *)pc; int take;
	s64 rs = r->gpr[op >> 21 & 31], rt = r->gpr[op >> 16 & 31];
	switch (op >> 26) {
	case 0: r->epc = rs; if ((op & 63) == 9) r->gpr[op >> 11 & 31] = (s32)(pc + 8); return;                         /* jr, jalr */
	case 2: case 3: r->epc = ((pc + 4) & 0xF0000000) | (op & 0x3FFFFFF) << 2; if (op >> 26 == 3) r->ra = (s32)(pc + 8); return;  /* j, jal */
	case 1: take = op >> 16 & 1 ? rs >= 0 : rs < 0; if (op >> 20 & 1) r->ra = (s32)(pc + 8); break;                 /* bltz, bgez and kin */
	case 4: case 20: take = rs == rt; break;
	case 5: case 21: take = rs != rt; break;
	case 6: case 22: take = rs <= 0; break;
	case 7: case 23: take = rs > 0; break;
	case 17: take = (r->fc31 >> 23 & 1) == (op >> 16 & 1); break;                                                   /* bc1f, bc1t */
	default: exception_default_handler(e); return;
	}
	r->epc = take ? pc + 4 + ((s32)(s16)op << 2) : pc + 8;
}

const u8 *platform_rom_ptr(u32 a)
{
	if (a >= rom_lo && a < rom_hi) return rom_main + (a - rom_lo);
	if (ext_on && a >= 0x290000 && a < 0x2A0000) return ROM_EXT + (a - 0x290000);
	return 0;
}

/* ------------------------------------------------------------ loading */
/* hash table over the entry points of the loaded overlay: index + 1 */
#define HSIZE 16384
static u16 htab[HSIZE];
static const struct ovl_header *ovl = (const struct ovl_header *)ovl_space;
static int game = -1;                   /* the one that is loaded */

static inline u32 hash(u32 pc) { return (pc >> 1 ^ pc >> 14) & (HSIZE - 1); }

fn_t machine_lookup(u32 pc)
{
	pc &= 0xFFFFFF;
	u32 h = hash(pc), v;
	while ((v = htab[h])) {
		const struct fnent *e = &ovl->fns[v - 1];
		if (e->pc == pc) return e->fn;
		h = (h + 1) & (HSIZE - 1);
	}
	return 0;
}

static void audio_feed(void);

u32 load_file(void *dst, const char *name, u32 max)
{
	int f = dfs_open(name);
	assertf(f >= 0, "missing %s", name);
	int n = dfs_size(f);
	assertf(n <= (int)max, "%s too large", name);
	dfs_close(f);
	u32 rom = dfs_rom_addr(name);
	data_cache_hit_writeback_invalidate(dst, (n + 15) & ~15);
	for (int at = 0, part; at < n; at += part) {
		part = n - at > 0x10000 ? 0x10000 : (n - at + 1) & ~1;
		dma_read((u8 *)dst + at, rom + at, part);
		audio_feed();
	}
	inst_cache_hit_invalidate(dst, (n + 15) & ~15);
	return n;
}

static const struct { const char *ovl, *rom; u32 lo, hi; } files[NGAME] = {
	[GAME_BEAN] = {"mbm.ovl", "mbm.rom", 0x100000, 0x200000},
	[GAME_SONIC1] = {"s1.ovl", "s1.rom", 0x200000, 0x280000},
	[GAME_SONIC2] = {"s2.ovl", "s2.rom", 0x000000, 0x100000},
};

static void load_game(int g)
{
	rspq_wait();
	game = g;
	rom_lo = files[g].lo; rom_hi = files[g].hi; ext_on = g == GAME_SONIC1;
	load_file(ovl_space, files[g].ovl, sizeof ovl_space);
	load_file(rom_main, files[g].rom, sizeof rom_main);
	load_file(rom_low, "low.rom", sizeof rom_low);
	if (ext_on) load_file(ROM_EXT, "s1x.rom", 0x10000);
	assertf(ovl->magic == OVL_MAGIC, "bad overlay");
	memset(htab, 0, sizeof htab);
	for (int i = 0; i < *ovl->nfns; i++) {
		u32 h = hash(ovl->fns[i].pc);
		while (htab[h]) h = (h + 1) & (HSIZE - 1);
		htab[h] = i + 1;
	}
	map_memory();
	z80_rom_changed();
}

int platform_code_here(u32 pc)
{
	pc &= 0xFFFFFF;
	return pc >= 0xE00000 || (pc >= rom_lo && pc < rom_hi) || (ext_on && pc >= 0x290000 && pc < 0x2A0000);
}

/* ------------------------------------------------------------ time
 * It is counted in half lines of the picture (about 32 us). */
#define VI ((volatile u32 *)0xA4400000)
static volatile u32 vi_count;           /* fields since the start */
static u32 field = 526;                 /* half lines in a field */
static u32 vi_target;                   /* the field in which the current frame was due to start */
static s32 phase;                       /* 0, or negative: that much before it began */

static u32 vi_now(void)
{
	u32 c, h, p;
	do { c = vi_count; h = VI[4] & 0x3FF; p = *(volatile u32 *)0xA4300008 & 8; } while (c != vi_count);
	h = h >= 2 ? h - 2 : h + field - 2;             /* the interrupt that counts the fields comes in half line 2 */
	if (p && h < field / 2) c++;                    /* it has been raised, but not served yet */
	return c * field + h;
}
static inline u32 due(void) { return vi_target * field + phase; }

/* ------------------------------------------------------------ sound */
#define ABUF 6
static s16 abuf[ABUF][SND_MAXSAMP * 2 + 8] __attribute__((aligned(8192)));      /* no buffer ends on an 8K boundary (see below) */
static u16 alen[ABUF];
static u32 dried;                       /* how often the sound ran out */
static volatile u32 awr, ard;
#define AI ((volatile u32 *)0xA4500000)
#define AI_BUSY 0x40000000
#define AI_FULL 0x80000000
#define PER_FIELD 444                   /* samples made by a frame of the games and played in a field: almost exactly the same number */
#define LEVEL 1064                      /* samples that should be waiting when a field begins: 40 ms, in case that a frame takes longer */

static void ai_kick(void)
{
	while (!(AI[3] & AI_FULL) && ard != awr) {
		u32 i = ard % ABUF;
		AI[0] = PHYS(abuf[i]);
		AI[1] = alen[i];
		ard++;
	}
}
static void ai_irq(void) { ai_kick(); }

/* ---- sampled sound in the opening and the menu */
void pcm_read(void *dst, u32 rom, u32 n)
{
	data_cache_hit_writeback_invalidate(dst, n);
	dma_read(dst, rom, n);
}

/* Start on the title screen, L + R + A in a game */
void accept_sound(void) { pcm_effect(dfs_rom_addr("accept.pcm"), 180); }

static s16 made[SND_MAXSAMP * 2];

/* samples that have not been played yet */
static s32 audio_left(void)
{
	disable_interrupts();
	u32 st = AI[3];
	s32 n = st & AI_BUSY ? (AI[1] & 0x3FFFF) >> 2 : 0;
	if (st & AI_FULL) n += alen[(ard - 1) % ABUF] >> 2;
	for (u32 i = ard; i != awr; i++) n += alen[i % ABUF] >> 2;
	enable_interrupts();
	return n;
}

static void audio_queue(const s16 *s, int n)
{
	static u32 held[3], holds;
	u32 *d = UNC(abuf[awr % ABUF]);
	int k = 0;
	for (int i = 0; i < holds; i++) d[k++] = held[i];
	for (int i = 0; i < n; i++) d[k++] = ((const u32 *)s)[i];
	/* the console wants an even number of samples, and they must not end on an 8K boundary (it would go wrong with the next ones): the rest waits */
	holds = k & 1;
	if (((PHYS(d) + (k - holds) * 4) & 0x1FFF) == 0) holds += 2;
	k -= holds;
	for (int i = 0; i < holds; i++) held[i] = d[k + i];
	alen[awr % ABUF] = k * 4;
	disable_interrupts();
	awr++;
	ai_kick();
	enable_interrupts();
}

/* The sound of a frame, or silence (s = 0), and whatever sampled sound is playing. late: how long ago the frame's field began. With that,
 * it does not matter how long the frame has taken: what is waiting only differs from the LEVEL if there is a reason to do something.
 * Returns how many samples are missing afterwards. */
static s32 audio_out(const s16 *s, int n, s32 late)
{
	if (awr - ard >= ABUF - 2) return 0;            /* far ahead */
	s32 miss = LEVEL - audio_left() - late * PER_FIELD / (s32)field;
	if (awr == ard && !(AI[3] & AI_BUSY)) {         /* it has run dry: silence first */
		dried++;
		memset(made, 0, sizeof made);
		do {
			int k = miss > PER_FIELD ? PER_FIELD : miss < 64 ? 64 : miss;
			audio_queue(made, k);
			miss -= k;
		} while (miss >= 64);
	}
	u32 all = s ? *(const u32 *)s : 0; int same = s ? 1 : n;
	while (same < n && ((const u32 *)s)[same] == all) same++;
	if (same == n) {                                /* silence can be made as long as it takes */
		if (miss > 32 || miss < -32) n += miss;
		if (n > SND_MAXSAMP) n = SND_MAXSAMP;
		if (n < 64) return 0;
		for (int i = 0; i < n; i++) ((u32 *)made)[i] = all;
		s = made; miss = 0;
	}
	if (pcm_active()) {
		if (s != made) memcpy(made, s, n * 4);
		pcm_mix(made, n);
		s = made;
	}
	audio_queue(s, n);
	return miss;
}

/* a frame's worth of sound from the chips */
void platform_audio(const s16 *s, int n)
{
	s32 miss = audio_out(s, n, vi_now() - vi_target * field);
#ifdef TEST
	replay_audio(s, n);                             /* must be the same as on a PC */
	(void)miss;
#else
	/* The console does not play exactly as fast as the games make their sound. So the chips' samples are taken a little earlier or later
	 * in every frame, by no more than one place: that cannot be heard. */
	snd_slip(miss > 256 ? -SND_DIV : miss < -256 ? SND_DIV : -miss * SND_DIV / 256);
#endif
}

/* called while the next program is being loaded: a sound effect plays on */
static void audio_feed(void)
{
	while (pcm_active() && awr - ard < ABUF - 2) {
		memset(made, 0, sizeof made);
		pcm_mix(made, PER_FIELD);
		audio_queue(made, PER_FIELD);
	}
}

static void audio_start(void)
{
	/* The AI and VI run from the same clock: choose the divider so that one field of the picture plays
	 * (almost exactly, but not more than) the samples that one frame of the game makes. */
	u32 line = (VI[7] & 0xFFF) + 1, half = (VI[6] & 0x3FF) + 1;
	u32 dac = line * half / 2 / (262 * 488 / (float)SND_DIV) + 1;
	memset(abuf, 0, sizeof abuf);
	data_cache_hit_writeback_invalidate(abuf, sizeof abuf);
	AI[4] = dac - 1;
	u32 br = dac / 66; if (br > 16) br = 16;
	AI[5] = br - 1;
	AI[2] = 1;
	register_AI_handler(ai_irq);
	set_AI_interrupt(1);
	for (int i = 0; i < 2; i++) { alen[awr % ABUF] = 440 * 4; awr++; }
	disable_interrupts(); ai_kick(); enable_interrupts();
}

/* ------------------------------------------------------------ video
 * One frame of the game is started in every field of the picture. Its controller data is read just before that, and its
 * picture must be finished when the next field begins. How long all this takes depends on the game and on the console:
 * when time is short, the frames start a little before the field, so that their pictures are still ready in time. */
static volatile u32 rdp_busy;
static u32 skipped;
#define TIGHT 48                        /* time that a picture should have in reserve (1.5 ms) */
#define EARLIEST 320                    /* 10 ms */

/* Finished pictures wait for the next field. A picture that comes too late makes every later one wait for a field, too:
 * when that goes on although there is enough time, one picture is left out. */
static volatile u32 waiting, drain;
static u32 wides[4], wide_w, wide_r, vi_wide = 320;     /* width of the finished pictures */
static u32 crowded;
static volatile s32 busy_peak = 400;                    /* how long the longest of the last frames took */
static u32 drawn_due, drawn_wide, drawn_pads;
static u32 pads_of[4], ages[4];                         /* when the controllers were read for the last frames; the same for the waiting pictures */
static struct { u32 missed, drained, n; s32 took, lag, lag_max; } stat;

/* L + R + Z shows at the bottom of the picture how long it takes from reading the controllers to the picture, how
 * long the console works on a frame, and how many pictures did not make it since the display was switched on */
static u32 show_on, show_missed, show_n;
static char show[40];                  /* as many letters as fit on the screen */
static void show_switch(void)
{
	show_on ^= 1;
	show[0] = 0; show_n = 0;
	show_missed = stat.missed;
	stat.lag = stat.n = 0;
}
static void show_update(void)
{
	if (++show_n % 32) return;
	s32 lag = stat.n ? stat.lag / (s32)stat.n * 317 / 1000 : 0, work = busy_peak * 317 / 1000;      /* in tenths of a millisecond */
	snprintf(show, sizeof show, "DELAY %ld.%ld MS  FRAME %ld.%ld MS  LOST %lu", lag / 10, lag % 10, work / 10, work % 10, stat.missed - show_missed);
#ifndef PROFILE
	stat.lag = stat.n = stat.lag_max = 0;
#endif
}

static void vi_irq(void)                                /* runs before the display's own interrupt routine */
{
	vi_count++;
	if (!waiting) { stat.missed++; crowded = 0; return; }
	waiting--;
	s32 lag = vi_now() - ages[wide_r & 3];
	stat.lag += lag; stat.n++;
	if (lag > stat.lag_max) stat.lag_max = lag;
	u32 w = wides[wide_r++ & 3];
	if (w != vi_wide) { vi_wide = w; VI[12] = 1024 * w / 640; }     /* 256 pixel modes fill the same width of the screen */
	if (!waiting) crowded = 0;
	else if (++crowded == 4) { crowded = 0; drain = 1; }
}

#ifdef RDP_US                                          /* for tests: the emulator draws in no time, a console does not */
static void *late_fb;
static void drawn(void *fb);
static void drawn_late(int ovfl) { drawn(late_fb); }
static void on_drawn(void *fb) { static timer_link_t t; late_fb = fb; start_timer(&t, TICKS_FROM_US(RDP_US), TF_ONE_SHOT, drawn_late); }
#define on_drawn drawn
#endif
static void on_drawn(void *fb)
{
	rdp_busy = 0;
	if (show_on) { graphics_set_color(0xFFFFFFFF, 0x00010001); graphics_draw_text(fb, 8, 222, show); }
	display_show(fb);
	ages[wide_w & 3] = drawn_pads;
	wides[wide_w++ & 3] = drawn_wide;
	waiting++;
	s32 took = vi_now() - drawn_due;
	stat.took = took;
	if (took > (s32)field * 8 / 5 || took < 0) return;      /* something was loaded: says nothing about the frames to come */
	if (took > busy_peak) busy_peak = took;
	else if (wide_w & 1) busy_peak--;
}
#undef on_drawn

/* A 60 Hz picture on PAL consoles: the games were written for 60 fields */
static void pal60(void)
{
	if (get_tv_type() != TV_PAL) return;
	disable_interrupts();
	VI[6] = 0x20D;                  /* lines per field */
	VI[10] = 0x002501FF;            /* active lines */
	VI[11] = 0x000E0204;            /* colour burst window */
	VI[13] = 0x400;                 /* 240 lines */
	enable_interrupts();
}

/* ------------------------------------------------------------ statistics */
#ifdef PROFILE
static u32 pf_t[8], pf_n, pf_max;
#define PF(i) do { u32 t_ = TICKS_READ(); pf_t[i] += t_ - pf_last; pf_last = t_; } while (0)
static u32 pf_last;
void pf_mark(int i) { PF(i); }
#else
#define PF(i)
#endif

/* ------------------------------------------------------------ one frame */
static u32 go_menu, asked, sound_from;
static s32 sound_time;                  /* how long making the sound takes */

/* The controllers are read by own requests, sent so that the answer comes just before it is needed. (Libdragon asks for
 * them at the beginning of every field, which is too early.) Others than the N64's own are taken from Libdragon. */
static u8 pad_cmd[64] __attribute__((aligned(16)));
static volatile u8 pad_data[2][7];
static volatile u32 pad_busy, pad_asked;
static volatile s32 pad_time = 64;                      /* how long an answer takes */

static void pads_answer(uint64_t *out, void *ctx)
{
	memcpy((void *)pad_data, out, sizeof pad_data);
	s32 t = vi_now() - pad_asked;
	if (t > pad_time) pad_time = t; else if (pad_time > 8 && vi_count % 32 == 0) pad_time--;
	pad_busy = 0;
}
static void pads_ask(void)
{
	if (pad_busy) return;
	if (!pad_cmd[0]) {                              /* "send 1 byte, receive 4: read the buttons" for the first two controllers */
		static const u8 rd[7] = {1, 4, 1, 0xFF, 0xFF, 0xFF, 0xFF};
		memcpy(pad_cmd, rd, 7); memcpy(pad_cmd + 7, rd, 7);
		pad_cmd[14] = 0xFE; pad_cmd[63] = 1;
	}
	pad_busy = 1;
	pad_asked = vi_now();
	joybus_exec_async(pad_cmd, pads_answer, NULL);
}

static u8 pad_bits(joypad_port_t port)
{
	joypad_buttons_t b;
	int x, y;
	const volatile u8 *d = pad_data[port];
	if (d[1] == 4 && joypad_get_style(port) == JOYPAD_STYLE_N64) { b.raw = d[3] << 8 | d[4]; x = (s8)d[5]; y = (s8)d[6]; }
	else { joypad_inputs_t in = joypad_get_inputs(port); b = in.btn; x = in.stick_x; y = in.stick_y; }
	u8 r = 0;
	if (b.d_up || y > 40) r |= 1;
	if (b.d_down || y < -40) r |= 2;
	if (b.d_left || x < -40) r |= 4;
	if (b.d_right || x > 40) r |= 8;
	if ((r & 3) == 3) r &= ~3;
	if ((r & 12) == 12) r &= ~12;
	if (b.a) r |= 0x10;                                     /* the Mega Drive's B, in the middle of the three */
	if (b.b) r |= 0x40;                                     /* A, left of it */
	if (b.z || b.c_up || b.c_down || b.c_left || b.c_right) r |= 0x20;      /* C, right of it */
	if (b.start) r |= 0x80;
	/* L + R + A while the game is paused: back to the menu (with Start instead of A the controller would only recalibrate its stick) */
	static u8 held[4];
	u8 k = b.a | b.z << 1;
	if (b.l && b.r) {
		if (k & ~held[port] & 1) go_menu = pause_shows();
		if (k & ~held[port] & 2) show_switch();
		r = 0;
	}
	held[port] = k;
	return r;
}

/* the renderer hands over its list in parts, so that the graphics chip can start early */
void render_send(const u64 *list, u32 bytes)
{
	rdpq_exec((u64 *)list, bytes);
	rspq_flush();
}

/* the picture of the frame that has just ended */
void platform_draw(void)
{
#ifdef CPU_US                                          /* for tests: a slower processor */
	{ u32 t = TICKS_READ(); while (TICKS_SINCE(t) < TICKS_FROM_US(CPU_US)) {} }
#endif
	PF(0);
#ifdef TEST
	u32 shot = replay_step(machine_frame);
	u32 chk = check_every && machine_frame % check_every == 0;
	if (shot || chk) { skipped = 9; vi_target = vi_count; } /* a picture that will be looked at is never skipped */
#endif

	/* when the console cannot keep up, pictures are dropped, never game time */
	s32 age = vi_now() - due();
	surface_t *fb = 0;
	if (drain) { drain = 0; stat.drained++; }
	else if (age < (s32)field * 2 || skipped >= 4) {
		fb = display_try_get();
		/* a frame behind with all pictures still queued: leaving one out catches up */
		if (!fb && (age < (s32)field || skipped >= 4)) while (!(fb = display_try_get())) {}
	}
	if (!fb) skipped++;
	else {
		skipped = 0;
		while (rdp_busy) {}
		PF(1);
		rdp_busy = 1;
		drawn_due = due();
		drawn_pads = pads_of[(machine_frame - 2) & 3];  /* read, digested by the game, sent to the video chip, shown */
		rdpq_attach(fb, NULL);
#if defined(TEST) && !defined(SHOW_PAUSE)              /* its pictures are compared with those of the games */
		int dark = 0;
#else
		int dark = pause_step(game == GAME_BEAN ? PAUSE_BEAN : PAUSE_SONIC);
#endif
		drawn_wide = render_build(PHYS(fb->buffer), 320);
		if (dark) pause_draw(drawn_wide);
		rdpq_detach_cb(on_drawn, fb);
		rspq_flush();
#ifdef TEST
		if (shot || chk) {
			while (rdp_busy) {}
			if (shot) replay_dump(machine_frame, fb->buffer);
			if (chk) replay_check(machine_frame, fb->buffer);
			vi_target = vi_count;
		}
#endif
		PF(2);
	}
	sound_from = vi_now();
	/* no time to spare after the sound: ask for the controllers now */
	if ((s32)(sound_from + sound_time + pad_time - (due() + field)) >= 0) pads_ask(), asked = 1;
}

/* waits until the next frame is due */
void platform_wait(void)
{
	s32 t = vi_now() - sound_from;
	if (t > sound_time) sound_time = t; else if (sound_time > 0) sound_time--;

	s32 want = (s32)field - TIGHT - busy_peak;
	if (want > 0) want = 0;
	if (want < -EARLIEST) want = -EARLIEST;
	if (phase < want) phase++;
	else if (phase > want) phase -= phase - want > 4 ? 4 : phase - want;

	vi_target++;
	s32 late = vi_now() - due();
	if (late > (s32)field * 6) { vi_target = vi_count; late = 0; }
	while (late < 0) {
		if (!asked && late >= -pad_time - 4) { pads_ask(); asked = 1; }
		late = vi_now() - due();
	}
	if (!asked) pads_ask();
	/* the answer may still be on its way */
	while (pad_busy && (s32)(vi_now() - due()) < 16) {}
	asked = 0;
	pads_of[machine_frame & 3] = pad_busy ? pads_of[(machine_frame - 1) & 3] : pad_asked;
	joypad_poll();
#ifndef TEST
	pad_state[0] = pad_bits(JOYPAD_PORT_1);
	pad_state[1] = pad_bits(JOYPAD_PORT_2);
	if (show_on) show_update();
#endif
	PF(3);
#ifdef PROFILE
	extern u32 z80_icount, interp_count;
	if (++pf_n == 60) {
		u32 tot = 0; for (int i = 0; i < 8; i++) tot += pf_t[i];
		extern u32 pf_runs, pf_samples, pf_loop;
		debugf("loops %lu us, %lu cycles per sample\n", TICKS_TO_US(pf_loop) / 60, pf_loop * 2 / (pf_samples + 1)); pf_loop = 0;
		debugf("frame %lu: 68k %lu us, z80 %lu, fm %lu psg %lu mix %lu, wait rdp %lu, build %lu, idle %lu | total %lu | runs %lu smp %lu cells %lu z80 %lu interp %lu\n", machine_frame, TICKS_TO_US(pf_t[0]) / 60, TICKS_TO_US(pf_t[4]) / 60, TICKS_TO_US(pf_t[6]) / 60, TICKS_TO_US(pf_t[7]) / 60, TICKS_TO_US(pf_t[5]) / 60, TICKS_TO_US(pf_t[1]) / 60,
			TICKS_TO_US(pf_t[2]) / 60, TICKS_TO_US(pf_t[3]) / 60, TICKS_TO_US(tot) / 60, pf_runs / 60, pf_samples / 60, render_cells, z80_icount / 60, interp_count);
		debugf("  picture done after %ld us, start at %ld us, pads take %ld us, sound %ld us, missed %lu, left out %lu\n", busy_peak * 31715 / 1000, phase * 31715 / 1000, pad_time * 31715 / 1000, sound_time * 31715 / 1000, stat.missed, stat.drained);
		debugf("  controller to screen: %ld us, at most %ld us; sound ran dry %lu times, %lu buffers ahead\n", stat.n ? stat.lag / (s32)stat.n * 31715 / 1000 : 0, stat.lag_max * 31715 / 1000, dried, awr - ard);
		stat.lag = stat.n = stat.lag_max = 0;
		z80_icount = 0; pf_runs = pf_samples = 0;
		memset(pf_t, 0, sizeof pf_t); pf_n = 0;
	}
	(void)pf_max;
#endif
}

/* ------------------------------------------------------------ the opening */
void *scene_begin(void)
{
	joypad_poll();
	while (rdp_busy) {}
	surface_t *fb = display_get();
	rdpq_attach_clear(fb, NULL);
	return fb;
}

void scene_end(void *fb)
{
	rdp_busy = 1;
	drawn_wide = 320;
	drawn_due = vi_now();
	rdpq_detach_cb(on_drawn, fb);
	rspq_flush();
	audio_out(0, PER_FIELD, 160);
	vi_target++;
	if ((s32)(vi_count - vi_target) > 3) vi_target = vi_count;
	else while ((s32)(vi_count - vi_target) < 0) {}
}

/* ------------------------------------------------------------ choosing a game */
static int choose(void)
{
	static int last = GAME_SONIC1;
	memset(htab, 0, sizeof htab);           /* the pictures take the place of the last game's program */
	last = gamemenu_run(ovl_space, sizeof ovl_space, last);
#ifdef VALIDATE_INTRO
	rdpq_debug_stop();
	debugf("the game select screen is over\n");
#endif
	return last;
}

int platform_other_game(void)
{
	if (!go_menu) return -1;
	go_menu = 0;
	pause_reset();
	for (int i = 0; i < PCM_VOICES; i++) pcm_stop(i);
	accept_sound();                         /* plays on while the menu is being loaded */
	memset(m68k_ram, 0, sizeof m68k_ram);   /* or the game would go on where it was, as after a console reset */
	load_game(choose());
	vi_target = vi_count;
	return game;
}

void machine_fault(const char *what, u32 pc)
{
	assertf(0, "68000: %s at %06lX", what, pc);
	abort();
}

int main(void)
{
	debug_init_isviewer();
	debug_init_usblog();
	dfs_init(DFS_DEFAULT_LOCATION);
	joypad_init();
#ifdef TEST
	replay_init();
#endif
	display_init(RESOLUTION_320x240, DEPTH_16_BPP, 3, GAMMA_NONE, FILTERS_RESAMPLE);
	rdpq_init();
	register_VI_handler(vi_irq);
	pal60();
	field = (VI[6] & 0x3FF) + 1;
	audio_start();
	render_reset();
	machine_is_pal = 0;
	vi_target = vi_count;
	register_exception_handler(on_exception);
	pause_load();
#if !defined(TEST) && !defined(PROFILE) || defined(INTRO)
	vi_target = vi_count;
#ifdef VALIDATE_INTRO
	rdpq_debug_start();
#endif
	intro_run(rom_main, sizeof rom_main);
#ifdef VALIDATE_INTRO
	debugf("the opening is over\n");
#endif
#endif
#ifdef TEST
	load_game(replay_game());
#else
	load_game(choose());
#endif
	machine_start(game);
	vi_target = vi_count;
	machine_enter();
	return 0;
}
