#include "Panel.h"

#include <algorithm>
#include <cmath>

#include "Platform.h"

namespace sim {

namespace {

// The panel drawn at this size: positions are the panel picture's (851 x 1080) halved.
constexpr float kScale = 0.5f;
constexpr int kPanelW = 426, kPanelH = 540;
const juce::Colour kPlate{0xff1c1c1e}, kText{0xffe8e8e8}, kCap{0xfff4f4f4}, kSkirt{0xff0c0c0c};

juce::Point<float> at(float x, float y) { return {x * kScale, y * kScale}; }

void drawJack(juce::Graphics &g, juce::Point<float> c) {
    g.setColour(juce::Colour(0xff8a8a8a));
    g.fillEllipse(juce::Rectangle<float>(26, 26).withCentre(c));
    g.setColour(juce::Colours::black);
    g.fillEllipse(juce::Rectangle<float>(14, 14).withCentre(c));
}

}  // namespace

// A potentiometer: drag up/down or turn the wheel.
class Panel::Knob : public juce::Component {
public:
    Knob(SimNebio &nebio, int channel) : mNebio(nebio), mChannel(channel) { mNebio.setPot(mChannel, mValue); }
    int channel() const { return mChannel; }
    void set(double v) {
        mValue = juce::jlimit(0.0, 1.0, v);
        mNebio.setPot(mChannel, mValue);
        repaint();
    }

    void paint(juce::Graphics &g) override {
        auto r = getLocalBounds().toFloat().reduced(2);
        g.setColour(kSkirt);
        g.fillEllipse(r);
        auto cap = r.reduced(r.getWidth() * 0.18f);
        g.setColour(kCap);
        g.fillEllipse(cap);
        float angle = juce::MathConstants<float>::pi * (1.5f * mValue - 0.75f);
        auto c = cap.getCentre();
        g.setColour(juce::Colours::black);
        g.drawLine({c, c.getPointOnCircumference(cap.getWidth() * 0.45f, angle)}, 2.5f);
    }
    void mouseDown(const juce::MouseEvent &) override { mStart = mValue; }
    void mouseDrag(const juce::MouseEvent &e) override { set(mStart - e.getDistanceFromDragStartY() / 150.0); }
    void mouseWheelMove(const juce::MouseEvent &, const juce::MouseWheelDetails &w) override {
        set(mValue + w.deltaY * 0.1);
    }
    void mouseDoubleClick(const juce::MouseEvent &) override { set(0.5); }

private:
    SimNebio &mNebio;
    int mChannel;
    double mValue = 0.5, mStart = 0.5;
};

// A rotary encoder with its click. Left drag or the wheel turns it,
// shift + left click clicks it, shift + left drag turns it pressed. Shift
// can be pressed or released during the drag.
class Panel::Encoder : public juce::Component {
public:
    Encoder(SimNebio &nebio, int id) : mNebio(nebio), mId(id) {}

    void paint(juce::Graphics &g) override {
        auto r = getLocalBounds().toFloat().reduced(2);
        g.setColour(kSkirt);
        g.fillEllipse(r);
        g.setColour(mPressed ? kCap.darker(0.25f) : kCap);
        g.fillEllipse(r.reduced(r.getWidth() * 0.16f));
    }
    void mouseWheelMove(const juce::MouseEvent &, const juce::MouseWheelDetails &w) override {
        turn(w.deltaY > 0 ? 1 : -1);
    }
    void mouseDown(const juce::MouseEvent &e) override {
        if (!e.mods.isLeftButtonDown()) return;
        mDragging = true;
        mLastY = 0;
        setPressed(e.mods.isShiftDown());
    }
    void mouseDrag(const juce::MouseEvent &e) override {
        if (!mDragging) return;
        setPressed(e.mods.isShiftDown());
        int y = -e.getDistanceFromDragStartY() / 8;
        if (y != mLastY) turn(y - mLastY);
        mLastY = y;
    }
    void mouseUp(const juce::MouseEvent &) override {
        mDragging = false;
        setPressed(false);
    }
    // Shift pressed or released during a drag, without moving the mouse.
    void modifierKeysChanged(const juce::ModifierKeys &mods) override {
        if (mDragging) setPressed(mods.isShiftDown());
    }

private:
    void setPressed(bool down) {
        if (down == mPressed) return;
        mPressed = down;
        mNebio.setEncoderPressed(mId, down);
        repaint();
    }
    void turn(int steps) {
        mNebio.turnEncoder(mId, steps);
    }

    SimNebio &mNebio;
    int mId;
    bool mPressed = false, mDragging = false;
    int mLastY = 0;
};

// A push button with its LED.
class Panel::Button : public juce::Component {
public:
    Button(SimNebio &nebio, int bit) : mNebio(nebio), mBit(bit) {}

    void setLed(float brightness) {
        if (std::abs(brightness - mLed) > 0.01f) {
            mLed = brightness;
            repaint();
        }
    }
    void paint(juce::Graphics &g) override {
        auto r = getLocalBounds().toFloat().reduced(1);
        g.setColour(juce::Colour(0xff9a9a9a).interpolatedWith(juce::Colours::white, mLed));
        g.fillEllipse(r);
        if (mDown) {
            g.setColour(juce::Colours::black.withAlpha(0.3f));
            g.fillEllipse(r);
        }
    }
    void mouseDown(const juce::MouseEvent &) override { press(true); }
    void mouseUp(const juce::MouseEvent &) override { press(false); }
    void press(bool down) {
        mDown = down;
        mNebio.setButton(mBit, down);
        repaint();
    }

private:
    SimNebio &mNebio;
    int mBit;
    bool mDown = false;
    float mLed = 0;
};

// A gate input jack: high while the mouse holds it.
class Panel::Gate : public juce::Component {
public:
    Gate(SimNebio &nebio, int pin) : mNebio(nebio), mPin(pin) {}

    void paint(juce::Graphics &g) override {
        drawJack(g, getLocalBounds().toFloat().getCentre());
        if (mHigh) {
            g.setColour(juce::Colours::orange.withAlpha(0.7f));
            g.drawEllipse(getLocalBounds().toFloat().reduced(1), 2);
        }
    }
    void mouseDown(const juce::MouseEvent &) override { set(true); }
    void mouseUp(const juce::MouseEvent &) override { set(false); }

private:
    void set(bool high) {
        mHigh = high;
        mNebio.setGate(mPin, high);
        repaint();
    }
    SimNebio &mNebio;
    int mPin;
    bool mHigh = false;
};

Panel::Panel(juce::File repoDir, juce::File dataDir) {
    juce::PropertiesFile::Options options;
    options.applicationName = "NebulaeInstrumentTester";
    options.filenameSuffix = ".settings";
    options.folderName = dataDir.getFullPathName();
    mSettings = std::make_unique<juce::PropertiesFile>(dataDir.getChildFile("paths.settings"), options);
    mLogFile = dataDir.getChildFile("sim.log");
    mLogFile.replaceWithText({});

    mNebulae = std::make_unique<NebulaeThread>(mNebio, repoDir, dataDir, [this](const juce::String &l) { addLog(l); });

    for (int ch : {kStart, kSize, kDensity, kOverlap, kBlend, kWindow})
        addAndMakeVisible(mKnobs.add(new Knob(mNebio, ch)));
    for (int id : {kSpeed, kPitch}) addAndMakeVisible(mEncoders.add(new Encoder(mNebio, id)));
    for (int bit : {kRecord, kFile, kSource, kReset, kFreeze})
        addAndMakeVisible(mButtons.add(new Button(mNebio, bit)));
    for (int pin : {24, 23, 6, 25, 4}) addAndMakeVisible(mGates.add(new Gate(mNebio, pin)));

    auto field = [this](juce::Label &label, juce::TextEditor &editor, juce::TextButton &browse, const char *key,
                        const juce::String &fallback, bool folder, const juce::String &pattern) {
        label.setColour(juce::Label::textColourId, kText);
        addAndMakeVisible(label);
        // A saved path that is gone (an engine moved or updated): the one found now.
        auto value = mSettings->getValue(key, fallback);
        if (!juce::File(value).exists() && juce::File(fallback).exists()) value = fallback;
        editor.setText(value, false);
        editor.onTextChange = [this] { saveSettings(); };
        addAndMakeVisible(editor);
        browse.onClick = [this, &editor, folder, pattern] { choose(editor, folder, pattern); };
        addAndMakeVisible(browse);
    };
    field(mInstrumentLabel, mInstrument, mInstrumentBrowse, "instrument",
          repoDir.getChildFile("Supercollider").getFullPathName(), false, "*.scd;*.pd;*.instr");
    field(mAudioLabel, mAudio, mAudioBrowse, "audio", {}, true, {});
    field(mSclangLabel, mSclang, mSclangBrowse, "sclang", platform::defaultSclang().getFullPathName(), false, {});
    field(mPdLabel, mPd, mPdBrowse, "pd", platform::defaultPd().getFullPathName(), false, {});
    field(mCsoundLabel, mCsound, mCsoundBrowse, "csound", platform::defaultCsound().getFullPathName(), false, {});

    mExtraBufferLabel.setColour(juce::Label::textColourId, kText);
    addAndMakeVisible(mExtraBufferLabel);
    mExtraBuffer.addItem("0 (as on the Pi)", 1);
    // Added to the instrument's Csound -b and -B at the next Load.
    for (int frames : {64, 128, 256, 512, 1024, 2048})
        mExtraBuffer.addItem("+" + juce::String(frames) + " frames", frames + 1);
    mExtraBuffer.setSelectedId(mSettings->getIntValue("extraBuffer", 0) + 1, juce::dontSendNotification);
    if (mExtraBuffer.getSelectedId() == 0) mExtraBuffer.setSelectedId(1, juce::dontSendNotification);
    mExtraBuffer.onChange = [this] { saveSettings(); };
    mExtraBuffer.setWantsKeyboardFocus(false);
    addAndMakeVisible(mExtraBuffer);

    mLoad.onClick = [this] { loadInstrument(); };
    addAndMakeVisible(mLoad);
    mStop.onClick = [this] { mNebulae->stop(); };
    addAndMakeVisible(mStop);
    // The panel keeps the keyboard (the button hotkeys).
    mLoad.setWantsKeyboardFocus(false);
    mStop.setWantsKeyboardFocus(false);
    mStatus.setColour(juce::Label::textColourId, kText);
    addAndMakeVisible(mStatus);
    mLog.setMultiLine(true);
    mLog.setReadOnly(true);
    mLog.setFont(juce::Font(juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
    addAndMakeVisible(mLog);

    setSize(kPanelW + 520, kPanelH);
    // Clicks on the panel take the keyboard from the text fields.
    setWantsKeyboardFocus(true);
    startTimerHz(30);
}

Panel::~Panel() {
    stopTimer();
    mNebulae.reset();
}

juce::Rectangle<int> Panel::usbSlot() const {
    return juce::Rectangle<float>(135 * kScale, 60 * kScale).withCentre(at(425, 702)).toNearestInt();
}

void Panel::paint(juce::Graphics &g) {
    g.fillAll(juce::Colour(0xff101012));
    g.setColour(kPlate);
    g.fillRect(0, 0, kPanelW, kPanelH);
    g.setColour(kText);
    g.setFont(30.0f * kScale * 2.0f * 0.75f);
    g.drawText("Nebulae", juce::Rectangle<float>(200, 30).withCentre(at(425, 35)), juce::Justification::centred);

    g.setFont(13.0f);
    auto label = [&](const char *text, float x, float y) {
        g.drawText(text, juce::Rectangle<float>(80, 16).withCentre(at(x, y)), juce::Justification::centred);
    };
    label("start", 115, 85);
    label("size", 735, 85);
    label("speed", 295, 165);
    label("density", 115, 295);
    label("overlap", 735, 295);
    label("pitch", 305, 395);
    label("blend", 242, 468);
    label("window", 610, 468);
    label("speed", 302, 655);
    label("pulse", 425, 655);
    label("v/oct", 550, 655);
    label("in L", 58, 782);
    label("record", 180, 782);
    label("file", 302, 782);
    label("source", 425, 782);
    label("reset", 550, 782);
    label("freeze", 672, 782);
    label("out L", 795, 782);
    label("in R", 58, 900);
    label("out R", 795, 900);

    // The printed lines: each knob to its CV jack, each gate jack to its button.
    g.setColour(juce::Colour(0xffc8c8c8));
    auto line = [&](std::initializer_list<juce::Point<float>> points) {
        juce::Path path;
        path.startNewSubPath(*points.begin());
        for (auto it = points.begin() + 1; it != points.end(); ++it) path.lineTo(*it);
        g.strokePath(path, juce::PathStrokeType(1.5f));
    };
    // start, density, blend, window, size, overlap
    line({at(52, 200), at(52, 550)});
    line({at(122, 415), at(122, 712), at(96, 712)});
    line({at(205, 540), at(183, 540), at(183, 675)});
    line({at(655, 540), at(668, 540), at(668, 675)});
    line({at(797, 175), at(797, 550)});
    line({at(732, 415), at(732, 712), at(758, 712)});
    for (float x : {180.0f, 302.0f, 425.0f, 550.0f, 672.0f}) line({at(x, 875), at(x, 935)});

    for (auto p : {at(58, 585), at(58, 712), at(180, 712), at(302, 712), at(550, 712), at(672, 712),
                   at(795, 712), at(795, 585), at(425, 585), at(58, 840), at(58, 965), at(795, 840), at(795, 965)})
        drawJack(g, p);

    // An unlit LED is dark grey. The square root brightens low PWM levels as
    // the eye sees a real LED; a glow around a lit one.
    auto led = [&](int id, float x, float y) {
        auto rgb = mNebio.rgbLed(id);
        float level = std::max({rgb[0], rgb[1], rgb[2]});
        auto lit = [](float c) { return 0.23f + 0.77f * std::sqrt(c); };
        auto colour = juce::Colour::fromFloatRGBA(lit(rgb[0]), lit(rgb[1]), lit(rgb[2]), 1.0f);
        if (level > 0.0f) {
            auto centre = at(x, y);
            juce::ColourGradient glow(colour.withAlpha(0.7f * std::sqrt(level)), centre,
                                      colour.withAlpha(0.0f), centre.translated(16, 0), true);
            g.setGradientFill(glow);
            g.fillEllipse(juce::Rectangle<float>(32, 32).withCentre(centre));
        }
        g.setColour(colour);
        g.fillEllipse(juce::Rectangle<float>(14, 14).withCentre(at(x, y)));
    };
    led(3, 295, 100);  // speed_neg
    led(2, 550, 100);  // speed_pos
    led(1, 295, 337);  // pitch_neg
    led(0, 550, 337);  // pitch_pos

    auto slot = usbSlot().toFloat();
    g.setColour(juce::Colour(0xffeeeeee));
    g.fillRoundedRectangle(slot, 3);
}

void Panel::resized() {
    auto place = [](juce::Component &c, juce::Point<float> centre, float size) {
        c.setBounds(juce::Rectangle<float>(size * kScale, size * kScale).withCentre(centre).toNearestInt());
    };
    const juce::Point<float> knobAt[6] = {at(115, 150), at(735, 150), at(115, 365),
                                          at(735, 365), at(245, 540), at(605, 540)};
    const float knobSize[6] = {110, 110, 110, 110, 90, 90};
    for (int i = 0; i < 6; ++i) place(*mKnobs[i], knobAt[i], knobSize[i]);
    place(*mEncoders[0], at(425, 165), 165);
    place(*mEncoders[1], at(425, 385), 165);
    const float columns[5] = {180, 302, 425, 550, 672};
    for (int i = 0; i < 5; ++i) {
        place(*mButtons[i], at(columns[i], 968), 72);
        place(*mGates[i], at(columns[i], 840), 60);
    }

    auto r = getLocalBounds().withTrimmedLeft(kPanelW).reduced(10);
    for (auto row : {std::tie(mInstrumentLabel, mInstrument, mInstrumentBrowse), std::tie(mAudioLabel, mAudio, mAudioBrowse),
                     std::tie(mSclangLabel, mSclang, mSclangBrowse), std::tie(mPdLabel, mPd, mPdBrowse),
                     std::tie(mCsoundLabel, mCsound, mCsoundBrowse)}) {
        auto line = r.removeFromTop(26);
        std::get<0>(row).setBounds(line.removeFromLeft(80));
        std::get<2>(row).setBounds(line.removeFromRight(30));
        std::get<1>(row).setBounds(line.reduced(2, 0));
        r.removeFromTop(4);
    }
    auto bufferLine = r.removeFromTop(26);
    mExtraBufferLabel.setBounds(bufferLine.removeFromLeft(80));
    mExtraBuffer.setBounds(bufferLine.removeFromLeft(180).reduced(2, 0));
    r.removeFromTop(4);
    auto line = r.removeFromTop(28);
    mLoad.setBounds(line.removeFromLeft(80));
    line.removeFromLeft(6);
    mStop.setBounds(line.removeFromLeft(80));
    mStatus.setBounds(line.reduced(6, 0));
    r.removeFromTop(6);
    mLog.setBounds(r);
}

void Panel::mouseDown(const juce::MouseEvent &e) {
    if (usbSlot().contains(e.getPosition())) choose(mAudio, true, {});
}

namespace {
const int kButtonKeys[5] = {'Z', 'X', 'C', 'V', 'B'};
}

bool Panel::keyPressed(const juce::KeyPress &key) {
    for (int k : kButtonKeys)
        if (key.getKeyCode() == k || key.getKeyCode() == k + 32) return true;
    return false;
}

bool Panel::keyStateChanged(bool) {
    bool used = false;
    for (int i = 0; i < 5; ++i) {
        bool down = juce::KeyPress::isKeyCurrentlyDown(kButtonKeys[i]);
        if (down == mKeyDown[i]) continue;
        mKeyDown[i] = down;
        mButtons[i]->press(down);
        used = true;
    }
    return used;
}

// A key let go in another window would leave its button held.
void Panel::focusLost(FocusChangeType) {
    for (int i = 0; i < 5; ++i)
        if (mKeyDown[i]) {
            mKeyDown[i] = false;
            mButtons[i]->press(false);
        }
}

void Panel::choose(juce::TextEditor &field, bool folder, const juce::String &pattern) {
    juce::File start(field.getText());
    mChooser = std::make_unique<juce::FileChooser>("Choose", start, pattern);
    auto flags = juce::FileBrowserComponent::openMode |
                 (folder ? juce::FileBrowserComponent::canSelectDirectories : juce::FileBrowserComponent::canSelectFiles);
    mChooser->launchAsync(flags, [this, &field](const juce::FileChooser &c) {
        if (c.getResult() == juce::File()) return;
        field.setText(c.getResult().getFullPathName());
        repaint();
    });
}

void Panel::saveSettings() {
    mSettings->setValue("instrument", mInstrument.getText());
    mSettings->setValue("audio", mAudio.getText());
    mSettings->setValue("sclang", mSclang.getText());
    mSettings->setValue("pd", mPd.getText());
    mSettings->setValue("csound", mCsound.getText());
    mSettings->setValue("extraBuffer", mExtraBuffer.getSelectedId() - 1);
    mSettings->saveIfNeeded();
}

void Panel::loadInstrument() {
    saveSettings();
    Paths paths{juce::File(mInstrument.getText()), juce::File(mAudio.getText()), juce::File(mSclang.getText()),
                juce::File(mPd.getText()), juce::File(mCsound.getText())};
    paths.extraBuffer = mExtraBuffer.getSelectedId() - 1;
    if (!paths.instrument.existsAsFile()) {
        addLog("No instrument file: " + mInstrument.getText());
        return;
    }
    mNebulae->load(paths);
}

void Panel::addLog(const juce::String &line) {
    const juce::ScopedLock lock(mLogLock);
    mPendingLog.add(line);
    mLogFile.appendText(line + "\n");
}

void Panel::applyArguments(const juce::StringArray &args) {
    static const std::pair<const char *, int> kPots[] = {{"start", kStart}, {"size", kSize},
        {"density", kDensity}, {"overlap", kOverlap}, {"blend", kBlend}, {"window", kWindow}};
    bool load = false;
    for (int i = 0; i + 1 < args.size(); ++i) {
        auto value = args[i + 1].unquoted();
        if (args[i] == "--load") {
            mInstrument.setText(value);
            load = true;
        } else if (args[i] == "--audio") {
            mAudio.setText(value);
        } else if (args[i] == "--pot") {
            for (auto &[name, channel] : kPots)
                if (value.upToFirstOccurrenceOf("=", false, false) == name)
                    for (auto *k : mKnobs)
                        if (k->channel() == channel) k->set(value.fromFirstOccurrenceOf("=", false, false).getDoubleValue());
        }
    }
    if (load) loadInstrument();
}

void Panel::timerCallback() {
    // The keys work from the start, before a click on the panel.
    if (!mFocusSet && isShowing()) {
        grabKeyboardFocus();
        mFocusSet = true;
    }
    juce::StringArray lines;
    {
        const juce::ScopedLock lock(mLogLock);
        lines.swapWith(mPendingLog);
    }
    for (auto &l : lines) {
        mLog.moveCaretToEnd();
        mLog.insertTextAtCaret(l + "\n");
    }
    mStatus.setText(mNebulae->status(), juce::dontSendNotification);
    // Panel order record, file, source, reset, freeze as NEBIO_LED_* ids.
    const int kLedId[5] = {0, 1, 2, 4, 3};
    for (int i = 0; i < 5; ++i) mButtons[i]->setLed(mNebio.buttonLed(kLedId[i]));
    repaint(0, 0, kPanelW, kPanelH);
}

}  // namespace sim
