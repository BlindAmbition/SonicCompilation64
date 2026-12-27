/* Checksums, the cipher and files */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "core.h"

#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
static u32 be(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void sha1_block(u32 *h, const u8 *p)
{
	u32 w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
	for (int i = 0; i < 80; i++) w[i] = i < 16 ? be(p + i * 4) : ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	for (int i = 0; i < 80; i++) {
		u32 f = i < 20 ? (b & c) | (~b & d) : i < 40 || i >= 60 ? b ^ c ^ d : (b & c) | (b & d) | (c & d);
		static const u32 k[4] = {0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6};
		u32 t = ROL(a, 5) + f + e + k[i / 20] + w[i];
		e = d; d = c; c = ROL(b, 30); b = a; a = t;
	}
	h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void sha1(u8 out[20], const u8 *d, size_t n)
{
	u32 h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
	u8 end[128] = {0};
	size_t i = 0;
	for (; i + 64 <= n; i += 64) sha1_block(h, d + i);
	memcpy(end, d + i, n - i); end[n - i] = 0x80;
	size_t len = n - i < 56 ? 64 : 128;
	for (int k = 0; k < 8; k++) end[len - 1 - k] = (u8)((u64)n * 8 >> k * 8);
	for (size_t k = 0; k < len; k += 64) sha1_block(h, end + k);
	for (int k = 0; k < 20; k++) out[k] = h[k / 4] >> (24 - k % 4 * 8);
}

static void sha256_block(u32 *h, const u8 *p)
{
	static const u32 k[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
	u32 w[64], v[8];
	memcpy(v, h, 32);
	for (int i = 0; i < 64; i++) w[i] = i < 16 ? be(p + i * 4)
		: w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
	for (int i = 0; i < 64; i++) {
		u32 a = v[0], e = v[4];
		u32 t = v[7] + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & v[5]) ^ (~e & v[6])) + k[i] + w[i];
		u32 u = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
		memmove(v + 1, v, 28);
		v[4] += t; v[0] = t + u;
	}
	for (int i = 0; i < 8; i++) h[i] += v[i];
}

void sha256_start(struct sha256 *s)
{
	static const u32 h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
	memcpy(s->h, h, 32); s->n = 0;
}
void sha256_add(struct sha256 *s, const void *data, size_t n)
{
	const u8 *d = data;
	while (n) {
		size_t at = s->n % 64, k = 64 - at < n ? 64 - at : n;
		if (!at && n >= 64) { sha256_block(s->h, d); k = 64; }
		else { memcpy(s->buf + at, d, k); if (at + k == 64) sha256_block(s->h, s->buf); }
		s->n += k; d += k; n -= k;
	}
}
void sha256_end(struct sha256 *s, u8 out[32])
{
	u8 end[72] = {0x80}, len[8];
	for (int i = 0; i < 8; i++) len[i] = (u8)(s->n * 8 >> (56 - i * 8));
	sha256_add(s, end, 1 + (119 - s->n % 64) % 64);
	sha256_add(s, len, 8);
	for (int i = 0; i < 32; i++) out[i] = s->h[i / 4] >> (24 - i % 4 * 8);
}

void chacha20(u8 *d, size_t n, const u8 key[32])
{
	u32 s[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
	for (int i = 0; i < 8; i++) s[4 + i] = key[i * 4] | key[i * 4 + 1] << 8 | key[i * 4 + 2] << 16 | (u32)key[i * 4 + 3] << 24;
	for (size_t at = 0; at < n; at += 64, s[12]++) {
		u32 x[16];
		memcpy(x, s, 64);
		#define Q(a, b, c, d) a += b; d = ROL(d ^ a, 16); c += d; b = ROL(b ^ c, 12); a += b; d = ROL(d ^ a, 8); c += d; b = ROL(b ^ c, 7);
		for (int i = 0; i < 10; i++) {
			Q(x[0], x[4], x[8], x[12]) Q(x[1], x[5], x[9], x[13]) Q(x[2], x[6], x[10], x[14]) Q(x[3], x[7], x[11], x[15])
			Q(x[0], x[5], x[10], x[15]) Q(x[1], x[6], x[11], x[12]) Q(x[2], x[7], x[8], x[13]) Q(x[3], x[4], x[9], x[14])
		}
		for (size_t i = 0; i < 64 && at + i < n; i++) d[at + i] ^= (u8)((x[i / 4] + s[i / 4]) >> i % 4 * 8);
	}
}

/* ------------------------------------------------------------ files */
static FILE *open_file(const char *path, const char *how)
{
#ifdef _WIN32
	wchar_t p[1024], h[8];
	if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, p, 1024) || !MultiByteToWideChar(CP_UTF8, 0, how, -1, h, 8)) return NULL;
	return _wfopen(p, h);
#else
	return fopen(path, how);
#endif
}

blob file_read(const char *path)
{
	blob b = {0};
	FILE *f = open_file(path, "rb");
	if (!f) return b;
	size_t room = 1 << 20;
	for (b.p = malloc(room); b.p; ) {
		size_t k = fread(b.p + b.n, 1, room - b.n, f);
		b.n += k;
		if (b.n < room) break;
		if (room >= (size_t)1 << 30) { blob_free(&b); break; }          /* nothing that belongs here is that large */
		u8 *q = realloc(b.p, room *= 2);
		if (!q) { blob_free(&b); break; }
		b.p = q;
	}
	if (ferror(f)) blob_free(&b);
	fclose(f);
	return b;
}

int file_write(const char *path, blob b)
{
	FILE *f = open_file(path, "wb");
	if (!f) return 0;
	int ok = fwrite(b.p, 1, b.n, f) == b.n;
	if (fclose(f)) ok = 0;
	return ok;
}

void blob_free(blob *b) { free(b->p); b->p = NULL; b->n = 0; }
