#include "gpiomem.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <fstream>
#include <iterator>

#include "log.h"

namespace nebio {

namespace {

// SoC from the device tree "compatible" list (NUL separated strings).
// Returns a description for supported SoCs, "" otherwise.
std::string SupportedBoard(std::string &aFound) {
    std::ifstream f("/proc/device-tree/compatible", std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    for (char &c : all)
        if (c == '\0') c = ' ';
    aFound = all;
    struct Soc {
        const char *compatible;
        const char *board;
    };
    // Same GPIO register layout on all of these.
    static const Soc kSupported[] = {
        {"brcm,bcm2711", "BCM2711 (Pi 4)"},
        {"brcm,bcm2837", "BCM2837 (Pi 3)"},
        {"brcm,bcm2710", "BCM2837 (Pi 3)"},
        {"brcm,bcm2836", "BCM2836 (Pi 2)"},
        {"brcm,bcm2709", "BCM2836 (Pi 2)"},
        {"brcm,bcm2835", "BCM2835 (Pi 1/Zero)"},
        {"brcm,bcm2708", "BCM2835 (Pi 1/Zero)"},
    };
    if (all.find("brcm,bcm2712") != std::string::npos) return "";  // Pi 5: RP1, different layout
    for (const Soc &s : kSupported)
        if (all.find(s.compatible) != std::string::npos) return s.board;
    return "";
}

}  // namespace

GpioMem &GpioMem::Instance() {
    static GpioMem *sMem = new GpioMem();  // never destroyed, see GpioChip
    return *sMem;
}

bool GpioMem::Open() {
    if (mRegs) return true;
    std::string compatible;
    mBoard = SupportedBoard(compatible);
    if (mBoard.empty()) {
        LogError("fast GPIO not supported on this board (compatible: %s)", compatible.c_str());
        return false;
    }
    int fd = ::open("/dev/gpiomem", O_RDWR | O_SYNC | O_CLOEXEC);
    if (fd < 0) {
        LogError("could not open /dev/gpiomem");
        return false;
    }
    void *p = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED) {
        LogError("could not map /dev/gpiomem");
        return false;
    }
    mRegs = static_cast<volatile uint32_t *>(p);
    LogInfo("fast GPIO available on %s", mBoard.c_str());
    return true;
}

int GpioMem::Function(unsigned aPin) const {
    if (!mRegs || aPin > 53) return -1;
    return static_cast<int>((mRegs[kFsel0 + aPin / 10] >> ((aPin % 10) * 3)) & 7);
}

void GpioMem::Write(uint32_t aSetMask, uint32_t aClearMask) {
    if (!mRegs) return;
    if (((aSetMask | aClearMask) & ~mWritable) != 0 && !mWarned) {
        mWarned = true;
        LogError("fast GPIO: write to pins outside the allowed mask ignored (0x%08x)",
                 static_cast<unsigned>((aSetMask | aClearMask) & ~mWritable));
    }
    aSetMask &= mWritable;
    aClearMask &= mWritable;
    if (aSetMask) mRegs[kSet0] = aSetMask;
    if (aClearMask) mRegs[kClr0] = aClearMask;
    __sync_synchronize();  // the write reaches the pin before any later read
}

}  // namespace nebio
