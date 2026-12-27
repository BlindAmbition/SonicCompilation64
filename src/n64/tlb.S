/* TLB refill handler: maps any address the way the 68000 bus would, that is
 * ignoring the top eight bits. The normal addresses have fixed entries; this
 * runs for the few pointers that carry extra data in their top byte. */
#define k0 $26
#define k1 $27
	.set noat
	.set noreorder
	.text
	.global tlb_refill_start, tlb_refill_end
tlb_refill_start:
	mfc0 k0, $8                     /* bad address */
	lui k1, %hi(tlb_lut)
	sll k0, k0, 8
	srl k0, k0, 25                  /* 128K page pair within 16M */
	sll k0, k0, 3
	addu k1, k1, k0
	lw k0, %lo(tlb_lut)(k1)
	beqz k0, 1f
	lw k1, %lo(tlb_lut)+4(k1)
	mtc0 k0, $2
	mtc0 k1, $3
	li k0, 0x1E000                  /* 64K pages */
	mtc0 k0, $5
	nop
	nop
	tlbwr
	nop
	nop
	nop
	eret
	nop
1:	j inthandler
	nop
tlb_refill_end:
