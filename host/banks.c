#include "../src/m68k_rt.h"
#include "../src/machine.h"
#define BANK(n) extern const struct fnent n##_fns[]; extern const int n##_nfns;
BANK(s1) BANK(s2) BANK(mbm)
const struct code_bank code_banks[3] = {
	{"s1", 0x200000, 0x2A0000, s1_fns, &s1_nfns},
	{"s2", 0, 0x100000, s2_fns, &s2_nfns}, {"mbm", 0x100000, 0x200000, mbm_fns, &mbm_nfns},
};
const u32 loop_heads[] = {
#include "gen/s1_loops.inc"
#include "gen/s2_loops.inc"
#include "gen/mbm_loops.inc"
};
const int nloop_heads = sizeof loop_heads / 4;
const int ncode_banks = 3;
