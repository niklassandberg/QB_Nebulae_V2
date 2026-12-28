#!/bin/bash
# The load test of live mode's engines, as root on the Pi (make_load.py writes
# the instruments into /tmp/zload first):
#   engine_load.sh install           z_load.* onto the stick and into the banks' folders
#   engine_load.sh load <bank> <instr>  Nebulae starts it (restart), waits until loaded
#   engine_load.sh cpu <process> [s]    CPU per thread over s seconds (default 10)
#   engine_load.sh idle <sc|pd|cs>...   engines idle beside Nebulae's (until "stopidle")
#   engine_load.sh stopidle
#   engine_load.sh xruns <seconds>      JACK's xruns during that time, per client
#   engine_load.sh remove            z_load.* off the stick and out of the folders
Q=/home/alarm/QB_Nebulae_V2/Code
D=/tmp/zload
I=$Q/config/bootinstr.txt
FILES="z_load.instr:instr z_load.scd:sc z_load.pd:pd"

stick() {
    mount /dev/sda1 /mnt/memory 2>/dev/null || mount /dev/sdb1 /mnt/memory || return 1
    "$@"
    sync
    umount /mnt/memory
}

copy_all() {
    for f in $FILES; do
        cp -p $D/${f%%:*} /mnt/memory/
        cp -p $D/${f%%:*} /home/alarm/${f##*:}/
        chown alarm:alarm /home/alarm/${f##*:}/${f%%:*}
    done
}

remove_all() {
    for f in $FILES; do rm -f /mnt/memory/${f%%:*} /home/alarm/${f##*:}/${f%%:*}; done
}

# The threads' CPU in percent of one core over $2 seconds, from /proc.
cpu() {
    local pid=$(pgrep -x "$1" | head -1) s=${2:-10} hz=$(getconf CLK_TCK)
    [ -z "$pid" ] && { echo "no $1"; return; }
    declare -A before
    for t in /proc/$pid/task/*; do
        read -r -a st < $t/stat
        before[${t##*/}]=$((st[13] + st[14]))
    done
    sleep $s
    for t in /proc/$pid/task/*; do
        local tid=${t##*/}
        read -r -a st < $t/stat
        local used=$((st[13] + st[14] - ${before[$tid]:-0}))
        local prio=$(ps -L -o tid=,rtprio= -p $pid | awk -v t=$tid '$1 == t {print $2}')
        echo "$((used * 100 / (hz * s))) % tid $tid rtprio $prio"
    done | sort -rn | head -4 | sed "s/^/  $1: /"
}

case "$1" in
    install) stick copy_all && echo installed ;;
    remove) stick remove_all && echo removed ;;
    load)
        since=$(date '+%Y-%m-%d %H:%M:%S')
        systemctl stop nebulae
        printf 'bank,%s\ninstr,%s\n' "$2" "$3" > $I
        systemctl start nebulae
        for i in $(seq 1 60); do
            journalctl -u nebulae --since "$since" --no-pager | grep -q "Stopping loading LED" && break
            sleep 1
        done
        sleep 5
        journalctl -u nebulae --since "$since" --no-pager |
            grep -E "Csound through|own buffer|-audiobuf|real-time priority|ERROR|Could not" | cut -c40-170 ;;
    cpu) cpu "$2" "$3" ;;
    idle)
        shift
        mkdir -p $D/idle
        printf '#N canvas 0 50 450 300 12;\n' > $D/idle/empty.pd
        printf '%s\n' '<CsoundSynthesizer>' '<CsOptions>' \
            '-+rtaudio=jack -iadc:system:capture_ -odac:system:playback_ -+jack_client=csidle -b512 -B2048 --realtime -d -m0' \
            '</CsOptions>' '<CsInstruments>' 'sr = 48000' 'ksmps = 64' 'nchnls = 2' '0dbfs = 1' \
            '</CsInstruments>' '<CsScore>' 'f 0 36000' '</CsScore>' '</CsoundSynthesizer>' > $D/idle/empty.csd
        export SC_JACK_DEFAULT_INPUTS=system SC_JACK_DEFAULT_OUTPUTS=system
        for e in "$@"; do
            case $e in
                sc) setsid scsynth -u 57190 -i 2 -o 2 -z 64 -Z 512 -R 0 -l 1 > $D/idle/sc.log 2>&1 < /dev/null & ;;
                pd) setsid pd -jack -rt -nogui -noprefs -audiobuf 11 $D/idle/empty.pd > $D/idle/pd.log 2>&1 < /dev/null & ;;
                cs) setsid csound $D/idle/empty.csd > $D/idle/cs.log 2>&1 < /dev/null & ;;
            esac
        done
        sleep 8
        echo "JACK clients: $(jack_lsp | sed 's/:.*//' | sort -u | tr '\n' ' ')" ;;
    stopidle)
        pkill -f "scsynth -u 57190"; pkill -f "noprefs -audiobuf 11"; pkill -f "idle/empty.csd"
        sleep 1
        pkill -9 -f "scsynth -u 57190"; pkill -9 -f "noprefs -audiobuf 11"; pkill -9 -f "idle/empty.csd"
        echo idle engines stopped ;;
    xruns)
        since=$(date '+%Y-%m-%d %H:%M:%S')
        sleep "$2"
        n=$(journalctl -u 'jack@*' --since "$since" --no-pager | grep -ci xrun)
        echo "xruns in $2 s: $n"
        journalctl -u 'jack@*' --since "$since" --no-pager | grep -i xrun |
            grep -oE "client( =)? [A-Za-z ]+(was|finished)" | sort | uniq -c | sed 's/^/  /' ;;
esac
