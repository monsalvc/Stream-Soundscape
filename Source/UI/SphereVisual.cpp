#include "SphereVisual.h"

namespace sr::ui
{
namespace
{
    juce::Colour wingColour (int index)
    {
        static const juce::uint32 table[] = { 0xff3b6fd8, 0xff2f9bd6, 0xff5b4fd0, 0xff2ab3a6, 0xff3fae4f, 0xff9ccc3a,
                                              0xffe5c92e, 0xff9b6b3d, 0xffd9413a, 0xffec8a78, 0xffc93fa8, 0xff8e4fc9,
                                              0xffe89a2c, 0xff7cc4ef, 0xffe8602c, 0xff7fd6b0, 0xff8c8c8c, 0xffe8e8e8 };
        return index >= 1 && index <= 18 ? juce::Colour (table[index - 1]) : colours::peach;
    }

    const juce::Colour deepGreen (0xff0b1a14);
}

SphereVisual::SphereVisual()
{
    setWantsKeyboardFocus (true);

    // A Fibonacci sphere of dots: evenly spread, no seams.
    const int dots = 420;
    const float golden = juce::MathConstants<float>::pi * (3.0f - std::sqrt (5.0f));
    for (int i = 0; i < dots; ++i)
    {
        const float y = 1.0f - 2.0f * ((float) i + 0.5f) / (float) dots;
        const float r = std::sqrt (1.0f - y * y);
        const float a = golden * (float) i;
        lattice.push_back ({ r * std::cos (a), y, r * std::sin (a) });
    }
}

void SphereVisual::start()
{
    sparks.clear();
    fadeIn = 0.0f;
    startTimerHz (60);
    grabKeyboardFocus();
}

void SphereVisual::stop()
{
    stopTimer();
}

void SphereVisual::mouseUp (const juce::MouseEvent&)
{
    if (onClose)
        onClose();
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

SphereVisual::Vec3 SphereVisual::rotate (Vec3 p) const
{
    // Slow turn around the vertical axis, with a gentle tilt towards the viewer.
    const float c = std::cos (spin), s = std::sin (spin);
    Vec3 q { p.x * c + p.z * s, p.y, -p.x * s + p.z * c };
    const float tilt = 0.32f, ct = std::cos (tilt), st = std::sin (tilt);
    return { q.x, q.y * ct - q.z * st, q.y * st + q.z * ct };
}

juce::Point<float> SphereVisual::project (Vec3 p, float& depthScale) const
{
    const float radius = (float) juce::jmin (getWidth(), getHeight()) * 0.22f;
    const float camera = 3.2f;
    depthScale = camera / (camera + p.z);
    return { (float) getWidth() * 0.5f + p.x * radius * depthScale, (float) getHeight() * 0.48f - p.y * radius * depthScale };
}

void SphereVisual::updateEmitters()
{
    const auto state = getConsole ? getConsole() : wing::ConsoleState();
    const bool connected = state.status == wing::ConsoleState::Status::Connected;

    std::vector<Emitter> next;
    if (connected)
    {
        std::vector<int> active;
        for (int i = 0; i < wing::numSources; ++i)
            if (state.sources[(size_t) i].known && (state.sources[(size_t) i].name.isNotEmpty() || state.sources[(size_t) i].inputDb() > -60.0f))
                active.push_back (i);

        const float golden = juce::MathConstants<float>::pi * (3.0f - std::sqrt (5.0f));
        const int count = juce::jmax (1, (int) active.size());
        for (int n = 0; n < (int) active.size(); ++n)
        {
            const int i = active[(size_t) n];
            const auto& s = state.sources[(size_t) i];
            // Spread evenly over the whole sphere, then nudged left or right by the channel's stream pan.
            const float y = 1.0f - 2.0f * ((float) n + 0.5f) / (float) count;
            const float r = std::sqrt (juce::jmax (0.0f, 1.0f - y * y));
            const float a = golden * (float) n;
            Vec3 d { r * std::cos (a) + s.streamPan() / 100.0f * 0.5f, y, r * std::sin (a) };
            const float len = std::sqrt (d.x * d.x + d.y * d.y + d.z * d.z);
            Emitter e;
            e.direction = d * (1.0f / juce::jmax (0.001f, len));
            e.colour = wingColour (s.colour);
            e.name = s.name.isNotEmpty() ? s.name : "Ch " + juce::String (i + 1);
            e.level = juce::jlimit (0.0f, 1.0f, (s.inputDb() + 60.0f) / 60.0f) * (s.feedsTarget() ? 1.0f : 0.35f);
            next.push_back (e);
        }
    }
    else
    {
        // No console: the stream itself as two voices, left and right.
        const float level = energy;
        Emitter l, r;
        l.direction = { -0.8f, 0.2f, -0.55f };
        r.direction = { 0.8f, -0.2f, -0.55f };
        l.colour = colours::peach;
        r.colour = colours::accent;
        l.name = "Stream L";
        r.name = "Stream R";
        l.level = r.level = level;
        next = { l, r };
    }

    // Keep each emitter's smoothing and spark budget across frames.
    for (size_t i = 0; i < next.size(); ++i)
        if (i < emitters.size())
        {
            next[i].level = emitters[i].level + (next[i].level - emitters[i].level) * (next[i].level > emitters[i].level ? 0.5f : 0.08f);
            next[i].spawn = emitters[i].spawn;
        }
    emitters = std::move (next);
}

void SphereVisual::timerCallback()
{
    const float dt = 1.0f / 60.0f;
    fadeIn = juce::jmin (1.0f, fadeIn + dt * 1.5f);

    const float lufs = getLoudnessLufs ? getLoudnessLufs() : -70.0f;
    const float target = juce::jlimit (0.0f, 1.0f, (lufs + 50.0f) / 40.0f);
    energy += (target - energy) * 0.1f;
    spin += dt * (0.12f + energy * 0.25f);
    breathe += dt * 1.6f;

    updateEmitters();

    // Sparks: each sounding channel throws them outward along its direction, with a little scatter.
    for (auto& e : emitters)
    {
        e.spawn += e.level * e.level * 3.0f;
        while (e.spawn >= 1.0f && sparks.size() < 1600)
        {
            e.spawn -= 1.0f;
            Spark s;
            Vec3 jitter { random.nextFloat() - 0.5f, random.nextFloat() - 0.5f, random.nextFloat() - 0.5f };
            s.position = e.direction * 1.02f;
            s.velocity = (e.direction + jitter * 0.6f) * (0.35f + e.level * 0.9f + random.nextFloat() * 0.3f);
            s.colour = e.colour;
            s.size = 1.5f + e.level * 3.0f;
            sparks.push_back (s);
        }
    }
    for (auto& s : sparks)
    {
        s.position = s.position + s.velocity * dt;
        s.velocity = s.velocity * 0.985f;
        s.life -= dt * 0.55f;
    }
    sparks.erase (std::remove_if (sparks.begin(), sparks.end(), [] (const Spark& s) { return s.life <= 0.0f; }), sparks.end());
    repaint();
}

void SphereVisual::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    g.fillAll (deepGreen);
    const auto centre = juce::Point<float> (bounds.getCentreX(), bounds.getHeight() * 0.48f);

    // A soft glow behind the sphere that swells with the stream.
    const float glowR = juce::jmin (bounds.getWidth(), bounds.getHeight()) * (0.35f + energy * 0.12f);
    juce::ColourGradient glow (colours::panelRaised.withAlpha (0.55f * fadeIn), centre.x, centre.y, deepGreen.withAlpha (0.0f),
                               centre.x + glowR, centre.y, true);
    g.setGradientFill (glow);
    g.fillEllipse (juce::Rectangle<float> (glowR * 2.0f, glowR * 2.0f).withCentre (centre));

    const float pulse = 1.0f + energy * 0.08f + std::sin (breathe) * 0.015f;

    // Arcs between the channels sounding together most, bowing through the inside of the sphere.
    std::vector<std::tuple<float, size_t, size_t>> pairs;
    for (size_t a = 0; a < emitters.size(); ++a)
        for (size_t b = a + 1; b < emitters.size(); ++b)
            if (const float strength = emitters[a].level * emitters[b].level; strength > 0.15f)
                pairs.emplace_back (strength, a, b);
    std::sort (pairs.begin(), pairs.end(), [] (const auto& x, const auto& y) { return std::get<0> (x) > std::get<0> (y); });
    if (pairs.size() > 14)
        pairs.resize (14);
    for (const auto& [strength, a, b] : pairs)
    {
        juce::Path arc;
        float ds = 1.0f;
        for (int t = 0; t <= 20; ++t)
        {
            const float u = (float) t / 20.0f;
            Vec3 p = emitters[a].direction * (1.0f - u) + emitters[b].direction * u;
            p = p * (pulse * (1.0f - 0.5f * std::sin (u * juce::MathConstants<float>::pi))); // dip towards the centre
            const auto pt = project (rotate (p), ds);
            if (t == 0)
                arc.startNewSubPath (pt);
            else
                arc.lineTo (pt);
        }
        g.setColour (emitters[a].colour.interpolatedWith (emitters[b].colour, 0.5f).withAlpha (juce::jmin (0.4f, strength * 0.6f) * fadeIn));
        g.strokePath (arc, juce::PathStrokeType (0.8f + strength * 1.6f));
    }

    // The sphere's body: a faint lit ball so it reads as solid.
    {
        float ds = 1.0f;
        const auto c = project ({ 0.0f, 0.0f, 0.0f }, ds);
        const float radius = (float) juce::jmin (getWidth(), getHeight()) * 0.22f * pulse;
        juce::ColourGradient body (colours::green.withAlpha (0.16f * fadeIn), c.x - radius * 0.35f, c.y - radius * 0.4f,
                                   colours::panel.withAlpha (0.05f * fadeIn), c.x + radius, c.y + radius, true);
        g.setGradientFill (body);
        g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c));
        g.setColour (colours::green.withAlpha (0.18f * fadeIn));
        g.drawEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c), 1.0f);
    }

    // The sphere: dots, brighter on the near side.
    for (const auto& dot : lattice)
    {
        const auto p = rotate (dot * pulse);
        float ds = 1.0f;
        const auto pt = project (p, ds);
        const float near = juce::jlimit (0.0f, 1.0f, 0.5f - p.z * 0.5f);
        const float size = 1.4f + near * 2.0f;
        g.setColour (colours::green.withAlpha ((0.18f + near * 0.62f) * fadeIn));
        g.fillEllipse (pt.x - size * 0.5f, pt.y - size * 0.5f, size, size);
    }

    // Sparks, far ones first so near ones draw on top.
    std::vector<std::pair<float, const Spark*>> order;
    order.reserve (sparks.size());
    for (const auto& s : sparks)
        order.emplace_back (rotate (s.position).z, &s);
    std::sort (order.begin(), order.end(), [] (const auto& x, const auto& y) { return x.first > y.first; });
    for (const auto& [z, s] : order)
    {
        float ds = 1.0f;
        const auto pt = project (rotate (s->position), ds);
        const float size = s->size * ds * (0.6f + s->life * 0.6f);
        g.setColour (s->colour.withAlpha (juce::jlimit (0.0f, 1.0f, s->life) * 0.9f * fadeIn));
        g.fillEllipse (pt.x - size * 0.5f, pt.y - size * 0.5f, size, size);
    }

    // Each channel's spot on the sphere, and its name when it's loud and facing us.
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    for (const auto& e : emitters)
    {
        const auto p = rotate (e.direction * pulse);
        float ds = 1.0f;
        const auto pt = project (p, ds);
        const float size = (3.0f + e.level * 7.0f) * ds;
        g.setColour (e.colour.withAlpha ((0.35f + e.level * 0.65f) * fadeIn));
        g.fillEllipse (pt.x - size * 0.5f, pt.y - size * 0.5f, size, size);
        if (e.level > 0.45f && p.z < 0.2f)
        {
            g.setColour (colours::text.withAlpha ((e.level - 0.3f) * fadeIn));
            g.drawText (e.name, juce::Rectangle<float> (pt.x + size, pt.y - 8.0f, 120.0f, 16.0f), juce::Justification::centredLeft);
        }
    }

    g.setColour (colours::dim.withAlpha (0.7f * fadeIn));
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("StreamRack   -   click anywhere or press Esc to return", bounds.removeFromBottom (36.0f),
                juce::Justification::centred);
}
} // namespace sr::ui
