#pragma once

#include <cstdint>

namespace sr
{
// Decides when to start and stop recording on its own: start once the stream mix has had sound
// for a few seconds, stop after a set stretch of silence. A recording started by hand is never
// stopped by it, and after someone stops a recording by hand it waits for the stream to go quiet
// before it may start again (so it doesn't restart the moment they click Stop).
class AutoRecord
{
public:
    enum class Action { None, Start, Stop };

    static constexpr float soundDb = -45.0f;    // the stream mix counts as having sound above this
    static constexpr int64_t startAfterMs = 3000;
    static constexpr int64_t rearmAfterMs = 60000;

    void setStopAfterSilenceMs (int64_t ms) { stopAfterMs = ms; }

    // Call regularly with the stream mix's peak level since the last call.
    Action update (int64_t nowMs, float peakDb, bool recording)
    {
        const bool sound = peakDb > soundDb;
        if (sound)
            lastSoundMs = nowMs;
        else if (nowMs - lastSoundMs >= rearmAfterMs)
            armed = true;

        if (! recording)
        {
            startedByUs = false;
            if (! armed || ! sound)
            {
                soundSinceMs = -1;
                return Action::None;
            }
            if (soundSinceMs < 0)
                soundSinceMs = nowMs;
            if (nowMs - soundSinceMs >= startAfterMs)
            {
                startedByUs = true;
                soundSinceMs = -1;
                return Action::Start;
            }
            return Action::None;
        }

        if (startedByUs && nowMs - lastSoundMs >= stopAfterMs)
        {
            startedByUs = false;
            return Action::Stop;
        }
        return Action::None;
    }

    // Someone stopped a recording by hand.
    void stoppedByHand() { armed = false; startedByUs = false; }
    bool isAutomaticRecording() const { return startedByUs; }

private:
    int64_t stopAfterMs = 5 * 60000, lastSoundMs = 0, soundSinceMs = -1;
    bool armed = true, startedByUs = false;
};
} // namespace sr
