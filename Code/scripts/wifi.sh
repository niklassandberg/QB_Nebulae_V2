#!/bin/bash
#   wifi.sh on|off
#   wifi.sh off web  Wi-Fi off, the web page (NebFile) stays on (web_server=on)
#   wifi.sh web on|off  the web page alone
#   wifi.sh driver   load the Wi-Fi driver
# On: the home network if wlan0-wifi is on the stick, else the access point;
# start_wifi.sh then starts the web page.

# The radio stays blocked until start_wifi.sh unblocks it.
driver() {
    [ -e /sys/class/net/wlan0 ] && return
    modprobe brcmfmac
    for i in $(seq 1 25); do [ -e /sys/class/net/wlan0 ] && break; sleep 0.2; done
    rfkill block wifi
}

wifi_on() {
    echo "wifi on"
    driver
    systemctl start nebwifi.service
}

# Also at start: the driver loads after startup.sh's rfkill block.
wifi_off() {
    echo "wifi off"
    [ "$1" = web ] || systemctl stop NebFile.service
    systemctl stop nebwifi.service
    netctl stop-all
    rfkill block wifi
    if [ "$1" = web ]; then web on; fi
}

web() {
    echo "web server $1"
    case "$1" in
        on) systemctl start NebFile.service ;;
        off) systemctl stop NebFile.service ;;
        *) echo "usage: $0 web on|off"; exit 2 ;;
    esac
}

case "$1" in
    on) wifi_on ;;
    off) wifi_off "$2" ;;
    web) web "$2" ;;
    driver) driver ;;
    *) echo "usage: $0 on|off [web]|web on|off|driver"; exit 2 ;;
esac
