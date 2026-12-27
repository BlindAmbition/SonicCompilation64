/* puts the file payload.bin into the program */
#ifdef __ELF__
	.section .rodata
#else
	.section .rdata, "dr"
#endif
	.globl payload
	.globl payload_end
	.balign 16
payload:
	.incbin PAYLOAD
payload_end:
	.byte 0
#ifdef __ELF__
	.section .note.GNU-stack, "", @progbits
#endif
