#!/bin/sh
# Builds Nebulae (cpp_port: the programs nebulae, bootleds, check_calibration,
# with nebio from Code/nebio) into cpp_port/build; a stamp skips cmake when
# no .h, .cpp or CMake file changed.
# Needs: pacman -S cmake gcc libgpiod liblo alsa-lib
#   build_nebulae.sh         build unless up to date
#   build_nebulae.sh check   only test: exit 0 if up to date, 1 if a build is needed

ROOT=/home/alarm/QB_Nebulae_V2
SRC=$ROOT/cpp_port
NEBIO=$ROOT/Code/nebio
BUILD=$SRC/build
STAMP=$BUILD/.src_stamp

stamp() {
    cat "$SRC/CMakeLists.txt" "$SRC"/src/* "$NEBIO/CMakeLists.txt" "$NEBIO"/include/* "$NEBIO"/src/* | md5sum
    pkg-config --modversion libgpiod liblo alsa 2>/dev/null
}

if [ -x "$BUILD/nebulae" ] && [ -x "$BUILD/bootleds" ] && [ -x "$BUILD/check_calibration" ] \
    && [ -f "$STAMP" ] && [ "$(stamp)" = "$(cat "$STAMP")" ]
then
    echo "nebulae up to date"
    exit 0
fi
[ "$1" = "check" ] && exit 1

rm -f "$STAMP"
cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DNEB_TESTS=OFF \
    && cmake --build "$BUILD" -- -j3 || exit 1
stamp > "$STAMP"
