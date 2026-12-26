// Nebulae on the desktop: the panel, the C++ port of Nebulae and the real
// engines (sclang, Pd) on this computer.
#include <juce_gui_basics/juce_gui_basics.h>

#include "Panel.h"

namespace {

class MainWindow : public juce::DocumentWindow {
public:
    explicit MainWindow(const juce::StringArray &args)
        : juce::DocumentWindow("Nebulae Instrument Tester", juce::Colours::black, allButtons) {
        auto appData = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
        auto data = appData.getChildFile("NebulaeInstrumentTester");
        // Settings saved under its old name.
        auto old = appData.getChildFile("NebulaeSim");
        if (!data.exists() && old.isDirectory()) old.moveFileTo(data);
        data.createDirectory();
        setUsingNativeTitleBar(true);
        auto *panel = new sim::Panel(juce::File(NEB_REPO_DIR), data);
        setContentOwned(panel, true);
        setResizable(false, false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
        panel->applyArguments(args);
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

class App : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Nebulae Instrument Tester"; }
    const juce::String getApplicationVersion() override { return "0.1"; }
    void initialise(const juce::String &) override {
        window_ = std::make_unique<MainWindow>(getCommandLineParameterArray());
    }
    void shutdown() override { window_.reset(); }

private:
    std::unique_ptr<MainWindow> window_;
};

}  // namespace

START_JUCE_APPLICATION(App)
