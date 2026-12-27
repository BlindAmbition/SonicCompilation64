# Building from the source

If you only want to play, take the ready ROM builder from the [releases](../../../releases/latest). This page is for people who want
to change something.

## What you need

* **Linux** on a PC (x86-64 or ARM64), or **Windows 10/11 with WSL2**. To install WSL2, open PowerShell as administrator, type
  `wsl --install`, and restart the PC. After that, all commands below go into the Ubuntu window. Work in your home folder there (`cd ~`)
  and not below `/mnt/c`, which is very slow.
* A few standard programs:

      sudo apt install build-essential git python3 curl          # Debian, Ubuntu, WSL2
      sudo dnf install gcc gcc-c++ make binutils git python3 curl    # Fedora

* An image of the cartridge **Sonic Compilation (Europe), MK-1190**. The three separate games are not enough here: the port is made from the
  programs as they are on that cartridge. [rom/README.md](../rom/README.md) has the checksums.

## The ROM

    bash setup.sh                  # once: GCC for the Nintendo 64 and Libdragon, into the folder n64
    cp /path/to/your/rom.md rom/   # the name does not matter
    make -j4

The result is `soniccomp.z64`; the first time, this takes a few minutes. `setup.sh` needs no administrator rights and changes nothing outside this folder; `make distclean`
removes everything again. If you already have Libdragon, you can skip it and set `N64_INST` to the folder where it is installed.

Libdragon still changes a lot. `setup.sh` takes the version that this port was made with, commit `e356bf3f` of its trunk. Other versions may
work or not. The compiler can be GCC 14 or 16.

The last step of the build is the ROM builder itself, which takes sounds and pictures out of the games and puts everything together.

### Your own music and pictures

They go into the folders `music` and `assets`; the texts in there tell what each file is for. The build works without any of them.

### If the memory gets short

A console without the Expansion Pak has only about 23 KB to spare, and nothing at run time would tell you that this is too little:
the picture would just break. That is why the build checks it and stops. `make EXPANSION_PAK=1` builds the ROM anyway, but then it needs the
Expansion Pak.

## The ROM builder

    sudo apt install gcc-mingw-w64-x86-64     # the compiler for Windows programs
    make windows                              # build/windows/SonicCompilationN64-Builder.exe

    make builder                              # the same as a command for Linux: build/release/builder/n64builder
    build/release/builder/n64builder ROM [ROM ROM] -o OUT.z64

With the image of the 3-in-1 cartridge alone, the builder accepts just that one. If the three separate games are in the folder `rom` as
well, it accepts these, too. The ROM is the same in both cases, byte by byte, and the same as `soniccomp.z64` if it gets the same music
and pictures.

## What to publish, and what not

* The ROM builder is meant for the releases page. It contains the translated programs of the games, but encrypted; the keys are computed from
  the ROMs, so nothing of them can be read without the ROMs.
* **Never** publish ROMs, neither the original ones nor any `.z64`, and nothing else from the folder `build`. All of that contains the
  games. `.gitignore` keeps these files out of Git.

## Tests

`host/` builds the translated games as a program for the PC that plays scripted input and writes pictures, sound and checksums. It needs the
compiler clang:

    cd host && make
    ./s3host patched.bin -n 2400 -i scripts/spindash.txt -s 2040,2140 -o /tmp

In the main folder, `make FLAVOR=profile` builds a ROM that prints timings to the debug channel, and
`make FLAVOR=test SCRIPT=script.bin` one that plays a script and checks its own pictures. `tools/mkscript.py` makes `script.bin`; the
line `1 K 8` in a script checks every eighth picture.

## Where things are

| Folder           | Contents                                                                                     |
|------------------|----------------------------------------------------------------------------------------------|
| `src`            | the machine: 68000 run time, video chip, sound chips, Z80                                    |
| `src/n64`        | everything that is only for the Nintendo 64: main program, picture, opening, game select, pause screen |
| `tools`          | the translator from 68000 code to C (`recomp.py`), the Spin Dash, the maker of the builder's package |
| `builder`        | the ROM builder: it recognises the ROMs, draws the screens, converts music, and writes the result. Its window is in `builder/win` |
| `host`           | the test program for the PC                                                                  |
| `rom`, `assets`, `music` | your files                                                                           |
