#include "MainComponent.h"
#include "Remote/Pin.h"
#include "Engine/AudioDevices.h"
#include <BinaryData.h>

namespace sr::ui
{
namespace
{
    constexpr int topBarHeight = 44;
    const char* sceneExtension = ".streamrack";
} // namespace

MainComponent::MainComponent (RackProcessor& r, juce::AudioDeviceManager& dm, juce::PropertiesFile& s)
    : rack (r), deviceManager (dm), settings (s), busPanel (r), master (r, pluginWindows), consolePanel (wingClient, settings)
{
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel); // dialogs and plugin windows too
    setLookAndFeel (&lookAndFeel);

    logo = juce::ImageCache::getFromMemory (BinaryData::icon_png, BinaryData::icon_pngSize);
    title.setText ("StreamRack", juce::dontSendNotification);
    title.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    addAndMakeVisible (title);

    status.setColour (juce::Label::textColourId, colours::dim);
    status.setFont (juce::FontOptions (11.0f));
    addAndMakeVisible (status);

    // Monitor: the same finished mix on this Mac's speakers or headphones. Separate from the main
    // output, which keeps feeding the stream computer. Off at every launch (speakers in a room).
    monitorButton.setTooltip ("Listen to the stream mix (after color) on this Mac's speakers, or headphones when plugged in");
    monitorButton.onClick = [this] { monitorClicked(); };
    rack.monitor.setGain (1.0f); // full level: the Mac's own volume sets how loud it is
    addAndMakeVisible (monitorButton);

    // A/B: while monitoring, hear the bus as it comes in (no effects) or the finished mix.
    // Only the monitor changes; the stream always gets the finished mix.
    abButton.setTooltip ("Monitor A/B: FX is the stream as it goes out, DRY is the bus as it comes in with no effects. "
                         "Only your listening changes; the stream always gets FX.");
    abButton.onClick = [this] { rack.monitorDry = abButton.getToggleState(); };
    addChildComponent (abButton); // shown while the monitor is on

    // Recording: the finished stream mix (and optionally the raw bus) to WAV files.
    recordButton.setTooltip ("Record the stream mix to a WAV file");
    recordButton.onClick = [this] { recordClicked(); };
    recordMenuButton.setButtonText (juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xbe")));
    recordMenuButton.setTooltip ("Recording options");
    recordMenuButton.onClick = [this] { showRecordMenu(); };
    addAndMakeVisible (recordButton);
    addAndMakeVisible (recordMenuButton);
    autoRecordOn = settings.getBoolValue ("recordAuto", false); // off unless someone turns it on
    autoRecord.setStopAfterSilenceMs ((int64_t) settings.getIntValue ("recordAutoStopMinutes", 5) * 60000);
    updateRecordButton();

    audioButton.onClick = [this]
    {
        getMenuForIndex (0, {}).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&audioButton),
                                               [this] (int id) { if (id != 0) menuItemSelected (id, 0); });
    };
    pluginsButton.onClick = [this] { showPluginScanner(); };
    scenesButton.onClick = [this] { showScenesMenu(); };
    lockButton.onClick = [this] { lockClicked(); };
   #if JUCE_MAC
    juce::MenuBarModel::setMacMainMenu (this); // Audio, Plugins, Scenes at the top of the screen
   #endif
    for (auto* b : { &audioButton, &pluginsButton, &scenesButton, &lockButton })
        addAndMakeVisible (b);

    // Mode switch: Bus (the stereo stream bus) or Advanced (individual channels).
    // Two views: Bus (color the stream bus coming in over Dante) and WING Mix (the console
    // channels feeding that bus, read and adjusted over the network).
    busViewButton.setTooltip ("Color the stream bus coming in over Dante");
    wingViewButton.setTooltip ("The WING channels feeding the stream bus: who's talking, sends, mutes");
    for (auto* b : { &busViewButton, &wingViewButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1001);
        b->setConnectedEdges (b == &busViewButton ? juce::Button::ConnectedOnRight : juce::Button::ConnectedOnLeft);
        addAndMakeVisible (b);
    }
    busViewButton.onClick = [this] { setView (false); };
    wingViewButton.onClick = [this]
    {
        setView (true);
        if (! wingClient.isActive() && ! locked)
            showConnectDialog();
    };

    addChildComponent (busPanel);
    addAndMakeVisible (master);

    // Hidden: click the logo for the mix as a sphere.
    sphere.pullAudio = [this] (float* dest, int max) { return rack.analyser.pull (dest, max); };
    sphere.getSampleRate = [this] { return rack.analyser.getSampleRate(); };
    sphere.getLoudnessLufs = [this] { return rack.loudness.momentary.load(); };
    sphere.onRunning = [this] (bool on) { rack.analyser.setEnabled (on); };
    sphere.onClose = [this]
    {
        sphere.stop();
        sphere.setVisible (false);
    };
    addChildComponent (sphere);
    busPanel.onEqBand = [this] (int band, wing::EqBand b) { wingClient.setTargetEqBand (band, b); };
    busPanel.onEqOn = [this] (bool on) { wingClient.setTargetEqOn (on); };
    busPanel.onUseDante = [this]
    {
        const auto error = devices::useDanteVirtualSoundcard (deviceManager);
        if (error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Dante Virtual Soundcard", error);
        updateStatus();
    };
    addChildComponent (consolePanel);

    rack.onSlotAboutToChange = [this] (PluginSlot& slot) { pluginWindows.close (slot); };
    rack.state.state.addListener (this);

    master.setBusMode (true);
    setView (settings.getBoolValue ("wingView", false));
    setLocked (settings.getBoolValue ("locked", false));
    updateStatus();
    startTimerHz (30);
    setSize (1440, 900);

    // Reconnect to the console used last time.
    if (const auto host = settings.getValue ("wingHost"); host.isNotEmpty())
        connectConsole (host);

    // The network remote, if it was on last time.
    if (settings.getBoolValue ("remoteOn", false))
        setRemoteOn (true, false);
}

MainComponent::~MainComponent()
{
   #if JUCE_MAC
    juce::MenuBarModel::setMacMainMenu (nullptr);
   #endif
    stopTimer();
    remoteApi.reset();
    wingClient.disconnect();
    demoConsole.reset();
    rack.state.state.removeListener (this);
    rack.onSlotAboutToChange = nullptr;
    pluginWindows.closeAll();
    setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::panel);
    g.fillRect (getLocalBounds().removeFromTop (topBarHeight));

    if (logo.isValid())
        g.drawImage (logo, logoArea.toFloat(), juce::RectanglePlacement::centred);

    if (locked)
    {
        g.setColour (colours::amber);
        g.fillRect (getLocalBounds().removeFromTop (topBarHeight).removeFromBottom (2));
    }
}

void MainComponent::resized()
{
    // The stream computer usually has several windows stacked, so this window has to work
    // small: narrow windows move the master section to a strip along the bottom, and short
    // windows shrink the faders (and tuck away the pan knobs). The right-hand column also
    // needs height, so a short window uses the bottom strip too rather than a squashed column.
    const bool narrowBar = getWidth() < 900;
    const bool masterAlongBottom = getWidth() < 1100 || getHeight() - topBarHeight < MasterPanel::minimumColumnHeight;

    sphere.setBounds (getLocalBounds());

    auto r = getLocalBounds();
    auto bar = r.removeFromTop (topBarHeight).reduced (10, 7);

    logoArea = bar.removeFromLeft (30).withSizeKeepingCentre (30, 30);
    bar.removeFromLeft (6);
    title.setVisible (! narrowBar);
    if (! narrowBar)
        title.setBounds (bar.removeFromLeft (114));
    for (auto* b : { &lockButton, &scenesButton, &pluginsButton, &audioButton })
    {
        if (b->isVisible())
        {
            const int w = b == &lockButton ? (narrowBar ? 56 : 80) : (narrowBar ? 66 : 96);
            b->setBounds (bar.removeFromRight (w));
            bar.removeFromRight (narrowBar ? 4 : 6);
        }
    }
    bar.removeFromRight (narrowBar ? 2 : 6);
    if (recordMenuButton.isVisible())
    {
        recordMenuButton.setBounds (bar.removeFromRight (22));
        bar.removeFromRight (2);
    }
    recordButton.setBounds (bar.removeFromRight (30).withSizeKeepingCentre (30, 30));
    bar.removeFromRight (narrowBar ? 4 : 8);
    monitorButton.setBounds (bar.removeFromRight (30).withSizeKeepingCentre (30, 30));
    bar.removeFromRight (narrowBar ? 4 : 10);
    if (abButton.isVisible())
    {
        abButton.setBounds (bar.removeFromRight (70));
        bar.removeFromRight (narrowBar ? 4 : 10);
    }

    // Bus | WING Mix in the middle of the window (as near the middle as the space allows).
    const int busW = narrowBar ? 50 : 64, wingW = narrowBar ? 78 : 92, viewW = busW + wingW;
    const int viewX = juce::jlimit (bar.getX(), juce::jmax (bar.getX(), bar.getRight() - viewW), getWidth() / 2 - viewW / 2);
    busViewButton.setBounds (viewX, bar.getY(), busW, bar.getHeight());
    wingViewButton.setBounds (viewX + busW, bar.getY(), wingW, bar.getHeight());

    // The status line takes the wider of the gaps either side of them.
    auto leftGap = bar.withRight (viewX - 12);
    auto rightGap = bar.withLeft (viewX + viewW + 12);
    auto statusArea = rightGap.getWidth() >= leftGap.getWidth() ? rightGap : leftGap;
    status.setVisible (statusArea.getWidth() >= 80);
    status.setBounds (statusArea);

    master.setAlongBottom (masterAlongBottom);
    if (masterAlongBottom)
        master.setBounds (r.removeFromBottom (juce::jmin (MasterPanel::preferredHeight, r.getHeight() / 2)));
    else
        master.setBounds (r.removeFromRight (MasterPanel::preferredWidth));

    busPanel.setBounds (r);
    consolePanel.setBounds (r);
}

void MainComponent::mouseUp (const juce::MouseEvent& e)
{
    if (logoArea.contains (e.getPosition()) && ! sphere.isVisible())
    {
        sphere.setVisible (true);
        sphere.toFront (true);
        sphere.start();
    }
}

//==============================================================================
void MainComponent::timerCallback()
{
    // The engine always processes the stream bus. Scenes saved with the old Advanced mode
    // would switch it to channel strips, so switch it back.
    if (rack.state.getRawParameterValue (masterId ("busMode"))->load() < 0.5f)
        rack.state.getParameter (masterId ("busMode"))->setValueNotifyingHost (1.0f);

    if (! wingView)
    {
        busPanel.tick();
        const auto console = wingClient.getState();
        busPanel.setWingBus (console.status == wing::ConsoleState::Status::Connected, console.targetMix().eq, console.target,
                             console.targetMix().name);
    }
    updateAutoRecord();
    master.tick();

    if (--statusCountdown <= 0)
    {
        statusCountdown = 15;
        updateStatus();
        updateRecordButton();
    }
}

void MainComponent::updateStatus()
{
    auto* device = deviceManager.getCurrentAudioDevice();

    // Tell the Bus screen where the audio really comes from (checking for Dante Virtual Soundcard
    // every few seconds, since it can be installed or started while StreamRack runs).
    if (--danteCheckCountdown <= 0)
    {
        danteCheckCountdown = 10;
        danteInstalled = devices::findDanteVirtualSoundcard (deviceManager).has_value();
    }
    const auto deviceName = device != nullptr ? device->getName() : juce::String();
    busPanel.setSource (deviceName, devices::isNetworkAudio (deviceName), danteInstalled);
    if (device == nullptr)
    {
        status.setText ("No audio device. Choose Audio > Audio Settings in the menu bar.", juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, colours::red);
        return;
    }

    if (rack.recorder.isRecording())
    {
        const auto file = rack.recorder.getStreamFile();
        const auto freeGb = (double) file.getBytesFreeOnVolume() / 1.0e9;
        const auto secs = (int) rack.recorder.getSecondsRecorded();
        juce::String text = "Recording " + juce::String::formatted ("%d:%02d:%02d", secs / 3600, (secs / 60) % 60, secs % 60) + "   "
                            + file.getFileName() + "   " + juce::File::descriptionOfSizeInBytes (file.getSize());
        if (rack.recorder.getDroppedBlocks() > 0)
            text << "   the disk is too slow: some audio was skipped";
        else if (freeGb < 2.0)
            text << "   only " << juce::String (freeGb, 1) << " GB free";
        status.setText (text, juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, freeGb < 2.0 || rack.recorder.getDroppedBlocks() > 0 ? colours::amber : colours::text);
        return;
    }

    const int ins = device->getActiveInputChannels().countNumberOfSetBits();
    const int outs = device->getActiveOutputChannels().countNumberOfSetBits();
    status.setText (device->getName() + "   " + juce::String (ins) + " in / " + juce::String (outs) + " out   "
                        + juce::String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz   "
                        + juce::String (device->getCurrentBufferSizeSamples()) + " samples   CPU "
                        + juce::String (juce::roundToInt (deviceManager.getCpuUsage() * 100.0)) + "%",
                    juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, colours::dim);
}

void MainComponent::valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& property)
{
    if (tree == rack.state.state && property.toString().startsWith ("name"))
        refreshAll();
}

void MainComponent::refreshAll()
{
    master.refresh();
}

void MainComponent::setView (bool wingMix)
{
    wingView = wingMix;
    settings.setValue ("wingView", wingView);
    busViewButton.setToggleState (! wingView, juce::dontSendNotification);
    wingViewButton.setToggleState (wingView, juce::dontSendNotification);
    busPanel.setVisible (! wingView);
    consolePanel.setVisible (wingView);
    resized();
    repaint();
}

void MainComponent::setLocked (bool shouldLock)
{
    locked = shouldLock;
    settings.setValue ("locked", locked);

    if (locked)
        pluginWindows.closeAll();

    // Volunteers can still switch views; both are view-only when locked.
    master.setLocked (locked);
    busPanel.setLocked (locked);
    consolePanel.setLocked (locked);

   #if JUCE_MAC
    // In the Mac menu bar instead (greyed out while locked).
    audioButton.setVisible (false);
    pluginsButton.setVisible (false);
    scenesButton.setVisible (false);
   #else
    audioButton.setVisible (! locked);
    pluginsButton.setVisible (! locked);
   #endif
    menuItemsChanged();
   #if JUCE_MAC
    recordMenuButton.setVisible (false); // the Record menu in the menu bar has the options
   #else
    recordMenuButton.setVisible (! locked); // volunteers can still start and stop recording
   #endif
    lockButton.setButtonText (locked ? "Unlock" : "Lock");
    resized();
    repaint();
}

//==============================================================================
void MainComponent::showConnectDialog()
{
    const auto host = settings.getValue ("wingHost");
    auto* panel = new ConnectPanel (host, wingClient.isActive());
    panel->onConnect = [this] (juce::String h) { connectConsole (h); };
    panel->onDemo = [this] { connectConsole ("demo"); };
    panel->onDisconnect = [this] { disconnectConsole(); };
    panel->getDiagnostics = [this] { return wingClient.getDiagnostics(); };

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (panel);
    options.dialogTitle = "Connect to the console";
    options.dialogBackgroundColour = colours::panel;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.componentToCentreAround = this;
    options.launchAsync();
}

void MainComponent::connectConsole (const juce::String& host)
{
    settings.setValue ("wingHost", host);
    if (host == "demo")
    {
        // A pretend WING on this computer.
        wingClient.disconnect();
        demoConsole = std::make_unique<wing::WingSimulator> (true);
        if (demoConsole->start())
            wingClient.connect ("127.0.0.1", demoConsole->getPorts());
        return;
    }
    demoConsole.reset();
    wingClient.connect (host);
}

void MainComponent::disconnectConsole()
{
    settings.setValue ("wingHost", juce::String());
    wingClient.disconnect();
    demoConsole.reset();
}

//==============================================================================
void MainComponent::updateRecordButton()
{
    if (rack.recorder.isRecording())
    {
        recordBlink = ! recordBlink;
        const auto secs = (int) rack.recorder.getSecondsRecorded();
        const auto time = juce::String::formatted ("%d:%02d:%02d", secs / 3600, (secs / 60) % 60, secs % 60);
        recordButton.setRecording (true, recordBlink);
        recordButton.setTooltip ("Recording " + time + (autoRecord.isAutomaticRecording() ? " (started automatically)" : juce::String())
                                 + ". Click to stop.");
    }
    else
    {
        recordButton.setRecording (false, true);
        recordButton.setTooltip ("Record the stream mix to a WAV file");
    }
}

void MainComponent::monitorClicked()
{
    monitorOutput.setOn (monitorButton.getToggleState());
    if (monitorButton.getToggleState() && monitorOutput.getError().isNotEmpty())
    {
        monitorButton.setToggleState (false, juce::dontSendNotification);
        monitorOutput.setOn (false);
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Monitor",
                                                "Couldn't open this Mac's speakers or headphones: " + monitorOutput.getError());
        return;
    }
    // Each time monitoring starts it starts on FX, the stream as it goes out.
    abButton.setToggleState (false, juce::dontSendNotification);
    rack.monitorDry = false;
    abButton.setVisible (monitorOutput.isOn());
    resized();
    monitorButton.setTooltip (monitorOutput.isOn() ? "Monitoring on " + monitorOutput.getDeviceName() + ". Click to stop."
                                                   : "Listen to the stream mix (after color) on this Mac's speakers, or headphones when plugged in");
}

void MainComponent::startRecording()
{
    const juce::File folder (settings.getValue ("recordFolder", Recorder::defaultFolder().getFullPathName()));
    juce::String error;
    if (! rack.recorder.start (folder, settings.getBoolValue ("recordRaw", false), error))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Record", error);
    updateRecordButton();
    updateStatus();
}

void MainComponent::updateAutoRecord()
{
    const float peakDb = juce::Decibels::gainToDecibels (rack.streamPeak.exchange (0.0f), -100.0f);
    if (! autoRecordOn)
        return;

    const auto now = (int64_t) juce::Time::getMillisecondCounterHiRes();
    switch (autoRecord.update (now, peakDb, rack.recorder.isRecording()))
    {
        case AutoRecord::Action::Start:
            startRecording();
            break;
        case AutoRecord::Action::Stop:
            rack.recorder.stop();
            updateRecordButton();
            updateStatus();
            break;
        case AutoRecord::Action::None:
            break;
    }
}

void MainComponent::recordClicked()
{
    if (! rack.recorder.isRecording())
    {
        startRecording();
        return;
    }

    // Stopping mid-service by accident would be costly, so ask.
    juce::Component::SafePointer<MainComponent> safeThis (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Stop recording?",
                                        "The file will be finished and saved in " + rack.recorder.getStreamFile().getParentDirectory().getFullPathName() + ".",
                                        "Stop", "Keep recording", this,
                                        juce::ModalCallbackFunction::create ([safeThis] (int result)
    {
        if (safeThis == nullptr || result != 1)
            return;
        safeThis->rack.recorder.stop();
        safeThis->autoRecord.stoppedByHand();
        safeThis->updateRecordButton();
        safeThis->updateStatus();
    }));
}

juce::PopupMenu MainComponent::buildRecordMenu() const
{
    const juce::File folder (settings.getValue ("recordFolder", Recorder::defaultFolder().getFullPathName()));
    juce::PopupMenu menu;
    menu.addItem (1, "Open recordings folder");
    menu.addItem (2, "Choose folder...  (" + folder.getFileName() + ")", ! rack.recorder.isRecording() && ! locked);
    menu.addSeparator();
    menu.addItem (3, "Also record the raw bus (before color)", ! rack.recorder.isRecording() && ! locked,
                  settings.getBoolValue ("recordRaw", false));
    menu.addSeparator();
    menu.addItem (5, "Record automatically when the stream has sound", ! locked, autoRecordOn);
    juce::PopupMenu stopAfter;
    const int stopMinutes = settings.getIntValue ("recordAutoStopMinutes", 5);
    for (int minutes : { 2, 5, 10, 20 })
        stopAfter.addItem (100 + minutes, juce::String (minutes) + " minutes of silence", autoRecordOn && ! locked, minutes == stopMinutes);
    menu.addSubMenu ("Stop automatic recordings after", stopAfter, autoRecordOn && ! locked);
    menu.addSeparator();
    menu.addItem (4, "WAV, 24-bit: about 1 GB per hour of stereo", false, false);
    return menu;
}

void MainComponent::recordMenuChosen (int result)
{
    const juce::File folder (settings.getValue ("recordFolder", Recorder::defaultFolder().getFullPathName()));
    juce::Component::SafePointer<MainComponent> safeThis (this);
    if (result == 1)
    {
        folder.createDirectory();
        folder.startAsProcess(); // opens it in Finder
    }
    else if (result == 2)
    {
        folderChooser = std::make_unique<juce::FileChooser> ("Where should recordings go?", folder);
        folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                    [safeThis] (const juce::FileChooser& chooser)
        {
            if (safeThis != nullptr && chooser.getResult() != juce::File())
            {
                safeThis->settings.setValue ("recordFolder", chooser.getResult().getFullPathName());
                safeThis->menuItemsChanged();
            }
        });
    }
    else if (result == 3)
    {
        settings.setValue ("recordRaw", ! settings.getBoolValue ("recordRaw", false));
    }
    else if (result == 5)
    {
        autoRecordOn = ! autoRecordOn;
        settings.setValue ("recordAuto", autoRecordOn);
    }
    else if (result > 100)
    {
        settings.setValue ("recordAutoStopMinutes", result - 100);
        autoRecord.setStopAfterSilenceMs ((int64_t) (result - 100) * 60000);
    }
    menuItemsChanged();
}

void MainComponent::showRecordMenu()
{
    juce::Component::SafePointer<MainComponent> safeThis (this);
    buildRecordMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&recordMenuButton), [safeThis] (int result)
    {
        if (safeThis != nullptr && result != 0)
            safeThis->recordMenuChosen (result);
    });
}

//==============================================================================
void MainComponent::askForText (const juce::String& heading, const juce::String& message, bool password,
                                std::function<void (juce::String)> onOk)
{
    auto* window = new juce::AlertWindow (heading, message, juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor ("text", {}, {}, password);
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<juce::AlertWindow> safeWindow (window);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([safeWindow, onOk] (int result)
    {
        if (result == 1 && safeWindow != nullptr)
            onOk (safeWindow->getTextEditorContents ("text"));
    }), true);

    // Put the cursor in the field, so the PIN can be typed straight away (also when the window
    // reopens after a wrong PIN).
    juce::MessageManager::callAsync ([safeWindow]
    {
        if (safeWindow != nullptr)
            if (auto* editor = safeWindow->getTextEditor ("text"))
                editor->grabKeyboardFocus();
    });
}

void MainComponent::askForUnlockPin (const juce::String& message)
{
    // A wrong PIN reopens the same window (empty) with a note, instead of a separate warning box.
    juce::Component::SafePointer<MainComponent> safeThis (this);
    askForText ("Unlock", message, true, [safeThis] (juce::String pin)
    {
        if (safeThis == nullptr)
            return;
        if (remote::hashPin (pin.trim()) == safeThis->settings.getValue ("pinHash"))
            safeThis->setLocked (false);
        else
            safeThis->askForUnlockPin ("That PIN didn't match. Try again.");
    });
}

void MainComponent::lockClicked()
{
    juce::Component::SafePointer<MainComponent> safeThis (this);

    if (locked)
    {
        askForUnlockPin ("Enter the engineer PIN.");
        return;
    }

    if (settings.getValue ("pinHash").isEmpty())
    {
        askForText ("Set engineer PIN", "Choose a PIN. Volunteers will need it to leave lock mode.", true,
                    [safeThis] (juce::String pin)
        {
            if (safeThis == nullptr || pin.trim().isEmpty())
                return;
            safeThis->settings.setValue ("pinHash", remote::hashPin (pin.trim()));
            safeThis->setLocked (true);
        });
        return;
    }

    setLocked (true);
}

//==============================================================================
juce::File MainComponent::getScenesFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("StreamRack Scenes");
    dir.createDirectory();
    return dir;
}

void MainComponent::saveScene (const juce::String& name)
{
    const auto file = getScenesFolder().getChildFile (juce::File::createLegalFileName (name.trim()) + sceneExtension);
    if (auto xml = rack.createStateTree().createXml(); xml == nullptr || ! xml->writeTo (file))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save scene",
                                                "Couldn't write " + file.getFullPathName());
}

void MainComponent::loadScene (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Load scene",
                                                "Couldn't read " + file.getFileName());
        return;
    }

    pluginWindows.closeAll();
    rack.restoreStateTree (juce::ValueTree::fromXml (*xml));
    settings.setValue ("lastScene", file.getFileNameWithoutExtension());
    refreshAll();
}

juce::Array<juce::File> MainComponent::sceneFiles() const
{
    auto files = getScenesFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + sceneExtension);
    files.sort();
    return files;
}

juce::PopupMenu MainComponent::buildScenesMenu (const juce::Array<juce::File>& files) const
{
    const auto current = settings.getValue ("lastScene");
    juce::PopupMenu menu, deleteMenu;
    menu.addSectionHeader ("Recall scene");
    for (int i = 0; i < files.size(); ++i)
    {
        const auto name = files[i].getFileNameWithoutExtension();
        menu.addItem (100 + i, name, true, name == current);
        deleteMenu.addItem (1000 + i, name);
    }
    if (files.isEmpty())
        menu.addItem (-1, "(no scenes saved yet)", false);

    if (! locked)
    {
        menu.addSeparator();
        menu.addItem (1, "Save current as...");
        menu.addSubMenu ("Delete scene", deleteMenu, ! files.isEmpty());
        menu.addItem (2, "Show scenes folder");
    }
    return menu;
}

void MainComponent::sceneChosen (int result, const juce::Array<juce::File>& files)
{
    juce::Component::SafePointer<MainComponent> safeThis (this);
    if (result == 1)
    {
        askForText ("Save scene", "Name for this scene (e.g. Sabbath Worship, Sabbath School)", false, [safeThis] (juce::String name)
        {
            if (safeThis != nullptr && name.trim().isNotEmpty())
            {
                safeThis->saveScene (name);
                safeThis->settings.setValue ("lastScene", juce::File::createLegalFileName (name.trim()));
                safeThis->menuItemsChanged();
            }
        });
    }
    else if (result == 2)
    {
        getScenesFolder().revealToUser();
    }
    else if (result >= 1000 && result - 1000 < files.size())
    {
        files[result - 1000].moveToTrash();
        menuItemsChanged();
    }
    else if (result >= 100 && result - 100 < files.size())
    {
        loadScene (files[result - 100]);
        menuItemsChanged();
    }
}

void MainComponent::showScenesMenu()
{
    const auto files = sceneFiles();
    juce::Component::SafePointer<MainComponent> safeThis (this);
    buildScenesMenu (files).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&scenesButton),
                                           [safeThis, files] (int result)
    {
        if (safeThis != nullptr && result != 0)
            safeThis->sceneChosen (result, files);
    });
}

//==============================================================================
juce::StringArray MainComponent::getMenuBarNames()
{
    return { "Audio", "Plugins", "Scenes", "Record" };
}

juce::PopupMenu MainComponent::getMenuForIndex (int topLevelMenuIndex, const juce::String&)
{
    juce::PopupMenu menu;
    if (topLevelMenuIndex == 0)
    {
        menu.addItem (1, "Audio Settings...", ! locked);
        menu.addItem (2, "Connect to WING...", ! locked);
        menu.addSeparator();
        const bool remoteOn = remoteApi != nullptr && remoteApi->isRunning();
        menu.addItem (3, "Remote control on the network", ! locked, remoteOn);
        menu.addItem (4, "Remote address...", remoteOn);
    }
    else if (topLevelMenuIndex == 1)
        menu.addItem (1, "Scan and Manage Plugins...", ! locked);
    else if (topLevelMenuIndex == 2)
        menu = buildScenesMenu (sceneFiles());
    else
        menu = buildRecordMenu();
    return menu;
}

void MainComponent::menuItemSelected (int menuItemID, int topLevelMenuIndex)
{
    if (topLevelMenuIndex == 0 && menuItemID == 1 && ! locked)
        showAudioSettings();
    else if (topLevelMenuIndex == 0 && menuItemID == 2 && ! locked)
        showConnectDialog();
    else if (topLevelMenuIndex == 0 && menuItemID == 3 && ! locked)
        setRemoteOn (remoteApi == nullptr || ! remoteApi->isRunning(), true);
    else if (topLevelMenuIndex == 0 && menuItemID == 4)
        showRemoteAddress();
    else if (topLevelMenuIndex == 1 && menuItemID == 1 && ! locked)
        showPluginScanner();
    else if (topLevelMenuIndex == 2)
        sceneChosen (menuItemID, sceneFiles());
    else if (topLevelMenuIndex == 3)
        recordMenuChosen (menuItemID);
}

//==============================================================================
void MainComponent::setRemoteOn (bool on, bool showAddress)
{
    settings.setValue ("remoteOn", on);
    if (! on)
    {
        remoteApi.reset();
        menuItemsChanged();
        return;
    }

    if (remoteApi == nullptr)
    {
        remote::RemoteApi::Hooks hooks;
        hooks.isLocked = [this] { return locked; };
        hooks.setRecording = [this] (bool record)
        {
            if (record && ! rack.recorder.isRecording())
            {
                startRecording();
            }
            else if (! record && rack.recorder.isRecording())
            {
                rack.recorder.stop();
                autoRecord.stoppedByHand();
                updateRecordButton();
                updateStatus();
            }
        };
        remoteApi = std::make_unique<remote::RemoteApi> (rack, wingClient, settings, std::move (hooks));
    }
    if (! remoteApi->start (settings.getIntValue ("remotePort", remote::RemoteApi::defaultPort)))
    {
        remoteApi.reset();
        settings.setValue ("remoteOn", false);
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Remote control",
                                                "StreamRack couldn't open a network port for the remote.", "OK", this);
    }
    else if (showAddress)
    {
        showRemoteAddress();
    }
    menuItemsChanged();
}

void MainComponent::showRemoteAddress()
{
    if (remoteApi == nullptr || ! remoteApi->isRunning())
        return;
    auto addresses = remoteApi->getAddresses();
    juce::String message;
    message << "On an iPad or phone on the same network, open Safari or Chrome and go to:\n\n";
    if (addresses.isEmpty())
        message << "(this Mac has no network address right now)\n";
    for (const auto& a : addresses)
        message << "    " << a << "\n";
    message << "\nAnyone on the network can watch and listen. Changes need the Lock PIN";
    message << (settings.getValue ("pinHash").isEmpty() ? " (set one with Lock first)." : ".");
    message << " While StreamRack is locked here, the remote can only watch and record.";
    message << "\n\nTip: in Safari, Share > Add to Home Screen makes it an app icon.";
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Remote control", message, "OK", this);
}

void MainComponent::showAudioSettings()
{
    auto* selector = new juce::AudioDeviceSelectorComponent (deviceManager, 0, maxInputs, 1, maxInputs,
                                                             false, false, false, false);
    selector->setSize (560, 520);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector);
    options.dialogTitle = "Audio Device";
    options.dialogBackgroundColour = colours::panel;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.componentToCentreAround = this;
    options.launchAsync();
}

void MainComponent::showPluginScanner()
{
    auto& host = rack.getHost();
    auto* list = new juce::PluginListComponent (host.formats, host.knownPlugins, host.getDeadMansPedalFile(),
                                                &settings, false);
    list->setSize (720, 520);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (list);
    options.dialogTitle = "Plugins (click Options... > Scan for new or updated VST3/AU plug-ins)";
    options.dialogBackgroundColour = colours::panel;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.componentToCentreAround = this;
    options.launchAsync();
}
} // namespace sr::ui
