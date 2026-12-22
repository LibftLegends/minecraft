#!/bin/sh
# Checks that this machine can build ft_minecraft and says what is missing.
#
# usage: scripts/doctor.sh
set -u

failures=0
os=$(uname -s)

say()
{
	printf '%s\n' "$*"
}

ok()
{
	say "  ok       $1"
}

missing()
{
	say "  MISSING  $1"
	say "           $2"
	failures=$((failures + 1))
}

have()
{
	command -v "$1" >/dev/null 2>&1
}

# Whether a library can be linked with the C++ compiler.
can_link()
{
	printf 'int main(void){return 0;}\n' \
		| g++ -x c++ - "$@" -o /dev/null >/dev/null 2>&1
}

say "ft_minecraft build check on $os"
case "$os" in
	Linux)
		hint_compiler="sudo apt install build-essential   (Fedora: sudo dnf install gcc-c++ make)"
		hint_libs="sudo apt install pkg-config libx11-dev libxext-dev libxi-dev libgl1-mesa-dev libasound2-dev zlib1g-dev libfreetype-dev   (Fedora: libX11-devel libXext-devel libXi-devel mesa-libGL-devel alsa-lib-devel zlib-devel freetype-devel)"
		;;
	Darwin)
		hint_compiler="xcode-select --install"
		hint_libs="brew install pkg-config freetype"
		;;
	MINGW*|MSYS*|CYGWIN*)
		hint_compiler="pacman -S mingw-w64-x86_64-gcc make   (MSYS2 MinGW 64-bit shell)"
		hint_libs="pacman -S mingw-w64-x86_64-pkgconf mingw-w64-x86_64-freetype mingw-w64-x86_64-zlib"
		;;
	*)
		say "  unknown system: building is only supported on Linux, macOS and Windows (MSYS2)"
		exit 1
		;;
esac

if have g++; then
	ok "g++ $(g++ -dumpversion 2>/dev/null)"
	if printf 'int main(){}\n' | g++ -std=c++17 -x c++ - -o /dev/null >/dev/null 2>&1; then
		ok "C++17"
	else
		missing "C++17 support" "$hint_compiler"
	fi
else
	missing "g++" "$hint_compiler"
fi
if have make; then
	ok "make $(make --version 2>/dev/null | head -n 1)"
else
	missing "make" "$hint_compiler"
fi
if have git; then
	ok "git"
else
	missing "git" "install git"
fi
if [ -f Libft/Makefile ]; then
	ok "Libft submodule present"
else
	missing "Libft submodule" "git submodule update --init --recursive   (or: make submodule_init)"
fi
if have pkg-config && pkg-config --exists freetype2 2>/dev/null; then
	ok "FreeType $(pkg-config --modversion freetype2)"
elif [ -d .deps/freetype ]; then
	ok "FreeType (local copy in .deps)"
else
	say "  optional FreeType not found: the interface falls back to the bitmap font"
	say "           $hint_libs   or run scripts/install_freetype.sh"
fi
if can_link -lz; then
	ok "zlib"
else
	missing "zlib" "$hint_libs"
fi
case "$os" in
	Linux)
		can_link -lX11 && ok "X11" || missing "libX11" "$hint_libs"
		can_link -lXext && ok "Xext" || missing "libXext" "$hint_libs"
		can_link -lXi && ok "Xi" || missing "libXi" "$hint_libs"
		can_link -lGL && ok "OpenGL (libGL)" || missing "libGL" "$hint_libs"
		can_link -lasound && ok "ALSA (sound)" \
			|| say "  optional ALSA not found: the game links without sound output ($hint_libs)"
		;;
	Darwin)
		if xcode-select -p >/dev/null 2>&1; then
			ok "Xcode command line tools"
		else
			missing "Xcode command line tools" "$hint_compiler"
		fi
		;;
	MINGW*|MSYS*|CYGWIN*)
		if [ -x "/c/Program Files/Git/bin/bash.exe" ]; then
			ok "Git for Windows bash (the Makefile's shell)"
		else
			missing "C:/Program Files/Git/bin/bash.exe" "install Git for Windows"
		fi
		;;
esac
if [ "$failures" -eq 0 ]; then
	say "Ready: run make"
	exit 0
fi
say "$failures thing(s) to fix before make will work."
exit 1
