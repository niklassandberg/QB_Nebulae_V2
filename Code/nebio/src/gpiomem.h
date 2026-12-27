// GPIO registers through /dev/gpiomem, for the fast input path; libgpiod
// still owns the lines. Pi 1-4 only (Pi 5 has GPIO on the RP1). Pin
// functions are never written; only pins in the writable mask are set.
#pragma once

#include <cstdint>
#include <string>

namespace nebio {

class GpioMem {
public:
    static GpioMem &Instance();

    // Checks the SoC and maps the GPIO registers. Idempotent. false (and
    // LastError) if the board is not supported or /dev/gpiomem is missing.
    bool Open();
    bool Ok() const { return mRegs != nullptr; }
    const std::string &Board() const { return mBoard; }

    // Function of a pin from GPFSEL: 0 = input, 1 = output, 2-7 = alt. -1 on error.
    int Function(unsigned aPin) const;

    // GPLEV0: levels of pins 0-31.
    uint32_t Levels() const { return mRegs[kLev0]; }

    // Only pins in this mask can ever be written (set once, by Inputs).
    void SetWritable(uint32_t aMask) { mWritable = aMask; }
    // Sets the pins in aSetMask high and those in aClearMask low. Pins outside
    // the writable mask are ignored (and logged once).
    void Write(uint32_t aSetMask, uint32_t aClearMask);

private:
    GpioMem() = default;
    static constexpr int kFsel0 = 0;   // GPFSEL0, word index
    static constexpr int kSet0 = 7;    // GPSET0  (0x1c)
    static constexpr int kClr0 = 10;   // GPCLR0  (0x28)
    static constexpr int kLev0 = 13;   // GPLEV0  (0x34)

    volatile uint32_t *mRegs = nullptr;
    uint32_t mWritable = 0;
    bool mWarned = false;
    std::string mBoard;
};

}  // namespace nebio
