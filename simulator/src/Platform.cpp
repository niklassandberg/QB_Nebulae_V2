#include "Platform.h"

#include <cstdlib>

namespace sim::platform {

namespace {

// The newest match of pattern (a wildcard in the last folder name) under dir.
juce::File newest(const juce::File &dir, const juce::String &pattern, const juce::String &tail) {
    auto found = dir.findChildFiles(juce::File::findDirectories, false, pattern);
    found.sort();
    for (int i = found.size() - 1; i >= 0; --i)
        if (found[i].getChildFile(tail).existsAsFile()) return found[i].getChildFile(tail);
    return {};
}

[[maybe_unused]] juce::File first(std::initializer_list<juce::File> candidates) {
    for (auto &f : candidates)
        if (f.existsAsFile()) return f;
    return *candidates.begin();
}

}  // namespace

juce::File defaultSclang() {
#if JUCE_WINDOWS
    auto found = newest(juce::File("C:\Program Files"), "SuperCollider*", "sclang.exe");
    return found.existsAsFile() ? found : juce::File("C:\Program Files\SuperCollider\sclang.exe");
#elif JUCE_MAC
    return juce::File("/Applications/SuperCollider.app/Contents/MacOS/sclang");
#else
    return first({juce::File("/usr/bin/sclang"), juce::File("/usr/local/bin/sclang")});
#endif
}

juce::File defaultPd() {
#if JUCE_WINDOWS
    for (auto dir : {juce::File("C:\Program Files"), juce::File("D:\nebulae_work\tools")}) {
        auto found = newest(dir, "Pd*", "bin\pd.exe");
        if (found.existsAsFile()) return found;
    }
    return juce::File("C:\Program Files\Pd\bin\pd.exe");
#elif JUCE_MAC
    auto found = newest(juce::File("/Applications"), "Pd*.app", "Contents/Resources/bin/pd");
    return found.existsAsFile() ? found : juce::File("/Applications/Pd.app/Contents/Resources/bin/pd");
#else
    return first({juce::File("/usr/bin/pd"), juce::File("/usr/local/bin/pd")});
#endif
}

juce::File defaultCsound() {
#if JUCE_WINDOWS
    return first({juce::File("C:\Program Files\Csound6_x64\bin\csound64.dll"),
                  juce::File("C:\Program Files\Csound6\bin\csound64.dll")});
#elif JUCE_MAC
    return juce::File("/Library/Frameworks/CsoundLib64.framework/CsoundLib64");
#else
    return first({juce::File("/usr/lib/libcsound64.so.6.0"), juce::File("/usr/lib/x86_64-linux-gnu/libcsound64.so.6.0"),
                  juce::File("/usr/lib/aarch64-linux-gnu/libcsound64.so.6.0"), juce::File("/usr/local/lib/libcsound64.so")});
#endif
}

juce::File scUserExtensions() {
#if JUCE_WINDOWS
    return juce::File(juce::SystemStats::getEnvironmentVariable("LOCALAPPDATA", {})).getChildFile("SuperCollider/Extensions");
#elif JUCE_MAC
    return juce::File("~/Library/Application Support/SuperCollider/Extensions");
#else
    auto data = juce::SystemStats::getEnvironmentVariable("XDG_DATA_HOME", "~/.local/share");
    return juce::File(data).getChildFile("SuperCollider/Extensions");
#endif
}

void prepareSclang([[maybe_unused]] const juce::File &sclang) {
#if JUCE_WINDOWS
    auto dir = sclang.getParentDirectory().getFullPathName();
    auto path = juce::SystemStats::getEnvironmentVariable("PATH", {});
    if (!path.startsWith(dir)) _putenv_s("PATH", (dir + ";" + path).toRawUTF8());
#endif
}

std::vector<std::string> csoundAudioOptions() {
#if JUCE_WINDOWS
    // PortAudio loads every ASIO driver; one of them (MOTU here) stopped mouse
    // and keyboard input to the panel. MME and no MIDI load none.
    return {"-iadc", "-odac", "-+rtaudio=winmm", "-+rtmidi=null"};
#else
    return {"-iadc", "-odac"};
#endif
}

}  // namespace sim::platform

#if JUCE_WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <vector>
#elif !JUCE_MAC
#include <fstream>
#include <sstream>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace sim::platform {

namespace {

#if JUCE_WINDOWS
// The system's UDP tables, as netstat shows them: a bind cannot tell, Windows
// lets a second socket bind a port the first opened shareable (Pd does).
template <typename Table, typename Get>
bool inTable(Get get, int port) {
    ULONG size = 0;
    get(nullptr, &size, FALSE);
    std::vector<char> buffer(size);
    auto *table = reinterpret_cast<Table *>(buffer.data());
    if (get(table, &size, FALSE) != NO_ERROR) return false;
    for (DWORD i = 0; i < table->dwNumEntries; ++i)
        if (ntohs((u_short) table->table[i].dwLocalPort) == port) return true;
    return false;
}
#elif !JUCE_MAC
// /proc/net/udp: a row's local address ends in the port, as nebulae.py reads it.
bool inProcTable(const char *path, int port) {
    std::ifstream f(path);
    std::string line, sl, local;
    char suffix[8];
    std::snprintf(suffix, sizeof suffix, ":%04X", port);
    std::getline(f, line);
    while (std::getline(f, line)) {
        std::istringstream fields(line);
        if ((fields >> sl >> local) && local.size() >= 5 && local.compare(local.size() - 5, 5, suffix) == 0)
            return true;
    }
    return false;
}
#else
bool canBind(int family, int port) {
    int s = socket(family, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return true;
    bool ok;
    if (family == AF_INET6) {
        int one = 1;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof one);
        sockaddr_in6 a{};
        a.sin6_family = AF_INET6;
        a.sin6_port = htons((unsigned short) port);
        a.sin6_addr = in6addr_any;
        ok = bind(s, (sockaddr *) &a, sizeof a) == 0;
    } else {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((unsigned short) port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        ok = bind(s, (sockaddr *) &a, sizeof a) == 0;
    }
    close(s);
    return ok;
}
#endif

}  // namespace

bool udpPortBusy(int port) {
#if JUCE_WINDOWS
    return inTable<MIB_UDPTABLE>(GetUdpTable, port) || inTable<MIB_UDP6TABLE>(GetUdp6Table, port);
#elif !JUCE_MAC
    return inProcTable("/proc/net/udp", port) || inProcTable("/proc/net/udp6", port);
#else
    return !canBind(AF_INET, port) || !canBind(AF_INET6, port);
#endif
}

}  // namespace sim::platform
