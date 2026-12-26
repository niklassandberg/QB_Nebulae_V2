# Sourced by build_nebulae.sh and build_nebio.sh before they build.
#
# The Pi's clock is behind (no clock battery, no NTP offline), and files from
# a firmware update keep the PC's dates: a source dated after the Pi's now is
# newer than every object compiled now, so make would compile it on every
# build. Such sources get the Pi's time; objects dated after it go, so they
# are compiled once more instead of hiding a changed source.
CODE=/home/alarm/QB_Nebulae_V2/Code
find "$CODE/nebulae" "$CODE/nebio" -path '*/build' -prune -o -type f -newermt now -exec touch {} +
find "$CODE/nebulae/build" "$CODE/nebio/build" -name '*.o' -newermt now -delete 2>/dev/null
#
# ccache, when installed,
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
