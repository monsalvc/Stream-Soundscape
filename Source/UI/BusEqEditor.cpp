#include "BusEqEditor.h"
#include "Console/EqCurve.h"

namespace sr::ui
{
namespace
{
    constexpr float graphRangeDb = 18.0f; // the graph shows -18..+18 dB; bands go to +/-15

    juce::Colour bandColour (int band)
    {
        static const juce::Colour colours[] = { juce::Colour (0xfff5751c), juce::Colour (0xfffca26e), juce::Colour (0xfff2c14e),
                                                juce::Colour (0xff9cc9b4), juce::Colour (0xff5fc2b5), juce::Colour (0xff6fa8dc),
                                                juce::Colour (0xff9d8df1), juce::Colour (0xffd98ee0) };
        return colours[juce::jlimit (0, wing::numEqBands - 1, band)];
    }

    juce::String formatFreq (float f)
    {
        return f >= 1000.0f ? juce::String (f / 1000.0f, f >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz";
    }

    juce::String formatGain (float g)
    {
        return (g > 0.05f ? "+" : "") + juce::String (g, 1) + " dB";
    }
} // namespace

juce::String BusEqEditor::bandLabel (int band)
{
    return band == 0 ? juce::String ("L") : band == wing::numEqBands - 1 ? juce::String ("H") : juce::String (band);
}

BusEqEditor::BusEqEditor()
{
    onButton.setClickingTogglesState (true);
    onButton.setColour (juce::TextButton::buttonOnColourId, colours::green.darker (0.3f));
    onButton.setColour (juce::TextButton::textColourOnId, colours::onAccent);
    onButton.setTooltip ("Turn the stream bus EQ on the WING on or off");
    onButton.onClick = [this]
    {
        if (! editable)
        {
            onButton.setToggleState (eq.on, juce::dontSendNotification);
            if (onLockedClick)
                onLockedClick();
            return;
        }
        if (onEqOn)
            onEqOn (onButton.getToggleState());
    };
    flatButton.setTooltip ("Set every band's gain to 0 dB (frequencies and Q stay)");
    flatButton.onClick = [this] { flatten(); };
    doneButton.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    for (auto* b : { &onButton, &flatButton, &doneButton })
        addAndMakeVisible (b);
}

void BusEqEditor::update (const wing::MixEq& newEq, const wing::Target& newTarget, const juce::String& mixName)
{
    // While dragging, keep what's on screen: the console's echo can lag behind the mouse.
    if (dragging < 0)
        eq = newEq;
    else
        eq.on = newEq.on;
    target = newTarget;
    name = mixName;
    onButton.setToggleState (eq.on, juce::dontSendNotification);
    repaint();
}

void BusEqEditor::setEditable (bool shouldEdit)
{
    editable = shouldEdit;
    if (! editable)
        dragging = -1;
    flatButton.setEnabled (editable);
    repaint();
}

//==============================================================================
float BusEqEditor::xForFreq (float freq) const
{
    const auto t = std::log (freq / wing::eqMinFreq) / std::log (wing::eqMaxFreq / wing::eqMinFreq);
    return (float) graph.getX() + t * (float) graph.getWidth();
}

float BusEqEditor::freqForX (float x) const
{
    const auto t = juce::jlimit (0.0f, 1.0f, (x - (float) graph.getX()) / (float) graph.getWidth());
    return wing::eqMinFreq * std::pow (wing::eqMaxFreq / wing::eqMinFreq, t);
}

float BusEqEditor::yForGain (float db) const
{
    return (float) graph.getCentreY() - db / graphRangeDb * (float) graph.getHeight() * 0.5f;
}

float BusEqEditor::gainForY (float y) const
{
    return ((float) graph.getCentreY() - y) / ((float) graph.getHeight() * 0.5f) * graphRangeDb;
}

juce::Point<float> BusEqEditor::handleFor (int band) const
{
    const auto& b = eq.bands[(size_t) band];
    return { xForFreq (b.freq), yForGain (b.gain) };
}

int BusEqEditor::bandAt (juce::Point<float> p) const
{
    int best = -1;
    float bestDistance = 16.0f;
    for (int b = 0; b < wing::numEqBands; ++b)
        if (const auto d = handleFor (b).getDistanceFrom (p); d < bestDistance)
        {
            best = b;
            bestDistance = d;
        }
    return best;
}

void BusEqEditor::change (int band, wing::EqBand b)
{
    b.gain = juce::jlimit (wing::eqMinGain, wing::eqMaxGain, b.gain);
    b.freq = juce::jlimit (wing::eqMinFreq, wing::eqMaxFreq, b.freq);
    b.q = juce::jlimit (wing::eqMinQ, wing::eqMaxQ, b.q);
    eq.bands[(size_t) band] = b;
    if (onBandChange)
        onBandChange (band, b);
    repaint();
}

void BusEqEditor::flatten()
{
    if (! editable)
        return;
    for (int b = 0; b < wing::numEqBands; ++b)
        if (std::abs (eq.bands[(size_t) b].gain) > 0.01f)
        {
            auto band = eq.bands[(size_t) b];
            band.gain = 0.0f;
            change (b, band);
        }
}

//==============================================================================
void BusEqEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 6.0f, 1.0f);

    // Header.
    auto h = header;
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    g.drawText (target.label().toUpperCase() + (name.isNotEmpty() ? "  " + name : juce::String()) + "  EQ", h.removeFromLeft (300),
                juce::Justification::centredLeft);
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("On the WING. Only the stream hears it; the house mix is untouched.", h.withTrimmedRight (250),
                juce::Justification::centredLeft);

    // Graph background, grid and labels.
    g.setColour (colours::background);
    g.fillRoundedRectangle (graph.toFloat(), 4.0f);
    g.setFont (juce::FontOptions (9.5f));
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const auto x = xForFreq (f);
        g.setColour (colours::outline.withAlpha (0.6f));
        g.drawVerticalLine ((int) x, (float) graph.getY(), (float) graph.getBottom());
        g.setColour (colours::dim);
        g.drawText (f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f),
                    juce::Rectangle<float> (x - 20.0f, (float) graph.getBottom() - 14.0f, 40.0f, 12.0f), juce::Justification::centred);
    }
    for (float db : { -15.0f, -10.0f, -5.0f, 0.0f, 5.0f, 10.0f, 15.0f })
    {
        const auto y = yForGain (db);
        g.setColour (juce::exactlyEqual (db, 0.0f) ? colours::dim.withAlpha (0.7f) : colours::outline.withAlpha (0.5f));
        g.drawHorizontalLine ((int) y, (float) graph.getX(), (float) graph.getRight());
        g.setColour (colours::dim);
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> ((float) graph.getX() + 4.0f, y - 7.0f, 30.0f, 14.0f),
                    juce::Justification::centredLeft);
    }

    // The combined curve.
    juce::Path curve;
    for (int px = 0; px <= graph.getWidth(); px += 2)
    {
        const float x = (float) (graph.getX() + px);
        const float y = juce::jlimit ((float) graph.getY(), (float) graph.getBottom(),
                                      yForGain ((float) wing::eqResponseDb (eq, freqForX (x))));
        if (px == 0)
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);
    }
    const auto curveColour = eq.on ? colours::accent : colours::dim;
    juce::Path fill (curve);
    fill.lineTo ((float) graph.getRight(), yForGain (0.0f));
    fill.lineTo ((float) graph.getX(), yForGain (0.0f));
    fill.closeSubPath();
    g.setColour (curveColour.withAlpha (0.15f));
    g.fillPath (fill);
    g.setColour (curveColour);
    g.strokePath (curve, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Band handles.
    for (int b = 0; b < wing::numEqBands; ++b)
    {
        const auto p = handleFor (b);
        const bool active = b == selected || b == hovered || b == dragging;
        const float size = active ? 22.0f : 18.0f;
        auto colour = bandColour (b);
        if (! eq.on)
            colour = colour.withSaturation (0.15f);
        g.setColour (colour.withAlpha (active ? 1.0f : 0.85f));
        g.fillEllipse (juce::Rectangle<float> (size, size).withCentre (p));
        if (b == selected)
        {
            g.setColour (colours::text);
            g.drawEllipse (juce::Rectangle<float> (size + 4.0f, size + 4.0f).withCentre (p), 1.5f);
        }
        g.setColour (colours::onAccent);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (bandLabel (b), juce::Rectangle<float> (size, size).withCentre (p), juce::Justification::centred);
    }

    if (! eq.known)
    {
        g.setColour (colours::amber);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText ("Waiting for the console to send this bus's EQ...", graph.withTrimmedTop (10).removeFromTop (20),
                    juce::Justification::centred);
    }

    // Readout: every band, the selected one highlighted.
    auto r = readout;
    const int cellW = r.getWidth() / wing::numEqBands;
    for (int b = 0; b < wing::numEqBands; ++b)
    {
        auto cell = r.removeFromLeft (cellW).reduced (3, 2);
        const auto& band = eq.bands[(size_t) b];
        g.setColour (b == selected ? colours::panelRaised.brighter (0.1f) : colours::panelRaised);
        g.fillRoundedRectangle (cell.toFloat(), 4.0f);
        if (b == selected)
        {
            g.setColour (bandColour (b));
            g.drawRoundedRectangle (cell.toFloat().reduced (0.5f), 4.0f, 1.5f);
        }
        auto lines = cell.reduced (4, 3);
        g.setColour (bandColour (b));
        g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
        g.drawText (b == 0 ? "LOW SHELF" : b == wing::numEqBands - 1 ? "HIGH SHELF" : "BAND " + juce::String (b),
                    lines.removeFromTop (14), juce::Justification::centred);
        g.setColour (std::abs (band.gain) > 0.05f ? colours::text : colours::dim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText (formatGain (band.gain), lines.removeFromTop (16), juce::Justification::centred);
        g.setColour (colours::dim);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText (formatFreq (band.freq) + "  Q " + juce::String (band.q, 2), lines.removeFromTop (14), juce::Justification::centred);
    }

    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (10.5f));
    g.drawText (editable ? "Drag a dot: sideways for frequency, up and down for gain. Scroll on it for Q (width). Double-click: back to 0 dB."
                         : "Look only: the WING isn't connected, or StreamRack is locked.",
                getLocalBounds().reduced (12, 6).removeFromBottom (16), juce::Justification::centredLeft);
}

void BusEqEditor::resized()
{
    auto r = getLocalBounds().reduced (12, 8);
    header = r.removeFromTop (30);
    auto buttons = header;
    doneButton.setBounds (buttons.removeFromRight (70).reduced (0, 2));
    buttons.removeFromRight (6);
    flatButton.setBounds (buttons.removeFromRight (60).reduced (0, 2));
    buttons.removeFromRight (6);
    onButton.setBounds (buttons.removeFromRight (80).reduced (0, 2));
    r.removeFromTop (8);
    r.removeFromBottom (20); // hint line
    readout = r.removeFromBottom (54);
    r.removeFromBottom (8);
    graph = r;
}

//==============================================================================
void BusEqEditor::mouseMove (const juce::MouseEvent& e)
{
    const int b = bandAt (e.position);
    if (b != hovered)
    {
        hovered = b;
        setMouseCursor (b >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void BusEqEditor::mouseDown (const juce::MouseEvent& e)
{
    // Clicking a band's readout selects it.
    if (readout.contains (e.getPosition()))
    {
        selected = juce::jlimit (0, wing::numEqBands - 1, (e.x - readout.getX()) / juce::jmax (1, readout.getWidth() / wing::numEqBands));
        repaint();
        return;
    }
    const int b = bandAt (e.position);
    if (b < 0)
        return;
    selected = b;
    if (! editable)
    {
        if (onLockedClick)
            onLockedClick();
        repaint();
        return;
    }
    dragging = b;
    dragStart = eq.bands[(size_t) b];
    dragStartPos = handleFor (b);
    repaint();
}

void BusEqEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0 || ! editable)
        return;
    auto b = dragStart;
    const auto p = dragStartPos + e.getOffsetFromDragStart().toFloat();
    b.freq = freqForX (p.x);
    b.gain = std::round (gainForY (p.y) * 10.0f) / 10.0f;
    change (dragging, b);
}

void BusEqEditor::mouseUp (const juce::MouseEvent&)
{
    dragging = -1;
    repaint();
}

void BusEqEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int b = bandAt (e.position);
    if (b < 0 || ! editable)
        return;
    auto band = eq.bands[(size_t) b];
    band.gain = 0.0f;
    change (b, band);
}

void BusEqEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    int b = bandAt (e.position);
    if (b < 0 && graph.contains (e.getPosition()))
        b = selected;
    if (b < 0 || ! editable)
        return;
    selected = b;
    auto band = eq.bands[(size_t) b];
    band.q *= std::pow (1.25f, wheel.deltaY / 0.15f);
    change (b, band);
}
} // namespace sr::ui
