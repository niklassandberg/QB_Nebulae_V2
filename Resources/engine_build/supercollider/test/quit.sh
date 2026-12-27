#!/bin/bash
# scsynth with the own buffer must quit cleanly on /quit.
inst="${SC_INST:-$HOME/scbuf/install}"; export LD_LIBRARY_PATH="$inst/lib"
plugins="${SC_PLUGINS:-$inst/lib/SuperCollider/plugins}"
# Its own JACK server and port: Nebulae's JACK and scsynth are not touched.
export JACK_DEFAULT_SERVER="${JACK_DEFAULT_SERVER:-scbtest}"
port="${SCB_PORT:-57190}"
mkdir -p /tmp/scb
jackd -n "$JACK_DEFAULT_SERVER" ${JACKD_OPTS:---no-realtime} -d dummy -r 48000 -p 64 > /tmp/scb/jackd.log 2>&1 &
jack_pid=$!
sleep 1
for z in 0 512; do
    opt=""; [ $z -gt 0 ] && opt="-Z $z"
    "$inst/bin/scsynth" -u "$port" -i 1 -o 1 -U "$plugins" -z 64 $opt > /tmp/scb/quit.log 2>&1 &
    pid=$!
    sleep 2
    python3 -c "
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.sendto(b'/quit' + bytes(3) + b',' + bytes(3), ('127.0.0.1', $port))"
    wait $pid; code=$?
    echo "-Z $z: exit code $code; $(grep -c -i -e segmentation -e exception /tmp/scb/quit.log) crash lines; last: $(tail -1 /tmp/scb/quit.log)"
done
kill $jack_pid; wait $jack_pid 2>/dev/null
