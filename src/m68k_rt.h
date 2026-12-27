/* Interface between the translated 68000 code and the machine it runs on.
 *
 * On the N64 the sixteen 68000 registers and the cycle counter live in MIPS
 * registers for the whole life of the program, the 68000 address space is
 * mapped straight into the MIPS one with the TLB, and return addresses pushed
 * by translated code are native code pointers. On a PC (test build) the same
 * generated C runs against ordinary variables and bounds-checked memory. */
#ifndef M68K_RT_H
#define M68K_RT_H
#pragma GCC system_header               /* the compiler would warn about the global register variables in every file */
#include "types.h"

typedef void (*fn_t)(void);
struct fnent { u32 pc; fn_t fn; };

#define FN(x) void x(void)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define LIKELY(x) __builtin_expect(!!(x), 1)

/* ---------------------------------------------------------------- registers */
#ifdef N64
#pragma GCC diagnostic ignored "-Wvolatile-register-var"
register u32 A0 __asm__("$16");
register u32 A1 __asm__("$17");
register u32 A7 __asm__("$18");
register u32 D0 __asm__("$19");
register u32 D1 __asm__("$20");
register s32 CYC __asm__("$21");
register u32 A2 __asm__("$22");
register u32 A6 __asm__("$23");
register u32 D2 __asm__("$30");
register u32 D3 __asm__("$8");
register u32 D4 __asm__("$9");
register u32 D5 __asm__("$10");
register u32 D6 __asm__("$11");
register u32 D7 __asm__("$12");
register u32 A3 __asm__("$13");
register u32 A4 __asm__("$14");
register u32 A5 __asm__("$15");
#else
extern u32 D0, D1, D2, D3, D4, D5, D6, D7, A0, A1, A2, A3, A4, A5, A6, A7;
extern s32 CYC;
#endif

/* condition codes that have to survive past a block, and friends */
extern s32 m68k_fn;             /* N = m68k_fn < 0 */
extern u32 m68k_fz;             /* Z = m68k_fz == 0 */
extern u32 m68k_fv, m68k_fc, m68k_fx;   /* 0 or 1 */
extern u32 m68k_imask;          /* interrupt mask 0-7 */
extern u32 m68k_usp;
extern u32 m68k_resume;         /* where to continue: 68000 address, or native code pointer (N64) */
#define FN_ m68k_fn
#define FZ_ m68k_fz
#define FV_ m68k_fv
#define FC_ m68k_fc
#define FX_ m68k_fx

#define SETW(d, v) ((d) ^= (u16)((d) ^ (v)))
#define SETB(d, v) ((d) ^= (u8)((d) ^ (v)))

/* ---------------------------------------------------------------- memory */
u32 iorb(u32 a), iorw(u32 a), iorl(u32 a);
void iowb(u32 a, u32 v), ioww(u32 a, u32 v), iowl(u32 a, u32 v);

#ifdef N64
typedef u8 u8a __attribute__((may_alias));
typedef u16 u16a __attribute__((may_alias));
typedef u32 u32a __attribute__((may_alias));
struct un32 { u32 v; } __attribute__((packed, may_alias));
#define rb(a) ((u32)*(u8a *)(a))
#define rw(a) ((u32)*(u16a *)(a))
#define rl(a) (((struct un32 *)(a))->v)
#define rl4(a) (*(u32a *)(a))
#define wb(a, x) (*(u8a *)(a) = (u8)(x))
#define ww(a, x) (*(u16a *)(a) = (u16)(x))
#define wl(a, x) (((struct un32 *)(a))->v = (x))
#define wl4(a, x) (*(u32a *)(a) = (x))
#define ISIO(a) UNLIKELY((s32)((u32)(a) << 8) < (s32)0xE0000000)
#else
extern u8 m68k_ram[0x10000];
extern const u8 *m68k_rom;
extern u32 m68k_romsize;
u32 host_bad(u32 a, const char *what);
void host_topbyte(u32 a);
static inline u8 *hptr(u32 a, int wr)
{
	if ((u32)(a + 0x1000000) >= 0x2000000) host_topbyte(a);
	a &= 0xFFFFFF;
	if (a >= 0xE00000) return m68k_ram + (a & 0xFFFF);
	if (a < m68k_romsize && !wr) { extern u32 host_lo, host_hi; void host_cross(u32 a); if (a < host_lo || a >= host_hi) host_cross(a); return (u8 *)m68k_rom + a; }
	host_bad(a, wr ? "write" : "read");
	static u8 junk[8];
	return junk;
}
static inline u32 rb(u32 a) { return *hptr(a, 0); }
static inline u32 rw(u32 a) { if (a & 1) host_bad(a, "odd read"); u8 *p = hptr(a, 0); return p[0] << 8 | p[1]; }
static inline u32 rl(u32 a) { return rw(a) << 16 | rw(a + 2); }
static inline void wb(u32 a, u32 v) { *hptr(a, 1) = v; }
static inline void ww(u32 a, u32 v) { if (a & 1) host_bad(a, "odd write"); u8 *p = hptr(a, 1); p[0] = v >> 8; p[1] = v; }
static inline void wl(u32 a, u32 v) { ww(a, v >> 16); ww(a + 2, v); }
#define rl4 rl
#define wl4 wl
#define ISIO(a) (((a) & 0xFFFFFF) >= 0x400000 && ((a) & 0xFFFFFF) < 0xE00000)
#endif

/* checked versions: the pointer may address hardware */
static inline u32 xrb(u32 a) { return ISIO(a) ? iorb(a) : rb(a); }
static inline u32 xrw(u32 a) { return ISIO(a) ? iorw(a) : rw(a); }
static inline u32 xrl(u32 a) { return ISIO(a) ? iorl(a) : rl(a); }
/* writes: everything but RAM takes the slow path. Some game code writes to the cartridge by mistake, which must have no effect. */
#ifdef N64
#define ISWR(a) UNLIKELY((u32)(a) << 8 < 0xE0000000u)
#else
#define ISWR(a) (((a) & 0xFFFFFF) < 0xE00000)
#endif
static inline void xwb(u32 a, u32 v) { if (ISWR(a)) iowb(a, v); else wb(a, v); }
static inline void xww(u32 a, u32 v) { if (ISWR(a)) ioww(a, v); else ww(a, v); }
static inline void xwl(u32 a, u32 v) { if (ISWR(a)) iowl(a, v); else wl(a, v); }

/* ---------------------------------------------------------------- control flow */
#if defined(__clang__)
#define TAIL(f) do { __attribute__((musttail)) return f(); } while (0)
#else
#define TAIL(f) return f()
#endif

void m68k_sync(void);       /* time for an event: continue at m68k_resume afterwards */
void m68k_dispatch(void);   /* continue at the 68000 address in m68k_resume */

#ifdef N64
#define CHECK(self, pc) do { if (UNLIKELY(CYC < 0)) { m68k_resume = (u32)&self; TAIL(m68k_sync); } } while (0)
#define PUSHRET(k, pc) do { A7 -= 4; wl(A7, (u32)&k); } while (0)
#define GO(a) do { u32 go_ = (a); if (LIKELY((s32)go_ < 0)) { fn_t f_ = (fn_t)go_; TAIL(f_); } m68k_resume = go_; TAIL(m68k_dispatch); } while (0)
#define JUMP(a) do { u32 go_ = (a); if (UNLIKELY((s32)go_ < 0)) { fn_t f_ = (fn_t)go_; TAIL(f_); } m68k_resume = go_; TAIL(m68k_dispatch); } while (0)
#else
#define CHECK(self, pc) do { if (UNLIKELY(CYC < 0)) { m68k_resume = (pc); TAIL(m68k_sync); } } while (0)
#define PUSHRET(k, pc) do { A7 -= 4; wl(A7, pc); } while (0)
#define GO(a) do { m68k_resume = (a); TAIL(m68k_dispatch); } while (0)
#define JUMP(a) GO(a)
#endif
#define NOCONT m68k_nocont
FN(m68k_nocont);

#define RTS() do { u32 r_ = rl(A7); A7 += 4; GO(r_); } while (0)
#define RTE() do { u32 s_ = rw(A7), r_ = rl(A7 + 2); A7 += 6; m68k_set_sr(s_); GO(r_); } while (0)
#define IDLE() (CYC = -1)
#define ILLEGAL(pc) do { m68k_resume = (pc); TAIL(m68k_illegal); } while (0)
#define TRAP(n, pc) do { m68k_resume = (pc); TAIL(m68k_illegal); } while (0)
#define STOP(sr, pc) do { m68k_set_sr(sr); m68k_resume = (pc); TAIL(m68k_illegal); } while (0)
FN(m68k_illegal);

/* ---------------------------------------------------------------- arithmetic helpers */
u32 m68k_get_sr(void);
void m68k_set_sr(u32 v);
void m68k_set_ccr(u32 v);
u32 m68k_divu(u32 a, u32 b), m68k_divs(u32 a, u32 b);
u32 m68k_abcd(u32 a, u32 b), m68k_sbcd(u32 a, u32 b);
u32 m68k_rol8(u32, u32), m68k_rol16(u32, u32), m68k_rol32(u32, u32);
u32 m68k_ror8(u32, u32), m68k_ror16(u32, u32), m68k_ror32(u32, u32);
u32 m68k_roxl8(u32, u32), m68k_roxl16(u32, u32), m68k_roxl32(u32, u32);
u32 m68k_roxr8(u32, u32), m68k_roxr16(u32, u32), m68k_roxr32(u32, u32);
u32 m68k_asl8(u32, u32), m68k_asl16(u32, u32), m68k_asl32(u32, u32);

/* overflow of an arithmetic left shift: did the sign bit ever change? */
static inline u32 asl_v32(u32 a, u32 c) { s32 t = (s32)a >> (31 - (c > 31 ? 31 : c)); return t != 0 && t != -1; }
static inline u32 asl_v16(u32 a, u32 c) { return asl_v32(a << 16, c); }
static inline u32 asl_v8(u32 a, u32 c) { return asl_v32(a << 24, c); }

#endif
