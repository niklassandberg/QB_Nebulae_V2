# Sourced by build_nebulae.sh and build_nebio.sh. ccache, when installed,
# keeps compiled files outside the firmware folder: a firmware update
# replaces the build folders, so without it every update compiles all.
# ccache knows a file by its content (the Pi's clock is behind, so file
# times are no use) and gives back what did not change.
CCACHE_CMAKE=
if command -v ccache > /dev/null
then
    export CCACHE_DIR=/home/alarm/.ccache
    export CCACHE_MAXSIZE=500M
    CCACHE_CMAKE="-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
fi
