/* Turns a sound into the format that src/pcm.c plays on the console.
 *
 * Samples are kept as 8 bits with a 16 bit scale for every 32 of them, which is half the size of plain 16 bit sound.
 * File: "PCM1", length, loop start (= length: plays once), channels, 0, then chunks of 512 samples:
 * 16 times { for every channel: scale, 32 samples }. Everything big endian. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "pcmconv.h"

#define PI 3.14159265358979323846

struct pcm_info pcm_info;

static unsigned le(const unsigned char *p, int n) { unsigned v = 0; while (n--) v = v << 8 | p[n]; return v; }

const char *wave_read(struct wave *w, const unsigned char *d, size_t size)
{
	int fmt = 0, bits = 0;
	memset(w, 0, sizeof *w); w->loop0 = w->loop1 = -1;
	if (size < 44 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return "This is not a WAV file.";
	for (size_t p = 12; p + 8 <= size;) {
		size_t n = le(d + p + 4, 4);
		const unsigned char *b = d + p + 8;
		if (n > size - p - 8) n = size - p - 8;
		if (!memcmp(d + p, "fmt ", 4) && n >= 16) {
			fmt = le(b, 2); w->ch = le(b + 2, 2); w->rate = le(b + 4, 4); bits = le(b + 14, 2);
			if (fmt == 0xFFFE && n >= 26) fmt = le(b + 24, 2);
		} else if (!memcmp(d + p, "smpl", 4) && n >= 60 && le(b + 28, 4)) {
			w->loop0 = le(b + 44, 4); w->loop1 = le(b + 48, 4) + 1.0;      /* a loop marked in the file itself */
		} else if (!memcmp(d + p, "data", 4) && !w->s) {
			int k = bits / 8;
			if (w->ch < 1 || w->ch > 8 || w->rate < 1000 || !((fmt == 1 && k >= 1 && k <= 4) || (fmt == 3 && (k == 4 || k == 8)))) return "This kind of WAV file is not supported. Please save it as normal PCM.";
			w->n = (int)(n / (k * w->ch));
			w->s = malloc(((size_t)w->n * w->ch + 1) * sizeof *w->s);
			if (!w->s) return "There is not enough memory.";
			for (size_t i = 0; i < (size_t)w->n * w->ch; i++) {
				const unsigned char *q = b + i * k;
				if (fmt == 3) { if (k == 8) { double v; memcpy(&v, q, 8); w->s[i] = (float)v; } else memcpy(&w->s[i], q, 4); }
				else if (k == 1) w->s[i] = (q[0] - 128) / 128.0f;
				else w->s[i] = (int)(le(q, k) << (32 - bits)) / 2147483648.0f;
			}
		}
		p += 8 + n + (n & 1);
	}
	return w->s && w->n ? NULL : "There is no sound in this file.";
}

/* The library's sine differs a little from system to system; this one gives the same file everywhere. */
static double sine(double x)
{
	double k = floor(x / (PI / 2) + .5), r = (x - k * 1.57079632673412561417e+00) - k * 6.07710050650619224932e-11, z = r * r;
	int q = (int)fmod(k, 4);
	double v = q & 1
		? 1 + z * (-1. / 2 + z * (1. / 24 + z * (-1. / 720 + z * (1. / 40320 + z * (-1. / 3628800 + z * (1. / 479001600 + z * (-1. / 87178291200. + z / 20922789888000.)))))))
		: r * (1 + z * (-1. / 6 + z * (1. / 120 + z * (-1. / 5040 + z * (1. / 362880 + z * (-1. / 39916800 + z * (1. / 6227020800. + z * (-1. / 1307674368000. + z / 355687428096000.))))))));
	return q & 2 ? -v : v;
}

static double bessel(double x) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= x / 2 / k; s += t * t; } return s; }
static int nearest(double x) { return x < 0 ? -(int)(.5 - x) : (int)(x + .5); }

static void w16(unsigned char **p, unsigned v) { *(*p)++ = v >> 8; *(*p)++ = v; }
static void w32(unsigned char **p, unsigned v) { w16(p, v >> 16 & 0xFFFF); w16(p, v & 0xFFFF); }

unsigned char *pcm_convert(struct wave *w, const struct pcm_opts *opt, size_t *size, const char **why)
{
	float *in = w->s;
	int nin = w->n, ch = w->ch;
	double rate = w->rate, loop0 = w->loop0, loop1 = w->loop1;
	*why = "There is not enough memory.";
	if (opt->cut1 > 0) {
		int a = (int)(opt->cut0 * rate), b = (int)(opt->cut1 * rate);
		if (b > nin) b = nin;
		if (a >= b) { *why = "There is no sound in this part of the file."; return NULL; }
		memmove(in, in + (size_t)a * ch, (size_t)(b - a) * ch * sizeof *in); nin = b - a;
		if (loop0 >= 0) { loop0 -= a; loop1 -= a; }
	}
	/* one or two channels */
	int out_ch = opt->mono || ch == 1 ? 1 : 2;
	if (out_ch == 1 && ch > 1) {
		double e[2] = {0, 0};
		for (int i = 0; i < nin; i++) for (int c = 0; c < 2; c++) e[c] += in[(size_t)i * ch + c] * in[(size_t)i * ch + c];
		int best = e[1] > e[0];
		for (int i = 0; i < nin; i++) in[i] = in[(size_t)i * ch + best];
		ch = 1;
	}
	if (opt->trim) {
		int a = 0, b = nin;
		#define LOUD(i) (fabsf(in[(size_t)(i) * ch]) > 1 / 2000.f || (ch > 1 && fabsf(in[(size_t)(i) * ch + 1]) > 1 / 2000.f))
		while (a < b && !LOUD(a)) a++;
		while (b > a && !LOUD(b - 1)) b--;
		memmove(in, in + (size_t)a * ch, (size_t)(b - a) * ch * sizeof *in); nin = b - a;
	}
	w->n = nin; w->ch = ch;
	if (opt->melt > 0 && loop0 >= 0) {
		int k = (int)(opt->melt * rate), a = (int)loop0, b = (int)loop1;
		if (k <= a && b <= nin && b - a > k) for (int i = 0; i < k; i++) for (int c = 0; c < ch; c++) {
			float f = (i + .5f) / k, *q = &in[(size_t)(b - k + i) * ch + c];
			*q += (in[(size_t)(a - k + i) * ch + c] - *q) * f;
		}
	}
	if (nin < 32) { *why = "There is no sound in this file."; return NULL; }
	if (loop1 > nin) loop1 = nin;
	int looped = loop0 >= 0 && loop1 > loop0 + 100;

	/* new sample rate; with a loop, one that makes its length a whole number of samples */
	double step = rate / PCM_RATE, phase = 0;
	int n, start = 0;
	if (looped) {
		int len = nearest((loop1 - loop0) / step);
		step = (loop1 - loop0) / len;
		start = (int)floor(loop0 / step); phase = loop0 - start * step; n = start + len;
	} else { n = (int)(nin / step); start = n; }
	double fc = (step > 1 ? 1 / step : 1) * 0.95, half = 24 / fc, b0 = bessel(8);
	/* the filter, tabulated */
	enum { SUB = 512 };
	int hw = (int)ceil(half);
	double *tab = malloc((hw * SUB + 2) * sizeof *tab);
	float *o = malloc((size_t)n * out_ch * sizeof *o);
	size_t blocks = (size_t)(n + 511) / 512 * 16;
	unsigned char *file = malloc(16 + blocks * out_ch * 34), *f = file;
	if (!tab || !o || !file) { free(tab); free(o); free(file); return NULL; }
	for (int i = 0; i <= hw * SUB + 1; i++) {
		double x = (double)i / SUB, y = x / half;
		tab[i] = y >= 1 ? 0 : (x == 0 ? fc : sine(PI * x * fc) / (PI * x)) * bessel(8 * sqrt(1 - y * y)) / b0;
	}
	double sum = 0, peak = 0;
	int from = (int)loop0, len = (int)(loop1 - loop0), end = (int)loop1;
	for (int i = 0; i < n; i++) {
		double t = phase + i * step, s[2] = {0, 0};
		int a = (int)ceil(t - half), b = (int)floor(t + half);
		if (!(i & 0xFFFF) && opt->tick) opt->tick(opt->ctx, (int)(100. * i / n));
		for (int j = a; j <= b; j++) {
			int k = j;
			if (looped && k >= end) k = from + (k - end) % len;            /* the filter looks across the seam */
			if (k < 0 || k >= nin) continue;
			double x = fabs(t - j) * SUB; int q = (int)x; double v = tab[q] + (tab[q + 1] - tab[q]) * (x - q);
			for (int c = 0; c < out_ch; c++) s[c] += in[(size_t)k * ch + c] * v;
		}
		for (int c = 0; c < out_ch; c++) { o[(size_t)i * out_ch + c] = (float)s[c]; sum += s[c] * s[c]; if (fabs(s[c]) > peak) peak = fabs(s[c]); }
	}
	double gain = 1;
	if (opt->level > 0) gain = opt->level / sqrt(sum / ((double)n * out_ch) + 1e-12);
	if (peak * gain > 0.97) gain = 0.97 / peak;             /* no peak is clipped */

	memcpy(f, "PCM1", 4); f += 4; w32(&f, n); w32(&f, start); w16(&f, out_ch); w16(&f, 0);
	double err = 0;
	for (size_t b = 0; b < blocks; b++) for (int c = 0; c < out_ch; c++) {
		double v[32], m = 0;
		for (int j = 0; j < 32; j++) { size_t i = b * 32 + j; v[j] = i < (size_t)n ? o[i * out_ch + c] * gain * 32768 : 0; if (fabs(v[j]) > m) m = fabs(v[j]); }
		unsigned scale = (unsigned)ceil(m * 128 / 127);
		if (scale > 65535) scale = 65535;
		w16(&f, scale);
		for (int j = 0; j < 32; j++) {
			int q = scale ? nearest(v[j] * 128 / scale) : 0;
			if (q > 127) q = 127;
			if (q < -127) q = -127;
			*f++ = q & 255;
			double e = q * (double)scale / 128 - v[j]; err += e * e;
		}
	}
	free(tab); free(o);
	*size = f - file;
	pcm_info = (struct pcm_info){n / PCM_RATE, start / PCM_RATE, out_ch, looped, gain,
		10 * log10((err / ((double)n * out_ch) + 1e-9) / (sum * gain * gain / ((double)n * out_ch) * 32768 * 32768 + 1e-9))};
	*why = NULL;
	return file;
}
