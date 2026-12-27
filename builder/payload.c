/* What the builder brings along: the program for the Nintendo 64.
 *
 * It holds no part of the games in a readable form. What was made from them (the translated program) is encrypted, and the
 * key is computed from the user's own ROM, all of it. Without the ROM it cannot be opened.
 *
 * Layout, numbers big endian: "SCN64-1\n", number of locks, number of things, then
 *   for every lock: name[16], SHA-1 of the ROM that opens it [20]
 *   for every thing: name[16], size, packed size, position (of the data, from the start), locked, start of its SHA-256 [16],
 *                    and for every lock its key[32], encrypted for this lock (zeros: this lock does not open it)
 * and the data, packed with deflate. See tools/mkpayload.py. */
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "payload.h"

char *stbi_zlib_decode_noheader_malloc(const char *buffer, int len, int *outlen);

static u32 be(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
#define LOCKS ((int)be(payload + 8))
#define THINGS ((int)be(payload + 12))
#define LOCK(i) (payload + 16 + (i) * 36)
#define THING(i) (payload + 16 + LOCKS * 36 + (size_t)(i) * (48 + LOCKS * 32))

static int find(const u8 sha[20])
{
	for (int i = 0; i < LOCKS; i++) if (!memcmp(LOCK(i) + 16, sha, 20)) return i;
	return -1;
}
int payload_opens(const u8 sha[20]) { return find(sha) >= 0; }
int payload_supports(int kind)
{
	static const char *const name[NROM] = {[ROM_COMPILATION] = "compilation", [ROM_SONIC1] = "sonic1", [ROM_SONIC2] = "sonic2", [ROM_BEAN] = "bean"};
	for (int i = 0; i < LOCKS; i++) if (name[kind] && !strncmp((const char *)LOCK(i), name[kind], strlen(name[kind]))) return 1;
	return 0;
}

int payload_key(u8 key[32], const u8 sha[20], blob rom)
{
	struct sha256 s;
	sha256_start(&s);
	sha256_add(&s, "Sonic Compilation for the Nintendo 64", 38);    /* so that the key is not the checksum that is on lists */
	sha256_add(&s, rom.p, rom.n);
	sha256_end(&s, key);
	return find(sha);
}

blob payload_get(const char *name, int lock, const u8 *key)
{
	blob b = {0};
	for (int i = 0; i < THINGS; i++) {
		const u8 *t = THING(i), *wrapped = t + 48 + lock * 32;
		static const u8 none[32];
		u8 check[32];
		if (strncmp((const char *)t, name, 16)) continue;
		u32 size = be(t + 16), packed = be(t + 20), at = be(t + 24), locked = be(t + 28);
		if (locked && (lock < 0 || !memcmp(wrapped, none, 32))) continue;
		u8 *d = malloc(packed + 1);
		if (!d) return b;
		memcpy(d, payload + at, packed);
		struct sha256 s;
		if (locked) {
			u8 k[32];
			sha256_start(&s); sha256_add(&s, key, 32); sha256_add(&s, t, 16); sha256_end(&s, k);
			for (int j = 0; j < 32; j++) k[j] ^= wrapped[j];
			chacha20(d, packed, k);
		}
		int n = 0;
		b.p = (u8 *)stbi_zlib_decode_noheader_malloc((char *)d, (int)packed, &n);
		free(d);
		b.n = n;
		if (b.p) { sha256_start(&s); sha256_add(&s, b.p, b.n); sha256_end(&s, check); }
		if (!b.p || b.n != size || memcmp(check, t + 32, 16)) blob_free(&b);
		return b;
	}
	return b;
}

/* the other half of tools/delta.py: number of steps, steps (position in old, bytes to take from there, bytes that are new),
 * what has to be added to the bytes that are taken, the new bytes */
int payload_undelta(u8 *out, size_t size, blob old, blob d)
{
	if (d.n < 4) return 0;
	size_t steps = be(d.p), at = 4 + steps * 12, more = at, o = 0;
	if (steps > d.n / 12 || at > d.n) return 0;
	for (size_t i = 0; i < steps; i++) more += be(d.p + 8 + i * 12);
	for (size_t i = 0; i < steps; i++) {
		size_t from = be(d.p + 4 + i * 12), n = be(d.p + 8 + i * 12), extra = be(d.p + 12 + i * 12);
		if (from + n > old.n || at + n > d.n || more + extra > d.n || o + n + extra > size) return 0;
		for (size_t k = 0; k < n; k++) out[o++] = old.p[from + k] + d.p[at++];
		memcpy(out + o, d.p + more, extra);
		o += extra; more += extra;
	}
	return o == size;
}
