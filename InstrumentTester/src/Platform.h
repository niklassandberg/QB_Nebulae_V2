// Where the engines live on Windows, macOS and Linux, and what differs in
// starting them.
#pragma once

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace sim::platform {

// The first installed one found, else the usual place (shown for editing).
juce::File defaultSclang();
juce::File defaultPd();
juce::File defaultCsound();  // the Csound 6 library (csound64.dll, CsoundLib64, libcsound64.so)

// SuperCollider's user Extensions folder (Platform.userExtensionDir).
juce::File scUserExtensions();

// Before starting sclang: on Windows it starts a bare "scsynth.exe" through
// cmd, which must find it on the PATH.
void prepareSclang(const juce::File &sclang);

// The engines' audio API here (Csound's -+rtaudio); empty: the default.
std::string AudioApi();

}  // namespace sim::platform

namespace sim::platform {

// True while another process has this UDP port (an engine listens there).
bool udpPortBusy(int port);

}  // namespace sim::platform
