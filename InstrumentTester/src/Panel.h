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

    SimNebio mNebio;
    std::unique_ptr<juce::PropertiesFile> mSettings;
    std::unique_ptr<NebulaeThread> mNebulae;
    std::unique_ptr<juce::FileChooser> mChooser;

    juce::OwnedArray<Knob> mKnobs;
    juce::OwnedArray<Encoder> mEncoders;
    juce::OwnedArray<Button> mButtons;
    juce::OwnedArray<Gate> mGates;
    std::array<bool, 5> mKeyDown{};
    bool mFocusSet = false;

    juce::Label mInstrumentLabel{{}, "Instrument"}, mAudioLabel{{}, "Audio files"}, mSclangLabel{{}, "sclang"},
        mPdLabel{{}, "Pd"}, mCsoundLabel{{}, "Csound"};
    juce::TextEditor mInstrument, mAudio, mSclang, mPd, mCsound;
    juce::TextButton mInstrumentBrowse{"..."}, mAudioBrowse{"..."}, mSclangBrowse{"..."}, mPdBrowse{"..."},
        mCsoundBrowse{"..."};
    juce::Label mExtraBufferLabel{{}, "Extra buffer"};
    juce::ComboBox mExtraBuffer;
    juce::TextButton mLoad{"Load"}, mStop{"Stop"};
    juce::Label mStatus;
    juce::TextEditor mLog;

    juce::File mLogFile;
    juce::CriticalSection mLogLock;
    juce::StringArray mPendingLog;
};

}  // namespace sim
