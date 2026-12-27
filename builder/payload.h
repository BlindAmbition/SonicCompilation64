/* What the builder brings along: the program for the Nintendo 64 */
#ifndef PAYLOAD_H
#define PAYLOAD_H
#include "sprite.h"
int payload_opens(const u8 sha[20]);            /* is there something that this ROM unlocks? */
int payload_supports(int kind);                  /* ... or some ROM of this kind (enum rom_kind)? */
int payload_key(u8 key[32], const u8 sha[20], blob rom);        /* the key that is made from the ROM; the number of its lock or -1 */
blob payload_get(const char *name, int lock, const u8 *key);    /* lock -1: only for things that are not locked */
int payload_undelta(u8 *out, size_t size, blob old, blob d);    /* makes new data out of old data and a description of the difference; 1: done */
#endif
