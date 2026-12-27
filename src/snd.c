#include <string.h>
#include "types.h"
#include "snd.h"
#include "ymtab.h"

/* ------------------------------------------------------------ queues */
#include "sndq.h"
static u32 dac_en;
static s32 samp_t;              /* time of the next sample to produce */
u32 snd_mute;

/* ------------------------------------------------------------ YM2612 */
enum { OFF, REL, SUS, DEC, ATT };

struct op {
	u32 phase, inc;
	s32 env;                /* 0..1023 */
	s32 tl;                 /* TL << 3 */
	s32 sl;
	u8 state, key, mul, dt;
	u8 ks, ar, d1r, d2r, rr, am;
	u8 rate[5];             /* effective rate by state */
	u8 ksv;
	u8 kc;
	u32 per;                /* the envelope moves on counts that are a multiple of this + 1 (all ones: never) */
};
struct chan {
	struct op op[4];        /* in S1 S2 S3 S4 order */
	u16 fnum; u8 block, kc;
	u8 alg, fb, ams, pms, l, r;
	s32 fb0, fb1;
	u8 dirty;
};
struct fmrun { u32 p[4], i[4], e[4]; s32 f0, f1; u32 fs; s32 fm; u32 sl; s32 mr; };

/* Everything the inner loops touch sits side by side, because the N64's data cache maps 8K directly.
 * The end of the 8K is left to the stack. */
static struct {
	u16 sin2[1024];
	s16 exp2_[512];
	s32 mix[SND_MAXSAMP + 8];       /* left << 16 plus right, both signed, at half scale */
	struct chan ch[6];
	struct fmrun q;
} hot __attribute__((aligned(8192)));
#define sin2 hot.sin2
#define exp2_ hot.exp2_
#define mix hot.mix
#define ch hot.ch
static struct {
	u8 latch_hi, latch_hi3;
	u8 lfo, mode;
	u16 f3[3]; u8 b3[3];
	u32 eg_cnt, eg_sub;
	u32 lfo_cnt, lfo_step;
} ym;

static const u8 egpat[4] = { 0xAA, 0xBA, 0xEE, 0xFE };   /* bit n = increment at step n for rates below 48 */

static u32 keycode(u32 fnum, u32 block)
{
	u32 f11 = fnum >> 10 & 1, f10 = fnum >> 9 & 1, f9 = fnum >> 8 & 1, f8 = fnum >> 7 & 1;
	return block << 2 | f11 << 1 | (f11 ? (f10 | f9 | f8) : (f10 & f9 & f8));
}

static inline void op_period(struct op *o)
{
	u32 r = o->state == OFF ? 0 : o->rate[o->state];
	o->per = r < 2 ? ~0u : r < 48 ? (1u << (11 - (r >> 2))) - 1 : 0;
}

static void op_rates(struct op *o)
{
	u32 k = o->kc >> (3 - o->ks);
	u32 r;
#define RATE(x) (x ? ((r = 2 * (x) + k) > 63 ? 63 : r) : 0)
	o->rate[ATT] = RATE(o->ar);
	o->rate[DEC] = RATE(o->d1r);
	o->rate[SUS] = RATE(o->d2r);
	r = 2 * (2 * o->rr + 1) + k; o->rate[REL] = r > 63 ? 63 : r;
	op_period(o);
}

static void op_freq(struct op *o, u32 fnum, u32 block, u32 kc)
{
	u32 b = fnum << block >> 1;
	u32 d = dt_tab[o->dt & 3][kc];
	b = o->dt & 4 ? b - d : b + d;
	b &= 0x1FFFF;
	o->inc = (o->mul ? b * o->mul : b >> 1) << 1;    /* two chip samples per output sample */
	if (o->kc != kc) { o->kc = kc; op_rates(o); }
}

static void chan_freq(struct chan *c)
{
	if (c == &ch[2] && ym.mode & 0xC0) {
		/* channel 3 special mode: S1..S3 have their own pitch */
		op_freq(&c->op[0], ym.f3[1], ym.b3[1], keycode(ym.f3[1], ym.b3[1]));
		op_freq(&c->op[2], ym.f3[0], ym.b3[0], keycode(ym.f3[0], ym.b3[0]));
		op_freq(&c->op[1], ym.f3[2], ym.b3[2], keycode(ym.f3[2], ym.b3[2]));
		op_freq(&c->op[3], c->fnum, c->block, c->kc);
	} else for (int i = 0; i < 4; i++) op_freq(&c->op[i], c->fnum, c->block, c->kc);
	c->dirty = 0;
}

static void key(struct op *o, u32 on)
{
	if (on == o->key) return;
	o->key = on;
	if (on) {
		o->phase = 0;
		if (o->rate[ATT] >= 62) { o->env = 0; o->state = o->sl ? DEC : SUS; }
		else o->state = ATT;
	} else if (o->state != OFF) o->state = REL;
	op_period(o);
}

static const u8 slot[4] = {0, 2, 1, 3};         /* register order S1 S3 S2 S4 */

static void ym_reg(u32 r, u32 v)
{
	u32 p = r >> 8;
	r &= 0xFF;
	if (r < 0x30) {
		if (p) return;
		switch (r) {
		case 0x22: ym.lfo = v; if (!(v & 8)) ym.lfo_step = 0; break;
		case 0x27: if ((v ^ ym.mode) & 0xC0) ch[2].dirty = 1; ym.mode = v; break;
		case 0x28: {
			u32 c = v & 3;
			if (c == 3) return;
			if (v & 4) c += 3;
			struct chan *k = &ch[c];
			if (k->dirty) chan_freq(k);
			key(&k->op[0], v >> 4 & 1); key(&k->op[1], v >> 5 & 1); key(&k->op[2], v >> 6 & 1); key(&k->op[3], v >> 7 & 1);
		} break;
		case 0x2B: break;
		}
		return;
	}
	u32 n = r & 3;
	if (n == 3) return;
	struct chan *c = &ch[n + p * 3];
	if (r < 0xA0) {
		struct op *o = &c->op[slot[r >> 2 & 3]];
		switch (r >> 4) {
		case 3: o->mul = v & 15; o->dt = v >> 4 & 7; c->dirty = 1; break;
		case 4: o->tl = (v & 127) << 3; break;
		case 5: o->ks = v >> 6; o->ar = v & 31; op_rates(o); break;
		case 6: o->am = v >> 7; o->d1r = v & 31; op_rates(o); break;
		case 7: o->d2r = v & 31; op_rates(o); break;
		case 8: o->sl = (v >> 4) == 15 ? 31 << 5 : (v >> 4) << 5; o->rr = v & 15; op_rates(o); break;
		}
		return;
	}
	switch (r & 0xFC) {
	case 0xA0:
		c->fnum = v | (ym.latch_hi & 7) << 8; c->block = ym.latch_hi >> 3 & 7;
		c->kc = keycode(c->fnum, c->block); c->dirty = 1;
		break;
	case 0xA4: ym.latch_hi = v; break;
	case 0xA8: if (!p) { ym.f3[n] = v | (ym.latch_hi3 & 7) << 8; ym.b3[n] = ym.latch_hi3 >> 3 & 7; ch[2].dirty = 1; } break;
	case 0xAC: if (!p) ym.latch_hi3 = v; break;
	case 0xB0: c->alg = v & 7; c->fb = v >> 3 & 7; break;
	case 0xB4: c->l = v >> 7; c->r = v >> 6 & 1; c->ams = v >> 4 & 3; c->pms = v & 7; break;
	}
}

/* one step of the envelope generator (every third chip sample) */
static void __attribute__((noinline)) eg_step(struct op *o, u32 cnt)
{
	u32 st = o->state;
	if (st == OFF) return;
	u32 r = o->rate[st];
	u32 inc;
	if (r < 48) {
		u32 sh = 11 - (r >> 2);
		if (cnt & ((1u << sh) - 1) || r < 2) return;
		inc = egpat[r & 3] >> (cnt >> sh & 7) & 1;
		if (!inc) return;
	} else {
		inc = 1u << ((r >> 2) - 12);
		if (r < 60 && egpat48[r & 3] >> (cnt & 7) & 1) inc <<= 1;
	}
	if (st == ATT) {
		if (r >= 62) o->env = 0;
		else o->env += (~o->env * (s32)inc) >> 4;
		if (o->env <= 0) { o->env = 0; o->state = o->sl ? DEC : SUS; op_period(o); }
	} else {
		o->env += inc;
		if (st == DEC) { if (o->env >= o->sl) { o->state = SUS; op_period(o); } }
		if (o->env >= 0x3FF) { o->env = 0x3FF; if (st != DEC) { o->state = OFF; op_period(o); } }
	}
}

/* Operator output 2^-(log2 sin + envelope) by table. Both tables are used with byte offsets so that phase,
 * modulation and envelope need no extra shifts: sin2 holds twice the log-sine with the sign in bit 1,
 * exp2 has a negative copy of every entry next to the positive one. */
static void fm_tables(void)
{
	for (int i = 0; i < 1024; i++) sin2[i] = sin_tab[i] << 1;
	for (int i = 0; i < 512; i++) exp2_[i] = i & 1 ? ~exp_tab[i >> 1] : exp_tab[i >> 1];
}


#define OP(p, e, m) ({ u32 t_ = *(const u16 *)(st + ((((p) >> 9) + (u32)(m)) & 0x7FE)) + (e); (s32)*(const s16 *)(et + (t_ & 0x3FE)) >> (t_ >> 10); })

#define LOOP(name, clip, body) \
static void __attribute__((noinline)) name(struct fmrun *q, s32 *b, s32 *end) \
{ \
	const u8 *st = (const u8 *)sin2, *et = (const u8 *)exp2_; \
	u32 p0 = q->p[0], p1 = q->p[1], p2 = q->p[2], p3 = q->p[3]; \
	const u32 i0 = q->i[0], i1 = q->i[1], i2 = q->i[2], i3 = q->i[3], e0 = q->e[0], e1 = q->e[1], e2 = q->e[2], e3 = q->e[3]; \
	s32 f0 = q->f0, f1 = q->f1; const s32 fm = q->fm, mr = q->mr; const u32 fs = q->fs, sl = q->sl; \
	do { \
		s32 a = OP(p0, e0, (f0 + f1) >> fs), o; \
		f1 = f0; f0 = a & fm; p0 += i0; \
		body; \
		p1 += i1; p2 += i2; p3 += i3; \
		if (clip) { if (o > 8191) o = 8191; else if (o < -8192) o = -8192; } \
		o >>= 1; \
		*b++ += (o << sl) + (o & mr); \
	} while (b != end); \
	q->p[0] = p0; q->p[1] = p1; q->p[2] = p2; q->p[3] = p3; q->f0 = f0; q->f1 = f1; \
}
LOOP(alg0, 0, { s32 x = OP(p1, e1, a); x = OP(p2, e2, x); o = OP(p3, e3, x); })
LOOP(alg1, 0, { s32 x = OP(p1, e1, 0) + a; x = OP(p2, e2, x); o = OP(p3, e3, x); })
LOOP(alg2, 0, { s32 x = OP(p1, e1, 0); x = OP(p2, e2, x) + a; o = OP(p3, e3, x); })
LOOP(alg3, 0, { s32 x = OP(p1, e1, a); x += OP(p2, e2, 0); o = OP(p3, e3, x); })
LOOP(alg4, 1, { s32 x = OP(p2, e2, 0); o = OP(p1, e1, a); o += OP(p3, e3, x); })
LOOP(alg5, 1, { o = OP(p1, e1, a); o += OP(p2, e2, a); o += OP(p3, e3, a); })
LOOP(alg6, 1, { o = OP(p1, e1, a); o += OP(p2, e2, 0); o += OP(p3, e3, 0); })
LOOP(alg7, 1, { o = OP(p1, e1, 0) + a; o += OP(p2, e2, 0); o += OP(p3, e3, 0); })
static void (*const algs[8])(struct fmrun *, s32 *, s32 *) = {alg0, alg1, alg2, alg3, alg4, alg5, alg6, alg7};

/* n samples of one channel into b (or only its envelopes if b is null) */
#ifndef N64
u32 st_calls, st_steps, st_runs, st_groups, st_dead, st_ev;
#define ST_(x) (x)++
#else
#define ST_(x)
#endif
static void __attribute__((noinline)) chan_run(struct chan *c, s32 *b, int n, u32 cnt, u32 sub, u32 lfoam)
{
	ST_(st_calls);
	struct op *o = c->op;
	u32 alg = c->alg;
	#define q hot.q
	u32 am = c->ams ? lfoam >> (c->ams == 1 ? 3 : c->ams == 2 ? 1 : 0) : 0;
	u32 loaded = 0;
	while (n > 0) {
		/* silent when every carrier has died out */
		u32 live = o[3].state;
		if (alg >= 4) live |= o[1].state;
		if (alg >= 5) live |= o[2].state;
		if (alg == 7) live |= o[0].state;
		u32 mask = o[0].per & o[1].per & o[2].per & o[3].per;   /* the shortest of the four */
		ST_(st_steps); if (!live) ST_(st_dead);
		/* the envelopes step twice after every third sample; run up to the next step that does something */
		int k = n;
		u32 at = (cnt + mask) & ~mask, step = 0;
		if (mask != ~0u) {
			u32 g = 3 - sub + (at - cnt >> 1) * 3;
			if (g <= (u32)n) { k = g; step = 1; }
		}
		if (live && b) {
			if (!loaded) {
				for (int i = 0; i < 4; i++) { q.p[i] = o[i].phase; q.i[i] = o[i].inc; }
				q.f0 = c->fb0; q.f1 = c->fb1; q.fs = c->fb ? 9 - c->fb : 0; q.fm = c->fb ? -1 : 0;
				q.sl = c->l ? 16 : 0; q.mr = c->l && c->r ? -1 : 0;
				loaded = 1;
			}
			for (int i = 0; i < 4; i++) {
				u32 e = o[i].env + o[i].tl + (o[i].am ? am : 0);
				q.e[i] = (e > 1023 ? 1023 : e) << 4;
			}
#if defined(N64) && defined(PROFILE)
			{ extern u32 pf_runs, pf_samples, pf_loop; pf_runs++; pf_samples += k; u32 t0; __asm__ volatile ("mfc0 %0,$9" : "=r"(t0)); algs[alg](&q, b, b + k); u32 t1; __asm__ volatile ("mfc0 %0,$9" : "=r"(t1)); pf_loop += t1 - t0; }
#else
			algs[alg](&q, b, b + k);
#endif
		}
		if (b) b += k;
		n -= k;
		if (!step) break;
		for (int i = 0; i < 4; i++) if (!(at & o[i].per)) eg_step(&o[i], at);
		for (int i = 0; i < 4; i++) if (!o[i].per) eg_step(&o[i], at + 1);
		cnt = at + 2; sub = 0;
	}
	if (loaded) {
		for (int i = 0; i < 4; i++) o[i].phase = q.p[i];
		c->fb0 = q.f0; c->fb1 = q.f1;
	}
}

#undef q
static void fm_run(int pos, int n)
{
	u32 am = 0;
	if (ym.lfo & 8) {
		static const u8 per[8] = {108, 77, 71, 67, 62, 44, 8, 5};
		ym.lfo_cnt += n * 2;
		while (ym.lfo_cnt >= per[ym.lfo & 7]) { ym.lfo_cnt -= per[ym.lfo & 7]; ym.lfo_step = (ym.lfo_step + 1) & 127; }
		am = ym.lfo_step < 64 ? ym.lfo_step * 2 : (127 - ym.lfo_step) * 2;
	}
	for (int i = 0; i < 6; i++) {
		struct chan *c = &ch[i];
		s32 *b = (c->l | c->r) && !(snd_mute >> i & 1) ? mix : 0;
		if (i == 5 && dac_en) b = 0;            /* channel 6 is replaced by the DAC, its envelopes still run */
		else if (c->dirty) chan_freq(c);
		chan_run(c, b ? b + pos : 0, n, ym.eg_cnt, ym.eg_sub, am);
	}
	u32 s = ym.eg_sub + n;
	ym.eg_cnt += s / 3 * 2;
	ym.eg_sub = s % 3;
}

/* ------------------------------------------------------------ SN76489 */
static struct {
	u16 per[4]; u8 vol[4];
	u32 latch;
	s32 cnt[4]; u8 lev[4];
	u32 lfsr, nctl;
} psg;
#define PSG_STEP ((s32)(SND_DIV * 7.0 / 15.0 / 16.0 * 4096))   /* chip ticks per sample, 20.12 */

static void psg_reg(u32 v)
{
	if (v & 0x80) psg.latch = v >> 4 & 7;
	u32 l = psg.latch, c = l >> 1;
	if (l & 1) { psg.vol[c] = v & 15; return; }
	if (c == 3) { psg.nctl = v & 7; psg.lfsr = 0x8000; return; }
	if (v & 0x80) psg.per[c] = (psg.per[c] & 0x3F0) | (v & 15);
	else psg.per[c] = (psg.per[c] & 15) | (v & 0x3F) << 4;
}

static void psg_run(int pos, int n)
{
	s32 *bl = mix + pos;
	for (int c = 0; c < 3; c++) {
		s32 per = (psg.per[c] ? psg.per[c] : 1) << 12, cnt = psg.cnt[c], vol = snd_mute >> (6 + c) & 1 ? 0 : psg_vol[psg.vol[c]] >> 1;
		u32 lev = psg.lev[c];
		if (!vol) continue;
		if (per <= PSG_STEP) continue;  /* far above hearing: only its average remains */
		for (int i = 0; i < n; i++) {
			s32 o;
			cnt -= PSG_STEP;
			if (cnt > 0) o = lev ? vol : -vol;
			else {
				/* one edge inside this sample: weight both halves */
				s32 after = -cnt;
				s32 w = (PSG_STEP - 2 * after) * vol / PSG_STEP;
				o = lev ? w : -w;
				lev ^= 1;
				cnt += per;
			}
			bl[i] += (o << 16) + o;
		}
		psg.cnt[c] = cnt; psg.lev[c] = lev;
	}
	s32 vol = snd_mute >> 9 & 1 ? 0 : psg_vol[psg.vol[3]];
	if (vol) {
		u32 m = psg.nctl & 3;
		s32 per = (m == 3 ? (psg.per[2] ? psg.per[2] : 1) : 0x10u << m) << 13, cnt = psg.cnt[3];
		u32 lf = psg.lfsr, white = psg.nctl & 4;
		for (int i = 0; i < n; i++) {
			s32 o = 0, rem = PSG_STEP;
			while (cnt <= rem) {
				o += lf & 1 ? cnt : -cnt;
				rem -= cnt;
				cnt = per;
				u32 fbk = white ? (lf ^ lf >> 3) & 1 : lf & 1;
				lf = lf >> 1 | fbk << 15;
			}
			o += lf & 1 ? rem : -rem;
			cnt -= rem;
			o = (o >> 4) * vol / (PSG_STEP * 4 >> 6);
			o = (o + (o >> 2)) >> 1;
			bl[i] += (o << 16) + o;
		}
		psg.lfsr = lf; psg.cnt[3] = cnt;
	}
}

#if defined(N64) && defined(PROFILE)
void pf_mark(int i);
extern u32 pf_runs, pf_samples, pf_loop;
u32 pf_runs, pf_samples, pf_loop;
#define PFS(i) pf_mark(i)
#else
#define PFS(i)
#endif
/* ------------------------------------------------------------ interface */
static void ym_clear(void);
static struct sndset *todo;            /* the frame that is still to be turned into samples */
void snd_reset(void)
{
	sndq_reset();
	todo = 0;
	fm_tables();
	samp_t = 0;
	ym_clear();
	for (int i = 0; i < 4; i++) { psg.vol[i] = 15; psg.per[i] = 0; psg.cnt[i] = 0; }
	psg.lfsr = 0x8000;
}

static void ym_clear(void)
{
	for (int i = 0; i < 6; i++) {
		struct chan *c = &ch[i];
		*c = (struct chan){0};
		c->l = c->r = 1;
		for (int j = 0; j < 4; j++) { c->op[j].env = 0x3FF; c->op[j].tl = 0x3F8; op_rates(&c->op[j]); }
	}
	ym.mode = ym.lfo = 0;
	dac_en = 0;
}

void snd_end_frame(s32 total) { todo = sndq_close(total); }

void snd_render(void)
{
	struct sndset *q = todo;
	if (!q) return;
	todo = 0;
	s32 total = q->total;
	static s16 out[SND_MAXSAMP * 2 + 16] __attribute__((aligned(16)));
	static s32 dac_v;
	int n = 0;
	for (s32 t = samp_t; t < total; t += SND_DIV) n++;
	if (n > SND_MAXSAMP) n = SND_MAXSAMP;
	for (int i = 0; i < n; i++) mix[i] = 0;

	/* FM: register changes take effect on an 8 sample grid to keep runs long */
	int pos = 0;
	u32 e = 0;
	while (pos < n) {
		int next = n;
		while (e < q->nev) {
			int at = (q->ev[e].t - samp_t) / SND_DIV & ~7;
			if (at > pos) { if (at < n) next = at; break; }
			if (q->ev[e].r == 0xFFFF) ym_clear();
			else if (q->ev[e].r == 0x2B) dac_en = q->ev[e].v >> 7;
			else ym_reg(q->ev[e].r, q->ev[e].v);
			e++;
		}
		ST_(st_groups);
		fm_run(pos, next - pos);
		pos = next;
	}
	while (e < q->nev) { if (q->ev[e].r == 0xFFFF) ym_clear(); else if (q->ev[e].r == 0x2B) dac_en = q->ev[e].v >> 7; else ym_reg(q->ev[e].r, q->ev[e].v); e++; }

	PFS(6);
	/* PSG */
	pos = 0; e = 0;
	while (pos < n) {
		int next = n;
		while (e < q->npsg) {
			int at = (q->psg[e].t - samp_t) / SND_DIV;
			if (at > pos) { if (at < n) next = at; break; }
			psg_reg(q->psg[e++].v);
		}
		psg_run(pos, next - pos);
		pos = next;
	}
	while (e < q->npsg) psg_reg(q->psg[e++].v);

	PFS(7);
	/* DAC and final mix */
	e = 0;
	s32 t = samp_t, tn = q->ndac ? q->dac[0].t : 0x7FFFFFFF;
	u32 on = dac_en && !(snd_mute >> 5 & 1), dsl = ch[5].l ? 16 : 0;
	s32 dl = on && (ch[5].l | ch[5].r) ? -1 : 0, dr = ch[5].l && ch[5].r ? -1 : 0, d = ((dac_v >> 1 & dl) << dsl) + (dac_v >> 1 & dl & dr);
	u32 *w = (u32 *)out;
	for (int i = 0; i < n; i++, t += SND_DIV) {
		if (tn <= t) {
			do dac_v = q->dac[e++].v; while (e < q->ndac && q->dac[e].t <= t);
			tn = e < q->ndac ? q->dac[e].t : 0x7FFFFFFF;
			d = ((dac_v >> 1 & dl) << dsl) + (dac_v >> 1 & dl & dr);
		}
		s32 v = mix[i] + d, r = (s16)v, l = (v - r) >> 16;
		l = l * 7 >> 2; r = r * 7 >> 2;         /* seven eighths: the loudest passages just fit */
		if (l != (s16)l) l = l < 0 ? -32768 : 32767;
		if (r != (s16)r) r = r < 0 ? -32768 : 32767;
#ifdef N64
		w[i] = (u32)l << 16 | (r & 0xFFFF);
#else
		w[i] = (u32)r << 16 | (l & 0xFFFF);
#endif
	}
	while (e < q->ndac) dac_v = q->dac[e++].v;
	samp_t = t - total;
	platform_audio(out, n);
}

void snd_slip(s32 cycles) { samp_t += cycles; }

#ifndef N64
void sndq_power_on(void);
void snd_power_on(void)
{
	sndq_power_on();
	todo = 0; dac_en = 0; samp_t = 0;
	memset(ch, 0, sizeof ch); memset(mix, 0, sizeof mix); memset(&hot.q, 0, sizeof hot.q);
	memset(&ym, 0, sizeof ym); memset(&psg, 0, sizeof psg);
}
#endif
