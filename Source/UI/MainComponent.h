#pragma once

#include "BusPanel.h"
#include "ConsolePanel.h"
#include "Console/WingSimulator.h"
#include "Engine/AutoRecord.h"
#include "Engine/MonitorOutput.h"
#include "MasterPanel.h"
#include "Remote/RemoteApi.h"
#include "SphereVisual.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_cryptography/juce_cryptography.h>

namespace sr::ui
{
class MainComponent : public juce::Component,
                      public juce::MenuBarModel,
                      private juce::Timer,
                      private juce::ValueTree::Listener
{
public:
    MainComponent (RackProcessor&, juce::AudioDeviceManager&, juce::PropertiesFile& settings);
    ~MainComponent() override;

    // Scenes are full snapshots (channel names, all settings and insert plugins).
    static juce::File getScenesFolder();
    void loadScene (const juce::File&);
    void saveScene (const juce::String& name);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override; // the logo opens the sphere view

    // Audio, Plugins and Scenes live in the Mac menu bar at the top of the screen.
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int topLevelMenuIndex, const juce::String& menuName) override;
    void menuItemSelected (int menuItemID, int topLevelMenuIndex) override;

private:
    void timerCallback() override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeRedirected (juce::ValueTree&) override { refreshAll(); }

    void setLocked (bool);
    void setView (bool wingMix);
    void refreshAll();
    void updateStatus();

    void showAudioSettings();
    void showPluginScanner();
    void showScenesMenu();
    juce::Array<juce::File> sceneFiles() const;
    juce::PopupMenu buildScenesMenu (const juce::Array<juce::File>&) const;
    void sceneChosen (int result, const juce::Array<juce::File>&);
    void lockClicked();
    void askForUnlockPin (const juce::String& message);
    void recordClicked();
    void showRecordMenu();
    juce::PopupMenu buildRecordMenu() const;
    void recordMenuChosen (int result);
    void updateRecordButton();
    void monitorClicked();
    void startRecording();
    void updateAutoRecord();
    void showConnectDialog();
    void connectConsole (const juce::String& host);
    void disconnectConsole();
    void setRemoteOn (bool on, bool showAddress);
    void showRemoteAddress();
    void askForText (const juce::String& title, const juce::String& message, bool password,
                     std::function<void (juce::String)> onOk);

    RackProcessor& rack;
    juce::AudioDeviceManager& deviceManager;
    juce::PropertiesFile& settings;
    LookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this, 600 };

    PluginWindows pluginWindows;

    juce::Label title, status;
    juce::Image logo;
    juce::Rectangle<int> logoArea;
    juce::TextButton audioButton { "Audio..." }, pluginsButton { "Plugins..." }, scenesButton { "Scenes" },
        lockButton { "Lock" };
    juce::TextButton busViewButton { "Bus" }, wingViewButton { "WING Mix" };
    RecordButton recordButton;
    juce::TextButton recordMenuButton; // recording options; in the Mac menu bar instead on a Mac
    bool recordBlink = false;
    HeadphoneButton monitorButton;
    ABButton abButton; // monitor A/B: the finished mix or the bus with no effects
    MonitorOutput monitorOutput { rack.monitor };
    AutoRecord autoRecord;
    bool autoRecordOn = false;
    std::unique_ptr<juce::FileChooser> folderChooser;

    BusPanel busPanel;
    MasterPanel master;

    // The WING mix (the panel is declared after the client so it goes first).
    std::unique_ptr<wing::WingSimulator> demoConsole;
    wing::WingClient wingClient;
    ConsolePanel consolePanel;

    // The network remote (a web page for iPads and phones). Declared after what it uses.
    std::unique_ptr<remote::RemoteApi> remoteApi;

    SphereVisual sphere; // behind the logo

    bool locked = false, wingView = false;
    int statusCountdown = 0, danteCheckCountdown = 0;
    bool danteInstalled = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
} // namespace sr::ui
