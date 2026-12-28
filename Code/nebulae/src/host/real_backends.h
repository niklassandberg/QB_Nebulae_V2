// The production backends (real_backends.cpp): nebio's C functions and
// libasound, for the programs that run on the Pi.
#pragma once

#include "host/nebio_api.h"
#include "host/nebmixer.h"

namespace neb {

NebioC &TheRealNebioC();
Asound &TheAlsaAsound();

}  // namespace neb
