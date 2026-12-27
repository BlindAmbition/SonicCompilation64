/* Event scheduler, interrupts, address decoding. */
#include <string.h>
#include "m68k_rt.h"
#include "machine.h"
#include "vdp.h"
#include "z80.h"
#include "snd.h"

#ifdef N64
extern u8 m68k_ram[0x10000];
int platform_other_game(void);          /* another game has been chosen: its number, or -1 */
#endif

static struct {
	s32 ev_time;            /* cycle of the next event, relative to line 0 */
	s32 poke_cyc;
	u32 poked;
	u32 vint, hint;         /* pending */
	s32 hline;              /* line of the next horizontal interrupt, or 9999 */
	u32 lines;              /* 262 or 313 */
	u32 phase;              /* 0 active display, 1 vertical blank */
	u32 busreq, z80reset;
	u8 ctrl[3], data[3];
} m;

u8 pad_state[2];
u32 machine_is_pal;
u32 machine_frame;

/* ------------------------------------------------------------ time */
static u32 in_sync;
static s32 sync_now;

s32 machine_now(void)
{
	if (in_sync) return sync_now;
	return m.ev_time - (m.poked ? CYC + m.poke_cyc + 1 : CYC);
}
u32 machine_line(void) { s32 n = machine_now(); return n < 0 ? 0 : (u32)n / LINE_CYC; }
u32 machine_hpos(void) { u32 c = (u32)machine_now() % LINE_CYC; return c * 210 / LINE_CYC; }
u32 machine_hblank(void) { u32 c = (u32)machine_now() % LINE_CYC; return c > 400; }
u32 machine_vint_pending(void) { return m.vint; }
u32 machine_pal(void) { return machine_is_pal; }

void machine_irq_poke(void)
{
	if (in_sync || m.poked) return;
	if (!m.vint && !m.hint) return;
	m.poked = 1;
	m.poke_cyc = CYC;
	CYC = -1;
}

void machine_dma(u32 words, u32 code)
{
	/* 68000 waits while the VDP owns the bus: about 205 bytes per line in vertical blank */
	u32 c = words * 2 * LINE_CYC / (m.phase || !(vdp.reg[1] & 0x40) ? 205 : 18);
	if (c > 60000) c = 60000;
	if (m.poked) m.poke_cyc -= c; else CYC -= c;
	(void)code;
}

/* next line at which the horizontal interrupt counter runs out */
static void hint_reload(s32 from)
{
	m.hline = from + vdp.reg[10];
	if (m.hline >= (s32)vdp_lines()) m.hline = 9999;
}

static void next_event(void)
{
	s32 v = (s32)(m.phase ? m.lines : vdp_lines()) * LINE_CYC;
	if (!m.phase && m.hline != 9999 && vdp.reg[0] & 0x10) {
		s32 h = (m.hline + 1) * LINE_CYC - 80;   /* raised in the blanking period that ends the line */
		if (h < v) v = h;
	}
	m.ev_time = v;
}

void machine_hint_changed(void)
{
	/* reg 10 is picked up at the next reload; enabling just changes what is scheduled */
	if (in_sync || m.phase) return;
	s32 now = machine_now(), line = now / LINE_CYC;
	while (m.hline != 9999 && m.hline < line) hint_reload(m.hline + 1);
	next_event();
	m.poked = 0;
	CYC = m.ev_time - now;
}

/* ------------------------------------------------------------ registers saved around events */
struct { u32 a[8], d[8]; s32 cyc; } rsave;

static void save_regs(void)
{
	rsave.d[0] = D0; rsave.d[1] = D1; rsave.d[2] = D2; rsave.d[3] = D3; rsave.d[4] = D4; rsave.d[5] = D5; rsave.d[6] = D6; rsave.d[7] = D7;
	rsave.a[0] = A0; rsave.a[1] = A1; rsave.a[2] = A2; rsave.a[3] = A3; rsave.a[4] = A4; rsave.a[5] = A5; rsave.a[6] = A6; rsave.a[7] = A7;
	rsave.cyc = CYC;
}
static void load_regs(void)
{
	D0 = rsave.d[0]; D1 = rsave.d[1]; D2 = rsave.d[2]; D3 = rsave.d[3]; D4 = rsave.d[4]; D5 = rsave.d[5]; D6 = rsave.d[6]; D7 = rsave.d[7];
	A0 = rsave.a[0]; A1 = rsave.a[1]; A2 = rsave.a[2]; A3 = rsave.a[3]; A4 = rsave.a[4]; A5 = rsave.a[5]; A6 = rsave.a[6]; A7 = rsave.a[7];
	CYC = rsave.cyc;
}

static void take_irq(u32 level)
{
	u32 sp = rsave.a[7] - 6;
	rsave.a[7] = sp;
	ww(sp, m68k_get_sr());
	wl(sp + 2, m68k_resume);
	m68k_imask = level;
	/* the cartridge's vectors: 6 -> $FFFFFA, 4 -> $FFFFF4 */
	u32 t = level == 6 ? 0xFFFFFA : 0xFFFFF4;
	/* the compilation points its vectors at a JMP in RAM */
	while ((t & 0xFFFFFF) >= 0xFF0000 && rw(0xFFFF0000 | (t & 0xFFFF)) == 0x4EF9) t = rl((0xFFFF0000 | (t & 0xFFFF)) + 2);
	m68k_resume = t & 0xFFFFFF;
	rsave.cyc -= 44;
}

#if defined(N64) && defined(PROFILE)
void pf_mark(int i);
#define PFM(i) pf_mark(i)
#else
#define PFM(i)
#endif
#if defined(TEST) || !defined(N64)
s32 test_over; u32 test_cnt;
#endif
/* runs with the CPU registers parked in rsave */
void __attribute__((noinline)) machine_events(void)
{
	s32 cyc = rsave.cyc;
	if (m.poked) { cyc += m.poke_cyc + 1; m.poked = 0; }
	s32 now = m.ev_time - cyc;
	in_sync = 1;
	sync_now = now;
#if defined(TEST) || !defined(N64)
	test_over = now - m.ev_time; test_cnt++;
#endif
	while (now >= m.ev_time) {
		s32 vline = (s32)vdp_lines() * LINE_CYC;
		if (!m.phase && m.ev_time < vline) {
			m.hint = 1;
			hint_reload(m.hline + 1);
		} else if (!m.phase) {
			m.phase = 1;
			vdp_frame_close();
			PFM(0); z80_sync(m.ev_time); PFM(4);
			m.vint = 1;
			z80_irq();
			/* first the picture: the sound of the last frame can be made while the graphics chip is drawing */
			platform_draw();
			snd_render(); PFM(5);
			platform_wait();
			machine_frame++;
		} else {
			s32 total = (s32)m.lines * LINE_CYC;
			PFM(0); z80_sync(total); PFM(4);
			snd_end_frame(total);
			z80_rebase(total);
			now -= total;
			sync_now = now;
			m.phase = 0;
			m.hint = 0;
			vdp_frame_begin();
			hint_reload(0);
		}
		next_event();
	}
	in_sync = 0;
	rsave.cyc = m.ev_time - now;
#ifdef N64
	int other = platform_other_game();
	if (other >= 0) { machine_start(other); return; }
#endif
	if (m.vint && vdp.reg[1] & 0x20 && m68k_imask < 6) { m.vint = 0; take_irq(6); }
	else if (m.hint && vdp.reg[0] & 0x10 && m68k_imask < 4) { m.hint = 0; take_irq(4); }
}

FN(m68k_sync)
{
	save_regs();
	machine_events();
	load_regs();
	GO(m68k_resume);
}

/* ------------------------------------------------------------ dispatch */
#ifndef N64
static fn_t *hosttab;
static u8 *cpflag;
int interp_only;
u8 interp_cycles[65536];
int machine_checkpoint(u32 pc) { return cpflag[pc >> 1]; }
extern const u32 loop_heads[]; extern const int nloop_heads;
void *calloc(size_t, size_t);
static void host_tab_init(void)
{
	hosttab = calloc(0x800000, sizeof(fn_t));
	cpflag = calloc(0x800000, 1);
	for (int b = 0; b < ncode_banks; b++)
		for (int i = 0; i < *code_banks[b].nfns; i++) hosttab[code_banks[b].fns[i].pc >> 1] = code_banks[b].fns[i].fn;
	for (int i = 0; i < nloop_heads; i++) cpflag[loop_heads[i] >> 1] = 1;
}
fn_t machine_lookup(u32 pc) { return interp_only ? 0 : hosttab[(pc & 0xFFFFFF) >> 1]; }
#endif

FN(m68k_interp);
FN(m68k_dispatch)
{
#ifndef N64
	{ extern u32 host_lo, host_hi; u32 a = m68k_resume & 0xFFFFFF; for (int b = 0; b < ncode_banks; b++) if (a >= code_banks[b].lo && a < code_banks[b].hi) { host_lo = code_banks[b].lo; host_hi = code_banks[b].hi; void host_group(u32); host_group(a); break; } }
#endif
	fn_t f = machine_lookup(m68k_resume);
	if (LIKELY(f)) TAIL(f);
	TAIL(m68k_interp);
}

static void reset(u32 pc, u32 sp)
{
#ifndef N64
	if (!hosttab) host_tab_init();
#endif
	m.lines = machine_is_pal ? 313 : 262;
	m.phase = 0; m.vint = m.hint = 0; m.poked = 0;
	m.busreq = 0; m.z80reset = 1;
	vdp_reset();
	z80_reset();
	snd_reset();
	vdp_frame_begin();
	hint_reload(0);
	next_event();
	m68k_set_ccr(0);
	m68k_imask = 7;
	for (int i = 0; i < 8; i++) rsave.d[i] = rsave.a[i] = 0;
	rsave.a[7] = sp;
	rsave.cyc = m.ev_time;
	m68k_resume = pc;
}

/* The cartridge starts with a game select program. The games begin with what it leaves behind: their interrupts go through two jumps
 * in RAM, and the ports for the controllers have been set up. */
void machine_start(int game)
{
	static const struct { u32 sp, pc, line, frame; } start[NGAME] = {
		[GAME_BEAN] = {0xFFFC00, 0x100200, 0x1007B4, 0x10054E}, [GAME_SONIC1] = {0xFFFE00, 0x200200, 0x2010DA, 0x200AC4}, [GAME_SONIC2] = {0xFFFE00, 0x000206, 0x000F1C, 0x0003CE}};
	for (int i = 0; i < 2; i++) {
		u32 to = i ? start[game].frame : start[game].line;
		u8 *p = &m68k_ram[0xFFF4 + i * 6];
		p[0] = 0x4E; p[1] = 0xF9; p[2] = to >> 24; p[3] = to >> 16; p[4] = to >> 8; p[5] = to;
	}
	for (int i = 0; i < 3; i++) { m.data[i] = 0; m.ctrl[i] = 0x40; }
	reset(start[game].pc, start[game].sp);
}

FN(machine_enter)
{
	load_regs();
	GO(m68k_resume);
}

/* ------------------------------------------------------------ hardware registers */
#ifdef N64
/* z80.c is ordinary code: park the 68000 registers that live in call-clobbered MIPS registers */
#define PARK(call) do { u32 p3 = D3, p4 = D4, p5 = D5, p6 = D6, p7 = D7, q3 = A3, q4 = A4, q5 = A5; call; \
	D3 = p3; D4 = p4; D5 = p5; D6 = p6; D7 = p7; A3 = q3; A4 = q4; A5 = q5; } while (0)
#else
#define PARK(call) call
#endif
static void __attribute__((noinline)) z80_now(void) { s32 n_ = machine_now(); PARK(z80_sync(n_)); }
static u32 pad_r(u32 n)
{
	u32 p = n < 2 ? pad_state[n] : 0, d;
	if (m.data[n] & 0x40 || !(m.ctrl[n] & 0x40)) {
		/* TH high: C B right left down up */
		d = 0x40 | (~((p & 0x0F) | (p & 0x10) | (p & 0x20)) & 0x3F);
	} else {
		/* TH low: start A 0 0 down up */
		d = ~((p & 3) | (p & 0x40) >> 2 | (p & 0x80) >> 2) & 0x33;
	}
	return (d & ~m.ctrl[n]) | (m.data[n] & m.ctrl[n]) | 0;
}

u32 iorb(u32 a)
{
	a &= 0xFFFFFF;
	if (a >= 0xC00000) {
		if ((a & 0x1F) < 4) { u32 v = vdp_data_r(); return a & 1 ? v & 0xFF : v >> 8; }
		if ((a & 0x1F) < 8) { u32 v = vdp_status(); return a & 1 ? v & 0xFF : v >> 8; }
		if ((a & 0x1F) < 16) { u32 v = vdp_hv(); return a & 1 ? v & 0xFF : v >> 8; }
		return 0xFF;
	}
	if (a < 0xA00000) return 0xFF;
	if (a < 0xA10000) {
		if (a < 0xA04000) { z80_now(); return z80_ram[a & 0x1FFF]; }
		if (a < 0xA06000) { z80_now(); return snd_ym_read(machine_now()); }
		return 0xFF;
	}
	if (a < 0xA10020) {
		switch (a & 0x1E) {
		case 0: return 0xA0 | machine_is_pal << 6;
		case 2: return pad_r(0);
		case 4: return pad_r(1);
		case 6: return pad_r(2);
		case 8: return m.ctrl[0];
		case 10: return m.ctrl[1];
		case 12: return m.ctrl[2];
		case 14: return 0xFF;
		}
		return 0;
	}
	if ((a & 0xFFFF00) == 0xA11100) return a & 1 ? 0 : (m.busreq && !m.z80reset ? 0 : m.busreq ? 0 : 1);
	return 0;
}

u32 iorw(u32 a)
{
	a &= 0xFFFFFF;
	if (a >= 0xC00000) {
		if ((a & 0x1F) < 4) return vdp_data_r();
		if ((a & 0x1F) < 8) return vdp_status();
		if ((a & 0x1F) < 16) return vdp_hv();
		return 0xFFFF;
	}
	if ((a & 0xFFFF00) == 0xA11100) return iorb(a) << 8;
	if (a < 0xA10000) return iorb(a) * 0x101;
	return iorb(a) << 8 | iorb(a + 1);
}

u32 iorl(u32 a) { u32 h = iorw(a); return h << 16 | iorw(a + 2); }

static void ym_w(u32 a, u32 v) { snd_ym_write(machine_now(), a & 3, v & 0xFF); }

#ifdef N64
#define STRAY(a)
#else
void host_stray(u32 a);
#define STRAY(a) host_stray(a)
#endif

void iowb(u32 a, u32 v)
{
	a &= 0xFFFFFF; v &= 0xFF;
	if (a >= 0xC00000) {
		if ((a & 0x1F) < 4) vdp_data_w(v * 0x101);
		else if ((a & 0x1F) < 8) vdp_ctrl_w(v * 0x101);
		else if ((a & 0x1D) == 0x11) snd_psg_write(machine_now(), v);
		return;
	}
	if (a < 0xA00000) { STRAY(a); return; }          /* the cartridge cannot be written */
	if (a < 0xA10000) {
		if (a < 0xA04000) { z80_now(); z80_ram[a & 0x1FFF] = v; z80_touched(); }
		else if (a < 0xA06000) { z80_now(); ym_w(a, v); }
		else if (a < 0xA06100) PARK(z80_bank_w(v));
		return;
	}
	if (a < 0xA10020) {
		switch (a & 0x1E) {
		case 2: m.data[0] = v; break;
		case 4: m.data[1] = v; break;
		case 6: m.data[2] = v; break;
		case 8: m.ctrl[0] = v; break;
		case 10: m.ctrl[1] = v; break;
		case 12: m.ctrl[2] = v; break;
		}
		return;
	}
	if ((a & 0xFFFFFE) == 0xA11100) {
		if (a & 1) return;
		v &= 1;
		if (v != m.busreq) { z80_now(); m.busreq = v; { s32 n_ = machine_now(); PARK(z80_set_running(!m.busreq && !m.z80reset, n_)); }; }
		return;
	}
	if ((a & 0xFFFFFE) == 0xA11200) {
		if (a & 1) return;
		v = !(v & 1);
		if (v != m.z80reset) {
			z80_now();
			m.z80reset = v;
			if (v) { PARK(z80_reset()); snd_ym_reset(machine_now()); }
			{ s32 n_ = machine_now(); PARK(z80_set_running(!m.busreq && !m.z80reset, n_)); };
		}
	}
}

void ioww(u32 a, u32 v)
{
	a &= 0xFFFFFF; v &= 0xFFFF;
	if (a >= 0xC00000) {
		if ((a & 0x1F) < 4) vdp_data_w(v);
		else if ((a & 0x1F) < 8) vdp_ctrl_w(v);
		else if ((a & 0x1C) == 0x10) snd_psg_write(machine_now(), v & 0xFF);
		return;
	}
	if (a >= 0xA11100 && a < 0xA11300) { iowb(a, v >> 8); return; }
	if (a < 0xA10000) { iowb(a, v >> 8); return; }
	iowb(a + 1, v);
}

void iowl(u32 a, u32 v) { ioww(a, v >> 16); ioww(a + 2, v); }

#ifndef N64
/* PC only: the state after switching on. The Nintendo 64 starts only once. */
void z80_power_on(void); void snd_power_on(void);
void machine_power_on(void)
{
	memset(&m, 0, sizeof m);
	in_sync = 0; sync_now = 0;
	machine_frame = 0; pad_state[0] = pad_state[1] = 0;
	memset(m68k_ram, 0, sizeof m68k_ram);
	z80_power_on(); snd_power_on();
}
#endif
