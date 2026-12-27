#!/usr/bin/env bash
# setup.sh : installs what is needed to build the ROM into the folder "n64" beside this file: the GCC for the Nintendo 64
# and Libdragon. Nothing else on the computer is changed, and no administrator rights are needed.
# For Linux, and for WSL2 on Windows.
#
#   bash setup.sh                downloads the compiler package and the source of Libdragon from GitHub
#   bash setup.sh PACKAGE.deb    uses a compiler package that was downloaded before
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

# The version of Libdragon that the port was made with. Its compiler package is always the latest one; the port was built with
# GCC 14.4 and with GCC 16.2, the package's version in September 2026.
COMMIT=${LIBDRAGON_COMMIT:-e356bf3f56f7afbf7e5246329562f145965cfdfc}
SOURCE=${LIBDRAGON_SOURCE:-https://github.com/DragonMinded/libdragon.git}
PACKAGES=https://github.com/DragonMinded/libdragon/releases/download/toolchain-continuous-prerelease

say() { printf '\n== %s\n' "$*"; }
stop() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

[ "$(uname -s)" = Linux ] || stop "this script is for Linux. On Windows, please use it inside WSL2 (see docs/building.md)."
case "$PWD" in *[[:space:]]*) stop "the path of this folder contains a space, and make cannot cope with that. Please move the folder." ;; esac
case "$(uname -m)" in
	x86_64) package=gcc-toolchain-mips64-x86_64.deb ;;
	aarch64) package=gcc-toolchain-mips64-arm64.deb ;;
	*) stop "there is no ready compiler package for this processor ($(uname -m)). Libdragon's wiki explains how to build one." ;;
esac
missing=()
for t in cc c++ make git python3 ar tar awk; do command -v "$t" >/dev/null || missing+=("$t"); done
[ $# -gt 0 ] || command -v curl >/dev/null || command -v wget >/dev/null || missing+=(curl)
[ ${#missing[@]} -eq 0 ] || stop "these programs are missing: ${missing[*]}
  Debian, Ubuntu, WSL2:  sudo apt install build-essential git python3 curl
  Fedora:                sudo dnf install gcc gcc-c++ make binutils git python3 curl
  Arch Linux:            sudo pacman -S base-devel git python curl"

export N64_INST=$PWD/n64
gcc=$N64_INST/bin/mips64-elf-gcc
work=$N64_INST/setup
mkdir -p "$work"

# ------------------------------------------------------------ the compiler
if [ $# -gt 0 ] || ! "$gcc" --version >/dev/null 2>&1; then
	deb=${1:-$work/$package}
	if [ $# -eq 0 ] && [ ! -f "$deb" ]; then
		say "Downloading the compiler: $package"
		if command -v curl >/dev/null; then curl -fL --retry 3 -o "$deb.part" "$PACKAGES/$package"; else wget -O "$deb.part" "$PACKAGES/$package"; fi ||
			stop "the download did not work. The package can also be downloaded in a browser, from
  https://github.com/DragonMinded/libdragon/releases/tag/toolchain-continuous-prerelease
and used like this:  bash setup.sh $package"
		mv "$deb.part" "$deb"
	fi
	[ -f "$deb" ] || stop "$deb was not found"
	say "Unpacking the compiler"
	data=$(ar t "$deb" 2>/dev/null | grep '^data\.tar' || true)
	case "$data" in
		*.gz) z=-z ;; *.xz) z=-J ;; *.zst) z=--zstd ;; *.bz2) z=-j ;; data.tar) z= ;;
		*) stop "$deb is not a package of Debian's kind (.deb)" ;;
	esac
	new=$(mktemp -d "$work/unpack.XXXXXX")
	ar p "$deb" "$data" | tar -x $z -f - -C "$new"
	found=$(find "$new" -path '*/bin/mips64-elf-gcc' | head -n 1)
	[ -n "$found" ] || stop "there is no compiler for the Nintendo 64 in $deb"
	cp -a "${found%/bin/mips64-elf-gcc}/." "$N64_INST/"
	rm -rf "$new"
fi
echo 'int main(void) { return 0; }' | "$gcc" -march=vr4300 -mabi=o64 -x c -c -o "$work/test.o" - || stop "the compiler does not run on this computer"
"$gcc" --version | head -n 1

# ------------------------------------------------------------ Libdragon
src=$work/libdragon
if [ "$(git -C "$src" rev-parse HEAD 2>/dev/null || true)" != "$COMMIT" ]; then
	say "Downloading Libdragon"
	rm -rf "$src"
	git init -q "$src"
	git -C "$src" fetch -q --depth 1 "$SOURCE" "$COMMIT" || stop "Libdragon could not be downloaded from $SOURCE"
	git -C "$src" -c advice.detachedHead=false checkout -q FETCH_HEAD
fi
say "Building Libdragon and its tools"
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)
{
	make -C "$src" install-mk &&
	make -C "$src" -j"$jobs" libdragon tools &&
	make -C "$src" install tools-install
} >"$work/libdragon.log" 2>&1 || { tail -n 30 "$work/libdragon.log" >&2; stop "Libdragon could not be built. The whole output is in $work/libdragon.log"; }

say "Done. Now put the image of your cartridge into the folder \"rom\" and type: make -j$jobs"
