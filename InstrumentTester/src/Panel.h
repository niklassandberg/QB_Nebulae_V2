// The Nebulae front panel and the instrument tester's settings: instrument file,
// audio folder (the USB stick), sclang.exe and pd.exe, and a log.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

#include "NebulaeThread.h"
#include "SimNebio.h"

namespace sim {

class Panel : public juce::Component, private juce::Timer {
public:
    Panel(juce::File repoDir, juce::File dataDir);

    // --load <instrument> --audio <folder> --pot <name>=<0..1> (any order, --pot repeated).
    void applyArguments(const juce::StringArray &args);
    ~Panel() override;

    void paint(juce::Graphics &g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent &e) override;
    // z x c v b: the buttons record, file, source, reset, freeze, held while
    // the key is.
    bool keyPressed(const juce::KeyPress &key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;

private:
    class Knob;
    class Encoder;
    class Button;
    class Gate;

    void timerCallback() override;
    void addLog(const juce::String &line);
    void choose(juce::TextEditor &field, bool folder, const juce::String &pattern);
    void loadInstrument();
    void saveSettings();
    juce::Rectangle<int> usbSlot() const;

    SimNebio nebio_;
    std::unique_ptr<juce::PropertiesFile> settings_;
    std::unique_ptr<NebulaeThread> nebulae_;
    std::unique_ptr<juce::FileChooser> chooser_;

    juce::OwnedArray<Knob> knobs_;
    juce::OwnedArray<Encoder> encoders_;
    juce::OwnedArray<Button> buttons_;
    juce::OwnedArray<Gate> gates_;
    std::array<bool, 5> keyDown_{};
    bool focusSet_ = false;

    juce::Label instrumentLabel_{{}, "Instrument"}, audioLabel_{{}, "Audio files"}, sclangLabel_{{}, "sclang"},
        pdLabel_{{}, "Pd"}, csoundLabel_{{}, "Csound"};
    juce::TextEditor instrument_, audio_, sclang_, pd_, csound_;
    juce::TextButton instrumentBrowse_{"..."}, audioBrowse_{"..."}, sclangBrowse_{"..."}, pdBrowse_{"..."},
        csoundBrowse_{"..."};
    juce::Label extraBufferLabel_{{}, "Extra buffer"};
    juce::ComboBox extraBuffer_;
    juce::TextButton load_{"Load"}, stop_{"Stop"};
    juce::Label status_;
    juce::TextEditor log_;

    juce::File logFile_;
    juce::CriticalSection logLock_;
    juce::StringArray pendingLog_;
};

}  // namespace sim
