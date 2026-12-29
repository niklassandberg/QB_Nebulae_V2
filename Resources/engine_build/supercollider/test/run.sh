#!/bin/bash
# Runs scbuftest against the patched scsynth on a JACK dummy server (WSL).
#   run.sh            all cases
# Logs: /tmp/scb/*.log
here="$(cd "$(dirname "$0")" && pwd)"
inst="${SC_INST:-$HOME/scbuf/install}"
export LD_LIBRARY_PATH="$inst/lib"
scsynth="$inst/bin/scsynth"
plugins="${SC_PLUGINS:-$inst/lib/SuperCollider/plugins}"
# Its own JACK server and port: Nebulae's JACK and scsynth are not touched.
export JACK_DEFAULT_SERVER="${JACK_DEFAULT_SERVER:-scbtest}" SCB_PORT="${SCB_PORT:-57190}"
defs=/tmp/scb/defs
test="/tmp/scb/scbuftest"
mkdir -p /tmp/scb "$defs"

g++ -O2 -std=c++17 -o "$test" "$here/scbuftest.cpp" -ljack -lpthread || exit 1
[ -f "$defs/fftspike.scsyndef" ] || SCB_DEFS="$defs" timeout 120 "$inst/bin/sclang" "$here/defs.scd" > /tmp/scb/sclang.log 2>&1
[ -f "$defs/fftspike.scsyndef" ] || { echo "no synth defs, see /tmp/scb/sclang.log"; exit 1; }

stop_all() {
    [ -n "$sc_pid" ] && kill "$sc_pid" 2>/dev/null && wait "$sc_pid" 2>/dev/null
    [ -n "$jack_pid" ] && kill "$jack_pid" 2>/dev/null && wait "$jack_pid" 2>/dev/null
    sc_pid= jack_pid=
}

# case <name> <jack period> <scsynth options...>
start() {
    stop_all
    jackd -n "$JACK_DEFAULT_SERVER" ${JACKD_OPTS:---no-realtime} -d dummy -r 48000 -p "$1" > /tmp/scb/jackd.log 2>&1 &
    jack_pid=$!
    sleep 1
    shift
    "$scsynth" -u "$SCB_PORT" -i 1 -o 1 -m 524288 -U "$plugins" "$@" > /tmp/scb/scsynth.log 2>&1 &
    sc_pid=$!
    for i in $(seq 1 50); do grep -q "server ready" /tmp/scb/scsynth.log 2>/dev/null && break; sleep 0.1; done
    grep -E "own buffer|block size|ready" /tmp/scb/scsynth.log | sed 's/^/    scsynth: /'
}

run() {
    echo "== $1"
    shift
    "$test" "$@" | sed 's/^/    /'
}

if [ -z "$SPIKE_ONLY" ]; then
start 64 -z 64
run "no -Z, JACK 64, block 64: latency 0 expected" latency "$defs"
run "no -Z: on time" timing "$defs"

start 64 -z 64 -Z 64
run "-Z 64 = JACK's period: no own buffer, latency 0" latency "$defs"

start 64 -z 64 -Z 512
run "-Z 512, JACK 64, block 64: latency 1024 expected" latency "$defs"
run "-Z 512: still on time" timing "$defs"

start 64 -z 256 -Z 1024
run "-Z 1024, block 256 > JACK 64: latency 2048 expected" latency "$defs"
run "-Z 1024, block 256: on time" timing "$defs"

echo "== JACK's period changed to 128 while -Z 512 runs: latency 1024 expected"
start 64 -z 64 -Z 512
jack_bufsize 128 > /dev/null 2>&1; sleep 1
grep -E "own buffer" /tmp/scb/scsynth.log | tail -1 | sed 's/^/    scsynth: /'
"$test" latency "$defs" | sed 's/^/    /'

echo "== -Z while running (/cmd nebOwnBuffer), JACK 64, block 64: latency 2 * -Z expected"
start 64 -z 64 -Z 512
for z in 256 1024 512; do
    run "-Z $z while running" ownbuffer "$defs" "$z"
    grep -E "own buffer now" /tmp/scb/scsynth.log | tail -1 | sed 's/^/    scsynth: /'
    run "-Z $z: latency $((2 * z)) expected" latency "$defs"
done
run "-Z 100 (not a multiple of 64): no /done expected" ownbuffer "$defs" 100
run "-Z 64 (= JACK's period, needs a restart): no /done expected" ownbuffer "$defs" 64
grep -E "needs a restart" /tmp/scb/scsynth.log | sed 's/^/    scsynth: /'
run "after the refused ones: still 1024 expected" latency "$defs"

echo "== -Z while running with a block larger than JACK's period (-z 256, JACK 64)"
start 64 -z 256 -Z 1024
run "-Z 512 while running" ownbuffer "$defs" 512
run "-Z 512, -z 256: latency 1024 expected" latency "$defs"
run "-Z 2048 while running" ownbuffer "$defs" 2048
run "-Z 2048, -z 256: latency 4096 expected" latency "$defs"

echo "== timed bundles after -Z changed while running (512 -> 256)"
start 64 -z 64 -Z 512
run "-Z 256 while running" ownbuffer "$defs" 256
run "-Z 256 (changed): still on time" timing "$defs"

echo "== JACK's period changed to 128 after -Z changed while running (512 -> 1024): latency 2048 expected"
start 64 -z 64 -Z 512
run "-Z 1024 while running" ownbuffer "$defs" 1024
jack_bufsize 128 > /dev/null 2>&1; sleep 1
grep -E "own buffer of" /tmp/scb/scsynth.log | tail -1 | sed 's/^/    scsynth: /'
run "after the period change: latency 2048 expected" latency "$defs"
fi

for n in ${SPIKE_SYNTHS:-50 150 400}; do
    start 64 -z 64
    run "spike, no own buffer: $n synths" spike "$defs" "$n" 6
    for z in ${SPIKE_Z:-2048}; do
    start 64 -z 64 -Z $z
    run "spike, own buffer $z: $n synths" spike "$defs" "$n" 6
    grep "too small" /tmp/scb/scsynth.log | tail -1 | sed 's/^/    scsynth: /'
    done
done

stop_all
