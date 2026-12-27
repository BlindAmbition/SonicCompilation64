/* Time stamped register writes waiting for the end of the frame. */
#ifndef SNDQ_H
#define SNDQ_H
#include "types.h"
#define NEV 3072
#define NDAC 1600
#define NPSG 512
struct ev { s32 t; u16 r; u16 v; };
struct evp { s32 t; s32 v; };
/* One set is being filled while the one of the frame before is turned into samples. */
struct sndset {
	u32 nev, ndac, npsg;
	s32 total;                              /* length of the frame in cycles */
	struct evp psg[NPSG], dac[NDAC];
	struct ev ev[NEV];
};
extern struct sndset *sndq;             /* the one being filled */
void sndq_reset(void);
struct sndset *sndq_close(s32 total);   /* ends the frame and returns its set */
#endif
