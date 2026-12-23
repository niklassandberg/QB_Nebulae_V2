// pdconvert.py: Nebulae sends to Pd as OSC on UDP port 3000. A patch written
// for the old TCP link ([netreceive 3000]) gets a converted copy next to it:
//   [netreceive -u -b 3000] -> [oscparse] -> [list trim] -> what it fed before
// ("/start 0.5" arrives as "start 0.5", as before). The original is never
// changed, and no other network object is touched.
#pragma once

#include <optional>
#include <string>

namespace neb::pdconvert {

constexpr int PORT = 3000;

// The patch text for OSC, nullopt when it needs nothing; PyError ValueError
// saying why it cannot be converted.
std::optional<std::string> convert(const std::string &text);
std::string copyPath(const std::string &path);
// The patch Pd should open: the original, or its OSC copy (written when
// missing or older). In the same folder, as the patch's samples and
// abstractions are found relative to it.
std::string forNebulae(const std::string &path);

}  // namespace neb::pdconvert
