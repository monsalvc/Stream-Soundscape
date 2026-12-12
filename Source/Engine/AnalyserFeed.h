#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace sr
{
// Hands a mono copy of the stream mix from the audio thread to the screen, for the spectrum
// view. Only runs while something is looking (enabled), and drops audio rather than wait.
class AnalyserFeed
{
public:
    void setEnabled (bool on) { enabled = on; }
    void prepare (double rate) { sampleRate = rate > 0 ? rate : 48000.0; }
    double getSampleRate() const { return sampleRate.load(); }

    // Audio thread.
    void push (const float* left, const float* right, int numSamples) noexcept
    {
        if (! enabled.load())
            return;
        const auto scope = fifo.write (juce::jmin (numSamples, fifo.getFreeSpace()));
        const auto copy = [&] (int start, int size, int offset)
        {
            for (int i = 0; i < size; ++i)
                ring[(size_t) (start + i)] = 0.5f * (left[offset + i] + right[offset + i]);
        };
        copy (scope.startIndex1, scope.blockSize1, 0);
        copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    }

    // Screen thread: takes what's waiting (up to maxSamples), oldest first. Returns how many.
    int pull (float* dest, int maxSamples) noexcept
    {
        const auto scope = fifo.read (juce::jmin (maxSamples, fifo.getNumReady()));
        int n = 0;
        for (int i = 0; i < scope.blockSize1; ++i)
            dest[n++] = ring[(size_t) (scope.startIndex1 + i)];
        for (int i = 0; i < scope.blockSize2; ++i)
            dest[n++] = ring[(size_t) (scope.startIndex2 + i)];
        return n;
    }

private:
    static constexpr int capacity = 1 << 15;
    juce::AbstractFifo fifo { capacity };
    std::array<float, capacity> ring {};
    std::atomic<bool> enabled { false };
    std::atomic<double> sampleRate { 48000.0 };
};
} // namespace sr
