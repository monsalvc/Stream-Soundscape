#pragma once

#include "Console/WingProtocol.h"
#include "Theme.h"

namespace sr::ui
{
// The stream bus's own EQ on the WING, drawn as a curve with a handle per band:
// low shelf (L), six parametric bands (1-6) and high shelf (H).
// Drag a handle to change frequency (sideways) and gain (up and down), scroll on it for Q,
// double-click it to put its gain back to 0. Only the stream hears this bus, never the house.
class BusEqEditor : public juce::Component
{
public:
    BusEqEditor();

    void update (const wing::MixEq&, const wing::Target&, const juce::String& mixName);
    void setEditable (bool);

    std::function<void (int band, wing::EqBand)> onBandChange;
    std::function<void (bool on)> onEqOn;
    std::function<void()> onClose, onLockedClick;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static juce::String bandLabel (int band);

private:
    float xForFreq (float freq) const;
    float freqForX (float x) const;
    float yForGain (float db) const;
    float gainForY (float y) const;
    juce::Point<float> handleFor (int band) const;
    int bandAt (juce::Point<float>) const;
    void change (int band, wing::EqBand);
    void flatten();

    wing::MixEq eq;
    wing::Target target;
    juce::String name;
    bool editable = false;
    int selected = 1, hovered = -1, dragging = -1;
    wing::EqBand dragStart;
    juce::Point<float> dragStartPos;

    juce::Rectangle<int> header, graph, readout;
    juce::TextButton onButton { "EQ ON" }, flatButton { "Flat" }, doneButton { "Done" };
};
} // namespace sr::ui
