#!/bin/bash
# Assembles spindash.s to spindash.bin. Only needed after changes. M68K is the beginning of the names of an assembler and a linker for the
# 68000, such as those of the package binutils-m68k-linux-gnu.
set -e
cd "$(dirname "$0")"
M68K=${M68K:-m68k-linux-gnu-}
T=$(mktemp -d)
${M68K}as --register-prefix-optional -m68000 spindash.s -o "$T/spindash.o"
${M68K}ld -Ttext 0x290000 -e 0x290000 "$T/spindash.o" -o "$T/spindash.elf"
${M68K}objcopy -O binary -j .text "$T/spindash.elf" spindash.bin
ls -l spindash.bin
