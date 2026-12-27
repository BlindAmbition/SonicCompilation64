/* Header at the start of each overlay. GAME is s1, s2 or mbm. */
#include "m68k_rt.h"
#include "n64/ovl.h"
#define JOIN(a, b) a##b
#define NAME(a, b) JOIN(a, b)
extern const struct fnent NAME(GAME, _fns)[];
extern const int NAME(GAME, _nfns);
const struct ovl_header __attribute__((section(".ovlhdr"), used)) ovl_hdr = {OVL_MAGIC, NAME(GAME, _fns), &NAME(GAME, _nfns)};
