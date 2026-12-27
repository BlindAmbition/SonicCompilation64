/* A game's translated code is linked on its own and loaded over that of the last one. */
#ifndef OVL_H
#define OVL_H
#include "../types.h"
#define OVL_MAGIC 0x53334F57
/* OVL_SIZE, the room for it, is worked out during the build: see ovlsize.h */
struct fnent;
struct ovl_header {
	u32 magic;
	const struct fnent *fns;        /* all functions that can be reached through a pointer */
	const int *nfns;
};
#endif
