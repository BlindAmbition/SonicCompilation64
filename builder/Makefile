# The ROM builder. "make builder" and "make windows" in the folder above use this file and make ../build/payload.bin first
#   make            the command for this computer: n64builder
#   make windows    SonicCompilationN64-Builder.exe. Needs MinGW-w64, for instance the package gcc-mingw-w64-x86-64 of Debian and
#                   Ubuntu, or mingw64-gcc of Fedora. CROSS= is the beginning of the names of its programs.
PAYLOAD ?= ../build/payload.bin
OUT ?= ../build/builder
WINOUT ?= ../build/windows
CC = cc
CROSS ?= x86_64-w64-mingw32-
WINCC ?= $(CROSS)gcc
WINDRES ?= $(CROSS)windres
CFLAGS = -O2 -std=gnu17 -Wall -Wextra -Wno-missing-field-initializers
EMU = ../src/m68k_rt.c ../src/machine.c ../src/vdp.c ../src/z80.c ../src/snd.c ../src/sndq.c ../host/render_soft.c
CORE = util.c rom.c payload.c sprite.c art.c controls.c emu.c pcmconv.c media.c build.c
HEAD = $(wildcard *.h third_party/* ../src/*.h)

all: $(OUT)/n64builder
$(OUT)/emu/%.o: ../src/%.c $(HEAD)
	@mkdir -p $(@D)
	$(CC) -O2 -std=gnu17 -w -DALL_ENTRIES -c -o $@ $<
$(OUT)/emu/%.o: ../host/%.c $(HEAD)
	@mkdir -p $(@D)
	$(CC) -O2 -std=gnu17 -w -c -o $@ $<
$(OUT)/emu.o: CFLAGS += -DALL_ENTRIES
$(OUT)/%.o: %.c $(HEAD)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<
$(OUT)/payload_data.o: payload.S $(PAYLOAD)
	@mkdir -p $(@D)
	$(CC) -DPAYLOAD='"$(PAYLOAD)"' -c -o $@ $<
OBJ = $(CORE:%.c=$(OUT)/%.o) $(patsubst %.c,$(OUT)/emu/%.o,$(notdir $(EMU))) $(OUT)/payload_data.o
$(OUT)/n64builder: $(OBJ) $(OUT)/cli.o
	$(CC) -o $@ $^ -lm

EXE = SonicCompilationN64-Builder.exe
$(OUT)/$(EXE): $(OBJ) $(OUT)/win/gui.o $(OUT)/win/builder_res.o
	$(CC) -mwindows -static -s -Wl,--gc-sections -o $@ $^ -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -ladvapi32
$(OUT)/win/builder_res.o: win/builder.rc win/resource.h win/builder.manifest $(wildcard win/art/*)
	@mkdir -p $(@D)
	cd win && $(WINDRES) builder.rc -O coff $(abspath $@)
windows:
	@command -v $(WINCC) >/dev/null || { echo "ERROR: $(WINCC) was not found. Please install MinGW-w64 (Debian, Ubuntu, WSL: sudo apt install gcc-mingw-w64-x86-64)"; false; }
	$(MAKE) CC=$(WINCC) OUT=$(WINOUT) $(WINOUT)/$(EXE)
clean:
	rm -rf $(OUT) $(WINOUT)
.PHONY: all windows clean
