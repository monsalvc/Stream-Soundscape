#pragma once

#include "Console/WingProtocol.h"
#include "Widgets.h"

namespace sr::ui
{
// The hidden view behind the StreamRack logo: the mix as a slowly turning sphere. Each console
// channel sits on its surface (placed left-right by its pan in the stream) and throws sparks of
// its colour outward while it has sound; channels sounding together are joined by arcs through
// the middle. The sphere breathes with the stream's loudness. Click or press Esc to leave.
class SphereVisual : public juce::Component, private juce::Timer
{
public:
    SphereVisual();

    std::function<wing::ConsoleState()> getConsole; // the WING channels, if connected
    std::function<float()> getLoudnessLufs;          // the stream's momentary loudness
    std::function<void()> onClose;

    void start();
    void stop();

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct Vec3
    {
        float x = 0, y = 0, z = 0;
        Vec3 operator+ (Vec3 o) const { return { x + o.x, y + o.y, z + o.z }; }
        Vec3 operator* (float k) const { return { x * k, y * k, z * k }; }
    };

    struct Emitter
    {
        Vec3 direction; // unit vector from the centre
        juce::Colour colour;
        juce::String name;
        float level = 0.0f; // 0..1, smoothed
        float spawn = 0.0f; // spark budget
    };

    struct Spark
    {
        Vec3 position, velocity;
        juce::Colour colour;
        float life = 1.0f, size = 2.0f;
    };

    void timerCallback() override;
    void updateEmitters();
    juce::Point<float> project (Vec3 p, float& depthScale) const;
    Vec3 rotate (Vec3 p) const;

    std::vector<Emitter> emitters;
    std::vector<Spark> sparks;
    std::vector<Vec3> lattice; // the sphere's dots
    float spin = 0.0f, breathe = 0.0f, energy = 0.0f, fadeIn = 0.0f;
    juce::Random random;
};
} // namespace sr::ui
