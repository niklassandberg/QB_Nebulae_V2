// The Nebulae program (nebulae.py's last lines): the boot instrument, then
// the main loop until Csound ends without a reload.
#include "classlogger.h"
#include "fatal.h"
#include "nebulae.h"
#include "pihost.h"
#include "real_backends.h"

int main() {
    neb::fatal::enabled = true;
    neb::setNebioC(&neb::realNebioC());
    neb::nebmixer::setAsound(&neb::alsaAsound());
    neb::Logger log("Nebulae");
    try {
        neb::PiHost host;
        neb::Nebulae app(host);
        app.startBank(app.new_bank, app.new_instr);
        while (app.step()) {
        }
    } catch (const std::exception &e) {
        NLOG(log, neb::CRITICAL, "Unhandled error in main execution: %s", e.what());
        return 1;
    }
    return 0;
}
