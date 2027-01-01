#!/bin/bash
# The USB stick, found as the USB disk whatever its name: after it drops off
# the bus it comes back as sdb1, and the dead sda can still be mounted.
#   stick.sh device                 its partition (/dev/sdX1); exit 1: no stick
#   stick.sh mount [--reset] [dir]  mount it at dir (/mnt/memory); a mount whose
#                                   device is gone is cleared first; --reset: no
#                                   stick, reset the USB controller once
#   stick.sh umount [dir]
# Needs root for mount and umount. USB must be on (usb_power.sh on).

SCRIPTS=$(dirname "$0")

# The kernel's /sys/block, right from the first moment of the boot (udev's
# /dev/disk links come later: update.sh runs before them); host/stick.cpp
# reads the same.
device() {
    local disk name
    for disk in /sys/block/sd*; do
        case "$(readlink -f "$disk")" in */usb*) ;; *) continue ;; esac
        name=${disk##*/}
        if [ -b "/dev/${name}1" ]; then echo "/dev/${name}1"; else echo "/dev/$name"; fi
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
