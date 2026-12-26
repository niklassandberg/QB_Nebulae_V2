#!/bin/bash
# Builds the Nebulae Instrument Tester. Windows: in the "MSYS2 UCRT64"
# terminal; Linux and macOS: any shell. Needs cmake, ninja, a C++17 compiler
# and git; CMake downloads JUCE on the first build (a few minutes).
#   bash InstrumentTester/build.sh          into InstrumentTester/build
#   bash InstrumentTester/build.sh <dir>    into another build folder
# Close the tester first: Windows does not let a running program be replaced.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
BUILD=${1:-$HERE/build}
[ -f "$BUILD/CMakeCache.txt" ] || cmake -S "$HERE" -B "$BUILD" -G Ninja
cmake --build "$BUILD"
echo "Built: $(find "$BUILD/InstrumentTester_artefacts" -maxdepth 3 \( -name '*.exe' -o -name '*.app' -o -type f -perm -u+x \) | head -1)"
