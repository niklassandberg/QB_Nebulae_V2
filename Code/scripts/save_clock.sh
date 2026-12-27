#!/bin/bash
# Saves the clock for the next boot: systemd sets the clock to this file's
# time at boot, before any service (the Pi has no clock battery).
# timesyncd saves it every minute, but quiet mode stops timesyncd, and a
# power cut is no shutdown. Without it the clock went back to the last save,
# so objects built since were "in the future" and ccache.sh deleted them: a
# full build. 2 s ahead: an object written in the same second is not after it.
# Needs root; does nothing without the file (timesyncd creates it).
f=/var/lib/systemd/timesync/clock
[ -e $f ] && touch -d "@$(( $(date +%s) + 2 ))" $f 2>/dev/null
exit 0
