/* The console around the CPU: interrupts, timing, dispatch, sound sync. */
#ifndef MACHINE_H
#define MACHINE_H
#include "types.h"

#define LINE_CYC 488            /* 68000 cycles per raster line */

/* The three games as they are on the cartridge "Sonic Compilation": Sonic 2 at 000000, Mean Bean Machine at 100000, Sonic 1 at 200000,
 * and its Spin Dash at 290000 */
enum { GAME_BEAN, GAME_SONIC1, GAME_SONIC2, NGAME };
void machine_start(int game);           /* switches the console on with this game in it */
void machine_power_on(void);            /* PC only: forgets everything that was before */
void machine_enter(void);               /* runs the game and never returns; platform_draw() and platform_wait() are called once per frame */
void machine_irq_poke(void);            /* something may allow a pending interrupt now */
void machine_hint_changed(void);
void (*machine_lookup(u32 pc))(void);   /* translated routine for a 68000 address, or NULL */
void machine_fault(const char *what, u32 pc) __attribute__((noreturn));
void machine_dma(u32 words, u32 code);  /* the bus was held for a DMA */

s32 machine_now(void);                  /* 68000 cycles since line 0 */
u32 machine_line(void), machine_hpos(void), machine_hblank(void);
u32 machine_vint_pending(void);
u32 machine_pal(void);

struct code_bank {                      /* one translated program */
	const char *name;
	u32 lo, hi;                     /* 68000 address range */
	const struct fnent *fns;
	const int *nfns;
};
extern const struct code_bank code_banks[];
extern const int ncode_banks;

/* set by the platform */
extern u8 pad_state[2];                 /* bit 0..7: up down left right B C A start */
extern u32 machine_is_pal;
extern u32 machine_frame;

/* provided by the platform */
void platform_draw(void);               /* vertical blank: show the frame that has just ended */
void platform_wait(void);               /* ... wait until the next one is due and read the pads */
#endif
