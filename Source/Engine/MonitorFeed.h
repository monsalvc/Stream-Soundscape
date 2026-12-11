#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace sr
{
// Carries the stream mix from the main audio device to a second device used for listening (the
// Mac's speakers or headphones). The two devices run on separate clocks, so the listening side
// keeps about 60 ms in hand and resamples very slightly to stay there; if it ever runs dry it goes
// quiet briefly and refills. Nothing here can slow down or change the main output.
class MonitorFeed
{
public:
    // Main device's sample rate (from prepareToPlay).
    void prepareSource (double sampleRate) { sourceRate = sampleRate > 0 ? sampleRate : 48000.0; }

    void setEnabled (bool shouldBeOn)
    {
        if (shouldBeOn && ! enabled.load())
            flushRequested = true; // start from fresh audio, not whatever was left from last time
        enabled = shouldBeOn;
    }
    bool isEnabled() const { return enabled.load(); }

    void setGain (float g) { gain = juce::jlimit (0.0f, 1.0f, g); }

    // Main device's audio thread.
    void push (const float* left, const float* right, int numSamples) noexcept
    {
        if (! enabled.load())
            return;
        const auto scope = fifo.write (juce::jmin (numSamples, fifo.getFreeSpace()));
        const auto copy = [&] (int start, int size, int offset)
        {
            if (size <= 0)
                return;
            ring.copyFrom (0, start, left + offset, size);
            ring.copyFrom (1, start, right + offset, size);
        };
        copy (scope.startIndex1, scope.blockSize1, 0);
        copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
        // Anything that didn't fit is dropped: the listening side has stalled and will catch up.
    }

    // Listening device's audio thread.
    void pull (float* left, float* right, int numSamples, double outputRate) noexcept
    {
        const auto silence = [&]
        {
            juce::FloatVectorOperations::clear (left, numSamples);
            juce::FloatVectorOperations::clear (right, numSamples);
        };

        if (flushRequested.exchange (false))
        {
            fifo.read (fifo.getNumReady()); // discard
            restart();
        }

        const double inRate = sourceRate.load();
        const int target = juce::jmax (256, (int) (inRate * 0.06));
        int ready = fifo.getNumReady();

        if (! primed)
        {
            if (ready < target)
            {
                silence();
                return;
            }
            primed = true;
        }
        if (ready > target * 4) // fell far behind (e.g. the listening device paused): skip ahead
        {
            fifo.read (ready - target);
            ready = target;
        }

        // Nudge the playback speed (at most 0.2 %, inaudible) to hold the buffer near the target.
        const double fill = (double) (ready + pendingCount);
        const double correction = juce::jlimit (-0.002, 0.002, (fill - target) / target * 0.002);
        const double ratio = inRate / juce::jmax (8000.0, outputRate) * (1.0 + correction);

        const int needed = (int) std::ceil (ratio * numSamples) + 4;
        if (pendingCount < needed)
        {
            const int want = juce::jmin (needed - pendingCount, ready, pending.getNumSamples() - pendingCount);
            const auto scope = fifo.read (want);
            const auto copy = [&] (int start, int size)
            {
                if (size <= 0)
                    return;
                pending.copyFrom (0, pendingCount, ring, 0, start, size);
                pending.copyFrom (1, pendingCount, ring, 1, start, size);
                pendingCount += size;
            };
            copy (scope.startIndex1, scope.blockSize1);
            copy (scope.startIndex2, scope.blockSize2);
        }
        if (pendingCount < needed)
        {
            // Ran dry: go quiet and refill rather than stutter.
            silence();
            restart();
            return;
        }

        const int used = interpolators[0].process (ratio, pending.getReadPointer (0), left, numSamples);
        interpolators[1].process (ratio, pending.getReadPointer (1), right, numSamples);

        const int remaining = pendingCount - used;
        for (int ch = 0; ch < 2; ++ch)
            std::memmove (pending.getWritePointer (ch), pending.getReadPointer (ch, used), sizeof (float) * (size_t) juce::jmax (0, remaining));
        pendingCount = juce::jmax (0, remaining);

        // Volume, ramped per block so changes don't click.
        const float g = gain.load();
        for (auto* out : { left, right })
        {
            const float step = (g - currentGain) / (float) numSamples;
            float level = currentGain;
            for (int i = 0; i < numSamples; ++i)
            {
                level += step;
                out[i] *= level;
            }
        }
        currentGain = g;
    }

private:
    void restart() noexcept
    {
        primed = false;
        pendingCount = 0;
        for (auto& i : interpolators)
            i.reset();
    }

    static constexpr int capacity = 1 << 16; // about 1.4 s at 48 kHz
    juce::AbstractFifo fifo { capacity };
    juce::AudioBuffer<float> ring { 2, capacity };
    std::atomic<bool> enabled { false }, flushRequested { false };
    std::atomic<double> sourceRate { 48000.0 };
    std::atomic<float> gain { 1.0f };

    // Listening side only.
    juce::AudioBuffer<float> pending { 2, 16384 };
    int pendingCount = 0;
    bool primed = false;
    float currentGain = 0.0f;
    juce::LagrangeInterpolator interpolators[2];
};
} // namespace sr
