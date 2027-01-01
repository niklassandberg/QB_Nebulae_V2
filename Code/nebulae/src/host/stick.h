// The USB stick, found through udev's /dev/disk/by-id/usb-* links: udev keeps
// them right at every plug and unplug, so a look costs no process and no
// stick costs nothing. The name behind them changes (sdb1 after the stick
// dropped off the bus). The Pi only; Code/scripts/stick.sh is the same for
// the scripts.
#pragma once

#include <optional>
#include <string>

namespace neb::stick {

// The stick's first partition (or the disk without one); nullopt: no stick.
std::optional<std::string> Device();
// USB on when quiet mode switched it off (usb_power.sh on, which waits for a
// stick); the controller's state is read first, so this costs nothing when on.
void PowerOn();
// Mounted at aDir. A mount whose device is gone is cleared first. False: no
// stick, or the mount failed.
bool Mount(const std::string &aDir);
void Umount(const std::string &aDir);

}  // namespace neb::stick
