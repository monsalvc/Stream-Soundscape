#pragma once

#include "Console/ChannelGroups.h"
#include "Console/WingClient.h"
#include "BusEqEditor.h"
#include "Widgets.h"

namespace sr::ui
{
// One console channel as a condensed fader strip: scribble strip, the send to the stream bus
// drawn as a fader, the channel's input meter, the send's ON button and the channel's mute light.
// When editing is allowed, the fader and ON button change the send (the stream only).
class SourceTile : public juce::Component
{
public:
    static constexpr int width = 72, minHeight = 200;

    void update (const wing::SourceState&, int index);
    void setEditable (bool);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    std::function<void (float db)> onSendLevel;
    std::function<void (bool on)> onSendOn;
    std::function<void (float pan)> onSendPan; // -100..100, the channel's pan in the stream bus
    void setPanAvailable (bool); // only bus targets have a send pan
    std::function<void()> onLockedClick; // touched while editing isn't allowed

    // Choosing channels for a group: a click adds or removes the strip instead of moving it.
    void setGroupMode (bool choosing, bool member);
    std::function<void()> onGroupToggle;

private:
    wing::SourceState source;
    int index = 0;
    float meterDb = -100.0f;
    bool editable = false, dragging = false, panDragging = false, groupMode = false, groupMember = false, panAvailable = true;
    float dragStartDb = 0.0f, dragStartPan = 0.0f;
    juce::Rectangle<int> faderArea, onArea, panArea;
};

// The stream bus itself as a master strip: its fader, stereo meter and mute. When editing is
// allowed, the fader and MUTE change the stream bus (which only the stream hears).
class MixTile : public juce::Component
{
public:
    void update (const wing::MixState&, const wing::Target&, bool metersFlowing);
    void setEditable (bool);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    std::function<void (float db)> onFader;
    std::function<void (bool mute)> onMute;
    std::function<void()> onLockedClick;
    std::function<void()> onEqClick; // opens the bus EQ (looking is allowed even when locked)

private:
    wing::MixState mix;
    wing::Target target;
    bool meters = false, editable = false, dragging = false;
    float meterL = -100.0f, meterR = -100.0f, dragStartDb = 0.0f;
    juce::Rectangle<int> faderArea, muteArea, eqArea;
};

// A tile in the WING Mix sidebar: a bank of channels or a virtual group, with a mini meter per
// channel and its name. Click to show those strips.
class NavTile : public juce::Button
{
public:
    explicit NavTile (const juce::String& name) : juce::Button (name) {}
    void setLevels (std::vector<float> levelsDb);
    void setSelected (bool);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    std::vector<float> levels; // dB, with meter ballistics
    bool selected = false;
};

// The WING mix for the stream: the console channels that feed the stream bus, read from the
// WING over the network (who is talking, what is on the stream, what is muted or turned down).
// While connected (and not locked), the sends and the stream bus fader and mute can be changed here.
// Tabs on the left show virtual groups of channels ("Voices", "Instruments", ...) chosen by hand.
class ConsolePanel : public juce::Component, private juce::Timer
{
public:
    ConsolePanel (wing::WingClient&, juce::PropertiesFile&);
    ~ConsolePanel() override;

    void setLocked (bool);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshTargets();
    void targetChosen();
    void layoutTiles();
    void updateEditable();
    juce::String lockedReason() const;
    void showLockedReason();
    juce::String statusText() const;
    bool showsSource (int index) const;

    // Sidebar: banks of channels, or virtual groups.
    void setGroupsView (bool);
    void rebuildNav();
    void selectNav (int index); // bank or group number in the current view
    std::vector<int> sourcesOf (int navIndex) const;
    void saveGroups();
    void setChoosing (bool);
    void showGroupMenu();
    void addGroup();

    wing::WingClient& client;
    juce::PropertiesFile& settings;
    wing::ConsoleState state;
    wing::ConsoleState::Status lastStatus = wing::ConsoleState::Status::Off;
    bool locked = false;

    juce::ComboBox targetBox;
    wing::ChannelGroups groups;
    bool groupsView = false, choosing = false;
    int currentBank = 0, currentGroup = -1;
    juce::TextButton channelsButton { "Channels" }, groupsButton { "Virtual Groups" };
    juce::Label mixTargetLabel { {}, "Mix Target" };
    juce::TextButton addGroupButton { "+ New group" }, chooseButton { "Choose channels" }, groupMenuButton { "Rename / delete" };
    juce::OwnedArray<NavTile> navTiles;
    juce::Rectangle<int> navArea;
    MixTile mixTile;
    BusEqEditor eqEditor; // over the strips while open
    juce::OwnedArray<SourceTile> tiles;
    juce::Component tileContainer;
    juce::Viewport viewport;
    juce::StringArray targetNames;
    std::vector<bool> shown;

    juce::Rectangle<int> statusArea, hintArea;
    juce::Label lockedNote;
    juce::uint32 lockedNoteUntil = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConsolePanel)
};

// Find the console on the network, type its address, or start the demo console.
class ConnectPanel : public juce::Component
{
public:
    ConnectPanel (const juce::String& currentHost, bool connected);
    ~ConnectPanel() override;

    std::function<void (juce::String host)> onConnect;
    std::function<void()> onDemo, onDisconnect;
    std::function<juce::String()> getDiagnostics;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void search();
    void close();

    juce::TextButton searchButton { "Search the network" }, connectButton { "Connect" },
        demoButton { "Demo console" }, disconnectButton { "Disconnect" }, diagnosticsButton { "Copy diagnostics" };
    juce::TextEditor address;
    juce::OwnedArray<juce::TextButton> found;
    juce::String searchMessage;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
};
} // namespace sr::ui
