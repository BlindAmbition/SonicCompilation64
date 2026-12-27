# Sonic Compilation for the Nintendo 64
#
#   bash setup.sh       once: installs the tools for the Nintendo 64 into the folder n64
#   (put the image of your cartridge into the folder rom)
#   make                builds soniccomp.z64; "make -j4" uses four processors
#   make windows        builds the ROM builder for Windows, build/windows/SonicCompilationN64-Builder.exe
#   make builder        builds the same as a command for this computer, build/builder/n64builder
#
# See docs/building.md. Settings, all optional:
#   ROM=file            the image of the cartridge, if it is not in the folder rom
#   N64_INST=folder     where Libdragon is, if it is not in the folder n64
#   EXPANSION_PAK=1     do not insist that the result runs without the Expansion Pak
#   FLAVOR=profile      prints timings to the debug channel;  FLAVOR=test plays a script

ROM ?= rom
SRC ?= src
TOOLS ?= tools
HOST ?= host
LINK ?= .
BUILDER ?= builder
# pictures and tunes that are not part of this repository; see the README.md in both folders
ASSETS ?= assets
MUSIC ?= music
PYTHON ?= python3
# FLAVOR=release (default), profile (timing on the debug channel) or test (scripted self test)
FLAVOR ?= release
COMMON = build/common
BUILD_DIR = build/$(FLAVOR)
EXTRA_profile = -DPROFILE
EXTRA_test = -DTEST
EXTRA_proftest = -DTEST -DPROFILE
EXTRA += $(EXTRA_$(FLAVOR))
SOURCE_DIR = $(SRC)

ifneq ($(filter-out clean distclean,$(or $(MAKECMDGOALS),all)),)
ifneq ($(wildcard n64/include/n64.mk),)
N64_INST = $(CURDIR)/n64
endif
export N64_INST
ifeq ($(wildcard $(N64_INST)/include/n64.mk),)
$(error Libdragon was not found$(if $(N64_INST), in $(N64_INST)). Run "bash setup.sh" first, or set N64_INST to the folder where it is installed)
endif
include $(N64_INST)/include/n64.mk

NAME = soniccomp$(if $(filter release,$(FLAVOR)),,-$(FLAVOR))
all: $(NAME).z64

N64_CFLAGS += -I$(SRC) -I$(COMMON)/gen -Wno-error -Wno-unused-function -Wno-volatile-register-var -Wno-parentheses -Wno-format-truncation -fno-delete-null-pointer-checks $(EXTRA)
# files that run while MIPS registers hold 68000 registers: no hidden calls to library code
FAST = -fno-tree-loop-distribute-patterns -fno-builtin -ffixed-8 -ffixed-9 -ffixed-10 -ffixed-11 -ffixed-12 -ffixed-13 -ffixed-14 -ffixed-15
# translated code: thousands of small functions
GENFLAGS = -march=vr4300 -mtune=vr4300 -mabi=o64 -DN64 -std=gnu17 -w -O2 -falign-functions=4 -fomit-frame-pointer \
	-fno-delete-null-pointer-checks -fno-tree-loop-distribute-patterns -mno-check-zero-division -G8 -I$(SRC) -I$(COMMON)/gen

$(shell mkdir -p $(BUILD_DIR)/n64 $(COMMON)/gen)
# $(call choice,NAME,PATTERN): NAME.choice changes whenever other files are put into a folder, even old ones
choice = $(shell n=$(COMMON)/$(1).choice; ls -l $(2) >$$n.new 2>/dev/null </dev/null; cmp -s $$n.new $$n || mv $$n.new $$n)

# ---------------------------------------------------------------- the program for the console
MAIN = m68k_rt machine vdp sndq z80 snd pcm n64/main n64/intro n64/pause n64/gamemenu n64/render_rdp n64/tlb n64/replay n64/check
$(BUILD_DIR)/m68k_rt.o $(BUILD_DIR)/machine.o $(BUILD_DIR)/vdp.o $(BUILD_DIR)/sndq.o: CFLAGS += $(FAST)
$(BUILD_DIR)/soniccomp.elf: $(MAIN:%=$(BUILD_DIR)/%.o)

# entry points the overlays call: the linker must not drop them
KEEP = m68k_sync m68k_dispatch m68k_nocont m68k_illegal m68k_get_sr m68k_set_sr m68k_set_ccr m68k_divu m68k_divs m68k_abcd m68k_sbcd m68k_usp \
	$(foreach o,rol ror roxl roxr asl,m68k_$(o)8 m68k_$(o)16 m68k_$(o)32) iorb iorw iorl iowb ioww iowl

# On a console without the Expansion Pak, what the program allocates while starting (three pictures, Libdragon's queues:
# 598728 bytes) has to fit between its own memory and the stack. Nothing checks that at run time.
$(BUILD_DIR)/memory.stamp: $(BUILD_DIR)/soniccomp.elf
	@end=$$(($$($(N64_NM) $< | awk '$$3 == "end" {print "0x" substr($$1, length($$1) - 5)}'))); room=$$((0x3F0000 - end - 598728)); \
	echo "    [MEM] $$room bytes to spare on a console without the Expansion Pak"; \
	test $$room -ge 8000 -o "$(FLAVOR)" != release -o -n "$(EXPANSION_PAK)" || { echo "ERROR: that is too little. With EXPANSION_PAK=1 the ROM is built anyway, but it needs the Expansion Pak."; false; }
	@touch $@

# a ROM with nothing but the program; the ROM builder puts the files of the games behind it
PROGRAM = $(BUILD_DIR)/program.bin
$(PROGRAM): $(BUILD_DIR)/soniccomp.elf $(BUILD_DIR)/memory.stamp
	@echo "    [PROGRAM] $@"
	$(N64_SYM) $< $<.sym
	cp $< $<.stripped
	$(N64_STRIP) -s $<.stripped
	$(N64_ELFCOMPRESS) -o $(BUILD_DIR) -c $(N64_ROM_ELFCOMPRESS) $<.stripped
	@mkdir -p $(BUILD_DIR)/none; echo nothing > $(BUILD_DIR)/none/none
	$(N64_MKDFS) $(BUILD_DIR)/soniccomp.dfs $(BUILD_DIR)/none >/dev/null
	$(N64_TOOL) $(N64_TOOLFLAGS) --toc --output $(BUILD_DIR)/program.z64 --align 256 $<.stripped --align 8 $<.sym --align 16 $(BUILD_DIR)/soniccomp.dfs
	$(N64_ED64ROMCONFIG) $(N64_ED64ROMCONFIGFLAGS) $(BUILD_DIR)/program.z64
	mv $(BUILD_DIR)/program.z64 $@
$(PROGRAM): N64_ROM_TITLE = "SONIC COMPILATION"
$(PROGRAM): N64_ROM_REGIONFREE = true
# n64.mk only sets these for targets that end in .z64
$(PROGRAM): CC = $(N64_CC)
$(PROGRAM): CXX = $(N64_CXX)
$(PROGRAM): CFLAGS = -MMD $(N64_CFLAGS)
$(PROGRAM): ASFLAGS = -MMD $(N64_ASFLAGS)
$(PROGRAM): LDFLAGS = $(N64_LDFLAGS) $(KEEP:%=--undefined=%)

# ---------------------------------------------------------------- the games: 68000 code -> C -> overlays
GAMES = s1 s2 mbm
$(COMMON)/rom.bin: $(TOOLS)/getrom.py
	@$(PYTHON) $< "$(ROM)" $@
$(COMMON)/patched.bin: $(COMMON)/rom.bin $(TOOLS)/spindash.py $(TOOLS)/spindash.bin
	@$(PYTHON) $(TOOLS)/spindash.py $< $@
RECOMP = $(addprefix $(TOOLS)/,recomp.py games.py analyze.py emit.py m68k.py) $(wildcard $(TOOLS)/entries_*.txt $(TOOLS)/places_*.txt)
$(COMMON)/gen/%.stamp: $(COMMON)/patched.bin $(RECOMP)
	@echo "    [68K] $*"
	@$(PYTHON) $(TOOLS)/recomp.py $< $* $(COMMON)/gen
	@touch $@
define genrule
$(foreach n,0 1 2 3,$(COMMON)/gen/$(1)_code$(n).c) $(COMMON)/gen/$(1)_table.c: $(COMMON)/gen/$(1).stamp ;
endef
$(foreach g,$(GAMES),$(eval $(call genrule,$(g))))
$(COMMON)/gen/%.o: $(COMMON)/gen/%.c $(SRC)/m68k_rt.h
	@echo "    [CC] $<"
	$(N64_CC) $(GENFLAGS) -c -o $@ $<
$(COMMON)/hdr_%.o: $(LINK)/ovl_group.c $(SRC)/m68k_rt.h $(SRC)/n64/ovl.h
	$(N64_CC) $(GENFLAGS) -DGAME=$* -c -o $@ $<
genobjs = $(COMMON)/hdr_$(1).o $(foreach n,0 1 2 3,$(COMMON)/gen/$(1)_code$(n).o) $(COMMON)/gen/$(1)_table.o
define ovlrule
$(BUILD_DIR)/$(1).ovl: $(call genobjs,$(1)) $(BUILD_DIR)/soniccomp.elf $(LINK)/ovl.ld
	@echo "    [OVL] $$@"
	$(N64_LD) -G8 --just-symbols=$(BUILD_DIR)/soniccomp.elf -T $(LINK)/ovl.ld -Map=$(BUILD_DIR)/$(1).map -o $(BUILD_DIR)/$(1)_ovl.elf $(call genobjs,$(1))
	$(N64_OBJCOPY) -O binary -j .text $(BUILD_DIR)/$(1)_ovl.elf $$@
	@n=$$$$(wc -c < $$@); room=$$$$(awk '{print $$$$3 + 0}' $(COMMON)/gen/ovlsize.h); test $$$$n -le $$$$room || { echo "ERROR: $$@ has $$$$n bytes, more than ovlsize.h allows ($$$$room)"; rm $$@; false; }
endef
$(foreach g,$(GAMES),$(eval $(call ovlrule,$(g))))

# One game at a time is in the memory. How much room the largest one needs depends on the compiler.
$(COMMON)/gen/ovlsize.stamp: $(foreach g,$(GAMES),$(call genobjs,$(g)))
	@max=0; for f in $(foreach g,$(GAMES),"$(call genobjs,$(g))"); do \
		n=$$($(N64_SIZE) -A $$f | awk '$$1 ~ /^\.(text|rodata|data|sdata|lit4|lit8)/ {n += $$2 + 16} END {print n}'); \
		test $$n -gt $$max && max=$$n; done; \
	echo "#define OVL_SIZE $$(((max / 4096 + 2) * 4096))" > $@.new; \
	cmp -s $@.new $(COMMON)/gen/ovlsize.h || cp $@.new $(COMMON)/gen/ovlsize.h; mv $@.new $@
$(COMMON)/gen/ovlsize.h: $(COMMON)/gen/ovlsize.stamp ;
$(BUILD_DIR)/n64/main.o: $(COMMON)/gen/ovlsize.h

# ---------------------------------------------------------------- the ROM builder
# It makes the ROM out of the image of the cartridge, here as well as on other people's computers. What it brings along: the program for
# the console, and the translated games, encrypted with keys that are computed from the images. If the three single games are in the folder
# rom, too, it accepts these as well.
SINGLES ?= $(ROM)
$(call choice,singles,"$(SINGLES)"/*)
$(COMMON)/singles.stamp: $(COMMON)/singles.choice $(TOOLS)/getrom.py
	@$(PYTHON) $(TOOLS)/getrom.py --singles "$(SINGLES)" $(COMMON)
	@touch $@
$(BUILD_DIR)/sonicteam.sprite: $(ASSETS)/sonicteam.png
	@echo "    [SPRITE] $@"
	$(N64_MKSPRITE) -c 0 -f CI4 -o $(BUILD_DIR) $<
PAYLOAD = $(BUILD_DIR)/payload.bin
$(PAYLOAD): $(PROGRAM) $(GAMES:%=$(BUILD_DIR)/%.ovl) $(COMMON)/patched.bin $(BUILD_DIR)/sonicteam.sprite $(COMMON)/singles.stamp $(TOOLS)/mkpayload.py $(TOOLS)/delta.py
	@$(PYTHON) $(TOOLS)/mkpayload.py $(BUILD_DIR) $(COMMON) $@
MAKER = $(BUILD_DIR)/builder/n64builder
$(MAKER): $(PAYLOAD) $(wildcard $(BUILDER)/* $(BUILDER)/third_party/* $(SRC)/*.[ch] $(HOST)/render_soft.c)
	@echo "    [BUILDER] $@"
	$(MAKE) --no-print-directory $(if $(V),,-s) -C $(BUILDER) PAYLOAD=$(abspath $(PAYLOAD)) OUT=$(abspath $(@D))
builder: $(MAKER)
	@$(PYTHON) $(TOOLS)/getrom.py --missing "$(SINGLES)"
windows: $(PAYLOAD)
	@$(PYTHON) $(TOOLS)/getrom.py --missing "$(SINGLES)"
	$(MAKE) --no-print-directory $(if $(V),,-s) -C $(BUILDER) windows PAYLOAD=$(abspath $(PAYLOAD)) WINOUT=$(abspath build/windows)

# ---------------------------------------------------------------- the ROM, with your own music and pictures
$(call choice,assets,$(ASSETS)/*)$(call choice,music,$(MUSIC)/*)
tune = $(firstword $(filter-out %.loop,$(wildcard $(MUSIC)/$(1).*)))
sound = $(if $(call tune,$(1)),--$(2) $(call tune,$(1)))$(if $(wildcard $(MUSIC)/$(1).loop), --$(1)-loop "$(shell cat $(MUSIC)/$(1).loop)")
picture = $(if $(wildcard $(ASSETS)/$(1).png),--$(2) $(ASSETS)/$(1).png)
EXTRAS = $(call sound,title,title-music) $(call sound,menu,menu-music) $(call sound,accept,start-sound) $(call picture,n64logo,logo) $(call picture,controller,controller) \
	$(if $(SCRIPT),--add $(SCRIPT))
$(NAME).z64: $(MAKER) $(COMMON)/rom.bin $(COMMON)/assets.choice $(COMMON)/music.choice $(SCRIPT)
	@echo "    [ROM] $@"
	$(MAKER) $(COMMON)/rom.bin -o $@ $(EXTRAS) --quiet

-include $(wildcard $(BUILD_DIR)/*.d) $(wildcard $(BUILD_DIR)/n64/*.d)
.SECONDARY:
.DELETE_ON_ERROR:
endif

clean:
	rm -rf build soniccomp*.z64
distclean: clean
	rm -rf n64
.PHONY: all clean distclean builder windows
