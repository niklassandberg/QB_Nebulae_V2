// endtimer.py: milliseconds since it was made.
#pragma once

#include "nebio_api.h"

namespace neb {

class EndTimer {
public:
    long long End() const { return static_cast<long long>((TheClock().time() - mStart) * 1000); }

private:
    double mStart = TheClock().time();
};

}  // namespace neb
