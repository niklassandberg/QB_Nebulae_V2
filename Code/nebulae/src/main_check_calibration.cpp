// check_calibration.py: check_calibration [force|only]
#include <string>

#include "calibration.h"
#include "real_backends.h"

int main(int argc, char **argv) {
    neb::SetNebioC(&neb::TheRealNebioC());
    neb::CheckCalibration(argc > 1 ? argv[1] : "");
    return 0;
}
