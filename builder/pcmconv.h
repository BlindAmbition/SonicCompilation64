/* Turns a sound into the format that src/pcm.c plays on the console */
#ifndef PCMCONV_H
#define PCMCONV_H
#include <stddef.h>

struct wave {
	float *s;                       /* interleaved, -1 to 1 */
	int n, ch;                      /* samples per channel, channels */
	double rate;
	double loop0, loop1;            /* repeated part in samples, loop0 < 0: none */
};

struct pcm_opts {
	int mono, trim;                 /* one channel (the louder side); no silence at both ends */
	double level;                   /* average loudness to set, 0.1 = -20 dB; 0: leave it as it is */
	double cut0, cut1;              /* only this part, in seconds; cut1 0: everything */
	double melt;                    /* the last seconds of the loop melt into what comes before its start: no click at the seam */
	void (*tick)(void *ctx, int percent);
	void *ctx;
};

#define PCM_RATE 26558.5                /* what the console plays: 444 samples in every field of 1/59.83 s (see audio_start in main.c) */

/* returns the finished file (to be freed) or NULL with a message in *why */
unsigned char *pcm_convert(struct wave *in, const struct pcm_opts *o, size_t *size, const char **why);

/* a WAV file with a loop marked in it or not; NULL or a message */
const char *wave_read(struct wave *w, const unsigned char *d, size_t size);

struct pcm_info { double seconds, loop_from; int channels, looped; double gain, noise; };
extern struct pcm_info pcm_info;        /* about the last sound that was converted */
#endif
