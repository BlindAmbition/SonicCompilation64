/* Sampled sound for the opening and the menu: one looping tune and a few effects at a time, played straight from the cartridge. */
#ifndef PCM_H
#define PCM_H
#include "types.h"
enum { PCM_MUSIC, PCM_FX, PCM_FX2, PCM_VOICES };
int pcm_play(int voice, u32 rom, s32 vol);      /* rom: where the file is (0: no such file); vol: 256 = as recorded. Returns 0 if there is none */
void pcm_fade(int voice, int samples);          /* down to nothing, then stop */
void pcm_stop(int voice);
void pcm_effect(u32 rom, s32 vol);              /* on whichever effect voice is free or older */
int pcm_active(void);
void pcm_mix(s16 *out, int n);                  /* adds n stereo samples */
void pcm_read(void *dst, u32 rom, u32 n);       /* provided by the platform */
#endif
