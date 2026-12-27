/* PC test build: runs the translated games with scripted input and dumps pictures, sound and state hashes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/m68k_rt.h"
#include "../src/machine.h"
#include "../src/vdp.h"
#include "../src/z80.h"
#include "../src/snd.h"

u8 m68k_ram[0x10000];
const u8 *m68k_rom; u32 m68k_romsize;
void render_soft(u32 *out); extern int soft_h, soft_w;
extern int interp_only; extern u8 interp_cycles[65536]; extern u32 interp_count, z80_icount;
static int nframes = 600, every, hashes; static int shots[4096], nshots;
static struct { int f; u8 p[2]; u32 addr, val; int kind; } ev[65536]; static u32 rnd, seed0; static int rndmode, rndfrom; static u8 rp[2]; static int nev, evi;
static const char *outdir = "."; static FILE *wav; static u32 wavn;
static u32 fb[320 * 480];
static int dumpf = -1; static const char *dumpn;

u32 host_lo, host_hi;
static u32 flat, flat_group = 99;
const u8 *platform_rom_ptr(u32 a) {
	static u32 seen[256]; static int n; int i; u32 k = a | (host_lo >> 20);
	for (i = 0; i < n; i++) if (seen[i] == k) break;
	if (i == n && n < 256) { seen[n++] = k; if (a < host_lo || a >= host_hi) fprintf(stderr, "z80 bank %06X frame %u (bank %06X)\n", a, machine_frame, host_lo); }
	if (flat) { u32 g = a >= 0x200000 ? 1 : a >= 0x100000 ? 0 : 2; if (g != flat_group) return 0; }
	return a < m68k_romsize ? m68k_rom + a : 0; }
/* -flat: behave like the N64 build, which holds one game at a time */
void host_group(u32 pc) { u32 g = pc >= 0x200000 ? 1 : pc >= 0x100000 ? 0 : 2; if (flat && g != flat_group) { flat_group = g; z80_rom_changed(); } }

static u32 crc(const void *p, int n) { const u8 *b = p; u32 h = 2166136261u; while (n--) h = (h ^ *b++) * 16777619u; return h; }

u32 host_lo, host_hi = 0x400000;
void host_cross(u32 a) { static u32 seen[64]; static int n; u32 k = a >> 12; if (!machine_frame) return; for (int i = 0; i < n; i++) if (seen[i] == k) return; if (n < 64) { seen[n++] = k; fprintf(stderr, "cross-bank read %06X frame %u (bank %06X)\n", a, machine_frame, host_lo); } }
void host_topbyte(u32 a) { static u32 seen[64]; static int n; u32 k = a >> 16; for (int i = 0; i < n; i++) if (seen[i] == k) return; if (n < 64) { seen[n++] = k; fprintf(stderr, "top byte %08X frame %u a0=%08X a1=%08X a2=%08X a3=%08X a4=%08X\n", a, machine_frame, A0, A1, A2, A3, A4); } }
u32 host_bad(u32 a, const char *w)
{
	static int n;
	if (n++ < 40) fprintf(stderr, "frame %u: bad access %s %06X  (a0=%08X a1=%08X a2=%08X a5=%08X a6=%08X sp=%08X)\n", machine_frame, w, a, A0, A1, A2, A5, A6, A7);
	return 0;
}
void host_stray(u32 a) { static u32 seen[64]; static int n; for (int i = 0; i < n; i++) if (seen[i] == a) return; if (n < 64) { seen[n++] = a; fprintf(stderr, "stray write to %06X, frame %u\n", a, machine_frame); } }
int host_trace_on; static int tr0 = -1, tr1; static u32 trlo, trhi;
void host_trace(u32 pc) { pc &= 0xFFFFFF; if (pc >= trlo && pc < trhi) printf("%u %06X op %04X d0=%X d1=%X d3=%X d4=%X d5=%X a1=%X a4=%X a5=%X a6=%X\n", machine_frame, pc, rw(pc), D0, D1, D3, D4, D5, A1, A4, A5, A6); }
void host_missed(u32 pc)
{
	static u32 seen[256]; static int n;
	for (int i = 0; i < n; i++) if (seen[i] == pc) return;
	if (n < 256) { seen[n++] = pc; fprintf(stderr, "untranslated entry %06X (frame %u)\n", pc & 0xFFFFFF, machine_frame); }
}
void machine_fault(const char *what, u32 pc) { fprintf(stderr, "FAULT %s at %06X frame %u\n", what, pc, machine_frame); exit(2); }

u32 z80_hist[65536]; static int zh; static int lostlog; void host_z80lost(u32 pc, u32 iff, u32 run) { if (lostlog) printf("lost z80 int frame %u pc %04X iff %d run %d\n", machine_frame, pc, iff, run); }
static FILE *yl;
void ymlog(s32 t, u32 r, u32 v) { if (yl) fprintf(yl, "%u %d %03X %02X\n", machine_frame, t, r, v); }
static void finish(void)
{
	if (zh) { u32 t = 0; for (int i = 0; i < 65536; i++) t += z80_hist[i]; for (int k = 0; k < 40; k++) { int b = 0; for (int i = 0; i < 65536; i++) if (z80_hist[i] > z80_hist[b]) b = i; printf("%04X:%.1f%%(%02X %02X %02X) ", b, 100.0 * z80_hist[b] / t, z80_ram[b & 0x1FFF], z80_ram[(b + 1) & 0x1FFF], z80_ram[(b + 2) & 0x1FFF]); z80_hist[b] = 0; } printf("\n"); }
	if (wav) { u32 v = wavn + 36; fseek(wav, 4, SEEK_SET); fwrite(&v, 4, 1, wav); fseek(wav, 40, SEEK_SET); fwrite(&wavn, 4, 1, wav); fclose(wav); }
	{ extern u32 st_calls, st_steps, st_runs, st_groups, st_dead; float k = machine_frame ? machine_frame : 1; fprintf(stderr, "synth per frame: groups %.1f, channel calls %.1f, steps %.1f, of them silent %.1f\n", st_groups / k, st_calls / k, st_steps / k, st_dead / k); }
	fprintf(stderr, "frames %u, interpreted 68k instructions %u, z80 instructions/frame %u\n", machine_frame, interp_count, z80_icount / (machine_frame ? machine_frame : 1));
	exit(0);
}

static u32 ahash = 2166136261u;
void platform_audio(const s16 *s, int n) { if (hashes) for (int i = 0; i < n * 2; i++) ahash = (ahash ^ (u16)s[i]) * 16777619u; if (wav) { fwrite(s, 4, n, wav); wavn += n * 4; } }

void platform_wait(void) {}
void platform_draw(void)
{
	int f = machine_frame, want = every && f % every == 0;
	host_trace_on = tr0 >= 0 && f >= tr0 && f <= tr1;
	for (int i = 0; i < nshots; i++) if (shots[i] == f) want = 1;
	if (want) {
		char fn[512]; extern int shs[8]; memset(shs, 0, 32); { extern int priostat[2]; priostat[0] = priostat[1] = 0; } render_soft(fb); if (getenv("PRIOSTAT")) { extern int priostat[2]; if (priostat[1]) fprintf(stderr, "prio %d %d zone %02X%02X mode %02X\n", f, priostat[1], m68k_ram[0xFE10], m68k_ram[0xFE11], m68k_ram[0xF600]); }
		if (getenv("SHSTAT") && shs[0]) fprintf(stderr, "f%d sh px %d hiprio-cell %d mixedprio %d sprite %d (lowprio %d) op-highlight %d op-shadow %d col14 %d nseg %u\n", f, shs[0], shs[1], shs[7], shs[2], shs[6], shs[3], shs[4], shs[5], vdp.nseg);
		snprintf(fn, sizeof fn, "%s/h%06d.ppm", outdir, f);
		FILE *o = fopen(fn, "wb"); fprintf(o, "P6\n320 %d\n255\n", soft_h);
		for (int i = 0; i < 320 * soft_h; i++) { fputc(fb[i] >> 16, o); fputc(fb[i] >> 8, o); fputc(fb[i], o); }
		fclose(o);
	}
	if (getenv("CHECKSOFT") && f % atoi(getenv("CHECKSOFT")) == 0) {       /* the N64 test build's picture check against the reference renderer */
		static u16 t[320 * 240]; static int nchk, nbad, nskip; extern u32 check_x, check_y; int check_picture(const u16 *, u32);
		render_soft(fb); extern int soft_h; int xo = 0;
		if (soft_h == 448) nskip++;
		else {
			if (vdp.nseg && !(vdp_seg[0].reg[12] & 1)) xo = 32;
			for (int y = 0; y < 224; y++) for (int x = 0; x < 320 - xo; x++) { u32 c = fb[y * 320 + x + xo]; t[(y + 8) * 320 + x] = ((c >> 16 & 255) * 31 + 127) / 255 << 11 | ((c >> 8 & 255) * 31 + 127) / 255 << 6 | ((c & 255) * 31 + 127) / 255 << 1; }
			int b = check_picture(t, 8); nchk++; if (b) { if (nbad++ < 5) fprintf(stderr, "check: frame %d differs in %d pixels, first %u,%u\n", f, b, check_x, check_y); }
		}
		if (f + atoi(getenv("CHECKSOFT")) > nframes) fprintf(stderr, "checked %d pictures, %d differ, %d skipped\n", nchk, nbad, nskip);
	}
	if (f == dumpf) { FILE *o = fopen(dumpn, "wb"); fwrite(m68k_ram, 1, 0x10000, o); fwrite(vdp_vram, 1, 0x10000, o); fwrite(z80_ram, 1, 0x2000, o); for (int i = 0; i < 64; i++) { fputc(vdp.cram[i] >> 8, o); fputc(vdp.cram[i] & 255, o); } /* the colours */ fclose(o); }
	if (getenv("VSTAT")) for (u32 i = 0; i < vdp.nseg; i++) {
		static u32 seen[512]; static int n; u8 *r = vdp_seg[i].reg; if (!(r[1] & 0x40)) continue;
		u32 k = (r[0] & 0x20) << 16 | (r[1] & 8) << 17 | (r[11] & 7) << 12 | (r[12] & 0x8F) << 4 | (r[16] & 0x33) << 16 | (r[17] || r[18] ? 1 : 0); int j;
		for (j = 0; j < n; j++) if (seen[j] == k) break;
		if (j == n && n < 512) { seen[n++] = k; fprintf(stderr, "vmode bank %06X frame %d: r0 %02X r1 %02X scroll(11) %02X mode4(12) %02X size(16) %02X win %02X/%02X nseg %u\n", host_lo, f, r[0], r[1], r[11], r[12], r[16], r[17], r[18], vdp.nseg); }
		static u32 mx; if (vdp.nseg > mx) { mx = vdp.nseg; fprintf(stderr, "max segments %u at frame %d bank %06X\n", mx, f, host_lo); }
	}
	static u32 mon_a, mon_n;
	extern s32 test_over; extern u32 test_cnt;
	if (mon_n == 1) printf("M %d %d %u %u %08X\n", f, test_over, test_cnt, interp_count, z80_icount);
	else if (mon_n) { printf("M %d", f); for (u32 i = 0; i < mon_n; i++) printf(" %02X", m68k_ram[(mon_a + i) & 0xFFFF]); printf("\n"); }
	if (getenv("TILEUSE") && vdp.nseg) {          /* pattern numbers in use, per zone */
		static u8 use[16][2048]; static u8 wr[16][2048]; static u8 last[0x10000]; static int init;
		int zn = m68k_ram[0xFE10] & 15, md = m68k_ram[0xF600] & 0x7F; if (md != 0x0C && md != 0x08) zn = 8 + (md >> 2 & 7);
		const u8 *reg = vdp_seg[0].reg; u32 link = 0, n = 0; const u8 *sat = vdp_vram + vdp_sat(reg);
		do { const u8 *a = sat + link * 8; int y = ((a[0] << 8 | a[1]) & 0x1FF) - 128, sz = a[2], t = (a[4] << 8 | a[5]) & 0x7FF, w = (sz >> 2 & 3) + 1, h = (sz & 3) + 1;
			if (y > -32 && y < 224) for (int i = 0; i < w * h; i++) use[zn][(t + i) & 0x7FF] |= 1;
			link = a[3] & 0x7F; } while (link && ++n < 80);
		for (int p = 0; p < 2; p++) { u32 nt = p ? (reg[4] & 7) << 13 : (reg[2] & 0x38) << 10; for (int i = 0; i < 2048; i++) use[zn][(vdp_vram[nt + i * 2] << 8 | vdp_vram[nt + i * 2 + 1]) & 0x7FF] |= 2; }
		if (init) for (int i = 0; i < 2048; i++) if (memcmp(last + i * 32, vdp_vram + i * 32, 32)) wr[zn][i] = 1;
		memcpy(last, vdp_vram, 0x10000); init = 1;
		if (f >= nframes) for (int z = 0; z < 16; z++) { printf("zone %2d free:", z); for (int i = 0, k; i < 2048; i = k + 1) { for (k = i; k < 2048 && !use[z][k] && !wr[z][k]; k++) {} if (k - i >= 6) printf(" %03X-%03X", i, k - 1); } printf("\n"); }
	}
	if (hashes) printf("A %d %08X\n", f, ahash);
	if (hashes) { printf("P %d ", f); for (int i = 0; i < 256; i++) printf("%02X", crc(m68k_ram + i * 256, 256) & 255); printf("\n"); printf("Z %d ", f); for (int i = 0; i < 128; i++) printf("%02X", crc(z80_ram + i * 64, 64) & 255); printf("\n"); }
	if (getenv("WATCH")) {                          /* 16 bit words of the main memory after every frame, e.g. WATCH=D008,D00C */
		printf("R %d", f);
		for (const char *p = getenv("WATCH"); *p; ) { u32 a = strtoul(p, (char **)&p, 16) & 0xFFFE; printf(" %04X", m68k_ram[a] << 8 | m68k_ram[a + 1]); if (*p == ',') p++; }
		printf("\n");
	}
	if (getenv("OBJ")) {                            /* Sonic 1: all objects of one kind, e.g. OBJ=26 */
		int id = strtoul(getenv("OBJ"), 0, 16);
		for (int i = 0; i < 128; i++) { const u8 *o = m68k_ram + 0xD000 + i * 64; if (o[0] == id) printf("O %d %d %02X%02X %02X%02X %02X %02X %02X %02X\n", f, i, o[8], o[9], o[12], o[13], o[0x24], o[0x25], o[0x22], o[0x1C]); }
	}
	if (hashes && getenv("ZTOP")) { u32 y = strtoul(getenv("ZTOP"), 0, 16); printf("Y %d", f); for (int i = 0; i < 64; i++) printf(" %02X", z80_ram[(y + i) & 0x1FFF]); printf("\n"); }
	if (hashes) printf("%d %08X %08X %08X %08X\n", f, crc(m68k_ram, 0x10000), crc(vdp_vram, 0x10000), crc(vdp.cram, 128), crc(z80_ram, 0x2000));
	while (evi < nev && ev[evi].f <= f) {
		if (ev[evi].kind == 1) { u32 a = ev[evi].addr & 0xFFFF; m68k_ram[a] = ev[evi].val >> 8; m68k_ram[a + 1] = ev[evi].val; }
		else if (ev[evi].kind == 2) m68k_ram[ev[evi].addr & 0xFFFF] = ev[evi].val;
		else if (ev[evi].kind == 6) { mon_a = ev[evi].addr; mon_n = ev[evi].val; }
		else if (ev[evi].kind == 3) { rndmode = ev[evi].val; rndfrom = f; rnd = seed0; }
		else { pad_state[0] = ev[evi].p[0]; pad_state[1] = ev[evi].p[1]; }
		evi++;
	}
	if (rndmode && (f - rndfrom) % 7 == 0) {      /* monkey: mostly runs right and jumps */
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
	if (f >= nframes) finish();
}

static u8 keys(const char *s)
{
	u8 r = 0;
	for (; *s; s++) switch (*s) { case 'U': r |= 1; break; case 'D': r |= 2; break; case 'L': r |= 4; break; case 'R': r |= 8; break; case 'B': r |= 16; break; case 'C': r |= 32; break; case 'A': r |= 64; break; case 'S': r |= 128; break; }
	return r;
}

int main(int argc, char **argv)
{
	const char *rom = argv[1]; int game = GAME_SONIC1, first = 0;
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "-n")) nframes = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-o")) outdir = argv[++i];
		else if (!strcmp(argv[i], "-e")) every = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-s")) { for (char *p = strtok(argv[++i], ","); p; p = strtok(0, ",")) shots[nshots++] = atoi(p); }
		else if (!strcmp(argv[i], "-game")) { game = atoi(argv[++i]); }
		else if (!strcmp(argv[i], "-w")) {
			wav = fopen(argv[++i], "wb"); u32 r = (machine_is_pal ? 7600489 : 7670454) / SND_DIV; u32 h[11] = {0x46464952, 0, 0x45564157, 0x20746d66, 16, 0x00020001, r, r * 4, 0x00100004, 0x61746164, 0}; fwrite(h, 4, 11, wav);
		}
		else if (!strcmp(argv[i], "-hash")) hashes = 1;
		else if (!strcmp(argv[i], "-interp")) interp_only = 1;
		else if (!strcmp(argv[i], "-pal")) machine_is_pal = 1;
		else if (!strcmp(argv[i], "-solo")) snd_mute = ~strtoul(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "-zhist")) zh = 1;
		else if (!strcmp(argv[i], "-lost")) lostlog = 1;
		else if (!strcmp(argv[i], "-ymlog")) yl = fopen(argv[++i], "w");
		else if (!strcmp(argv[i], "-trace")) { tr0 = atoi(argv[++i]); tr1 = atoi(argv[++i]); trlo = strtoul(argv[++i], 0, 16); trhi = strtoul(argv[++i], 0, 16); interp_only = 1; }
		else if (!strcmp(argv[i], "-dump")) { dumpf = atoi(argv[++i]); dumpn = argv[++i]; }
		else if (!strcmp(argv[i], "-noskip")) { extern int z80_noskip; z80_noskip = 1; }
		else if (!strcmp(argv[i], "-seed")) seed0 = rnd = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-i")) {          /* see tools/mkscript.py */
			FILE *f = fopen(argv[++i], "r"); char l[256], a[64], b[64]; int fr;
			while (f && nev < 65536 && fgets(l, 256, f)) { a[0] = b[0] = 0; if (l[0] == '#') continue;
				u32 ad, va; if (sscanf(l, "%d GAME %d %d", &fr, &game, &first) == 3) continue;
				if (sscanf(l, "%d W %x %x", &fr, &ad, &va) == 3) { ev[nev].f = fr; ev[nev].kind = 1; ev[nev].addr = ad; ev[nev++].val = va; continue; }
				if (sscanf(l, "%d Y %x %x", &fr, &ad, &va) == 3) { ev[nev].f = fr; ev[nev].kind = 2; ev[nev].addr = ad; ev[nev++].val = va; continue; }
				if (sscanf(l, "%d M %x %x", &fr, &ad, &va) == 3) { ev[nev].f = fr; ev[nev].kind = 6; ev[nev].addr = ad; ev[nev++].val = va; continue; }
				if (sscanf(l, "%d RND %x", &fr, &va) == 2) { ev[nev].f = fr; ev[nev].kind = 3; ev[nev++].val = va; continue; } if (sscanf(l, "%d %63s %63s", &fr, a, b) >= 2) { ev[nev].f = fr; ev[nev].p[0] = keys(a); ev[nev].p[1] = keys(b); nev++; } }
			if (f) fclose(f);
		}
	}
	FILE *f = fopen(rom, "rb"); fseek(f, 0, SEEK_END); m68k_romsize = ftell(f); rewind(f);
	u8 *r = malloc(m68k_romsize); if (fread(r, 1, m68k_romsize, f) != m68k_romsize) return 1; fclose(f); m68k_rom = r;
	memset(interp_cycles, 10, 65536);       /* without the table: 10 cycles for every instruction */
	f = fopen("cycles.bin", "rb"); if (f) { if (fread(interp_cycles, 1, 65536, f)) {} fclose(f); }
	flat = getenv("FLATCYC") != 0;
	if (flat) memset(interp_cycles, 10, 65536);     /* the N64 build charges ten cycles for every interpreted instruction */
	machine_frame = first;
	machine_start(game);
	machine_enter();
	return 0;
}
