#!/bin/bash
# Pd's audio modes on a JACK server without a sound card (jackd -d dummy):
# per case Pd plays a patch adc~ -> dac~, pdbuftest sends clicks through it
# and reports Pd's own delay and JACK's xruns. Nebulae's JACK and Pd are not
# touched (own server). Needs jack2, jack-example-tools, pd, g++.
#   sudo bash run.sh                    all cases
#   JACKD_OPTS="-R -P 70" sudo -E ...   real time, as on the Nebulae
# Logs: /tmp/pdb/*.log
here="$(cd "$(dirname "$0")" && pwd)"
export JACK_DEFAULT_SERVER="${JACK_DEFAULT_SERVER:-pdbtest}"
dir=/tmp/pdb
mkdir -p $dir
g++ -O2 -std=c++17 -o $dir/pdbuftest "$here/pdbuftest.cpp" -ljack -lpthread || exit 1
printf '#N canvas 0 0 450 300 12;\n#X obj 20 20 adc~ 1;\n#X obj 20 60 dac~ 1;\n#X connect 0 0 1 0;\n' \
    > $dir/thru.pd

stop_all() {
    [ -n "$pd_pid" ] && kill "$pd_pid" 2>/dev/null && wait "$pd_pid" 2>/dev/null
    [ -n "$jack_pid" ] && kill "$jack_pid" 2>/dev/null && wait "$jack_pid" 2>/dev/null
    pd_pid= jack_pid=
}
trap stop_all EXIT

# run <title> <JACK period> <Pd audio options...>
run() {
    local title=$1 period=$2
    shift 2
    stop_all
    jackd -n "$JACK_DEFAULT_SERVER" ${JACKD_OPTS:---no-realtime} -d dummy -r 48000 -p "$period" \
        > $dir/jackd.log 2>&1 &
    jack_pid=$!
    jack_wait -s "$JACK_DEFAULT_SERVER" -w -t 10 > /dev/null 2>&1 || { echo "== $title: no jackd"; return; }
    pd -jack -nogui -noprefs -rt "$@" -send "pd dsp 1" $dir/thru.pd > $dir/pd.log 2>&1 &
    pd_pid=$!
    echo "== $title (JACK $period, pd $*)"
    $dir/pdbuftest "${CASE_SECONDS:-5}" | sed 's/^/    /'
    kill -0 "$pd_pid" 2>/dev/null || echo "    Pd has exited"
    grep -iE "warning|error|jack:" $dir/pd.log | sort | uniq -c | head -3 | sed 's/^/    pd:/'
}

run "Nebulae at JACK 64 and more: callback, no own delay" 64 -callback
run "callback at JACK 32: silent (Pd cuts the period to whole 64 blocks)" 32 -callback
run "Nebulae's automatic buffer at JACK 32" 32 -audiobuf 3
run "2 ms at JACK 32: a ring of one block (96 frames, rounded down to 64)" 32 -audiobuf 2
run "1 ms at JACK 32: a ring below one block (48 frames: raised to the period, 32)" 32 -audiobuf 1
run "an instrument's -audiobuf 10 at JACK 32" 32 -audiobuf 10
run "own buffer at JACK 64" 64 -audiobuf 3
run "1 ms at JACK 128: a ring of JACK's period (128)" 128 -audiobuf 1
run "4 ms at JACK 128" 128 -audiobuf 4
