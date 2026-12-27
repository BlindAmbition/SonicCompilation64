# Sonic Compilation for the Nintendo 64 - By BlindAmbition

This is a source port of the recently released Sonic Compilation 1995 Source code and asset dump onto the Hidden Palace website (www.hiddenpalace.org). However, this repository does not retain those, instead it was used as an easy to port base to create a build environment that uses the existing singular games to recreate the 3 in 1 game.

Sonic the Hedgehog, Sonic the Hedgehog 2 and Dr. Robotnik's Mean Bean Machine in one ROM for the Nintendo 64, with a more polished looking start sequence and menu screen. and also includes the Spin Dash in Sonic 1.

**There are no ROMs, no music and no logo files in this repository.** You need your own copies of the games. The ROM builder turns them into a ROM for the Nintendo 64, on your own PC.

## Screenshots

| Title screen | Game select | Controls |
|:---:|:---:|:---:|
| ![Title screen: Sonic Compilation, Push Start](docs/title.png) | ![Game select screen with Sonic the Hedgehog 2 chosen](docs/game-select.png) | ![Controls of all three games on the Nintendo 64 controller](docs/controls.png) |

The ROM builder for Windows:

![The ROM builder](docs/builder.png)

## How to get the ROM ##

1. Download `SonicCompilationN64-Builder.exe` from the [releases](../../releases/latest). There is nothing to install.
2. Drop your ROMs onto the window: either the one of the 3-in-1 cartridge, or those of the three separate games.
3. Add your own music and pictures, if you like.
4. Press **Build the ROM**, and copy the result to your flash cartridge.

Windows may say that it does not know the publisher of the program, because the program is not signed: choose
*More info*, then *Run anyway*. The builder works on your PC alone and sends nothing over the internet.

On Linux, or to change something, [build it from the source](docs/building.md).

### Which ROMs are supported? ###

Names do not matter, and the files may be inside ZIP files. The versions do matter:

|                 | Game                                    | Size            | CRC-32     | SHA-1                                      |
|-----------------|-----------------------------------------|-----------------|------------|--------------------------------------------|
| **3 in 1**      | Sonic Compilation (Europe), MK-1190     | 3,145,728 bytes | `8c70b84e` | `109e6d7b31d00fbdb9d4ecb304d4ea19e96c8607` |
| **or all three** | Sonic the Hedgehog (USA, Europe)       | 524,288 bytes   | `f9394e97` | `6ddb7de1e17e7f6cdb88927bd906352030daa194` |
|                 | Sonic the Hedgehog 2 (World) (Rev A)    | 1,048,576 bytes | `7b905383` | `8bca5dcef1af3e00098666fd892dc1c2a76333f9` |
|                 | Dr. Robotnik's Mean Bean Machine (USA)  | 1,048,576 bytes | `c7ca517f` | `aa6b60103fa92bc95fcc824bf1675e411627c8d3` |

Both ways give exactly the same ROM.

### Extras

All of them are optional.

| Box                | Files                | What it does                                                       | Without it                              |
|--------------------|----------------------|--------------------------------------------------------------------|-----------------------------------------|
| Title screen music | MP3, WAV, OGG, FLAC  | plays on the title screen; you can set which part repeats          | a tune of Sonic 2 plays                 |
| Game select music  | MP3, WAV, OGG, FLAC  | plays on the game select screen                                    | the tune from the 3-in-1 cartridge plays |
| Start sound        | MP3, WAV, OGG, FLAC  | for Start on the title screen and for going back to the game select screen | no sound                        |
| Opening logo       | PNG, JPG, GIF, BMP   | slides in after the console was switched on                        | the opening begins with the next screen |
| Sonic Team screen  | PNG, JPG, GIF, BMP   | "Sonic Team presents"; a picture is included                       | can be left out                         |
| Controller picture | PNG, JPG, GIF, BMP   | on the screen that explains the controls                           | a simple drawing is shown               |

## Play conditions ##

It runs on original hardware with the original jumper pak (4 MB RAM); the Expansion Pak is not needed. NTSC and PAL consoles both show 60 frames a second (PAL consoles need a television that accepts 60 Hz, which practically all do). It has been played on an Analogue 3D
and tested in the Ares emulator (https://ares-emu.net). Other emulators need low level emulation of the RSP and the RDP.
The Mupen64Plus-Next core of RetroArch does not start it with its standard settings.

| Nintendo 64     | Mega Drive | Sonic 1 and 2 | Mean Bean Machine |
|-----------------|------------|---------------|-------------------|
| D-pad or stick  | D-pad      | move          | move              |
| B               | A          | jump          | turn right        |
| A               | B          | jump          | turn left         |
| any C button, Z | C          | jump          | turn right        |
| Start           | Start      | pause         | pause             |
| L + R + A while paused |     | game select   | game select       |
| L + R + Z       |            | delay display on/off | delay display on/off |

* On the game select screen, **left and right** choose a game, **A** starts it, and **Start** shows the controls.
* To go back there from a game, pause it first, then press **L + R + A**.
* **Spin Dash in Sonic 1:** hold down to duck, press a jump button (more presses give more speed), let go of down.
* The second controller works for the two player modes of Sonic 2 and Mean Bean Machine.

### What is different from the originals

* The opening, the game select screen and the pause screen are new.
* Sonic 1 has the Spin Dash of Sonic 2, and its camera keeps up with him. (It was not made for such speeds.) Holding down scrolls the screen after half a second instead of at once.
* In Sonic 1, a rolling Sonic also breaks item boxes when he starts right in front of them or rolls up a slope.
* The two player split screen of Sonic 2 blends two lines of the Megadrive's double resolution picture into one, so there is no flicker, but small text is a little less sharp.

## For programmers

* [Building from the source](docs/building.md)
* [How it works](docs/how-it-works.md): the translation of the 68000 programs to C, the picture, the sound, the timing

## Credits

* **BlindAmbition**: port, builder, and the "Sonic Team presents" screen, drawn with the font *Broadway Pixel C* - https://fontstruct.com/fontstructions/show/2378084/broadway-pixel-c
* **[Libdragon](https://github.com/DragonMinded/libdragon)** by DragonMinded and its contributors, the library that this port is built on
* Small libraries by Sean Barrett (stb), David Reid (dr_libs) and Daniel Hepper (font8x8), and the MinGW-w64 project's runtime for the Windows program. Their licences are in [THIRD-PARTY.md](THIRD-PARTY.md).

Sonic the Hedgehog and Dr. Robotnik's Mean Bean Machine are the property of SEGA, Nintendo 64 is a trademark of Nintendo. This is a free fan project that is not affiliated with either company. Please do not ask for ROMs, and do not upload any: neither the original ones nor those that the builder makes.
