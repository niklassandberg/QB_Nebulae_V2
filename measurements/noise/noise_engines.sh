#!/bin/bash
# Noise, CPU and xruns of idle engines side by side on one JACK (for live
# mode: are engines kept running for quick switching free?). Root, over ssh,
# with a cable from the output to the input:
#   noise_engines.sh [seconds per case] [case numbers...]   default 10, cases 1-8
#   noise_engines.sh 10 1 7 1 7 1 7                          repeats, alternating
# Everything that makes noise is off as in noise_test.sh (SPIN=shell: with its
# spinner), JACK runs as live mode starts it (32-3-48000), each engine is
# started on its own as Nebulae starts it; afterwards noise_test.sh stop puts
# everything back. Results: /tmp/noise_engines.txt (and the noise lines in
# /tmp/noise_measure.txt); KEEP_DIR=<dir>: the recordings too.

CODE=/home/alarm/QB_Nebulae_V2/Code
# The tools next to this one (measurements/noise, copied to the Pi).
HERE="$(cd "$(dirname "$0")" && pwd)"
SECONDS_PER_CASE=${1:-10}
shift
CASES="${*:-1 2 3 4 5 6 7 8}"
JACK=jack@32-3-48000.service
OUT=/tmp/noise_engines.txt
DIR=/tmp/noise_engines
MEASURE=$HERE/noise_measure.py
mkdir -p $DIR
: > $OUT

printf '#N canvas 0 0 450 300 12;\n' > $DIR/empty.pd

# Csound as Nebulae runs it through JACK (CsoundOnJack), without instruments.
cat > $DIR/empty.csd <<'EOF'
<CsoundSynthesizer>
<CsOptions>
-+rtaudio=jack -iadc:system:capture_ -odac:system:playback_ -+jack_client=csound -b64 -B512 --realtime -d -m0
</CsOptions>
<CsInstruments>
sr = 48000
ksmps = 64
nchnls = 2
0dbfs = 1
instr 1
endin
</CsInstruments>
<CsScore>
f 0 36000
</CsScore>
</CsoundSynthesizer>
EOF

# The CPU load of noise_test.sh's cpu step (8 voices, muted), through JACK.
cat > $DIR/load.csd <<'EOF'
<CsoundSynthesizer>
<CsOptions>
-+rtaudio=jack -iadc:system:capture_ -odac:system:playback_ -+jack_client=csound -b64 -B512 --realtime -d -m0
</CsOptions>
<CsInstruments>
sr = 48000
ksmps = 64
nchnls = 2
0dbfs = 1
gaload init 0
instr 1
  a1 vco2 0.1, 80 + p4 * 7
  a2 moogladder a1, 1500 + p4 * 20, 0.4
  gaload = gaload + a2
endin
instr 2
  outs gaload * 0, gaload * 0
  gaload = 0
endin
instr 3
  icnt = 0
  loop:
  schedule 1 + (icnt + 1) / 1000, 0, -1, icnt
  loop_lt icnt, 1, 8, loop
endin
</CsInstruments>
<CsScore>
i 2 0 36000
i 3 0 0
</CsScore>
</CsoundSynthesizer>
EOF

export SC_JACK_DEFAULT_INPUTS=system SC_JACK_DEFAULT_OUTPUTS=system
scsynth_idle() { scsynth -u 57190 -i 2 -o 2 -z 64 "$@" -R 0 -l 1 > $DIR/scsynth.log 2>&1 & }
pd_idle() { pd -jack -rt -nogui -noprefs -audiobuf 3 "$@" $DIR/empty.pd > $DIR/pd.log 2>&1 & }
csound_run() { csound "$1" > $DIR/csound.log 2>&1 & }
stop_engines() {
    pkill -x scsynth; pkill -x pd; pkill -x csound
    sleep 1
    pkill -9 -x scsynth; pkill -9 -x pd; pkill -9 -x csound
}

# case <label> <commands...>: starts them, waits, measures noise + CPU + xruns.
run_case() {
    local label=$1
    shift
    stop_engines
    for cmd in "$@"; do eval "$cmd"; done
    sleep 4
    local since
    since=$(date '+%Y-%m-%d %H:%M:%S')
    sh $HERE/../cpustat/cpustat.sh -d "$SECONDS_PER_CASE" -i 1 -l "$label" -o $DIR > /dev/null 2>&1 &
    local cpu=$!
    local noise
    # KEEP_DIR=<dir>: the recordings stay there, case<n>_<time>.wav.
    noise=$(NOISE_JACK=1 NOISE_KEEP=${KEEP_DIR:+$KEEP_DIR/case${label%% *}_$(date +%H%M%S).wav} \
        python3 $MEASURE "$SECONDS_PER_CASE" "$label")
    wait $cpu
    local xruns
    xruns=$(journalctl -u $JACK --since "$since" --no-pager | grep -ci xrun)
    {
        echo "$noise"
        echo "  xruns: $xruns"
        echo "  cpu:"
        grep -E "^(program|scsynth|pd |csound|jackd|total Pi|whole Pi)" "$(ls -t $DIR/cpustat_*.txt | head -1)" \
            | sed 's/^/    /'
    } | tee -a $OUT
}

# Everything that makes noise off, as noise_test.sh does it (Nebulae, sclang,
# LEDs, USB, Wi-Fi/BT, services, journal; SPIN=shell: its spinner), then JACK
# instead of its silence player.
bash $HERE/noise_test.sh start silence ${SPIN:+spin=$SPIN} > $DIR/noise_test.log 2>&1
pkill -x aplay
for i in $(seq 1 25); do
    grep -q closed /proc/asound/card0/pcm0p/sub0/status 2>/dev/null && break
    sleep 0.2
done
stop_engines
systemctl start $JACK
jack_wait -w -t 10 > /dev/null 2>&1 || { echo "JACK did not start"; bash $HERE/noise_test.sh stop; exit 1; }

# A case number given more than once runs that often, in the given order.
for n in $CASES; do
    case $n in
        1) run_case "1 JACK only" ;;
        2) run_case "2 + scsynth idle" "scsynth_idle" ;;
        3) run_case "3 + scsynth idle -Z 128" "scsynth_idle -Z 128" ;;
        4) run_case "4 + Pd idle, DSP off" "pd_idle" ;;
        5) run_case "5 + Pd idle, DSP on" "pd_idle -send 'pd dsp 1'" ;;
        6) run_case "6 + Csound, empty orchestra" "csound_run $DIR/empty.csd" ;;
        7) run_case "7 all idle: scsynth -Z 128, Pd DSP off, Csound empty" \
               "scsynth_idle -Z 128" "pd_idle" "csound_run $DIR/empty.csd" ;;
        8) run_case "8 one engine computing: Csound, 8 muted voices" "csound_run $DIR/load.csd" ;;
    esac
done

stop_engines
systemctl stop $JACK
# Everything back; sclang and Nebulae start (Nebulae applies its settings).
bash $HERE/noise_test.sh stop > /dev/null 2>&1
echo "done: $OUT"
