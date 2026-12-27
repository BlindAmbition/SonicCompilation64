/* YM2612 + SN76489. Register writes are queued with a time stamp and turned
 * into samples once per frame. All times are 68000 cycles since line 0. */
#ifndef SND_H
#define SND_H
#include "types.h"
#define SND_DIV 288                     /* 68000 cycles per output sample (half the chip's own rate: 26.6 kHz) */
#define SND_MAXSAMP 560
void snd_reset(void);
void snd_ym_reset(s32 t);
void snd_ym_write(s32 t, u32 port, u32 v);
void snd_dac_write(s32 t, u32 v);        /* register 2A selected and written */
u32 snd_ym_read(s32 t);
s32 snd_timer_next(s32 t);              /* when timer B will raise its flag */
void snd_psg_write(s32 t, u32 v);
void snd_end_frame(s32 total);          /* the frame is over */
void snd_render(void);                  /* turns the last complete frame into samples and hands it to platform_audio() */
void platform_audio(const s16 *stereo, int n);
void snd_slip(s32 cycles);              /* the next sample is taken that much later: fewer samples for the same time, but no gap in the waves */
extern u32 snd_mute;
#endif
