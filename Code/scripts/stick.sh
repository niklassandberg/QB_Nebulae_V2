#!/bin/bash
# The USB stick, found through udev whatever its name: after it drops off
# the bus it comes back as sdb1, and the dead sda can still be mounted.
#   stick.sh device                 its partition (/dev/sdX1); exit 1: no stick
#   stick.sh mount [--reset] [dir]  mount it at dir (/mnt/memory); a mount whose
#                                   device is gone is cleared first; --reset: no
#                                   stick, reset the USB controller once
#   stick.sh umount [dir]
# Needs root for mount and umount. USB must be on (usb_power.sh on).

SCRIPTS=$(dirname "$0")

# udev's links, kept right at every plug and unplug (host/stick.cpp reads the same).
device() {
    local link
    for link in /dev/disk/by-id/usb-*-part1 /dev/disk/by-id/usb-*; do
        [ -e "$link" ] || continue
        case "$link" in *-part[0-9]*) [ "${link%-part1}" = "$link" ] && continue ;; esac
        readlink -f "$link"
        return 0
    done
    return 1
}

case "$1" in
    device)
        device
        ;;
    mount)
        shift
        reset=""
        [ "$1" = --reset ] && { reset=1; shift; }
        dir="${1:-/mnt/memory}"
        dev=$(device)
        if [ -z "$dev" ] && [ -n "$reset" ]; then
            bash $SCRIPTS/usb_power.sh reset
            dev=$(device)
        fi
        src=$(findmnt -rno SOURCE "$dir")
        if [ -n "$src" ]; then
            [ "$src" = "$dev" ] && exit 0
            umount -l "$dir"
        fi
        [ -n "$dev" ] || exit 1
        mkdir -p "$dir"
        mount "$dev" "$dir"
        ;;
    umount)
        dir="${2:-/mnt/memory}"
        mountpoint -q "$dir" || exit 0
        umount "$dir" 2>/dev/null || umount -l "$dir"
        ;;
    *)
        echo "usage: stick.sh device | mount [--reset] [dir] | umount [dir]" >&2
        exit 2
        ;;
esac
