/* The builder without its window: turns the user's ROM and files into the ROM for the Nintendo 64 */
#ifndef CORE_H
#define CORE_H
#include "sprite.h"

/* ------------------------------------------------------------ files */
blob file_read(const char *path);                               /* p NULL: cannot be read. UTF-8 names, on Windows as well */
int file_write(const char *path, blob b);                       /* 1: done */
void blob_free(blob *b);

/* ------------------------------------------------------------ the user's ROM */
enum rom_kind { ROM_UNKNOWN, ROM_COMPILATION, ROM_SONIC1, ROM_SONIC2, ROM_BEAN, ROM_OTHER, NROM };

struct rom {
	enum rom_kind kind;
	int usable;                     /* this version can be used */
	const char *name;               /* which one it is */
	char note[240];                 /* if it is not usable: why, in one or two sentences */
	blob data;                      /* the plain image (unpacked, bytes in order) */
};
/* file: anything that may be a ROM, also .zip, .smd and byte-swapped ones. It is not changed. */
void rom_identify(struct rom *r, blob file);
int rom_looks_like(blob file);          /* could this file be a cartridge image at all? */

/* ------------------------------------------------------------ the optional files */
enum extra { X_TITLE, X_MENU, X_START, X_LOGO, X_TEAM, X_PAD, NEXTRA };
#define X_IS_SOUND(x) ((x) <= X_START)

struct media {                          /* a sound or a picture that has been read */
	int is_sound;
	blob ready;                     /* already in the format of the ROM (.pcm) */
	float *s; int n, ch;            /* sound */
	double rate, seconds, loop0, loop1;     /* loop in seconds; loop0 < 0: none is marked in the file */
	u8 *px; int w, h;               /* picture, RGBA */
};
/* NULL or a message for the user */
const char *media_read(struct media *m, blob file, int want_sound);
void media_free(struct media *m);
/* the picture as it will be shown for this extra: RGBA, to be freed; background removed and reduced */
u8 *media_fit(const struct media *m, enum extra x, int *w, int *h);

/* ------------------------------------------------------------ building */
struct job {
	const struct rom *compilation;                  /* either this one ... */
	const struct rom *sonic1, *sonic2, *bean;       /* ... or all of these */
	const struct media *extra[NEXTRA];              /* NULL: not there */
	double loop[2][2];                              /* X_TITLE and X_MENU: repeat from, to (seconds); to 0: the end */
	int no_team;                                    /* leave the "Sonic Team" screen out */
	const char *add;                                /* one more file for the ROM (tests), or NULL */
	void (*progress)(void *ctx, int percent, const char *what);
	void *ctx;
	blob rom;                                       /* the result */
	char error[400];
};
int build(struct job *j);               /* 1: done, 0: see error */
int build_supports(enum rom_kind k);    /* can ROMs of this kind be used by this version of the builder? */
extern const unsigned char payload[], payload_end[];

/* ------------------------------------------------------------ tools */
void sha1(u8 out[20], const u8 *d, size_t n);
struct sha256 { u32 h[8]; u64 n; u8 buf[64]; };
void sha256_start(struct sha256 *s);
void sha256_add(struct sha256 *s, const void *d, size_t n);
void sha256_end(struct sha256 *s, u8 out[32]);
void chacha20(u8 *d, size_t n, const u8 key[32]);               /* encrypts and decrypts; every key is used only once */
#endif
