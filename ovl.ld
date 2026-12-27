/* A game's translated code, linked against the main program and placed in its overlay area. */
OUTPUT_ARCH(mips)
ENTRY(ovl_hdr)
SECTIONS
{
	.text ovl_space : {
		KEEP(*(.ovlhdr))
		*(.text .text.*)
		*(.rodata .rodata.*)
		*(.data .data.*)
		*(.sdata .sdata.*)
		*(.lit4 .lit8)
		. = ALIGN(16);
	}
	.bss : { *(.sbss .sbss.* .scommon .bss .bss.* COMMON) }
	ASSERT(SIZEOF(.bss) == 0, "overlays have no zero-initialised data")
	/DISCARD/ : { *(.MIPS.*) *(.reginfo) *(.comment) *(.pdr) *(.mdebug*) *(.gnu.attributes) *(.eh_frame) }
}
