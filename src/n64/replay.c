/* Test builds only: plays back a script of inputs and memory pokes in game frames, prints state
 * checksums and dumps pictures, so that a run can be compared with the PC build. */
#ifdef TEST
#include <libdragon.h>
#include "../types.h"
#include "../machine.h"
#include "../vdp.h"
#include "../z80.h"
#include "replay.h"

extern u8 m68k_ram[];
struct rec { u32 frame; u8 kind, p0, p1, pad; u32 addr, val; };
static struct rec rec[1024] __attribute__((aligned(16)));
static u32 mon_a, mon_n;
u32 check_every;                        /* compare every so many pictures with the software renderer */
static u32 nrec, pos, rnd, rndmode, rndfrom, every = 100, ytop = 0x1FC0;

static int fh = -1;

/* the script can be longer than the buffer: it is read piece by piece */
static u32 more(void)
{
	if (pos < nrec) return 1;
	if (fh < 0) return 0;
	int n = dfs_read(rec, 1, sizeof rec, fh);
	pos = 0; nrec = n > 0 ? n / sizeof rec[0] : 0;
	if (!nrec) { dfs_close(fh); fh = -1; }
	return nrec;
}

void replay_init(void)
{
	fh = dfs_open("script.bin");
	more();
}

int replay_game(void)
{
	for (u32 i = pos; i < nrec && !rec[i].frame; i++) if (rec[i].kind == 11) { machine_frame = rec[i].val; return rec[i].addr; }
	return GAME_SONIC1;
}

static u32 ahash = 2166136261u;
void replay_audio(const s16 *s, int n) { for (int i = 0; i < n * 2; i++) ahash = (ahash ^ (u16)s[i]) * 16777619u; }

static u32 fnv(const void *p, u32 n) { const u8 *b = p; u32 h = 2166136261u; while (n--) h = (h ^ *b++) * 16777619u; return h; }

static void dump(u32 f, const u16 *fb)
{
	static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	debugf("FB %lu\n", f);
	for (u32 y = 0; y < 240; y++) {
		char l[320 * 3 + 2]; u32 k = 0;
		for (u32 x = 0; x < 320; x++) { u32 v = fb[y * 320 + x] >> 1; l[k++] = b64[v >> 12 & 7]; l[k++] = b64[v >> 6 & 63]; l[k++] = b64[v & 63]; }
		l[k++] = '\n'; l[k] = 0;
		debugf("%s", l);
	}
}

/* stores to the read-only cartridge pages, alone and in every kind of delay slot: they must do nothing, and nothing else may go wrong */
static void stray_test(void)
{
	volatile u32 *rom = (volatile u32 *)0x100;
	u32 was = *rom, t, good = 0, n = 0; s32 neg = -5, pos5 = 5;
#define OK(c) do { n++; if ((c) && *rom == was) good++; else debugf("stray test %lu failed: %lu\n", n, t); } while (0)
#define BR(op, r1, r2) __asm__ volatile(".set push; .set noreorder; li %0, 1; " op ", 1f; sw $0, 0(%1); addiu %0, %0, 10; 1: addiu %0, %0, 100; .set pop" : "=&r"(t) : "r"(rom), "r"(r1), "r"(r2))
	t = 0; __asm__ volatile("sw $0, 0(%0)" :: "r"(rom)); OK(1);
	BR("beq %2, %3", 5, 5); OK(t == 101);          BR("beq %2, %3", 5, 6); OK(t == 111);
	BR("bne %2, %3", 5, 6); OK(t == 101);          BR("bne %2, %3", 5, 5); OK(t == 111);
	BR("beql %2, %3", 5, 5); OK(t == 101);         BR("bnel %2, %3", 5, 6); OK(t == 101);
	BR("blez %2", neg, 0); OK(t == 101);           BR("blez %2", pos5, 0); OK(t == 111);
	BR("bgtz %2", pos5, 0); OK(t == 101);          BR("bgtz %2", 0, 0); OK(t == 111);
	BR("bltz %2", neg, 0); OK(t == 101);           BR("bltz %2", 0, 0); OK(t == 111);
	BR("bgez %2", 0, 0); OK(t == 101);             BR("bgez %2", neg, 0); OK(t == 111);
	__asm__ volatile(".set push; .set noreorder; li %0, 1; j 1f; sw $0, 0(%1); addiu %0, %0, 10; 1: addiu %0, %0, 100; .set pop" : "=&r"(t) : "r"(rom)); OK(t == 101);
	__asm__ volatile(".set push; .set noreorder; li %0, 1; jal 1f; sw $0, 0(%1); b 2f; addiu %0, %0, 10; 1: addiu %0, %0, 100; jr $31; sw $0, 0(%1); 2: .set pop" : "=&r"(t) : "r"(rom) : "$31"); OK(t == 111);
	__asm__ volatile(".set push; .set noreorder; li %0, 1; la $2, 1f; jalr $2; sw $0, 0(%1); b 2f; addiu %0, %0, 10; 1: addiu %0, %0, 100; jr $31; sw $0, 0(%1); 2: .set pop" : "=&r"(t) : "r"(rom) : "$31", "$2"); OK(t == 111);
	*(volatile u8 *)0x500001 = 1; *(volatile u16 *)0x7FFFF0 = 1; t = *(volatile u32 *)0x600000; OK(1);     /* no such memory at all */
	debugf("stray test: %lu of %lu good\n", good, n);
}

int check_picture(const u16 *fb, u32 yofs);
void replay_check(u32 f, const u16 *fb)
{
	extern u32 check_x, check_y;
	static u32 n, bad, skip;
	data_cache_hit_invalidate((void *)((u32)fb & ~0x20000000), 320 * 240 * 2);
	int d = check_picture((const u16 *)((u32)fb & ~0x20000000), 8);
	n++;
	if (d < 0) skip++;
	else if (d) { if (bad++ < 60) debugf("CHECK frame %lu: %d pixels, first %lu,%lu\n", f, d, check_x, check_y); }
	if (n % 100 == 0) debugf("CHECKED %lu pictures, %lu bad, %lu skipped, frame %lu\n", n, bad, skip, f);
}

/* returns nonzero if this frame's picture has to be dumped */
u32 replay_step(u32 f)
{
	u32 shot = 0;
	extern s32 test_over; extern u32 test_cnt, interp_count;
	if (mon_n == 1) debugf("M %lu %ld %lu %lu %08lX\n", f, test_over, test_cnt, interp_count, z80_icount);
	else if (mon_n) { debugf("M %lu", f); for (u32 i = 0; i < mon_n; i++) debugf(" %02X", m68k_ram[(mon_a + i) & 0xFFFF]); debugf("\n"); }
	if (f % every == 0) {
		static const char hx[] = "0123456789ABCDEF"; char l[1026];
		for (u32 i = 0; i < 256; i++) { u32 c = fnv(m68k_ram + i * 256, 256); l[i * 2] = hx[c >> 4 & 15]; l[i * 2 + 1] = hx[c & 15]; }
		l[512] = '\n'; l[513] = 0; debugf("P %lu ", f); debugf("%s", l);
		for (u32 i = 0; i < 128; i++) { u32 c = fnv(z80_ram + i * 64, 64); l[i * 2] = hx[c >> 4 & 15]; l[i * 2 + 1] = hx[c & 15]; }
		l[256] = '\n'; l[257] = 0; debugf("Z %lu ", f); debugf("%s", l);
	}
	if (f % every == 0) { debugf("Y %lu", f); for (int i = 0; i < 64; i++) debugf(" %02X", z80_ram[(ytop + i) & 0x1FFF]); debugf("\n"); }
	if (f % every == 0) debugf("A %lu %08lX\n", f, ahash);
	if (f % every == 0) debugf("H %lu %08lX %08lX %08lX\n", f, fnv(m68k_ram, 0x10000), fnv(vdp_vram, 0x10000), fnv(z80_ram, 0x2000));
	while (more() && rec[pos].frame <= f) {
		struct rec *r = &rec[pos++];
		switch (r->kind) {
		case 0: pad_state[0] = r->p0; pad_state[1] = r->p1; break;
		case 1: m68k_ram[r->addr & 0xFFFF] = r->val >> 8; m68k_ram[(r->addr + 1) & 0xFFFF] = r->val; break;
		case 2: m68k_ram[r->addr & 0xFFFF] = r->val; break;
		case 3: rndmode = r->val; rndfrom = f; rnd = r->addr; break;
		case 4: shot = 1; break;
		case 5: every = r->val; break;
		case 7:
			if (r->val) rdpq_debug_start(); else rdpq_debug_stop();
			debugf("validator %s at frame %lu\n", r->val ? "on" : "off", f);
			break;
		case 8: ytop = r->addr; break;
		case 9: stray_test(); break;
		case 10: check_every = r->val; break;
		case 6: mon_a = r->addr; mon_n = r->val; break;
		}
	}
	if (rndmode && (f - rndfrom) % 7 == 0) {
		for (int k = 0; k < 2; k++) {
			rnd = rnd * 1103515245 + 12345; u32 r = rnd >> 16;
			u8 q = 0;
			if (rndmode == 1) { q |= (r & 15) < 11 ? 8 : (r & 15) < 14 ? 4 : 0; if ((r >> 4 & 7) < 3) q |= 0x20; if ((r >> 7 & 15) == 0) q |= 2; if ((r >> 7 & 15) == 1) q |= 1; }
			else if (rndmode == 4) { q = (r & 15) < 9 ? 1 << (1 + (r >> 4 & 3)) & 15 : 0; if ((r >> 8 & 7) < 2) q |= 0x10 << (r >> 11 & 1); }       /* beans, no pauses */
			else if (rndmode == 3) { q = (r & 7) < 5 ? 2 : (r & 7) == 5 ? 0 : r & 8 ? 4 : 8; if (q == 2 && r & 0x30) q |= 0x10; }       /* spin dashes */
			else { q = (r & 15) < 5 ? 1 << (r >> 4 & 3) : 0; if ((r >> 8 & 7) < 2) q |= 0x10 << (r >> 11 & 1); if ((r >> 7 & 31) == 0) q |= 0x80; }
			pad_state[k] = q;
		}
	}
	return shot;
}

void replay_dump(u32 f, void *fb) { data_cache_hit_invalidate(fb, 320 * 240 * 2); dump(f, fb); }
#endif
