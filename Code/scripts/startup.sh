#!/bin/bash
# Needs root.
[ "$(id -u)" = 0 ] || exec sudo bash "$0" "$@"

#disable network by default.
# Not on a Nebulae restart with the access point up: nebwifi would stay
# "active" with its radio off. Nebulae applies the Wi-Fi setting itself.
systemctl -q is-active nebwifi.service || rfkill block wifi

#sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw

NEB=/home/alarm/QB_Nebulae_V2
BIN=$NEB/Code/nebulae/build
# The boot animation (bootleds), once Nebulae is built.
leds() {
    pkill -1 -x bootleds
    [ -x $BIN/bootleds ] && $BIN/bootleds "$@" &
}

echo "enable i2c"
modprobe i2c-dev
echo "starting bootup LEDs"
leds booting

bash /home/alarm/QB_Nebulae_V2/Code/scripts/eeprom_update.sh

# Before anything that reads buttons or knobs.
echo "building nebulae (only if changed)"
if ! sh $NEB/Code/scripts/build_nebulae.sh check
then
    # The previous build shows the progress on the button LEDs when it can
    # (nebulae --building, no engine), else the compiling animation.
    BUILDER=
    if [ -f $BIN/.building_mode ] && [ -x $BIN/nebulae ]
    then
        pkill -1 -x bootleds
        $BIN/nebulae --building /tmp/nebulae_build_progress &
        BUILDER=$!
    else
        leds compiling pulse
    fi
    sh $NEB/Code/scripts/mountfs.sh rw
    sh $NEB/Code/scripts/build_nebulae.sh
    BUILT=$?
    sh $NEB/Code/scripts/mountfs.sh ro
    if [ -n "$BUILDER" ]
    then
        # It ends at "done", or after 3 s of red at "failed".
        for i in $(seq 50); do kill -0 $BUILDER 2>/dev/null || break; sleep 0.1; done
        kill $BUILDER 2>/dev/null
    fi
    # Failed with nothing to start: red LEDs (nebulae_leds.sh) and no restart
    # loop (exit 3). With a previous Nebulae, that one starts.
    if [ $BUILT -ne 0 ] && [ ! -x $BIN/nebulae ]
    then
        echo "nebulae build failed, nothing to start"
        touch /run/nebulae-fatal
        exit 3
    fi
    if [ $BUILT -ne 0 ] && [ -z "$BUILDER" ]
    then
        leds error pulse
        sleep 3
    fi
    leds booting
fi

echo "optimizing system."
sh /home/alarm/QB_Nebulae_V2/Code/scripts/sys_opt_lite.sh

echo "checking for firmware update"
sh /home/alarm/QB_Nebulae_V2/Code/scripts/update.sh

#echo "checking for reversion file"
#if [ -f /mnt/memory/revert_to_factory_firmware ]
#then
#    sh /home/alarm/revertfactoryfw.sh
#fi
# config.txt for the next boot, only when changed (/boot is FAT). /boot is
# automounted ~1.5 s later: never write into the empty mount point.
(
    for i in $(seq 200); do mountpoint -q /boot && [ -f /boot/cmdline.txt ] && break; sleep 0.1; done
    if [ -f /boot/cmdline.txt ] && [ -f /home/alarm/QB_Nebulae_V2/Code/localfiles/config.txt ] && ! cmp -s /home/alarm/QB_Nebulae_V2/Code/localfiles/config.txt /boot/config.txt
    then
        echo "updating /boot/config.txt for next boot up."
        bash -c "cat /home/alarm/QB_Nebulae_V2/Code/localfiles/config.txt > /boot/config.txt"
    fi
) &


# Codec inputs, after the card and alsa-restore are there.
(
    for i in $(seq 100); do [ -e /proc/asound/sndrpiproto ] && break; sleep 0.1; done
    for i in $(seq 50); do systemctl is-active --quiet alsa-restore.service && break; sleep 0.1; done
    sh /home/alarm/QB_Nebulae_V2/Code/scripts/enable_inputs.sh
) &

# jackd early for the boot instrument (jack line in bootinstr.txt), unless
# one runs already (nebulae.service restarted).
JACK_EARLY=$(sed -n 's/^jack,\([0-9]*-[0-9]*-[0-9]*\)$/\1/p' /home/alarm/QB_Nebulae_V2/Code/config/bootinstr.txt 2>/dev/null)
if [ -n "$JACK_EARLY" ] && ! pgrep -x jackd > /dev/null
then
    (
        for i in $(seq 100); do [ -e /proc/asound/sndrpiproto ] && break; sleep 0.1; done
        echo "starting jack@$JACK_EARLY early (boot instrument)"
        systemctl start "jack@$JACK_EARLY.service"
    ) &
fi

if ! cmp -s /home/alarm/QB_Nebulae_V2/Code/localfiles/environment /etc/environment
then
    sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw
    bash -c "cat /home/alarm/QB_Nebulae_V2/Code/localfiles/environment > /etc/environment"
    sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro
fi
export HOME=/root
set -a; . /etc/environment; set +a

# Until the kernel and udev have set up the boot's devices: after a reboot
# into another kernel the card and the knobs' SPI came a second after nebio
# and the engine looked for them. As late as this, it is mostly no wait.
SETTLE_START=$(date +%s%N)
udevadm settle --timeout=10
echo "devices settled after $(( ($(date +%s%N) - SETTLE_START) / 1000000 )) ms"

# Hardware test firmware (create_fw_update.sh --hwtest). exit 0: no restart.
if [ -f /home/alarm/QB_Nebulae_V2/Code/hwtest_mode ]
then
    echo "hardware test mode"
    HWLOG=/tmp/hwtest_log.txt
    if bash /home/alarm/QB_Nebulae_V2/Code/scripts/stick.sh mount
    then
        HWLOG=/mnt/memory/hwtest_log.txt
    fi
    # update.sh may just have installed libgpiod/liblo.
    leds compiling pulse
    sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw
    sh /home/alarm/QB_Nebulae_V2/Code/scripts/build_nebio.sh > /tmp/nebio_build.log 2>&1
    BUILD=$?
    sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro
    pkill -1 -x bootleds
    if [ $BUILD -ne 0 ]
    then
        echo "hardware test: nebio build failed"
        bash -c "{ echo '==== nebio build FAILED' \$(date); pkg-config --modversion libgpiod liblo; cat /tmp/nebio_build.log; } >> $HWLOG 2>&1"
        leds error
    else
        python3 /home/alarm/QB_Nebulae_V2/Code/python_test_that_needs_to_be_cpp/hwtest.py --headless --log $HWLOG
    fi
    sync
    exit 0
fi

#sudo systemctl start sclang.service

# Pitch encoder held at boot (GPIO22 = 0): calibration. Read here, so
# check_calibration only starts when it is needed.
if [ "$(gpioget -c gpiochip0 --bias=pull-up --numeric 22 2>/dev/null)" != 1 ]
then
    sh $NEB/Code/scripts/mountfs.sh rw
    $BIN/check_calibration
    sh $NEB/Code/scripts/mountfs.sh ro
fi

pkill -1 -x bootleds

echo "Running Nebulae"

# Log: journalctl -u nebulae.service -f (add -n 100 for the last 100 lines)
exec $BIN/nebulae
