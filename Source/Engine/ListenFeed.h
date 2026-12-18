#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>

namespace sr
{
// The stream for the network remote's Listen button: the finished mix (FX) and the bus as it came
// in (DRY), kept for the last few seconds so phones and iPads can fetch it in small chunks and
// play it about a second behind. The audio thread only writes while someone has asked for audio
// recently; readers on other threads copy out whatever is old enough to be complete.
class ListenFeed
{
public:
    static constexpr double seconds = 4.0;
    static constexpr int listenRate = 24000; // what's sent: plenty for judging a mix, half the data

    // Not while audio is running.
    void prepare (double sampleRate)
    {
        rate = sampleRate > 0 ? sampleRate : 48000.0;
        capacity = (int) (rate * seconds);
        for (auto& b : buffers)
            b.assign ((size_t) capacity, 0.0f);
        written = 0;
    }

    // Audio thread.
    void push (const float* fxL, const float* fxR, const float* dryL, const float* dryR, int n) noexcept
    {
        if (capacity == 0 || juce::Time::getMillisecondCounter() - lastRequest.load() > 5000)
            return;
        auto pos = written.load (std::memory_order_relaxed);
        const float* sources[] = { fxL, fxR, dryL, dryR };
        for (int i = 0; i < n; ++i)
        {
            const auto idx = (size_t) ((pos + i) % capacity);
            for (size_t c = 0; c < 4; ++c)
                buffers[c][idx] = sources[c][i];
        }
        written.store (pos + n, std::memory_order_release);
    }

    // Any thread. Copies the audio after `from` (a position from an earlier call, or 0 to start a
    // little behind now) as interleaved stereo 16-bit at about listenRate, at most maxSeconds of
    // it. Returns the position to ask from next time.
    int64_t read (int64_t from, bool dry, double maxSeconds, juce::MemoryBlock& out)
    {
        lastRequest = juce::Time::getMillisecondCounter();
        out.reset();
        const auto end = written.load (std::memory_order_acquire);
        if (capacity == 0)
            return 0;
        const int step = juce::jmax (1, juce::roundToInt (rate / listenRate));
        const auto oldestSafe = end - (int64_t) (capacity * 3 / 4);
        if (from <= 0 || from < oldestSafe || from > end)
            from = juce::jmax ((int64_t) 0, end - (int64_t) (rate * 0.25)); // start (or catch up) near now
        from -= from % step;
        const auto count = juce::jmin (end - from, (int64_t) (rate * maxSeconds));
        const auto frames = (int) (count / step);
        out.setSize ((size_t) frames * 4);
        auto* dest = static_cast<int16_t*> (out.getData());
        const auto& l = buffers[dry ? 2 : 0];
        const auto& r = buffers[dry ? 3 : 1];
        for (int f = 0; f < frames; ++f)
        {
            float sl = 0.0f, sr = 0.0f;
            for (int k = 0; k < step; ++k) // average the skipped samples: a gentle low-pass
            {
                const auto idx = (size_t) ((from + (int64_t) f * step + k) % capacity);
                sl += l[idx];
                sr += r[idx];
            }
            dest[f * 2] = toInt16 (sl / (float) step);
            dest[f * 2 + 1] = toInt16 (sr / (float) step);
        }
        return from + (int64_t) frames * step;
    }

    int getSendRate() const { return juce::roundToInt (rate / juce::jmax (1, juce::roundToInt (rate / listenRate))); }

private:
    static int16_t toInt16 (float v) { return (int16_t) juce::jlimit (-32767.0f, 32767.0f, v * 32767.0f); }

    double rate = 48000.0;
    int capacity = 0;
    std::array<std::vector<float>, 4> buffers; // FX L, FX R, DRY L, DRY R
    std::atomic<int64_t> written { 0 };
    std::atomic<juce::uint32> lastRequest { 0 };
};
} // namespace sr
