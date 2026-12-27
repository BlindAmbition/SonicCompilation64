# How it works

## Game code

`tools/recomp.py` reads the 68000 programs out of the image of the cartridge and translates them to C ahead of time, nearly
14,000 functions; GCC turns those into native MIPS code. The 68000's registers live in MIPS registers, and its address space is mapped
with the TLB, so memory accesses need no translation of addresses in software. Each game is an overlay that is loaded when it starts. A small
interpreter covers the few instructions that run from RAM.

The files `tools/entries_*.txt` and `places_*.txt` help the translator: addresses of routines that are only reached through pointers, and
places where routines or data begin.

The programs are those of the 3-in-1 cartridge "Sonic Compilation". Its game select program is not used; the port has an own one. The only change to
the games is the Spin Dash in Sonic 1 (see below).

## Picture

`src/n64/render_rdp.c` rebuilds each picture of the Mega Drive's video chip with the RDP: scroll planes as textures, line scrolling,
sprites with the original limits per line, shadow and highlight, and the double resolution split screen of Sonic 2.

## Sound

The original Z80 sound programs run in an interpreter (`src/z80.c`) that skips their waiting loops. `src/snd.c` synthesises the YM2612 and the
PSG at 26.6 kHz.

At the beginning of each field, 40 ms of sound are waiting to be played, in case that a frame takes longer than usual (`LEVEL` in
`src/n64/main.c`). The console does not play exactly as many samples in a field as a frame of the games makes. So the chips' samples are taken a
little earlier or later in every frame, which cannot be heard, and silence is made longer or shorter when much more or less than that is waiting,
as after loading.

The tunes and effects of the opening and the menu are played by `src/pcm.c` straight from the cartridge: 8 bit samples with a 16 bit scale for
every 32 of them. They come out of the games: the ROM builder lets Sonic 2 play the effects, and Mean Bean Machine the tune that is used on the
cartridge's game select screen.

## Timing

Each frame of a game begins with a field of the television picture. The controllers are read just before that, by own requests that are
sent as late as possible, and the finished picture is shown with the next field that begins. A button takes 34 to 36 ms to have an effect on
the screen; on a Mega Drive it takes about 19 ms, because its video chip draws while the television shows the picture. If the console needs
more time than one field for all this, the frames begin a little earlier, only by as much as necessary; the port measures that all the time, so
it uses whatever speed the console has.

A frame needs 7 to 13 of the 16.7 ms available (emulated timing). If one ever takes too long, a picture is dropped, never game time.

L + R + Z shows three numbers at the bottom of the picture: the delay from reading the controllers to the picture, the time that the slowest of
the last frames took, and how many pictures were not ready in time since the display was switched on (loading counts, too). What the television or
a converter adds is not included.

## Opening, game select, controls and pause

* `src/n64/intro.c` runs before any game is loaded and draws with rdpq. The background is that of Sonic 2's options screen, and the name is set
  in the letters of its title cards. The background also drifts to the left, which it does not do in the game; `DRIFT` in `intro.c` sets the
  speed, 0 stops it. The line at the bottom is `CREDIT` in `builder/build.c`.
* `src/n64/gamemenu.c` is the game select screen, with pictures of the games' title screens.
* `builder/controls.c` draws the screen with the controls.
* `src/n64/pause.c` darkens the picture while a game is paused. It looks at the games' own variables for that. L + R + A only works while it does.

## Spin Dash

`tools/spindash.s` is a small 68000 program added to Sonic 1. Its pictures and its sound are taken from Sonic 2 when the image is patched
(`tools/spindash.py`). It also contains the changes to the camera: its lower edge moves down as fast as Sonic does (before: 2 pixels a frame),
while it moves the place where it is going to be decides whether Sonic has fallen out of the level (as in Sonic 3), and rolling brings the screen
back to its usual place (as in Sonic 2). And it repairs two cases in which a ball did not break an item box: if Sonic had just been pushing against
it, and uphill. The demos and the credits run without these changes.

## The ROM builder

It brings along a package of 1 MB (`tools/mkpayload.py`, `builder/payload.c`): the program for the console and the translated games. Everything that
was made from the games is encrypted with ChaCha20, and the keys are computed with SHA-256 from the complete ROMs. The games' pictures and sounds are not in
it, not even encrypted; the builder takes them out of the ROMs. For the sound effects and the pictures of the title screens it runs the games for a
moment (`builder/emu.c`).

For the three separate games the package holds the differences to the programs on the 3-in-1 cartridge, only 6 to 30 KB each.

## What has been tested

The tests below were done in the emulator [ares](https://ares-emu.net), set up as a console with 4 MB and with 8 MB, NTSC and PAL. The display
lists pass Libdragon's validator, which looks for mistakes that only show on the real graphics chip.

* Scripts played every act of Sonic 1 and 2 (at least 30 seconds each, with random input), every boss fight through to the next zone, all
  special stages, the endings, the two player modes, and all opponents and modes of Mean Bean Machine: over 500,000 frames. Video memory, sound
  memory and sound samples matched the test program for the PC throughout.
* About 30,000 pictures from these runs were compared pixel by pixel with those of a software renderer. They are identical, apart from the
  split screen, where two lines are blended into one.
* The test program for the PC in turn was checked against an independent 68000 interpreter and the emulator Genesis Plus GX.
* Sonic 1's demos and credits play exactly as before the Spin Dash was added. Spin Dashes were launched in both directions from some 800 places in
  all acts. Sonic dies at the lower edge only where the level really ends there. More Spin Dashes went against every item box of the game.
