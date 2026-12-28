// check_calibration [force|only]
#include <string>

#include "controls/calibration.h"
#include "host/real_backends.h"

int main(int argc, char **argv) {
    neb::SetNebioC(&neb::TheRealNebioC());
    neb::CheckCalibration(argc > 1 ? argv[1] : "");
    return 0;
}
