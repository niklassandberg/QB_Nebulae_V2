#!/bin/bash
# neb::JackBuffer (Programs/common/neb_jack_buffer.h) on a JACK server without
# a sound card (jackd -d dummy): proxy and spikeprog with and without -z/-Z;
# the delay of a click through them, JACK's xruns, late chunks. Nebulae's JACK
# is not touched (own server). Needs jack2, jack-example-tools, liblo, g++.
#   sudo env JACKD_OPTS="-R -P 70" bash run.sh      real time, as on the Nebulae
# Logs: /tmp/progb/*.log
here="$(cd "$(dirname "$0")" && pwd)"
programs="$here/../.."
export JACK_DEFAULT_SERVER="${JACK_DEFAULT_SERVER:-progbtest}"
dir=/tmp/progb
mkdir -p $dir
g++ -O2 -std=c++17 -o $dir/measure "$programs/../Resources/engine_build/puredata/test/pdbuftest.cpp" -ljack -lpthread \
    || exit 1
g++ -O2 -std=c++17 -I"$here/.." -o $dir/spikeprog "$here/spikeprog.cc" -ljack -lpthread || exit 1
cmake -S "$programs/Proxy/source" -B $dir/proxy-build -DCMAKE_BUILD_TYPE=Release > /dev/null &&
    cmake --build $dir/proxy-build -j3 > $dir/proxy-build.log 2>&1 || { echo "proxy does not build"; exit 1; }

stop_all() {
    [ -n "$prog_pid" ] && kill "$prog_pid" 2>/dev/null && wait "$prog_pid" 2>/dev/null
    [ -n "$jack_pid" ] && kill "$jack_pid" 2>/dev/null && wait "$jack_pid" 2>/dev/null
    prog_pid= jack_pid=
}
trap stop_all EXIT

start_jack() {
    jackd -n "$JACK_DEFAULT_SERVER" ${JACKD_OPTS:---no-realtime} -d dummy -r 48000 -p "$1" > $dir/jackd.log 2>&1 &
    jack_pid=$!
    jack_wait -s "$JACK_DEFAULT_SERVER" -w -t 10 > /dev/null 2>&1
}

# report <title>: the measurement and the program's own lines.
report() {
    echo "== $1"
    $dir/measure "${CASE_SECONDS:-5}" "$client" | sed 's/^/    /'
    kill "$prog_pid" 2>/dev/null && wait "$prog_pid" 2>/dev/null
    prog_pid=
    grep -E "own buffer|no own|at most|-Z" $dir/prog.log | sort | uniq -c | sed 's/^/    prog:/'
}

# run <title> <JACK period> <proxy|spikeprog> <arguments...>
run() {
    local title=$1 period=$2 prog=$3
    shift 3
    stop_all
    start_jack "$period" || { echo "== $title: no jackd"; return; }
    if [ "$prog" = proxy ]; then
        client=proxy
        $dir/proxy-build/proxy --port 3099 "$@" > $dir/prog.log 2>&1 &
    else
        client=spikeprog
        $dir/spikeprog "$@" > $dir/prog.log 2>&1 &
    fi
    prog_pid=$!
    report "$title (JACK $period, $prog $*)"
}

run "proxy in JACK's callback" 64 proxy
run "proxy, own buffer 512: 1024 frames" 64 proxy -Z 512
run "proxy at JACK 32, -Z 256 -z 64: 512 frames" 32 proxy -Z 256 -z 64
run "-Z 96 not a multiple of 64: no own buffer" 64 proxy -Z 96
run "a 2 ms spike every 200 ms in JACK's callback at JACK 32: xruns" 32 spikeprog
run "the same with -Z 256 (5.3 ms): none" 32 spikeprog -Z 256
run "the same with -Z 64 (1.3 ms, less than the spike): late chunks" 32 spikeprog -Z 64
run "-z 16 -Z 256: process() gets at most 16 frames" 32 spikeprog -z 16 -Z 256 --spike-ms 0

# JACK's period changes while -Z 512 runs: the buffer starts again, same delay.
stop_all
start_jack 64
client=proxy
$dir/proxy-build/proxy --port 3099 -Z 512 > $dir/prog.log 2>&1 &
prog_pid=$!
sleep 2
jack_bufsize -s "$JACK_DEFAULT_SERVER" 128 > /dev/null 2>&1 || jack_bufsize 128 > /dev/null 2>&1
sleep 1
report "JACK 64 -> 128 while proxy -Z 512 runs: 1024 frames"
