# PC test program: the translated games as a command (needs clang)
#   make                the image of the cartridge is in ../rom, or ROM=file
#   ./s3host patched.bin -n FRAMES [-i script] [-s frame,frame,...] [-e every] [-o folder] [-w sound.wav] [-seed N] [-hash]
ROM ?= ../rom
CC = clang
PYTHON ?= python3
CFLAGS = -O1 -g -std=gnu17 -w -DALL_ENTRIES -DYMLOG -I../src -Igen
GAMES = s1 s2 mbm
GEN = $(foreach g,$(GAMES),$(foreach n,0 1 2 3,$(g)_code$(n)) $(g)_table)
OBJ = $(GEN:%=obj/%.o) $(addprefix obj/,m68k_rt.o machine.o vdp.o z80.o snd.o sndq.o render_soft.o check.o host_main.o banks.o)
all: s3host cycles.bin
s3host: $(OBJ)
	$(CC) -o $@ $(OBJ) -lm
rom.bin: ../tools/getrom.py
	$(PYTHON) ../tools/getrom.py "$(ROM)" $@
patched.bin: rom.bin ../tools/spindash.py ../tools/spindash.bin
	$(PYTHON) ../tools/spindash.py $< $@
gen/%.stamp: patched.bin $(wildcard ../tools/*.py) $(wildcard ../tools/*.txt)
	$(PYTHON) ../tools/recomp.py patched.bin $* gen
	@touch $@
define rule
$(foreach n,0 1 2 3,gen/$(1)_code$(n).c) gen/$(1)_table.c gen/$(1)_loops.inc: gen/$(1).stamp ;
endef
$(foreach g,$(GAMES),$(eval $(call rule,$(g))))
obj/%.o: gen/%.c ../src/m68k_rt.h ; @mkdir -p obj; $(CC) $(CFLAGS) -c -o $@ $<
obj/%.o: ../src/%.c $(wildcard ../src/*.h) ; @mkdir -p obj; $(CC) $(CFLAGS) -O2 -c -o $@ $<
obj/check.o: ../src/n64/check.c $(wildcard ../src/*.h) ; @mkdir -p obj; $(CC) $(CFLAGS) -O2 -c -o $@ $<
obj/banks.o: banks.c $(GAMES:%=gen/%_loops.inc) ; @mkdir -p obj; $(CC) $(CFLAGS) -O2 -c -o $@ $<
obj/%.o: %.c $(wildcard ../src/*.h) ; @mkdir -p obj; $(CC) $(CFLAGS) -O2 -c -o $@ $<
cycles.bin:
	$(PYTHON) ../tools/mkcycles.py $@
clean:
	rm -rf obj gen s3host rom.bin patched.bin cycles.bin
.PHONY: all clean
.SECONDARY:
