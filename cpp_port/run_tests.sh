#!/bin/bash
# Builds the port and runs every test: C++ unit and thread tests, and every
# scenario against its expected trace in tests/expected/ (recorded from the
# Python originals before they were removed). Needs g++/cmake.
#   ./run_tests.sh [build-dir]
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="${1:-$HERE/build}"

cmake -S "$HERE" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo > /dev/null
cmake --build "$BUILD" -j"$(nproc)"
(cd "$BUILD" && ctest --output-on-failure)
