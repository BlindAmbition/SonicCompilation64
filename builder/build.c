/* Puts the ROM for the Nintendo 64 together: the same steps as in the Makefile, with the same result */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/machine.h"
#include "art.h"
#include "core.h"
#include "emu.h"
#include "payload.h"
#include "pcmconv.h"

#define CREDIT "@ 1995 Sega, N64 port by BlindAmbition"         /* the @ is the copyright sign in this font */
#define MOST (64u << 20)                /* the largest cartridge */

static void say(struct job *j, int percent, const char *what) { if (j->progress) j->progress(j->ctx, percent, what); }
static int fail(struct job *j, const char *why) { snprintf(j->error, sizeof j->error, "%s", why); return 0; }
#define NOMEM "There is not enough memory."

/* ------------------------------------------------------------ the file system: Libdragon's "DragonFS" */
struct file { char name[24]; blob data; };
struct files { struct file f[64]; int n; };

static int add(struct files *fs, const char *name, blob data)
{
	if (!data.p) return 0;
	struct file *f = &fs->f[fs->n++];
	snprintf(f->name, sizeof f->name, "%s", name);
	f->data = data;
	return 1;
}
static void drop(struct files *fs) { while (fs->n) blob_free(&fs->f[--fs->n].data); }

static void w32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static u32 hash(const char *s) { u32 h = 0; while (*s) h = h * 31 + (u8)*s++; return h; }
static int by_name(const void *a, const void *b) { return strcmp(((const struct file *)a)->name, ((const struct file *)b)->name); }
static int by_hash(const void *a, const void *b) { u32 x = hash(((const struct file *)a)->name), y = hash(((const struct file *)b)->name); return (x > y) - (x < y); }

#define SECTOR 256
#define ROUND(n) (((size_t)(n) + SECTOR - 1) / SECTOR * SECTOR)

/* after "from" bytes that are left free at the start of the result */
static blob filesystem(struct files *fs, size_t from, size_t align)
{
	size_t size = SECTOR, names = 0, table = 8 + (size_t)fs->n * 16;
	for (int i = 0; i < fs->n; i++) { size += SECTOR + ROUND(fs->f[i].data.n); names += (strlen(fs->f[i].name) + 2) & ~(size_t)1; }
	size += ROUND(table) + ROUND(names);
	size_t all = (from + size + align - 1) / align * align;
	blob b = {calloc(1, all), all};
	if (!b.p) return b;
	u8 *d = b.p + from;
	w32(d, 0xDEADBEEF); w32(d + 4, 0xFFFFFFFF); strcpy((char *)d + 8, "DragonFS 2.0");
	size_t at = SECTOR, entry = 0;
	u32 where[64];
	qsort(fs->f, fs->n, sizeof *fs->f, by_name);
	for (int i = 0; i < fs->n; i++) {
		struct file *f = &fs->f[i];
		if (entry) w32(d + entry, (u32)at);
		entry = at; at += SECTOR;
		w32(d + entry + 4, (u32)f->data.n);
		strcpy((char *)d + entry + 8, f->name);
		w32(d + entry + 252, (u32)at);
		memcpy(d + at, f->data.p, f->data.n);
		where[i] = (u32)at; at += ROUND(f->data.n);
	}
	/* a table to find them faster, sorted by a checksum of the names */
	struct { struct file f; u32 at; } t[64];
	for (int i = 0; i < fs->n; i++) { t[i].f = fs->f[i]; t[i].at = where[i]; }
	qsort(t, fs->n, sizeof *t, by_hash);
	w32(d, (u32)table); w32(d + 252, (u32)at);
	u8 *q = d + at, *s = q + ROUND(table);
	w32(q, fs->n); w32(q + 4, (u32)(s - d));
	size_t o = 0;
	for (int i = 0; i < fs->n; i++) {
		size_t len = strlen(t[i].f.name) + 1;
		w32(q + 8 + i * 16, hash(t[i].f.name)); w32(q + 12 + i * 16, (u32)(len << 20 | o));
		w32(q + 16 + i * 16, t[i].at); w32(q + 20 + i * 16, (u32)t[i].f.data.n);
		memcpy(s + o, t[i].f.name, len);
		o += (len + 1) & ~(size_t)1;
	}
	return b;
}

/* ------------------------------------------------------------ what comes out of the games themselves */
#define PIC_W 128                       /* the pictures of the game select screen */
#define PIC_H 84
static struct own {                     /* kept for the next time */
	u8 key[32];
	blob ring, points, stage, title, menu;
	u8 *pic[3];                     /* Mean Bean Machine, Sonic 1, Sonic 2 */
	struct emu_result r;
} own;
static int own_ready;

struct part { struct job *j; int from, to; const char *what; };
static void part_tick(void *ctx, int percent) { struct part *p = ctx; say(p->j, p->from + (p->to - p->from) * percent / 100, p->what); }

struct cut { double from, to, loop0, loop1, melt; };            /* seconds in the recording; loop0 < 0: an effect, played once */
static blob cut(const struct emu_result *r, struct cut c)
{
	struct pcm_opts o = {.cut0 = c.from, .cut1 = c.to, .mono = c.loop0 < 0, .trim = c.loop0 < 0, .level = c.loop0 < 0 ? 0 : .1, .melt = c.melt};
	struct wave w = {.n = r->samples, .ch = 2, .rate = r->rate, .loop0 = -1, .loop1 = -1};
	blob b = {0};
	const char *why;
	w.s = malloc(((size_t)w.n * 2 + 1) * sizeof *w.s);
	if (!w.s) return b;
	for (size_t i = 0; i < (size_t)w.n * 2; i++) w.s[i] = r->sound[i] / 32768.0f;
	if (c.loop0 >= 0) { w.loop0 = c.loop0 * w.rate; w.loop1 = c.loop1 * w.rate; }
	b.p = pcm_convert(&w, &o, &b.n, &why);
	free(w.s);
	return b;
}

static const char *run(const u8 *rom, int game, int frames, const struct emu_step *steps, struct part *p)
{
	free(own.r.sound); own.r.sound = NULL;
	return emu_run(&own.r, rom, 0x300000, game, frames, steps, part_tick, p);
}
/* what Sonic 2 plays, "late" seconds after it was started */
static void effects(double late)
{
	own.ring = cut(&own.r, (struct cut){50.01 - late, 51.95 - late, -1, 0, 0});
	own.points = cut(&own.r, (struct cut){52.01 - late, 53.95 - late, -1, 0, 0});
	own.stage = cut(&own.r, (struct cut){54.01 - late, 57.9 - late, -1, 0, 0});
	own.title = cut(&own.r, (struct cut){31.95 - late, 45 - late, 32.0027 - late, 38.0721 - late, 0});
}

/* Sonic 2 itself plays the effects and the tune of its options screen, and Mean Bean Machine the tune of the game select screen, the same as on the
 * cartridge "Sonic Compilation". The title screens become the pictures there. */
static const char *play(struct job *j, const u8 *rom)
{
	static const struct emu_step sonic2[] = {{333, 'K', KEY_START, 0}, {343, 'K', 0, 0}, {733, 'K', KEY_START, 0}, {743, 'K', 0, 0}, {770, 'P', 0, 0}, {783, 'K', KEY_START, 0}, {793, 'K', 0, 0},
		{1233, 'W', 0xF600, 0x2400}, {2233, 'B', 0xFFC0, 0xFD}, {2333, 'B', 0xFFC1, 0xB5}, {2453, 'B', 0xFFC1, 0xC0}, {2573, 'B', 0xFFC1, 0xCA}, {0}};
	static const struct emu_step sonic1[] = {{740, 'P', 0, 0}, {0}};
	static const struct emu_step bean[] = {{340, 'K', KEY_START, 0}, {350, 'K', 0, 0}, {590, 'K', KEY_START, 0}, {600, 'K', 0, 0}, {760, 'P', 0, 0}, {840, 'K', KEY_START, 0}, {850, 'K', 0, 0},
		{1300, 'Z', 0x1FFF, 0xFD}, {1300, 'Z', 0x1FFE, 0}, {1330, 'Z', 0x1FFF, 3}, {1330, 'Z', 0x1FFE, 0}, {0}};       /* in the mode menu: silence, tune 3 */
	struct part p = {j, 5, 11, "Taking the sounds from Sonic 2"}, q = {j, 11, 12, "Taking a picture from Sonic 1"}, m = {j, 12, 20, "Taking the menu's tune from Mean Bean Machine"};
	const char *why = run(rom, GAME_SONIC2, 2813, sonic2, &p);
	if (why) return why;
	effects(11.1182);
	own.pic[2] = art_part(own.r.picture, 28, 17, 266, 174, PIC_W, PIC_H);
	if ((why = run(rom, GAME_SONIC1, 742, sonic1, &q))) return why;
	own.pic[1] = art_part(own.r.picture, 22, 16, 266, 174, PIC_W, PIC_H);
	if ((why = run(rom, GAME_BEAN, 6700, bean, &m))) return why;
	own.pic[0] = art_part(own.r.picture, 27, 1, 266, 174, PIC_W, PIC_H);
	say(j, 20, "Taking the menu's tune from Mean Bean Machine");
	own.menu = cut(&own.r, (struct cut){22.19, 111.4, 23.7030, 23.7030 + 87.66269, .02});
	return own.pic[0] && own.pic[1] && own.pic[2] && own.menu.p ? NULL : NOMEM;
}

static int record(struct job *j, const u8 *rom, const u8 key[32])
{
	if (own_ready && !memcmp(own.key, key, 32)) return 1;
	own_ready = 0;
	blob_free(&own.ring); blob_free(&own.points); blob_free(&own.stage); blob_free(&own.title); blob_free(&own.menu);
	for (int i = 0; i < 3; i++) { free(own.pic[i]); own.pic[i] = NULL; }
	const char *why = play(j, rom);
	free(own.r.sound); own.r.sound = NULL;
	if (!why && (!own.ring.p || !own.points.p || !own.stage.p || !own.title.p)) why = "The sounds could not be taken from the ROM.";
	if (why) return fail(j, why);
	memcpy(own.key, key, 32);
	return own_ready = 1;
}

/* ------------------------------------------------------------ the user's own things */
static blob clone(blob b) { blob c = {malloc(b.n ? b.n : 1), b.n}; if (c.p) memcpy(c.p, b.p, b.n); return c; }

static blob tune(struct job *j, enum extra x, struct part *p)
{
	const struct media *m = j->extra[x];
	if (m->ready.p) return clone(m->ready);
	struct wave w = {.n = m->n, .ch = m->ch, .rate = m->rate, .loop0 = -1, .loop1 = -1};
	struct pcm_opts o = {.mono = x == X_START, .trim = x == X_START, .level = x == X_START ? 0 : .1, .tick = part_tick, .ctx = p};
	blob b = {0};
	const char *why = NOMEM;
	size_t size = ((size_t)m->n + 1) * m->ch * sizeof(float);
	if ((w.s = malloc(size))) {                             /* the converter changes it */
		memcpy(w.s, m->s, size - m->ch * sizeof(float));
		if (x != X_START) {
			double from = j->loop[x][0], to = j->loop[x][1] > 0 ? j->loop[x][1] : m->seconds;
			if (to > m->seconds) to = m->seconds;
			if (from < 0 || from >= to) from = 0;
			w.loop0 = from * w.rate; w.loop1 = to * w.rate;
		}
		b.p = pcm_convert(&w, &o, &b.n, &why);
		free(w.s);
	}
	if (!b.p) fail(j, why);
	return b;
}

static blob shown(struct job *j, enum extra x)
{
	int w, h;
	blob b = {0};
	u8 *p = media_fit(j->extra[x], x, &w, &h);
	if (p) b = sprite_rgba16(p, w, h);
	free(p);
	if (!b.p) fail(j, NOMEM);
	return b;
}

static blob painted(struct pic8 *p, int ok, int bits)
{
	blob b = {0};
	if (ok) b = sprite_ci(p, bits);
	if (ok) free(p->px);
	return b;
}

/* ------------------------------------------------------------ everything together */
#define DAMAGED "The builder is damaged. Please download it again."

/* the games' data with the changes of the port, and the translated programs */
static int unlock(struct job *j, struct files *fs, u8 *rom, u8 key[32])
{
	static const struct { const char *data, *code; u32 to; } games[3] = {{"s1.dif", "s1.ovl", 0x200000}, {"s2.dif", "s2.ovl", 0}, {"bean.dif", "mbm.ovl", 0x100000}};
	u8 sha[20];
	int lock;
	if (j->compilation) {
		const blob *d = &j->compilation->data;
		sha1(sha, d->p, d->n);
		if ((lock = payload_key(key, sha, *d)) < 0) return fail(j, "This ROM does not fit.");
		blob p = payload_get("patch", lock, key);
		int ok = p.p && payload_undelta(rom, 0x300000, *d, p);
		blob_free(&p);
		for (int i = 0; i < 3; i++) ok = ok && add(fs, games[i].code, payload_get(games[i].code, lock, key));
		return ok ? 1 : fail(j, DAMAGED);
	}
	const struct rom *in[3] = {j->sonic1, j->sonic2, j->bean};
	struct sha256 all;
	sha256_start(&all);
	memset(rom, 0xFF, 0x300000);
	for (int i = 0; i < 3; i++) {
		u8 k[32];
		size_t size = i ? 0x100000 : 0x83000;                   /* Sonic 1: with the Spin Dash behind it */
		u8 *out = malloc(size);
		sha1(sha, in[i]->data.p, in[i]->data.n);
		if ((lock = payload_key(k, sha, in[i]->data)) < 0) { free(out); return fail(j, "One of the ROMs does not fit."); }
		blob p = payload_get(games[i].data, lock, k);
		int ok = out && p.p && payload_undelta(out, size, in[i]->data, p);
		if (ok && i) memcpy(rom + games[i].to, out, size);
		if (ok && !i) { memcpy(rom + 0x200000, out, 0x80000); memcpy(rom + 0x290000, out + 0x80000, 0x3000); }
		ok = ok && add(fs, games[i].code, payload_get(games[i].code, lock, k));
		blob_free(&p); free(out);
		if (!ok) return fail(j, DAMAGED);
		sha256_add(&all, k, 32);
	}
	sha256_end(&all, key);
	return 1;
}

static blob labels(int w, int h, const struct label *l, int n) { struct pic8 p; return painted(&p, art_labels(&p, w, h, l, n), 4); }
static blob label(char colour, const char *text) { struct pic8 p; return painted(&p, art_label(&p, colour, text), 4); }

/* golden letters at their normal size, half of what art_gold makes */
static blob gold_line(const u8 *rom, const char *text)
{
	const char *const word[] = {text};
	struct pic8 p;
	blob b = {0};
	if (!art_gold(&p, rom, word, 1, 2)) return b;
	int w = p.w / 2, h = p.h / 2;
	u8 *o = calloc((size_t)w * h, 4);
	if (o) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		int t[3] = {0}, n = 0;
		for (int k = 0; k < 4; k++) { const u8 *c = p.pal[p.px[(y * 2 + k / 2) * p.w + x * 2 + k % 2]]; if (c[3]) { for (int i = 0; i < 3; i++) t[i] += c[i]; n++; } }
		if (n > 1) { for (int i = 0; i < 3; i++) o[(y * w + x) * 4 + i] = t[i] / n; o[(y * w + x) * 4 + 3] = 255; }
	}
	if (o) b = sprite_rgba16(o, w, h);
	free(o); free(p.px);
	return b;
}

static int game_select(struct files *fs, const u8 *rom)
{
	static const struct label name0[] = {{0, 0, 'y', "DR. ROBOTNIK'S"}, {0, 10, 'y', "MEAN BEAN MACHINE"}};
	static const struct label hint[] = {{12, 0, 'y', "SELECT - LEFT or RIGHT"}, {-12, 0, 'y', "PLAY - A"}, {12, 12, 'y', "CONTROLS - START"}, {-12, 12, 'y', "QUIT - PAUSE, THEN L+R+A"}};
	struct pic8 p;
	int ok = add(fs, "menuback.sprite", painted(&p, art_diamond(&p), 4)) && add(fs, "menuhead.sprite", gold_line(rom, "GAME SELECT"))
		&& add(fs, "menupress.sprite", label('w', "PRESS A BUTTON")) && add(fs, "menuhint.sprite", labels(320, 21, hint, 4))
		&& add(fs, "menuname0.sprite", labels(160, 19, name0, 2)) && add(fs, "menuname1.sprite", label('y', "SONIC THE HEDGEHOG")) && add(fs, "menuname2.sprite", label('y', "SONIC THE HEDGEHOG 2"));
	for (int i = 0; ok && i < 3; i++) { char n[20]; snprintf(n, sizeof n, "menupic%d.sprite", i); ok = add(fs, n, sprite_rgba16(own.pic[i], PIC_W, PIC_H)); }
	return ok;
}

static int collect(struct job *j, struct files *fs, u8 *rom)
{
	static const struct { const char *name; u32 from, to; } parts[] = {{"low.rom", 0, 0x10000}, {"s2.rom", 0, 0x100000}, {"mbm.rom", 0x100000, 0x200000},
		{"s1.rom", 0x200000, 0x280000}, {"s1x.rom", 0x290000, 0x293000}};
	u8 key[32];
	say(j, 2, "Unlocking the games");
	if (!unlock(j, fs, rom, key)) return 0;
	for (int i = 0; i < 5; i++) if (!add(fs, parts[i].name, clone((blob){rom + parts[i].from, parts[i].to - parts[i].from}))) return fail(j, NOMEM);

	if (!record(j, rom, key)) return 0;
	if (!add(fs, "ring.pcm", clone(own.ring)) || !add(fs, "points.pcm", clone(own.points)) || !add(fs, "stage.pcm", clone(own.stage))) return fail(j, NOMEM);

	say(j, 25, "Drawing the screens");
	static const char *const name[] = {"SONIC", "COMPILATION"}, *const paused[] = {"PAUSED"};
	static const struct { const char *file, *text; } lines[] = {{"credit.sprite", CREDIT}, {"tomenu.sprite", "Game Menu - L+R+A"}, {"resume.sprite", "Resume - START"}};
	struct pic8 p;
	int ok = 1;
	for (int i = 0; i < 4; i++) { char n[16]; snprintf(n, sizeof n, "back%d.sprite", i); ok = ok && add(fs, n, painted(&p, art_back(&p, rom, i), 4)); }
	ok = ok && add(fs, "name.sprite", painted(&p, art_gold(&p, rom, name, 2, 1), 8))
		&& add(fs, "paused.sprite", painted(&p, art_gold(&p, rom, paused, 1, 3), 8))
		&& add(fs, "push.sprite", painted(&p, art_push(&p, rom), 4));
	for (int i = 0; i < 3; i++) ok = ok && add(fs, lines[i].file, label('w', lines[i].text));
	if (!ok || !game_select(fs, rom)) return fail(j, NOMEM);
	struct rgba pad = {0};
	if (j->extra[X_PAD] && !(pad.px = media_fit(j->extra[X_PAD], X_PAD, &pad.w, &pad.h))) return fail(j, NOMEM);
	u8 *c = art_controls(rom, pad.px ? &pad : NULL);
	free(pad.px);
	if (!c) return fail(j, NOMEM);
	ok = add(fs, "controls.sprite", sprite_rgba16(c, 320, 224));
	free(c);
	if (!ok) return fail(j, NOMEM);
	if (j->extra[X_LOGO] && !add(fs, "n64logo.sprite", shown(j, X_LOGO))) return 0;
	if (!j->no_team && !add(fs, "sonicteam.sprite", j->extra[X_TEAM] ? shown(j, X_TEAM) : payload_get("sonicteam", -1, NULL))) return j->error[0] ? 0 : fail(j, DAMAGED);

	struct part title = {j, 28, 62, "Converting the music of the title screen"}, menu = {j, 62, 90, "Converting the music of the menu"}, start = {j, 90, 91, "Converting the start sound"};
	if (!add(fs, "title.pcm", j->extra[X_TITLE] ? tune(j, X_TITLE, &title) : clone(own.title))) return j->error[0] ? 0 : fail(j, NOMEM);
	if (!add(fs, "menu.pcm", j->extra[X_MENU] ? tune(j, X_MENU, &menu) : clone(own.menu))) return j->error[0] ? 0 : fail(j, NOMEM);
	if (j->extra[X_START] && !add(fs, "accept.pcm", tune(j, X_START, &start))) return 0;
	if (j->add) {
		const char *base = strrchr(j->add, '/');
		if (!add(fs, base ? base + 1 : j->add, file_read(j->add))) return fail(j, "The additional file cannot be read.");
	}
	return 1;
}

int build(struct job *j)
{
	struct files fs = {.n = 0};
	int ok = 0;
	j->error[0] = 0; j->rom = (blob){0};
	if (j->compilation ? !j->compilation->usable : !j->sonic1 || !j->sonic2 || !j->bean || !j->sonic1->usable || !j->sonic2->usable || !j->bean->usable) return fail(j, "A ROM is missing.");
	say(j, 0, "Checking the ROM");
	u8 *rom = malloc(0x300000);
	blob start = payload_get("boot", -1, NULL);
	if (!rom) fail(j, NOMEM);
	else if (!start.p) fail(j, DAMAGED);
	else ok = collect(j, &fs, rom);
	if (ok) {
		say(j, 92, "Writing the ROM");
		j->rom = filesystem(&fs, start.n, 16384);
		if (!j->rom.p) ok = fail(j, NOMEM);
		else if (j->rom.n > MOST) {
			blob_free(&j->rom);
			ok = fail(j, "The ROM would be larger than 64 MB, which is the most that a cartridge can hold. Please use shorter music.");
		} else memcpy(j->rom.p, start.p, start.n);
	}
	drop(&fs); blob_free(&start); free(rom);
	if (ok) say(j, 100, "Done");
	return ok;
}

int build_supports(enum rom_kind k) { return payload_supports(k); }
