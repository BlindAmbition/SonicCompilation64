/* Finds out which cartridge image a file is, whatever it is called and however it is packed */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "payload.h"

char *stbi_zlib_decode_noheader_malloc(const char *buffer, int len, int *outlen);

/* checksums from the No-Intro collection */
static const struct { const char *sha; u8 kind; const char *name, *more; } known[] = {
	{"109e6d7b31d00fbdb9d4ecb304d4ea19e96c8607", ROM_COMPILATION, "Sonic Compilation (Europe)", 0},
	{"2196cbe754cfcd1d7bbbd0a8a45ae44de4deb2fb", ROM_COMPILATION, "Sonic Compilation / Sonic Classics (Rev A)", "This is the later version of the cartridge. The builder needs the first one (Europe, MK-1190)."},
	{"6ddb7de1e17e7f6cdb88927bd906352030daa194", ROM_SONIC1, "Sonic the Hedgehog (USA, Europe)", 0},
	{"69e102855d4389c3fd1a8f3dc7d193f8eee5fe5b", ROM_SONIC1, "Sonic the Hedgehog (Japan, Europe, Korea) (Rev A)", 0},
	{"802fe9a31a5973a46efbff3c29bfb634dc3f2f61", ROM_SONIC1, "Sonic the Hedgehog (Sonic Classic Collection)", 0},
	{"95b6aac7e11bb2d908aafa06973ffeb45817a992", ROM_SONIC1, "Sonic the Hedgehog (Sonic Mega Collection)", 0},
	{"14dd06fc3aa19a59a818ea1f6de150c9061b14d4", ROM_SONIC2, "Sonic the Hedgehog 2 (World)", 0},
	{"8bca5dcef1af3e00098666fd892dc1c2a76333f9", ROM_SONIC2, "Sonic the Hedgehog 2 (World) (Rev A)", 0},
	{"fdc2caf8e450481b090fdcae025a90d817c13144", ROM_SONIC2, "Sonic the Hedgehog 2 (Rev A) (Sonic Classic Collection)", 0},
	{"4050c7ba90a53138407c66dcae9891e5a5c73e8f", ROM_SONIC2, "Sonic the Hedgehog 2 (Rev A) (Sonic Mega Collection)", 0},
	{"2af1003247aec262089c8df22d05e80d04a1b5e4", ROM_SONIC2, "Sonic the Hedgehog 2 (Rev B)", 0},
	{"aa6b60103fa92bc95fcc824bf1675e411627c8d3", ROM_BEAN, "Dr. Robotnik's Mean Bean Machine (USA)", 0},
	{"8cdaca024585aab557e9a09732a298e5112ee15b", ROM_BEAN, "Dr. Robotnik's Mean Bean Machine (Europe)", 0},
	{"6cd0537a3aee0e012bb86d5837ddff9342595004", ROM_OTHER, "Sonic & Knuckles + Sonic the Hedgehog 2", 0},
	{"695f5262828fb81b3ff505eef4549249b627fd3a", ROM_OTHER, "Sonic & Knuckles + Sonic the Hedgehog 2 + 3", 0},
};

#define LEAST 0x40000
#define MOST 0x800000

/* the old SMD format: a header of 512 bytes, then blocks of 16 KB: first the odd bytes, then the even ones */
static blob from_smd(blob b)
{
	blob o = {malloc(b.n - 512), b.n - 512};
	if (o.p) for (size_t i = 0; i < o.n; i += 0x4000) for (size_t k = 0; k < 0x2000; k++) {
		o.p[i + k * 2 + 1] = b.p[512 + i + k];
		o.p[i + k * 2] = b.p[512 + i + 0x2000 + k];
	}
	return o;
}
static blob from_swapped(blob b)
{
	blob o = {malloc(b.n), b.n};
	if (o.p) for (size_t i = 0; i < b.n; i++) o.p[i] = b.p[i ^ 1];
	return o;
}
static int cartridge(blob b) { return b.n >= LEAST && !memcmp(b.p + 0x100, "SEGA", 4); }

static int hex_digit(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

/* one image: takes over b if it is what is wanted; the better answer stays in r */
static int look(struct rom *r, blob b)
{
	u8 h[20];
	char hex[41];
	sha1(h, b.p, b.n);
	for (int i = 0; i < 20; i++) snprintf(hex + i * 2, 3, "%02x", h[i]);
	for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (!strcmp(hex, known[i].sha)) {
		if (r->usable) return 0;
		r->kind = known[i].kind; r->name = known[i].name;
		r->usable = payload_opens(h);
		if (r->usable) { r->data.p = malloc(b.n); if (r->data.p) { memcpy(r->data.p, b.p, b.n); r->data.n = b.n; r->note[0] = 0; } }
		else if (known[i].more) snprintf(r->note, sizeof r->note, "%s", known[i].more);
		else if (r->kind == ROM_OTHER) snprintf(r->note, sizeof r->note, "This is %s. It is not needed here.", r->name);
		else {
			const char *other = NULL;               /* which version is the right one? */
			for (size_t k = 0; k < sizeof known / sizeof *known; k++) {
				u8 t[20];
				for (int q = 0; q < 20; q++) t[q] = hex_digit(known[k].sha[q * 2]) << 4 | hex_digit(known[k].sha[q * 2 + 1]);
				if (known[k].kind == r->kind && payload_opens(t)) other = known[k].name;
			}
			if (other) snprintf(r->note, sizeof r->note, "This is %s. The builder needs another version: %s.", r->name, other);
			else snprintf(r->note, sizeof r->note, "This is %s. The builder cannot use this game alone, it needs the ROM of Sonic Compilation.", r->name);
		}
		return 1;
	}
	if (r->kind == ROM_UNKNOWN && cartridge(b)) {
		/* the name inside the image, without its many spaces */
		char name[49]; int n = 0;
		for (int i = 0; i < 48; i++) { int c = b.p[0x150 + i]; if (c < 32 || c > 126) c = ' '; if (c != ' ' || (n && name[n - 1] != ' ')) name[n++] = c; }
		while (n && name[n - 1] == ' ') n--;
		name[n] = 0;
		r->kind = ROM_OTHER; r->name = "another Mega Drive ROM";
		snprintf(r->note, sizeof r->note, "This Mega Drive ROM (%s) is not one that the builder knows. It may be a changed or a bad copy.", n ? name : "no name");
	}
	return 0;
}

static void image(struct rom *r, blob b)
{
	if (b.n < LEAST || b.n > MOST) return;
	if (look(r, b)) return;
	blob o = {0};
	if (b.n % 0x4000 == 512) o = from_smd(b);
	else if (b.n % 2 == 0 && !cartridge(b)) o = from_swapped(b);
	if (o.p) { look(r, o); free(o.p); }
}

static u32 le(const u8 *p, int n) { u32 v = 0; while (n--) v = v << 8 | p[n]; return v; }

static int unzip(struct rom *r, blob z)
{
	size_t end = z.n - 22;
	int found = 0;
	for (;; end--) { if (!memcmp(z.p + end, "PK\5\6", 4)) break; if (!end || z.n - end > 66000) return 0; }
	size_t p = le(z.p + end + 16, 4);
	for (int i = le(z.p + end + 10, 2); i > 0 && p + 46 <= z.n && !memcmp(z.p + p, "PK\1\2", 4); i--) {
		int how = le(z.p + p + 10, 2), locked = z.p[p + 8] & 1;
		size_t packed = le(z.p + p + 20, 4), size = le(z.p + p + 24, 4), at = le(z.p + p + 42, 4);
		p += 46 + le(z.p + p + 28, 2) + le(z.p + p + 30, 2) + le(z.p + p + 32, 2);
		if (size < LEAST || size > MOST || at + 30 > z.n) continue;
		found++;
		size_t d = at + 30 + le(z.p + at + 26, 2) + le(z.p + at + 28, 2);
		if (d + packed > z.n || locked) continue;
		if (how == 0) image(r, (blob){z.p + d, size < packed ? size : packed});
		else if (how == 8) {
			int n; char *q = stbi_zlib_decode_noheader_malloc((char *)z.p + d, (int)packed, &n);
			if (q) { image(r, (blob){(u8 *)q, n}); free(q); }
		}
		if (r->usable) break;
	}
	return found;
}

int rom_looks_like(blob b)
{
	if (b.n < 512) return 0;
	if (!memcmp(b.p, "PK\3\4", 4)) return 1;
	if (b.n < LEAST || b.n > MOST) return 0;
	return cartridge(b) || !memcmp(b.p + 0x100, "ESAG", 4) || (b.n % 0x4000 == 512 && b.p[8] == 0xAA && b.p[9] == 0xBB);
}

void rom_identify(struct rom *r, blob b)
{
	memset(r, 0, sizeof *r);
	if (b.n >= 22 && !memcmp(b.p, "PK\3\4", 4)) {
		if (!unzip(r, b)) snprintf(r->note, sizeof r->note, "There is no ROM in this ZIP file.");
	} else if (b.n >= 6 && (!memcmp(b.p, "7z\xBC\xAF\x27\x1C", 6) || !memcmp(b.p, "Rar!", 4)))
		snprintf(r->note, sizeof r->note, "Please unpack this archive first. Of the packed files, the builder can only open ZIP.");
	else image(r, b);
	if (r->kind == ROM_UNKNOWN && !r->note[0]) snprintf(r->note, sizeof r->note, "This file is not a Mega Drive ROM.");
}
