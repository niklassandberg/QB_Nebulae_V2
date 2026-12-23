// endtimer.py: milliseconds since it was made.
#pragma once

#include "nebio_api.h"

namespace neb {

class EndTimer {
public:
    long long end() const { return static_cast<long long>((clock().time() - start_) * 1000); }

private:
    double start_ = clock().time();
};

}  // namespace neb
