// adc.h - MCP3208 over spidev.
#pragma once

#include <cstdint>
#include <string>

namespace nebio {

class Mcp3208 {
public:
    ~Mcp3208();
    bool Open(const std::string &aDevice, uint32_t aSpeedHz);
    void Close();
    bool Ok() const { return mFd >= 0; }
    // Channels to read (bit n = channel n). Unread channels keep the value
    // codes[] already holds. Default: all 8.
    void SetChannelMask(uint8_t aMask) { mMask = aMask; }
    // Reads the masked channels in one ioctl. Returns false on error.
    bool ReadAll(uint16_t aCodes[8]);

private:
    int mFd = -1;
    uint32_t mSpeedHz = 1000000;
    uint8_t mMask = 0xFF;
};

}  // namespace nebio
