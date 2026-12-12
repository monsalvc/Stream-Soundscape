#include "PluginUi.h"

namespace sr::ui
{
namespace
{
    class PluginWindow : public juce::DocumentWindow
    {
    public:
        PluginWindow (juce::AudioPluginInstance& plugin, std::function<void()> onCloseRequest)
            : DocumentWindow (plugin.getName(), colours::panel, DocumentWindow::closeButton),
              onClose (std::move (onCloseRequest))
        {
            setUsingNativeTitleBar (true);

            juce::AudioProcessorEditor* editor = plugin.hasEditor() ? plugin.createEditorIfNeeded() : nullptr;
            if (editor == nullptr)
                editor = new juce::GenericAudioProcessorEditor (plugin);

            setContentOwned (editor, true);
            setResizable (editor->isResizable(), false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        ~PluginWindow() override { clearContentComponent(); }

        void closeButtonPressed() override { onClose(); }

    private:
        std::function<void()> onClose;
    };
} // namespace

void PluginWindows::open (PluginSlot& slot)
{
    auto* plugin = slot.getPlugin();
    if (plugin == nullptr)
        return;

    if (auto it = windows.find (&slot); it != windows.end())
    {
        it->second->toFront (true);
        return;
    }

    juce::WeakReference<PluginWindows> weakThis (this);
    auto* slotPtr = &slot;
    windows[&slot] = std::make_unique<PluginWindow> (*plugin, [weakThis, slotPtr]
    {
        // Defer: the window can't delete itself from inside its own callback.
        juce::MessageManager::callAsync ([weakThis, slotPtr]
        {
            if (weakThis != nullptr)
                weakThis->close (*slotPtr);
        });
    });
}

//==============================================================================
void PowerButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto size = (float) juce::jmin (getWidth(), getHeight()) - 2.0f;
    const auto circle = getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
    const bool on = getToggleState();
    auto fill = on ? colours::green : colours::background;
    if (highlighted || down)
        fill = fill.brighter (0.15f);
    g.setColour (fill);
    g.fillEllipse (circle);
    g.setColour (on ? colours::green.brighter (0.2f) : colours::outline);
    g.drawEllipse (circle.reduced (0.5f), 1.0f);

    // Power symbol: an open ring with a line through the gap.
    const auto icon = circle.reduced (size * 0.27f);
    const float stroke = juce::jmax (1.5f, size * 0.09f);
    juce::Path ring;
    ring.addCentredArc (icon.getCentreX(), icon.getCentreY(), icon.getWidth() * 0.5f, icon.getHeight() * 0.5f, 0.0f,
                        juce::MathConstants<float>::pi * 0.22f, juce::MathConstants<float>::twoPi - juce::MathConstants<float>::pi * 0.22f, true);
    g.setColour (on ? colours::onAccent : colours::dim);
    g.strokePath (ring, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.drawLine (icon.getCentreX(), icon.getY() - stroke * 0.3f, icon.getCentreX(), icon.getCentreY(), stroke);
}

SlotButton::SlotButton (RackProcessor& r, PluginWindows& w) : rack (r), windows (w)
{
    power.setTooltip ("Turn this insert on or off (off passes the sound through untouched)");
    power.onClick = [this]
    {
        if (slot != nullptr)
            slot->bypassed = ! power.getToggleState();
        refresh();
    };
    addChildComponent (power);
    refresh();
}

void SlotButton::resized()
{
    const int s = juce::jmin (getHeight() - 6, 20);
    power.setBounds (getWidth() - s - 5, (getHeight() - s) / 2, s, s);
}

void SlotButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto& lf = getLookAndFeel();
    lf.drawButtonBackground (g, *this, findColour (getToggleState() ? buttonOnColourId : buttonColourId), highlighted, down);

    // The name, kept clear of the on/off switch.
    auto area = getLocalBounds().reduced (6, 0);
    if (power.isVisible())
        area.setRight (power.getX() - 4);
    g.setColour (findColour (textColourOffId));
    g.setFont (lf.getTextButtonFont (*this, getHeight()));
    g.drawFittedText (getButtonText(), area, juce::Justification::centred, 1, 0.8f);
}

void SlotButton::setSlot (PluginSlot* newSlot)
{
    slot = newSlot;
    refresh();
}

void SlotButton::refresh()
{
    if (slot == nullptr || slot->getPlugin() == nullptr)
    {
        setButtonText (emptyText);
        setColour (juce::TextButton::buttonColourId, colours::panelRaised);
        setColour (juce::TextButton::textColourOffId, colours::dim);
        power.setVisible (false);
        repaint();
        return;
    }

    setButtonText (slot->getPluginName());
    setColour (juce::TextButton::buttonColourId, slot->bypassed ? colours::panelRaised : colours::accent.darker (0.6f));
    setColour (juce::TextButton::textColourOffId, slot->bypassed ? colours::dim : colours::text);
    power.setToggleState (! slot->bypassed, juce::dontSendNotification);
    power.setVisible (true);
    repaint();
}

void SlotButton::load (const juce::PluginDescription& desc)
{
    juce::String error;
    if (! rack.loadPlugin (*slot, &desc, error))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't load plugin",
                                                desc.name + "\n\n" + error);
        return;
    }

    refresh();
    windows.open (*slot);
}

void SlotButton::clicked()
{
    if (slot == nullptr)
        return;

    const auto effects = rack.getHost().getEffects();
    const bool hasPlugin = slot->getPlugin() != nullptr;

    juce::PopupMenu pluginMenu;
    if (effects.isEmpty())
        pluginMenu.addItem (-1, "No plugins scanned yet. Use Plugins > Scan and Manage Plugins in the menu bar.", false);
    else
        juce::KnownPluginList::addToMenu (pluginMenu, effects, juce::KnownPluginList::sortByManufacturer,
                                          hasPlugin ? slot->getPlugin()->getPluginDescription().createIdentifierString()
                                                    : juce::String());

    juce::PopupMenu menu;
    if (hasPlugin)
    {
        menu.addItem (1, "Open editor");
        menu.addItem (2, "Off (bypass)", true, slot->bypassed);
        menu.addItem (3, "Remove");
        menu.addSeparator();
        menu.addSubMenu ("Replace with", pluginMenu);
    }
    else
    {
        menu = pluginMenu;
    }

    juce::Component::SafePointer<SlotButton> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safeThis, effects] (int result)
    {
        if (safeThis == nullptr || result == 0)
            return;

        auto& self = *safeThis;
        if (result == 1)
            self.windows.open (*self.slot);
        else if (result == 2)
            self.slot->bypassed = ! self.slot->bypassed;
        else if (result == 3)
        {
            juce::String error;
            self.rack.loadPlugin (*self.slot, nullptr, error);
        }
        else if (const int index = juce::KnownPluginList::getIndexChosenByMenu (effects, result); index >= 0)
            self.load (effects.getReference (index));

        if (safeThis != nullptr)
            safeThis->refresh();
    });
}
} // namespace sr::ui
