// Milliseconds since it was made.
#pragma once

#include "host/nebio_api.h"

namespace neb {

class EndTimer {
public:
    long long End() const { return static_cast<long long>((TheClock().Time() - mStart) * 1000); }

private:
    double mStart = TheClock().Time();
};

}  // namespace neb
