/* Plays the files made by builder/pcmconv.c: 8 bit samples with a 16 bit scale for every 32 of them, in chunks of 512. */
#include "pcm.h"
#define CHUNK 512
#define BLOCK 34                                /* bytes for 32 samples of one channel */

static struct voice {
	u32 rom, pos, end, loop, ch, chunk, on;
	s32 vol, dec;                           /* 16.16; dec: taken away after every block */
} voices[PCM_VOICES];
static u8 store[PCM_VOICES][16 * 2 * BLOCK] __attribute__((aligned(16)));
static u32 last_fx;

int pcm_play(int n, u32 rom, s32 vol)
{
	static u8 h[16] __attribute__((aligned(16)));
	struct voice *v = &voices[n];
	v->on = 0;
	if (!rom) return 0;
	pcm_read(h, rom, 16);
	if (h[0] != 'P' || h[1] != 'C' || h[2] != 'M' || h[3] != '1') return 0;
#define BE(p) ((u32)h[p] << 24 | h[(p) + 1] << 16 | h[(p) + 2] << 8 | h[(p) + 3])
	v->rom = rom + 16; v->pos = 0; v->end = BE(4); v->loop = BE(8); v->ch = h[13] == 2 ? 2 : 1;
	v->chunk = ~0u; v->vol = vol << 8; v->dec = 0; v->on = v->end != 0;
	return 1;
}

void pcm_stop(int n) { voices[n].on = 0; }
void pcm_fade(int n, int samples) { struct voice *v = &voices[n]; v->dec = v->vol / (samples / 32 + 1) + 1; }

void pcm_effect(u32 rom, s32 vol)
{
	int n = !voices[PCM_FX].on ? PCM_FX : !voices[PCM_FX2].on ? PCM_FX2 : last_fx == PCM_FX ? PCM_FX2 : PCM_FX;
	last_fx = n;
	pcm_play(n, rom, vol);
}

int pcm_active(void)
{
	for (int i = 0; i < PCM_VOICES; i++) if (voices[i].on) return 1;
	return 0;
}

static inline s32 clip(s32 x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

static void mix_voice(struct voice *v, u8 *buf, s16 *out, int n)
{
	u32 size = 16 * BLOCK * v->ch;
	while (n > 0) {
		if (v->pos >= v->end) {
			if (v->loop >= v->end) { v->on = 0; return; }
			v->pos = v->loop;
		}
		u32 c = v->pos / CHUNK, o = v->pos % CHUNK, i = o % 32, m = 32 - i;
		if (c != v->chunk) { pcm_read(buf, v->rom + c * size, size); v->chunk = c; }
		if (m > (u32)n) m = n;
		if (m > v->end - v->pos) m = v->end - v->pos;
		const u8 *p = buf + o / 32 * BLOCK * v->ch, *q = v->ch == 2 ? p + BLOCK : p;
		s32 vol = v->vol >> 8, l = ((p[0] << 8 | p[1]) * vol) >> 8, r = ((q[0] << 8 | q[1]) * vol) >> 8;
		const s8 *a = (const s8 *)p + 2 + i, *b = (const s8 *)q + 2 + i;
		for (u32 k = 0; k < m; k++, out += 2) {
			out[0] = clip(out[0] + (*a++ * l >> 7));
			out[1] = clip(out[1] + (*b++ * r >> 7));
		}
		v->pos += m; n -= m;
		if (v->dec && i + m == 32) { v->vol -= v->dec; if (v->vol <= 0) { v->on = 0; return; } }
	}
}

void pcm_mix(s16 *out, int n)
{
	for (int i = 0; i < PCM_VOICES; i++) if (voices[i].on) mix_voice(&voices[i], store[i], out, n);
}
