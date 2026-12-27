/* Register write queues and the YM2612 timers. Called straight from the 68000's
 * I/O path, so this file is built without the registers that hold 68000 state. */
#include <string.h>
#include "types.h"
#include "snd.h"
#include "sndq.h"

static struct sndset sets[2];
struct sndset *sndq = &sets[0];
static u8 ymaddr[2];
static struct { u32 ta, tb; s32 ta_t, tb_t; u32 tflag, trun; } tm;

static inline void add_ev(s32 t, u32 r, u32 v)
{
	struct sndset *q = sndq;
	if (q->nev >= NEV) return;
	struct ev *e = &q->ev[q->nev++];
	e->t = t; e->r = r; e->v = v;
}
static inline void add_dac(s32 t, s32 v)
{
	struct sndset *q = sndq;
	if (q->ndac >= NDAC) return;
	struct evp *e = &q->dac[q->ndac++];
	e->t = t; e->v = v;
}

void sndq_reset(void)
{
	sndq = &sets[0];
	sndq->nev = sndq->ndac = sndq->npsg = 0;
	tm.trun = tm.tflag = 0; tm.ta_t = tm.tb_t = 0;
}
struct sndset *sndq_close(s32 total)
{
	struct sndset *q = sndq;
	q->total = total;
	sndq = q == &sets[0] ? &sets[1] : &sets[0];
	sndq->nev = sndq->ndac = sndq->npsg = 0;
	tm.ta_t -= total; tm.tb_t -= total;
	return q;
}
void snd_ym_reset(s32 t)
{
	add_ev(t, 0xFFFF, 0);
	add_dac(t, 0);                          /* the sample channel goes back to its middle: no click later */
	ymaddr[0] = ymaddr[1] = 0;
	tm.trun = tm.tflag = 0;
}

static void timers(s32 t)
{
	if (tm.trun & 1) { s32 p = (1024 - tm.ta) * 144; if (t - tm.ta_t >= p) { tm.ta_t += (t - tm.ta_t) / p * p; if (tm.trun & 4) tm.tflag |= 1; } }
	if (tm.trun & 2) { s32 p = (256 - tm.tb) * 2304; if (t - tm.tb_t >= p) { tm.tb_t += (t - tm.tb_t) / p * p; if (tm.trun & 8) tm.tflag |= 2; } }
}

#ifdef YMLOG
void ymlog(s32 t, u32 r, u32 v);
#endif
void snd_ym_write(s32 t, u32 port, u32 v)
{
	u32 p = port >> 1 & 1;
	if (!(port & 1)) { ymaddr[p] = v; return; }
	u32 r = ymaddr[p];
	if (!p) {
		switch (r) {
		case 0x2A: add_dac(t, ((s32)v - 128) << 6); return;
		case 0x24: tm.ta = (tm.ta & 3) | v << 2; return;
		case 0x25: tm.ta = (tm.ta & 0x3FC) | (v & 3); return;
		case 0x26: tm.tb = v; return;
		case 0x27:
			timers(t);
			if ((v & 1) && !(tm.trun & 1)) tm.ta_t = t;
			if ((v & 2) && !(tm.trun & 2)) tm.tb_t = t;
			tm.trun = v & 15;
			if (v & 0x10) tm.tflag &= ~1;
			if (v & 0x20) tm.tflag &= ~2;
			break;
		}
	}
#ifdef YMLOG
	ymlog(t, r | p << 8, v);
#endif
	add_ev(t, r | p << 8, v);
}

void snd_dac_write(s32 t, u32 v)
{
	ymaddr[0] = 0x2A;
	add_dac(t, ((s32)v - 128) << 6);
}

u32 snd_ym_read(s32 t) { timers(t); return tm.tflag; }
s32 snd_timer_next(s32 t)
{
	timers(t);
	if (tm.tflag & 2) return t;
	return (tm.trun & 10) == 10 ? tm.tb_t + (s32)(256 - tm.tb) * 2304 : 0x7FFFFFFF;
}

void snd_psg_write(s32 t, u32 v)
{
#ifdef YMLOG
	ymlog(t, 0xFFF, v);
#endif
	struct sndset *q = sndq;
	if (q->npsg < NPSG) { q->psg[q->npsg].t = t; q->psg[q->npsg++].v = v; }
}

#ifndef N64
void sndq_power_on(void)
{
	memset(sets, 0, sizeof sets);
	memset(ymaddr, 0, sizeof ymaddr);
	memset(&tm, 0, sizeof tm);
}
#endif
