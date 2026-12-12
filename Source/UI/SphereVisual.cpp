#include "SphereVisual.h"

namespace sr::ui
{
namespace
{
    const juce::Colour deepGreen (0xff0b1a14);

    juce::String formatHz (float hz)
    {
        return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 0 : 1) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
    }
} // namespace

SphereVisual::SphereVisual()
{
    setWantsKeyboardFocus (true);
    demoSound = juce::SystemStats::getEnvironmentVariable ("STREAMRACK_DEMO_SOUND", {}).isNotEmpty();

    const float golden = juce::MathConstants<float>::pi * (3.0f - std::sqrt (5.0f));

    // Bands spiral up from the bottom pole (lows) to the top (highs).
    for (int b = 0; b < numBands; ++b)
    {
        const float y = -1.0f + 2.0f * ((float) b + 0.5f) / (float) numBands;
        const float r = std::sqrt (1.0f - y * y);
        bandDirs[(size_t) b] = { r * std::cos (golden * (float) b * 3.0f), y, r * std::sin (golden * (float) b * 3.0f) };
    }
}

void SphereVisual::start()
{
    ripples.clear();
    bands.fill (0.0f);
    fadeIn = 0.0f;
    if (onRunning)
        onRunning (true);
    startTimerHz (60);
    grabKeyboardFocus();
}

void SphereVisual::stop()
{
    stopTimer();
    if (onRunning)
        onRunning (false);
}

void SphereVisual::mouseDown (const juce::MouseEvent& e)
{
    dragging = true;
    dragged = false;
    lastDrag = e.position;
    spinVelocity = tiltVelocity = 0.0f;
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void SphereVisual::mouseDrag (const juce::MouseEvent& e)
{
    const auto delta = e.position - lastDrag;
    lastDrag = e.position;
    dragged = dragged || e.getDistanceFromDragStart() > 4;
    constexpr float perPixel = 0.008f;
    spin += delta.x * perPixel;
    tilt = juce::jlimit (-1.45f, 1.45f, tilt + delta.y * perPixel);
    // Remember the hand's speed so the sphere carries on a little after it's let go.
    spinVelocity = delta.x * perPixel * 60.0f;
    tiltVelocity = delta.y * perPixel * 60.0f;
}

void SphereVisual::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
    setMouseCursor (juce::MouseCursor::NormalCursor);
    if (! dragged && onClose) // a plain click leaves; a drag just turns the sphere
        onClose();
}

void SphereVisual::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    zoom = juce::jlimit (0.5f, 2.2f, zoom * std::exp (wheel.deltaY * 0.6f));
}

bool SphereVisual::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && onClose)
    {
        onClose();
        return true;
    }
    return false;
}

float SphereVisual::bandHz (int band) const
{
    return lowHz * std::pow (highHz / lowHz, ((float) band + 0.5f) / (float) numBands);
}

juce::Colour SphereVisual::bandColour (float t) const
{
    // Warm lows, green mids, cool highs.
    static const juce::Colour stops[] = { juce::Colour (0xfff5751c), juce::Colour (0xfffca26e), juce::Colour (0xff9be08a),
                                          juce::Colour (0xff5fd0c0), juce::Colour (0xff7cc4ef), juce::Colour (0xffa58cf5) };
    const float x = juce::jlimit (0.0f, 1.0f, t) * 5.0f;
    const int i = juce::jmin (4, (int) x);
    return stops[i].interpolatedWith (stops[i + 1], x - (float) i);
}

float SphereVisual::bandEnergyAt (float y) const
{
    const float f = juce::jlimit (0.0f, (float) numBands - 1.0f, (y + 1.0f) * 0.5f * (float) numBands - 0.5f);
    const int i = (int) f;
    const int j = juce::jmin (numBands - 1, i + 1);
    return bands[(size_t) i] + (bands[(size_t) j] - bands[(size_t) i]) * (f - (float) i);
}

void SphereVisual::analyse()
{
    // Bring in the newest audio and keep the last fftSize samples.
    int got = pullAudio ? pullAudio (incoming.data(), (int) incoming.size()) : 0;
    if (demoSound)
    {
        // A made-up "song": a bass line, a voice-like tone with harmonics, and hats.
        const double sr = 48000.0;
        got = 800;
        for (int i = 0; i < got; ++i)
        {
            const double t = demoPhase[3] / sr;
            const double bassHz = (std::fmod (t, 2.0) < 1.0) ? 55.0 : 73.4;
            const double voiceHz = 220.0 * (1.0 + 0.5 * (std::fmod (t * 0.5, 1.0) > 0.5 ? 1.0 : 0.0));
            float v = 0.4f * (float) std::sin (demoPhase[0]);
            for (int h = 1; h <= 6; ++h)
                v += (0.25f / (float) h) * (float) std::sin (demoPhase[1] * h) * (float) (0.5 + 0.5 * std::sin (t * 3.0));
            if (std::fmod (t, 0.25) < 0.03)
                v += 0.2f * (random.nextFloat() * 2.0f - 1.0f);
            incoming[(size_t) i] = v * 0.5f;
            demoPhase[0] += juce::MathConstants<double>::twoPi * bassHz / sr;
            demoPhase[1] += juce::MathConstants<double>::twoPi * voiceHz / sr;
            demoPhase[3] += 1.0;
        }
    }
    if (got > 0)
    {
        const int fresh = juce::jmin (got, fftSize);
        const int keep = fftSize - fresh;
        std::memmove (history.data(), history.data() + fresh, sizeof (float) * (size_t) keep);
        std::memcpy (history.data() + keep, incoming.data() + (got - fresh), sizeof (float) * (size_t) fresh);
    }

    std::fill (fftData.begin(), fftData.end(), 0.0f);
    std::copy (history.begin(), history.end(), fftData.begin());
    window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    const double rate = demoSound ? 48000.0 : (getSampleRate ? getSampleRate() : 48000.0);
    const float binHz = (float) (rate / fftSize);
    float loudest = 0.0f;
    for (int b = 0; b < numBands; ++b)
    {
        const float lo = lowHz * std::pow (highHz / lowHz, (float) b / (float) numBands);
        const float hi = lowHz * std::pow (highHz / lowHz, (float) (b + 1) / (float) numBands);
        const int first = juce::jlimit (1, fftSize / 2 - 1, (int) (lo / binHz));
        const int last = juce::jlimit (first, fftSize / 2 - 1, (int) (hi / binHz));
        float peak = 0.0f;
        for (int k = first; k <= last; ++k)
            peak = juce::jmax (peak, fftData[(size_t) k]);
        // Magnitude to dB (relative to a full-scale sine), tilted up 3 dB per octave so the highs
        // aren't buried, then to 0..1 over a 60 dB window.
        const float db = juce::Decibels::gainToDecibels (peak / ((float) fftSize * 0.25f), -120.0f)
                         + 3.0f * std::log2 (bandHz (b) / 500.0f);
        const float target = juce::jlimit (0.0f, 1.0f, (db + 66.0f) / 60.0f);
        auto& v = bands[(size_t) b];
        v = target > v ? v + (target - v) * 0.6f : v + (target - v) * 0.08f;
        loudest = juce::jmax (loudest, v);
    }
    quietFor = loudest < 0.05f ? quietFor + 1.0f / 60.0f : 0.0f;
}

SphereVisual::Vec3 SphereVisual::rotate (Vec3 p) const
{
    const float c = std::cos (spin), s = std::sin (spin);
    Vec3 q { p.x * c + p.z * s, p.y, -p.x * s + p.z * c };
    const float ct = std::cos (tilt), st = std::sin (tilt);
    return { q.x, q.y * ct - q.z * st, q.y * st + q.z * ct };
}

juce::Point<float> SphereVisual::project (Vec3 p, float& depthScale) const
{
    const float radius = (float) juce::jmin (getWidth(), getHeight()) * 0.22f * zoom;
    const float camera = 3.2f;
    depthScale = camera / (camera + p.z);
    return { (float) getWidth() * 0.5f + p.x * radius * depthScale, (float) getHeight() * 0.48f - p.y * radius * depthScale };
}

juce::Path SphereVisual::ringPath (int band, float scale, float& nearness) const
{
    // A horizontal circle at the band's height on the sphere, scaled outward by `scale`.
    const float y = -1.0f + 2.0f * ((float) band + 0.5f) / (float) numBands;
    const float radius = std::sqrt (juce::jmax (0.0f, 1.0f - y * y));
    juce::Path path;
    float frontZ = 0.0f;
    for (int i = 0; i <= 72; ++i)
    {
        const float t = juce::MathConstants<float>::twoPi * (float) i / 72.0f;
        const Vec3 p = rotate (Vec3 { radius * std::cos (t), y, radius * std::sin (t) } * scale);
        float ds = 1.0f;
        const auto pt = project (p, ds);
        frontZ = juce::jmin (frontZ, p.z);
        if (i == 0)
            path.startNewSubPath (pt);
        else
            path.lineTo (pt);
    }
    nearness = juce::jlimit (0.0f, 1.0f, -frontZ);
    return path;
}

void SphereVisual::timerCallback()
{
    const float dt = 1.0f / 60.0f;
    fadeIn = juce::jmin (1.0f, fadeIn + dt * 1.5f);

    analyse();
    const float lufs = demoSound ? -18.0f : (getLoudnessLufs ? getLoudnessLufs() : -70.0f);
    energy += (juce::jlimit (0.0f, 1.0f, (lufs + 50.0f) / 40.0f) - energy) * 0.1f;
    if (! dragging)
    {
        // Let a flick carry on and slow down, then drift back to turning slowly by itself.
        spin += spinVelocity * dt;
        tilt = juce::jlimit (-1.45f, 1.45f, tilt + tiltVelocity * dt);
        spinVelocity *= 0.96f;
        tiltVelocity *= 0.96f;
        const float autoSpin = 0.1f + energy * 0.2f;
        spin += dt * autoSpin * juce::jlimit (0.0f, 1.0f, 1.0f - std::abs (spinVelocity) / 1.5f);
    }
    breathe += dt * 1.6f;

    // Loud bands send out rings that grow away from the sphere.
    for (int b = 0; b < numBands; ++b)
    {
        const float e = bands[(size_t) b];
        spawn[(size_t) b] += e * e * e * 0.16f;
        if (spawn[(size_t) b] >= 1.0f && ripples.size() < 220)
        {
            spawn[(size_t) b] = 0.0f;
            ripples.push_back ({ b, 1.0f + 0.55f * e, 0.15f + e * 1.0f, 1.0f });
        }
    }
    for (auto& r : ripples)
    {
        r.scale += r.speed * dt;
        r.life -= dt * 0.55f;
    }
    ripples.erase (std::remove_if (ripples.begin(), ripples.end(), [] (const Ripple& r) { return r.life <= 0.0f; }), ripples.end());
    repaint();
}

void SphereVisual::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    g.fillAll (deepGreen);
    const auto centre = juce::Point<float> (bounds.getCentreX(), bounds.getHeight() * 0.48f);
    const float baseRadius = (float) juce::jmin (getWidth(), getHeight()) * 0.22f * zoom;
    const float pulse = 1.0f + energy * 0.06f + std::sin (breathe) * 0.012f;

    // Glow behind the sphere, swelling with the stream.
    const float glowR = baseRadius * (1.7f + energy * 0.5f);
    juce::ColourGradient glow (colours::panelRaised.withAlpha (0.5f * fadeIn), centre.x, centre.y, deepGreen.withAlpha (0.0f),
                               centre.x + glowR, centre.y, true);
    g.setGradientFill (glow);
    g.fillEllipse (juce::Rectangle<float> (glowR * 2.0f, glowR * 2.0f).withCentre (centre));

    // Harmonic arcs: a strong band joined to the band an octave up, through the inside.
    const float bandsPerOctave = (float) numBands / std::log2 (highHz / lowHz);
    std::vector<std::tuple<float, int, int>> arcs;
    for (int b = 0; b < numBands; ++b)
    {
        const int up = b + juce::roundToInt (bandsPerOctave);
        if (up < numBands)
            if (const float s = bands[(size_t) b] * bands[(size_t) up]; s > 0.2f)
                arcs.emplace_back (s, b, up);
    }
    std::sort (arcs.begin(), arcs.end(), [] (const auto& x, const auto& y) { return std::get<0> (x) > std::get<0> (y); });
    if (arcs.size() > 10)
        arcs.resize (10);
    for (const auto& [strength, a, b] : arcs)
    {
        juce::Path arc;
        float ds = 1.0f;
        for (int t = 0; t <= 20; ++t)
        {
            const float u = (float) t / 20.0f;
            Vec3 p = bandDirs[(size_t) a] * (1.0f - u) + bandDirs[(size_t) b] * u;
            p = p * (pulse * (1.0f - 0.5f * std::sin (u * juce::MathConstants<float>::pi)));
            const auto pt = project (rotate (p), ds);
            if (t == 0)
                arc.startNewSubPath (pt);
            else
                arc.lineTo (pt);
        }
        const auto colour = bandColour ((float) a / (float) (numBands - 1))
                                .interpolatedWith (bandColour ((float) b / (float) (numBands - 1)), 0.5f);
        g.setColour (colour.withAlpha (juce::jmin (0.45f, strength * 0.6f) * fadeIn));
        g.strokePath (arc, juce::PathStrokeType (0.8f + strength * 1.8f));
    }

    // Rings that have left the sphere, growing and fading.
    for (const auto& r : ripples)
    {
        float nearness = 0.0f;
        const auto path = ringPath (r.band, pulse * r.scale, nearness);
        g.setColour (bandColour ((float) r.band / (float) (numBands - 1)).withAlpha (juce::jlimit (0.0f, 1.0f, r.life) * 0.4f * fadeIn));
        g.strokePath (path, juce::PathStrokeType (0.6f + r.life * 1.4f));
    }

    // The sphere itself: one ring per band, wider and brighter as its level rises.
    for (int b = 0; b < numBands; ++b)
    {
        const float e = bands[(size_t) b];
        float nearness = 0.0f;
        const auto path = ringPath (b, pulse * (1.0f + 0.55f * e), nearness);
        const auto colour = colours::green.interpolatedWith (bandColour ((float) b / (float) (numBands - 1)), juce::jmin (1.0f, 0.3f + e));
        g.setColour (colour.withAlpha ((0.22f + e * 0.7f) * fadeIn));
        g.strokePath (path, juce::PathStrokeType (0.8f + e * 2.6f));
    }

    // Name the three strongest frequencies, where they face us.
    std::array<int, numBands> strongest {};
    std::iota (strongest.begin(), strongest.end(), 0);
    std::partial_sort (strongest.begin(), strongest.begin() + 3, strongest.end(),
                       [this] (int x, int y) { return bands[(size_t) x] > bands[(size_t) y]; });
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    for (int k = 0; k < 3; ++k)
    {
        const int b = strongest[(size_t) k];
        const float e = bands[(size_t) b];
        const auto p = rotate (bandDirs[(size_t) b] * (pulse * (1.0f + 0.3f * e)));
        if (e < 0.45f || p.z > 0.3f)
            continue;
        float ds = 1.0f;
        const auto pt = project (p, ds);
        g.setColour (bandColour ((float) b / (float) (numBands - 1)).withAlpha (juce::jmin (1.0f, e) * fadeIn));
        g.drawText (formatHz (bandHz (b)), juce::Rectangle<float> (pt.x + 8.0f, pt.y - 8.0f, 90.0f, 16.0f), juce::Justification::centredLeft);
    }

    g.setFont (juce::FontOptions (12.0f));
    auto footer = bounds.removeFromBottom (36.0f);
    g.setColour (colours::dim.withAlpha (0.7f * fadeIn));
    g.drawText ("StreamRack   -   lows at the bottom, highs at the top   -   drag to turn, scroll to zoom   -   click or Esc to return", footer,
                juce::Justification::centred);
    if (quietFor > 1.0f)
    {
        g.setColour (colours::dim.withAlpha (0.8f * fadeIn));
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("Waiting for sound...", bounds.removeFromBottom (40.0f), juce::Justification::centred);
    }
}
} // namespace sr::ui
