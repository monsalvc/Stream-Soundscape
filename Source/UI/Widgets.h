#pragma once

#include "Theme.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace sr::ui
{
using Apvts = juce::AudioProcessorValueTreeState;

// Vertical peak meter with a short peak hold. Feed it a linear peak every UI frame.
class Meter : public juce::Component
{
public:
    void setLevel (float linearPeak)
    {
        const float db = juce::Decibels::gainToDecibels (linearPeak, -100.0f);
        level = db > level ? db : juce::jmax (db, level - 1.5f);

        if (db >= holdDb)
        {
            holdDb = db;
            holdFrames = 45;
        }
        else if (--holdFrames <= 0)
        {
            holdDb = juce::jmax (-100.0f, holdDb - 1.0f);
        }

        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (colours::background);
        g.fillRoundedRectangle (r, 2.0f);

        const auto yFor = [&] (float db) { return r.getBottom() - r.getHeight() * proportion (db); };

        // Coloured gradient clipped to the current level.
        juce::ColourGradient grad (colours::green, 0, r.getBottom(), colours::red, 0, r.getY(), false);
        grad.addColour (proportion (-18.0f), colours::green);
        grad.addColour (proportion (-6.0f), colours::amber);
        g.setGradientFill (grad);
        const float top = yFor (level);
        g.fillRect (r.withTop (top));

        if (holdDb > minDb)
        {
            g.setColour (holdDb > -0.5f ? colours::red : colours::text);
            g.fillRect (r.getX(), yFor (holdDb) - 1.0f, r.getWidth(), 2.0f);
        }
    }

    static float proportion (float db) { return juce::jlimit (0.0f, 1.0f, (db - minDb) / (maxDb - minDb)); }

private:
    static constexpr float minDb = -60.0f, maxDb = 6.0f;
    float level = -100.0f, holdDb = -100.0f;
    int holdFrames = 0;
};

// Rotary knob with a caption, attached to a parameter.
class Knob : public juce::Component
{
public:
    explicit Knob (const juce::String& caption)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        slider.setPopupDisplayEnabled (false, false, nullptr);
        addAndMakeVisible (slider);

        label.setText (caption, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centred);
        label.setFont (juce::FontOptions (10.0f));
        label.setColour (juce::Label::textColourId, colours::dim);
        addAndMakeVisible (label);
    }

    void attach (Apvts& state, const juce::String& paramId)
    {
        attachment.reset();
        attachment = std::make_unique<Apvts::SliderAttachment> (state, paramId, slider);
        slider.setDoubleClickReturnValue (true, state.getParameter (paramId)->convertFrom0to1 (
                                                    state.getParameter (paramId)->getDefaultValue()));
    }

    void resized() override
    {
        auto r = getLocalBounds();
        label.setBounds (r.removeFromTop (14));
        slider.setBounds (r);
    }

    juce::Slider slider;

private:
    juce::Label label;
    std::unique_ptr<Apvts::SliderAttachment> attachment;
};

// Latching button attached to a bool parameter.
class Toggle : public juce::TextButton
{
public:
    explicit Toggle (const juce::String& buttonText, juce::Colour onColour = colours::accent) : TextButton (buttonText)
    {
        setClickingTogglesState (true);
        setColour (juce::TextButton::buttonOnColourId, onColour);
    }

    void attach (Apvts& state, const juce::String& paramId)
    {
        attachment.reset();
        attachment = std::make_unique<Apvts::ButtonAttachment> (state, paramId, *this);
    }

private:
    std::unique_ptr<Apvts::ButtonAttachment> attachment;
};

// Round on/off button with a headphone symbol (the Monitor button). Orange when on.
class HeadphoneButton : public juce::Button
{
public:
    HeadphoneButton() : juce::Button ("Monitor") { setClickingTogglesState (true); }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto size = (float) juce::jmin (getWidth(), getHeight()) - 2.0f;
        const auto circle = getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
        const bool on = getToggleState();
        auto fill = on ? colours::accent : colours::panelRaised;
        if (highlighted || down)
            fill = fill.brighter (0.15f);
        g.setColour (fill);
        g.fillEllipse (circle);
        g.setColour (on ? colours::accent.brighter (0.3f) : colours::outline);
        g.drawEllipse (circle.reduced (0.5f), 1.0f);

        // Headphones: a headband arc and two ear cups.
        const auto icon = circle.reduced (size * 0.25f);
        const auto ink = on ? colours::onAccent : colours::text;
        juce::Path band;
        band.addCentredArc (icon.getCentreX(), icon.getCentreY() + icon.getHeight() * 0.08f, icon.getWidth() * 0.45f,
                            icon.getHeight() * 0.45f, 0.0f, -juce::MathConstants<float>::halfPi * 1.05f,
                            juce::MathConstants<float>::halfPi * 1.05f, true);
        g.setColour (ink);
        g.strokePath (band, juce::PathStrokeType (size * 0.07f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        const float cupW = icon.getWidth() * 0.24f, cupH = icon.getHeight() * 0.42f;
        const float cupY = icon.getCentreY() + icon.getHeight() * 0.02f;
        g.fillRoundedRectangle (icon.getX() + icon.getWidth() * 0.02f, cupY, cupW, cupH, cupW * 0.35f);
        g.fillRoundedRectangle (icon.getRight() - icon.getWidth() * 0.02f - cupW, cupY, cupW, cupH, cupW * 0.35f);
    }
};

// A/B switch for the monitor: FX (the finished stream mix) or DRY (the bus as it came in).
// Toggle state true = DRY. Click anywhere to flip.
class ABButton : public juce::Button
{
public:
    ABButton() : juce::Button ("A/B") { setClickingTogglesState (true); }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f, 3.0f);
        const float radius = r.getHeight() * 0.5f;
        g.setColour (highlighted || down ? colours::panelRaised.brighter (0.15f) : colours::panelRaised);
        g.fillRoundedRectangle (r, radius);

        const bool dryOn = getToggleState();
        auto fxHalf = r.withWidth (r.getWidth() * 0.5f);
        auto dryHalf = r.withLeft (fxHalf.getRight());
        auto lit = (dryOn ? dryHalf : fxHalf).reduced (2.0f);
        g.setColour (dryOn ? colours::green : colours::accent);
        g.fillRoundedRectangle (lit, lit.getHeight() * 0.5f);
        g.setColour (colours::outline);
        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);

        g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
        g.setColour (dryOn ? colours::dim : colours::onAccent);
        g.drawText ("FX", fxHalf, juce::Justification::centred);
        g.setColour (dryOn ? colours::onAccent : colours::dim);
        g.drawText ("DRY", dryHalf, juce::Justification::centred);
    }
};

// Round record button: a red dot when idle; while recording, a red circle with a dot that blinks.
class RecordButton : public juce::Button
{
public:
    RecordButton() : juce::Button ("Record") {}

    void setRecording (bool isRecording, bool blinkOn)
    {
        if (isRecording == recording && blinkOn == blink)
            return;
        recording = isRecording;
        blink = blinkOn;
        repaint();
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto size = (float) juce::jmin (getWidth(), getHeight()) - 2.0f;
        const auto circle = getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
        auto fill = recording ? colours::red : colours::panelRaised;
        if (highlighted || down)
            fill = fill.brighter (0.15f);
        g.setColour (fill);
        g.fillEllipse (circle);
        g.setColour (recording ? colours::red.brighter (0.4f) : colours::outline);
        g.drawEllipse (circle.reduced (0.5f), 1.0f);

        const auto dot = circle.withSizeKeepingCentre (size * 0.42f, size * 0.42f);
        g.setColour (recording ? (blink ? colours::text : colours::text.withAlpha (0.35f)) : colours::red);
        g.fillEllipse (dot);
    }

private:
    bool recording = false, blink = true;
};

// Lays knobs out left to right inside an area.
inline void layoutRow (juce::Rectangle<int> area, std::initializer_list<juce::Component*> items, int itemWidth)
{
    for (auto* c : items)
        c->setBounds (area.removeFromLeft (itemWidth));
}
} // namespace sr::ui
