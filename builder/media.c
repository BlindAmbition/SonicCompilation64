/* Reads the user's own sounds and pictures */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "pcmconv.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wtautological-compare"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "third_party/stb_image.h"
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "third_party/stb_vorbis.c"
#undef C
#undef L
#undef R
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "third_party/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#include "third_party/dr_flac.h"
#pragma GCC diagnostic pop

#define LONGEST 900                     /* seconds */

static u32 be(const u8 *p, int n) { u32 v = 0; while (n--) v = v << 8 | *p++; return v; }

/* ------------------------------------------------------------ sounds */
static const char *vorbis(struct media *m, blob f)
{
	int err = 0;
	stb_vorbis *v = stb_vorbis_open_memory(f.p, (int)f.n, &err, NULL);
	if (!v) return "This Ogg file cannot be read. Only Ogg Vorbis is supported.";
	stb_vorbis_info i = stb_vorbis_get_info(v);
	double from = -1, len = -1;
	stb_vorbis_comment c = stb_vorbis_get_comment(v);
	for (int k = 0; k < c.comment_list_length; k++) {               /* loop marks as many games have them */
		const char *s = c.comment_list[k];
		if (!strncmp(s, "LOOPSTART=", 10)) from = atof(s + 10);
		if (!strncmp(s, "LOOPLENGTH=", 11)) len = atof(s + 11);
	}
	m->n = stb_vorbis_stream_length_in_samples(v);
	m->ch = i.channels > 2 ? 2 : i.channels; m->rate = i.sample_rate;
	if (m->n / m->rate <= LONGEST && (m->s = malloc(((size_t)m->n + 1) * m->ch * sizeof(float)))) {
		int at = 0, k;
		while (at < m->n && (k = stb_vorbis_get_samples_float_interleaved(v, m->ch, m->s + (size_t)at * m->ch, (m->n - at) * m->ch)) > 0) at += k;
		m->n = at;
		if (from >= 0 && len > 0) { m->loop0 = from / m->rate; m->loop1 = (from + len) / m->rate; }
	}
	stb_vorbis_close(v);
	return NULL;
}

static const char *mp3(struct media *m, blob f)
{
	drmp3_config c; drmp3_uint64 n = 0;
	m->s = drmp3_open_memory_and_read_pcm_frames_f32(f.p, f.n, &c, &n, NULL);
	if (!m->s) return "This MP3 file cannot be read.";
	m->ch = c.channels; m->rate = c.sampleRate; m->n = (int)n;
	return NULL;
}

static const char *flac(struct media *m, blob f)
{
	unsigned ch, rate; drflac_uint64 n = 0;
	m->s = drflac_open_memory_and_read_pcm_frames_f32(f.p, f.n, &ch, &rate, &n, NULL);
	if (!m->s) return "This FLAC file cannot be read.";
	m->ch = ch; m->rate = rate; m->n = (int)n;
	return NULL;
}

static const char *wav(struct media *m, blob f)
{
	struct wave w;
	const char *why = wave_read(&w, f.p, f.n);
	if (why) { free(w.s); return why; }
	m->s = w.s; m->n = w.n; m->ch = w.ch; m->rate = w.rate;
	if (w.loop0 >= 0 && w.loop1 > w.loop0) { m->loop0 = w.loop0 / w.rate; m->loop1 = w.loop1 / w.rate; }
	return NULL;
}

/* a file that has been converted before */
static const char *converted(struct media *m, blob f)
{
	u32 n = be(f.p + 4, 4), start = be(f.p + 8, 4), ch = be(f.p + 12, 2);
	if (f.n < 16 || (ch != 1 && ch != 2) || start > n || f.n != 16 + (size_t)((n + 511) / 512) * 16 * ch * 34) return "This .pcm file is damaged.";
	m->ready.p = malloc(f.n);
	if (!m->ready.p) return "There is not enough memory.";
	memcpy(m->ready.p, f.p, f.n); m->ready.n = f.n;
	m->n = n; m->ch = ch; m->rate = PCM_RATE;
	if (start < n) { m->loop0 = start / PCM_RATE; m->loop1 = n / PCM_RATE; }
	return NULL;
}

static const char *sound(struct media *m, blob f)
{
	const u8 *d = f.p;
	const char *why;
	m->is_sound = 1; m->loop0 = m->loop1 = -1;
	if (f.n < 16) return "There is no sound in this file.";
	if (!memcmp(d, "PCM1", 4)) why = converted(m, f);
	else if (!memcmp(d, "RIFF", 4)) why = wav(m, f);
	else if (!memcmp(d, "OggS", 4)) why = vorbis(m, f);
	else if (!memcmp(d, "fLaC", 4)) why = flac(m, f);
	else if (!memcmp(d, "MThd", 4) || !memcmp(d, "SMF", 3)) return "A MIDI file holds only notes, no sound. Please convert it to MP3 or WAV first.";
	else if (!memcmp(d + 4, "ftyp", 4) || !memcmp(d, "\x30\x26\xB2\x75", 4)) return "This kind of sound file is not supported. Please convert it to MP3, WAV, OGG or FLAC.";
	else if (!memcmp(d, "ID3", 3) || (d[0] == 0xFF && (d[1] & 0xE0) == 0xE0)) why = mp3(m, f);
	else return "This is not a sound file that the builder can read. It takes MP3, WAV, OGG and FLAC.";
	if (why) return why;
	if (m->rate < 1000 || m->ch < 1 || m->n < 32) return "There is no sound in this file.";
	m->seconds = m->n / m->rate;
	if (m->seconds > LONGEST) return "This sound is too long. Up to 15 minutes are possible.";
	return m->s || m->ready.p ? NULL : "There is not enough memory.";
}

/* ------------------------------------------------------------ pictures */
static const char *picture(struct media *m, blob f)
{
	int n, w = 0, h = 0;
	if (f.n >= 12 && !memcmp(f.p, "RIFF", 4) && !memcmp(f.p + 8, "WEBP", 4)) return "WebP pictures are not supported. Please save it as PNG or JPG.";
	if (f.n < 16 || f.n > 0x7FFFFFFF || !stbi_info_from_memory(f.p, (int)f.n, &w, &h, &n)) return "This is not a picture that the builder can read. It takes PNG, JPG, GIF and BMP.";
	if (w > 8192 || h > 8192) return "This picture is too large. Up to 8192 x 8192 pixels are possible.";
	m->px = stbi_load_from_memory(f.p, (int)f.n, &m->w, &m->h, &n, 4);
	return m->px ? NULL : "This picture cannot be read. It may be damaged.";
}

const char *media_read(struct media *m, blob f, int want_sound)
{
	memset(m, 0, sizeof *m);
	const char *why = want_sound ? sound(m, f) : picture(m, f);
	if (why) media_free(m);
	return why;
}
void media_free(struct media *m) { free(m->s); free(m->px); blob_free(&m->ready); memset(m, 0, sizeof *m); }

/* A picture without transparent parts: its background is taken away, if its corners have the same colour. */
static void cut_out(u8 *px, int w, int h)
{
	const u8 *c[4] = {px, px + (w - 1) * 4, px + (size_t)(h - 1) * w * 4, px + ((size_t)h * w - 1) * 4};
	int back[3];
	for (size_t i = 0; i < (size_t)w * h; i++) if (px[i * 4 + 3] < 250) return;
	for (int k = 0; k < 3; k++) {
		int lo = 255, hi = 0;
		for (int i = 0; i < 4; i++) { if (c[i][k] < lo) lo = c[i][k]; if (c[i][k] > hi) hi = c[i][k]; }
		if (hi - lo > 24) return;
		back[k] = (lo + hi) / 2;
	}
	int *todo = malloc((size_t)w * h * sizeof *todo), n = 0;
	if (!todo) return;
	#define TRY(i) do { u8 *q = px + (size_t)(i) * 4; if (q[3] && abs(q[0] - back[0]) + abs(q[1] - back[1]) + abs(q[2] - back[2]) < 60) { q[3] = 0; todo[n++] = (i); } } while (0)
	for (int x = 0; x < w; x++) { TRY(x); TRY((h - 1) * w + x); }
	for (int y = 0; y < h; y++) { TRY(y * w); TRY(y * w + w - 1); }
	while (n) {
		int i = todo[--n], x = i % w, y = i / w;
		if (x) TRY(i - 1);
		if (x < w - 1) TRY(i + 1);
		if (y) TRY(i - w);
		if (y < h - 1) TRY(i + w);
	}
	free(todo);
}

/* a picture that fits into w x h, in the middle, over black; only fully transparent parts stay so */
static u8 *reduce(const u8 *px, int pw, int ph, int w, int h)
{
	int x0 = pw, x1 = 0, y0 = ph, y1 = 0;
	for (int y = 0; y < ph; y++) for (int x = 0; x < pw; x++) if (px[((size_t)y * pw + x) * 4 + 3] > 20) {
		if (x < x0) x0 = x;
		if (x >= x1) x1 = x + 1;
		if (y < y0) y0 = y;
		if (y >= y1) y1 = y + 1;
	}
	u8 *o = calloc((size_t)w * h, 4);
	if (!o || x0 >= x1) return o;
	double k = fmax((x1 - x0) / (double)w, (y1 - y0) / (double)h);
	if (k < 1) k = 1. / floor(1 / k + 1e-6);                /* small ones two or three times as large, without blur */
	int ow = (int)((x1 - x0) / k + .5), oh = (int)((y1 - y0) / k + .5), ox, oy;
	if (ow < 1) ow = 1;
	if (oh < 1) oh = 1;
	if (ow > w) ow = w;
	if (oh > h) oh = h;
	ox = (w - ow) / 2; oy = (h - oh) / 2;
	for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) {
		double ax = x0 + i * k, bx = fmin(x1, ax + k), ay = y0 + j * k, by = fmin(y1, ay + k), t[5] = {0};
		for (int y = (int)ay; y < ph && y < by; y++) for (int x = (int)ax; x < pw && x < bx; x++) {
			const u8 *q = px + ((size_t)y * pw + x) * 4;
			double f = (fmin(by, y + 1) - fmax(ay, y)) * (fmin(bx, x + 1) - fmax(ax, x)), a = f * q[3] / 255;
			for (int c = 0; c < 3; c++) t[c] += q[c] * a;
			t[3] += a; t[4] += f;
		}
		u8 *q = o + ((size_t)(oy + j) * w + ox + i) * 4;
		if (t[4] > 0 && t[3] / t[4] > .06) { for (int c = 0; c < 3; c++) q[c] = (u8)(t[c] / t[4] + .5); q[3] = 255; }
	}
	return o;
}

static u8 *copy(const struct media *m)
{
	size_t n = (size_t)m->w * m->h * 4;
	u8 *p = malloc(n);
	if (p) memcpy(p, m->px, n);
	return p;
}

u8 *media_fit(const struct media *m, enum extra x, int *w, int *h)
{
	static const int size[NEXTRA][2] = {[X_LOGO] = {128, 108}, [X_TEAM] = {320, 224}};
	*w = size[x][0]; *h = size[x][1];
	if (!m->px) return NULL;
	if (m->w == *w && m->h == *h) return copy(m);           /* made for this place: not touched */
	u8 *p = copy(m);
	if (!p) return NULL;
	if (x != X_TEAM) cut_out(p, m->w, m->h);
	if (x == X_PAD) { *w = m->w; *h = m->h; return p; }     /* it is reduced when it is put into the screen with the controls */
	u8 *o = reduce(p, m->w, m->h, *w, *h);
	free(p);
	return o;
}
