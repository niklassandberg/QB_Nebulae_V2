#!/bin/sh
# Builds Nebulae (Code/nebulae: the programs nebulae, bootleds, check_calibration,
# with nebio from Code/nebio) into Code/nebulae/build; a stamp skips cmake when
# no .h, .cpp or CMake file changed.
# Needs: pacman -S cmake gcc libgpiod liblo alsa-lib
#   build_nebulae.sh         build unless up to date
#   build_nebulae.sh check   only test: exit 0 if up to date, 1 if a build is needed
#   NEB_INJECT=ON build_nebulae.sh   a test build (inject.h); any other run builds
#                            without it again, also the check at boot
# While building, PROGRESS holds make's percentage, then "done" or "failed"
# (nebulae --building shows it on the LEDs).

ROOT=/home/alarm/QB_Nebulae_V2
SRC=$ROOT/Code/nebulae
NEBIO=$ROOT/Code/nebio
BUILD=$SRC/build
STAMP=$BUILD/.src_stamp
PROGRESS=/tmp/nebulae_build_progress
RESULT=/tmp/nebulae_build_result
# The programs in BUILD can show a build (nebulae --building): written by a
# build of this script's version, which has that mode.
BUILDING_MODE=$BUILD/.building_mode

stamp() {
    # src has subdirectories: every file in it, and the list of their paths
    # (a moved file changes the build too).
    {
        find "$SRC/src" -type f | LC_ALL=C sort
        find "$SRC/src" -type f | LC_ALL=C sort | xargs cat
        cat "$SRC/CMakeLists.txt" "$NEBIO/CMakeLists.txt" "$NEBIO"/include/* "$NEBIO"/src/*
    } | md5sum
    pkg-config --modversion libgpiod liblo alsa 2>/dev/null
    echo "inject ${NEB_INJECT:-OFF}"
}

if [ -x "$BUILD/nebulae" ] && [ -x "$BUILD/bootleds" ] && [ -x "$BUILD/check_calibration" ] \
    && [ -f "$STAMP" ] && [ "$(stamp)" = "$(cat "$STAMP")" ]
then
    echo "nebulae up to date"
    exit 0
fi
[ "$1" = "check" ] && exit 1

rm -f "$STAMP" "$BUILDING_MODE" $RESULT
echo 0 > $PROGRESS
. "$ROOT/Code/scripts/ccache.sh"
{
    cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DNEB_TESTS=OFF -DNEB_INJECT=${NEB_INJECT:-OFF} $CCACHE_CMAKE \
        && cmake --build "$BUILD" -- -j3
    echo $? > $RESULT
} 2>&1 | while IFS= read -r line
do
    echo "$line"
    percent=$(echo "$line" | sed -n 's/^\[ *\([0-9]*\)%\].*/\1/p')
    [ -n "$percent" ] && echo "$percent" > $PROGRESS
done
if [ "$(cat $RESULT 2>/dev/null)" != 0 ]
then
    echo failed > $PROGRESS
    exit 1
fi
stamp > "$STAMP"
bash "$ROOT/Code/scripts/save_clock.sh"
touch "$BUILDING_MODE"
echo done > $PROGRESS
