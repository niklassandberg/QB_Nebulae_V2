#include "host/nebulaehost.h"

#include "util/textfile.h"

namespace neb {

bool NebulaeHost::WriteSystemFile(const std::string &aPath, const std::string &aText,
                                  std::string &aError) {
    std::string err;
    if (textfile::WriteAtomic(aPath, aText, err)) return true;
    aError = "cannot write " + aPath + ": " + err;
    return false;
}

}  // namespace neb
