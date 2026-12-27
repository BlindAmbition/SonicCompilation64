# Work by others

The port's own code is under the [MIT licence](LICENSE). That does not cover the work by others listed here, and it gives nobody any rights to the
games, which belong to SEGA and are not part of this repository.

| What | Where | By | Licence |
|------|-------|----|---------|
| [Libdragon](https://github.com/DragonMinded/libdragon) | in every ROM and in the builder | DragonMinded and contributors | Unlicense (public domain) |
| [newlib](https://sourceware.org/newlib/), the C library of the Nintendo 64 toolchain | in every ROM and in the builder | Red Hat and others | several free licences, see [licenses/newlib.txt](licenses/newlib.txt) |
| libgcc, part of [GCC](https://gcc.gnu.org) | in every ROM and in the builder | Free Software Foundation | GPL 3 with the GCC Runtime Library Exception, which allows use in any program |
| [stb_image, stb_vorbis](https://github.com/nothings/stb) | `builder/third_party` | Sean Barrett and contributors | public domain or MIT, as you like |
| [dr_mp3, dr_flac](https://github.com/mackron/dr_libs) | `builder/third_party` | David Reid | public domain or MIT No Attribution, as you like |
| [font8x8](https://github.com/dhepper/font8x8) | `builder/font8x8.h` | Daniel Hepper | public domain |
| [MinGW-w64](https://www.mingw-w64.org) runtime | in the builder for Windows | the MinGW-w64 project | several free licences, see [licenses/MinGW-w64-runtime.txt](licenses/MinGW-w64-runtime.txt) |
| [Broadway Pixel C](https://fontstruct.com/fontstructions/show/2378084/broadway-pixel-c), a font | the letters in `assets/sonicteam.png` were drawn with it; the font itself is not included | its designer on FontStruct | [FontStruct's licence for it](https://fontstruct.com/fontstructions/license/2378084/broadway-pixel-c) |

The full texts of the small libraries' licences are at the end of their files. Neither Libdragon nor the toolchain is
part of this repository; `setup.sh` downloads them from their own pages.
