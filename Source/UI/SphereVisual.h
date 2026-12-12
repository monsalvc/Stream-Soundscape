#pragma once

#include "Widgets.h"
#include <juce_dsp/juce_dsp.h>

namespace sr::ui
{
// The hidden view behind the StreamRack logo: the stream's sound as a slowly turning sphere.
// The sphere is made of rings, one per frequency band: lows at the bottom, highs at the top, each
// in its own colour. A ring widens and brightens with its band's level, loud bands send out rings
// that grow away from the sphere as they fade, and a strong band is joined to its octave by an arc,
// so harmonics show up as links. The whole sphere breathes with the stream's loudness. Drag to turn
// it, scroll to zoom; a click or Esc leaves.
class SphereVisual : public juce::Component, private juce::Timer
{
public:
    SphereVisual();

    std::function<int (float*, int)> pullAudio; // mono stream mix since the last call
    std::function<double()> getSampleRate;
    std::function<float()> getLoudnessLufs; // momentary loudness
    std::function<void (bool)> onRunning;    // asks the engine to feed (or stop feeding) audio
    std::function<void()> onClose;

    void start();
    void stop();

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct Vec3
    {
        float x = 0, y = 0, z = 0;
        Vec3 operator+ (Vec3 o) const { return { x + o.x, y + o.y, z + o.z }; }
        Vec3 operator* (float k) const { return { x * k, y * k, z * k }; }
    };

    // A ring that leaves the sphere at its band's height and grows outward as it fades.
    struct Ripple
    {
        int band = 0;
        float scale = 1.0f, speed = 0.3f, life = 1.0f;
    };

    static constexpr int fftOrder = 11, fftSize = 1 << fftOrder, numBands = 48;
    static constexpr float lowHz = 40.0f, highHz = 16000.0f;

    void timerCallback() override;
    void analyse();
    float bandEnergyAt (float y) const; // y: -1 (bottom, lows) .. 1 (top, highs)
    juce::Colour bandColour (float t) const; // t: 0 (lows) .. 1 (highs)
    float bandHz (int band) const;
    juce::Point<float> project (Vec3 p, float& depthScale) const;
    Vec3 rotate (Vec3 p) const;

    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> history = std::vector<float> ((size_t) fftSize, 0.0f); // latest samples, oldest first
    std::vector<float> fftData = std::vector<float> ((size_t) fftSize * 2, 0.0f);
    std::vector<float> incoming = std::vector<float> (8192, 0.0f);
    std::array<float, numBands> bands {};   // 0..1 per band, with ballistics
    std::array<Vec3, numBands> bandDirs {};  // each band's spot on the sphere
    std::array<float, numBands> spawn {};

    std::vector<Ripple> ripples;
    juce::Path ringPath (int band, float scale, float& nearness) const;
    float spin = 0.0f, breathe = 0.0f, energy = 0.0f, fadeIn = 0.0f, quietFor = 0.0f;
    // Turning it by hand: drag to rotate (it keeps spinning a little after you let go), scroll to zoom.
    float tilt = 0.28f, spinVelocity = 0.0f, tiltVelocity = 0.0f, zoom = 1.0f;
    bool dragging = false, dragged = false;
    juce::Point<float> lastDrag;
    bool demoSound = false; // STREAMRACK_DEMO_SOUND: a made-up signal, for previews without audio
    double demoPhase[4] {};
    juce::Random random;
};
} // namespace sr::ui
