/* Z80 sound CPU. Time is kept in 68000 cycles at the interface. */
#ifndef Z80_H
#define Z80_H
#include "types.h"
extern u8 z80_ram[0x2000];
void z80_reset(void);
void z80_rom_changed(void);
void z80_sync(s32 t68);                 /* run up to a point of the frame */
void z80_irq(void);
void z80_rebase(s32 total68);           /* frame wrap */
void z80_set_running(u32 run, s32 t68);
void z80_bank_w(u32 v);
static inline void z80_touched(void) {}
const u8 *platform_rom_ptr(u32 a);      /* 32K window of cartridge space, or NULL */
extern u32 z80_icount;
#endif
