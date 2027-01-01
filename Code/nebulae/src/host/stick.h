// The USB stick, found as the USB disk in the kernel's /sys/block: right from
// the start of the boot (udev's /dev/disk links come later), whatever its name
// (sdb1 after the stick dropped off the bus), and a look costs no process, so
// no stick costs nothing. The Pi only; Code/scripts/stick.sh is the same for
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
