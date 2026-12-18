// Headless checks for the DSP and the engine. Run: ./StreamRackTests (exit code 0 = pass).

#include "Engine/Dsp.h"
#include "Engine/LoudnessMeter.h"
#include "Engine/Leveler.h"
#include "Engine/PitchCorrector.h"
#include "Engine/RackProcessor.h"
#include "Console/WingSimulator.h"
#include "Engine/MonitorFeed.h"
#include "Engine/AutoRecord.h"
#include "Console/ChannelGroups.h"
#include "Console/EqCurve.h"
#include "Remote/Pin.h"
#include "Remote/RemoteApi.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <cstdio>

namespace
{
int failures = 0;

void check (bool ok, const char* what, double value)
{
    std::printf ("%s  %-58s %10.3f\n", ok ? "PASS" : "FAIL", what, value);
    if (! ok)
        ++failures;
}

constexpr double fs = 48000.0;

void testLoudness()
{
    // EBU Tech 3341 case 1: stereo 1 kHz sine at -23 dBFS reads -23.0 LUFS (+/- 0.1).
    sr::LoudnessMeter meter;
    meter.prepare (fs);
    const float amp = juce::Decibels::decibelsToGain (-23.0f);
    std::vector<float> L (480), R (480);
    double phase = 0;
    for (int block = 0; block < 2000; ++block) // 20 s
    {
        for (size_t i = 0; i < L.size(); ++i)
        {
            L[i] = R[i] = amp * (float) std::sin (phase);
            phase += juce::MathConstants<double>::twoPi * 1000.0 / fs;
        }
        meter.process (L.data(), R.data(), (int) L.size());
    }
    check (std::abs (meter.momentary.load() + 23.0f) < 0.1f, "loudness: momentary of -23 dBFS 1k stereo sine", meter.momentary.load());
    check (std::abs (meter.shortTerm.load() + 23.0f) < 0.1f, "loudness: short-term", meter.shortTerm.load());
    check (std::abs (meter.integrated.load() + 23.0f) < 0.1f, "loudness: integrated", meter.integrated.load());

    // Relative gating: 10 s at -20 then 10 s at -40 -> the quiet part is gated out (~-20 + ~-0.0).
    sr::LoudnessMeter gated;
    gated.prepare (fs);
    for (int block = 0; block < 2000; ++block)
    {
        const float a = juce::Decibels::decibelsToGain (block < 1000 ? -20.0f : -40.0f);
        for (size_t i = 0; i < L.size(); ++i)
        {
            L[i] = R[i] = a * (float) std::sin (phase);
            phase += juce::MathConstants<double>::twoPi * 1000.0 / fs;
        }
        gated.process (L.data(), R.data(), (int) L.size());
    }
    check (std::abs (gated.integrated.load() + 20.0f) < 0.3f, "loudness: relative gate ignores quiet section", gated.integrated.load());
}

void testLimiter()
{
    sr::Limiter lim;
    lim.prepare (fs);
    juce::Random rng (42);
    float maxOut = 0;
    std::vector<float> L (256), R (256);
    for (int block = 0; block < 2000; ++block)
    {
        for (size_t i = 0; i < L.size(); ++i)
        {
            // Noise with occasional +12 dB spikes.
            const float spike = rng.nextInt (500) == 0 ? 4.0f : 1.0f;
            L[i] = spike * (rng.nextFloat() * 2 - 1);
            R[i] = spike * (rng.nextFloat() * 2 - 1);
        }
        lim.process (L.data(), R.data(), (int) L.size(), -1.0f, 80.0f);
        for (size_t i = 0; i < L.size(); ++i)
            maxOut = juce::jmax (maxOut, std::abs (L[i]), std::abs (R[i]));
    }
    const float ceiling = juce::Decibels::decibelsToGain (-1.0f);
    check (maxOut <= ceiling + 1e-6f, "limiter: output never exceeds -1 dBFS ceiling", juce::Decibels::gainToDecibels (maxOut));

    // Without the final safety clip the gain curve alone should already hold the ceiling,
    // so the reported reduction must be non-trivial on this hot signal.
    check (lim.getReductionDb() < -1.0f, "limiter: applies gain reduction on hot input", lim.getReductionDb());
}

double sineGainDb (const sr::BiquadCoeffs& c, double freq)
{
    sr::Biquad b { c };
    double peak = 0;
    for (int i = 0; i < 48000; ++i)
    {
        const float y = b.process ((float) std::sin (juce::MathConstants<double>::twoPi * freq * i / fs));
        if (i > 24000)
            peak = juce::jmax (peak, (double) std::abs (y));
    }
    return juce::Decibels::gainToDecibels (peak);
}

void testEq()
{
    check (std::abs (sineGainDb (sr::rbj::peak (fs, 1000, 1.0, 6.0), 1000) - 6.0) < 0.1, "eq: +6 dB peak at its centre", sineGainDb (sr::rbj::peak (fs, 1000, 1.0, 6.0), 1000));
    check (std::abs (sineGainDb (sr::rbj::lowShelf (fs, 100, -6.0), 30) + 6.0) < 0.5, "eq: -6 dB low shelf well below corner", sineGainDb (sr::rbj::lowShelf (fs, 100, -6.0), 30));
    check (std::abs (sineGainDb (sr::rbj::highShelf (fs, 8000, 4.0), 18000) - 4.0) < 0.5, "eq: +4 dB high shelf above corner", sineGainDb (sr::rbj::highShelf (fs, 8000, 4.0), 18000));
    check (sineGainDb (sr::rbj::highPass (fs, 100, 0.7071), 25) < -20.0, "eq: high-pass rejects 2 octaves below", sineGainDb (sr::rbj::highPass (fs, 100, 0.7071), 25));
}

void testEqCurve()
{
    // The drawn response matches the filter's real gain, and the bus EQ curve adds up its bands.
    const auto c = sr::rbj::peak (fs, 1000, 1.0, 6.0);
    check (std::abs (sr::magnitudeDb (c, 1000, fs) - sineGainDb (c, 1000)) < 0.1, "eq curve: magnitude matches a measured sine", sr::magnitudeDb (c, 1000, fs));

    sr::wing::MixEq eq;
    eq.on = true;
    eq.bands[0] = { 4.0f, 100.0f, 0.7f };  // low shelf +4
    eq.bands[4] = { -3.0f, 2500.0f, 2.0f }; // a dip at 2.5 kHz
    check (std::abs (sr::wing::eqResponseDb (eq, 25.0) - 4.0) < 0.3, "eq curve: low shelf reaches its gain below the corner", sr::wing::eqResponseDb (eq, 25.0));
    check (std::abs (sr::wing::eqResponseDb (eq, 2500.0) + 3.0) < 0.2, "eq curve: peak band hits its gain at its frequency", sr::wing::eqResponseDb (eq, 2500.0));
    check (std::abs (sr::wing::eqResponseDb (eq, 12000.0)) < 0.3, "eq curve: flat where no band reaches", sr::wing::eqResponseDb (eq, 12000.0));
    eq.on = false;
    check (std::abs (sr::wing::eqResponseDb (eq, 25.0)) < 1e-9, "eq curve: flat when the EQ is off", 0);
}

void testCompressor()
{
    sr::Compressor comp;
    comp.prepare (fs);
    std::vector<float> L (480), R (480);
    double phase = 0;
    for (int block = 0; block < 200; ++block)
    {
        for (size_t i = 0; i < L.size(); ++i)
        {
            L[i] = R[i] = (float) std::sin (phase); // 0 dBFS peak
            phase += juce::MathConstants<double>::twoPi * 1000.0 / fs;
        }
        comp.process (L.data(), R.data(), (int) L.size(), -20.0f, 4.0f, 5.0f, 100.0f, 0.0f);
    }
    // 20 dB over a -20 threshold at 4:1 -> about -15 dB of reduction (peak detector).
    check (std::abs (comp.getReductionDb() + 15.0f) < 1.0f, "compressor: 4:1, 20 dB over -> ~15 dB reduction", comp.getReductionDb());
}

void setParam (sr::RackProcessor& rack, const juce::String& id, float value)
{
    auto* p = rack.state.getParameter (id);
    p->setValueNotifyingHost (p->convertTo0to1 (value));
}

void testEngine()
{
    sr::PluginHost host (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
    sr::RackProcessor rack (host);

    const int numIn = 64, block = 256;
    rack.setPlayConfigDetails (numIn, 2, fs, block);
    rack.prepareToPlay (fs, block);

    // Advanced mode, leveler off. Channel 1 (input 1) at 0 dB fader, centre; everything else at -inf.
    setParam (rack, sr::masterId ("busMode"), 0.0f);
    setParam (rack, sr::masterId ("levOn"), 0.0f);
    setParam (rack, sr::stripId (0, "fader"), 0.0f);
    setParam (rack, sr::stripId (0, "hpfOn"), 0.0f);
    setParam (rack, sr::stripId (0, "eqOn"), 0.0f);
    setParam (rack, sr::masterId ("limOn"), 0.0f);

    juce::AudioBuffer<float> buffer (numIn, block);
    juce::MidiBuffer midi;
    double phase = 0;
    float outPeak = 0;
    bool finite = true;
    for (int b = 0; b < 400; ++b)
    {
        buffer.clear();
        for (int i = 0; i < block; ++i)
        {
            buffer.setSample (0, i, 0.5f * (float) std::sin (phase));
            buffer.setSample (5, i, 0.9f); // input 6 feeds strip 6, whose fader is down
            phase += juce::MathConstants<double>::twoPi * 440.0 / fs;
        }
        rack.processBlock (buffer, midi);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < block; ++i)
                finite = finite && std::isfinite (buffer.getSample (ch, i));
        if (b > 100)
            outPeak = juce::jmax (outPeak, buffer.getMagnitude (0, 0, block));
    }
    check (finite, "engine: output is finite", 0);
    // -3 dB pan law: 0.5 * 0.7071 = 0.354
    check (std::abs (outPeak - 0.3536f) < 0.01f, "engine: centred mono channel at unity, -3 dB pan law", outPeak);

    // Mute must remove it.
    setParam (rack, sr::stripId (0, "mute"), 1.0f);
    for (int b = 0; b < 50; ++b)
    {
        buffer.clear();
        for (int i = 0; i < block; ++i)
            buffer.setSample (0, i, 0.5f);
        rack.processBlock (buffer, midi);
    }
    check (buffer.getMagnitude (0, 0, block) < 1e-5f, "engine: mute silences the channel", buffer.getMagnitude (0, 0, block));

    // A tuned channel and an untuned one stay time-aligned (delay compensation): the same
    // click sent through both comes out as one click, not two.
    {
        sr::PluginHost host2 (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
        sr::RackProcessor rack2 (host2);
        rack2.setPlayConfigDetails (numIn, 2, fs, block);
        rack2.prepareToPlay (fs, block);
        setParam (rack2, sr::masterId ("busMode"), 0.0f);
        setParam (rack2, sr::masterId ("levOn"), 0.0f);
        setParam (rack2, sr::masterId ("limOn"), 0.0f);
        for (int s = 0; s < 2; ++s)
        {
            setParam (rack2, sr::stripId (s, "src"), 1.0f); // both strips listen to input 1
            setParam (rack2, sr::stripId (s, "fader"), 0.0f);
            setParam (rack2, sr::stripId (s, "hpfOn"), 0.0f);
            setParam (rack2, sr::stripId (s, "eqOn"), 0.0f);
        }
        setParam (rack2, sr::stripId (0, "tuneOn"), 1.0f);

        juce::AudioBuffer<float> buf (numIn, block);
        std::vector<int> peaks;
        int sampleIndex = 0;
        for (int b = 0; b < 60; ++b)
        {
            buf.clear();
            if (b == 20)
                buf.setSample (0, 0, 1.0f);
            rack2.processBlock (buf, midi);
            for (int i = 0; i < block; ++i, ++sampleIndex)
                if (std::abs (buf.getSample (0, i)) > 0.2f)
                    peaks.push_back (sampleIndex);
        }
        const int spread = peaks.empty() ? 99999 : peaks.back() - peaks.front();
        check (! peaks.empty() && spread < 8, "engine: tuned + untuned channel stay aligned (sample spread)", spread);
    }

    // State round trip keeps parameters and names.
    rack.setStripName (2, "Pastor");
    setParam (rack, sr::stripId (2, "lowGain"), 3.5f);
    auto saved = rack.createStateTree();
    setParam (rack, sr::stripId (2, "lowGain"), 0.0f);
    rack.setStripName (2, "x");
    rack.restoreStateTree (saved);
    const float restored = rack.state.getRawParameterValue (sr::stripId (2, "lowGain"))->load();
    check (std::abs (restored - 3.5f) < 0.01f && rack.getStripName (2) == "Pastor", "engine: state save/restore", restored);
}
void runSine (sr::Leveler& lev, sr::LoudnessMeter* meter, float amplitudeDb, float seconds, double& phase,
              float target, float range)
{
    const float amp = juce::Decibels::decibelsToGain (amplitudeDb);
    std::vector<float> L (480), R (480);
    for (int block = 0; block < (int) (seconds * 100); ++block)
    {
        for (size_t i = 0; i < L.size(); ++i)
        {
            L[i] = R[i] = amp * (float) std::sin (phase);
            phase += juce::MathConstants<double>::twoPi * 1000.0 / fs;
        }
        lev.process (L.data(), R.data(), (int) L.size(), true, target, range, 2.0f);
        if (meter != nullptr)
            meter->process (L.data(), R.data(), (int) L.size());
    }
}

void testLeveler()
{
    // A -30 LUFS programme is brought up to a -16 LUFS target when the range allows it...
    sr::Leveler lev;
    lev.prepare (fs);
    sr::LoudnessMeter meter;
    meter.prepare (fs);
    double phase = 0;
    runSine (lev, nullptr, -30.0f, 30.0f, phase, -16.0f, 18.0f);
    runSine (lev, &meter, -30.0f, 5.0f, phase, -16.0f, 18.0f);
    check (std::abs (meter.shortTerm.load() + 16.0f) < 0.5f, "leveler: brings -30 LUFS up to -16 LUFS target", meter.shortTerm.load());

    // ...but never by more than its range.
    sr::Leveler limited;
    limited.prepare (fs);
    runSine (limited, nullptr, -30.0f, 30.0f, phase, -16.0f, 9.0f);
    check (std::abs (limited.getGainDb() - 9.0f) < 0.2f, "leveler: boost capped at +9 dB range", limited.getGainDb());

    // Silence (below the gate) holds the gain instead of pumping it up.
    const float before = lev.getGainDb();
    runSine (lev, nullptr, -100.0f, 10.0f, phase, -16.0f, 18.0f);
    check (std::abs (lev.getGainDb() - before) < 1.0f, "leveler: holds gain through silence", lev.getGainDb() - before);

    // When the same programme returns after the pause, it doesn't surge.
    float maxGain = -100.0f;
    for (int s = 0; s < 10; ++s)
    {
        runSine (lev, nullptr, -30.0f, 1.0f, phase, -16.0f, 18.0f);
        maxGain = juce::jmax (maxGain, lev.getGainDb());
    }
    check (maxGain < before + 1.5f, "leveler: no surge when music resumes after a pause", maxGain - before);

    // A loud section is turned down.
    sr::Leveler down;
    down.prepare (fs);
    runSine (down, nullptr, -6.0f, 30.0f, phase, -16.0f, 18.0f);
    check (std::abs (down.getGainDb() + 10.0f) < 0.5f, "leveler: turns -6 LUFS down by 10 dB", down.getGainDb());
}

void testBusMode()
{
    sr::PluginHost host (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
    sr::RackProcessor rack (host);
    const int numIn = 8, block = 256;
    rack.setPlayConfigDetails (numIn, 2, fs, block);
    rack.prepareToPlay (fs, block);

    // Bus on inputs 3-4, leveler and limiter off: it should pass through untouched.
    setParam (rack, sr::masterId ("busSrc"), 1.0f);
    setParam (rack, sr::masterId ("levOn"), 0.0f);
    setParam (rack, sr::masterId ("limOn"), 0.0f);

    juce::AudioBuffer<float> buffer (numIn, block);
    juce::MidiBuffer midi;
    float maxErr = 0;
    for (int b = 0; b < 50; ++b)
    {
        buffer.clear();
        for (int i = 0; i < block; ++i)
        {
            buffer.setSample (0, i, 0.9f); // inputs 1-2 must be ignored
            buffer.setSample (2, i, 0.25f);
            buffer.setSample (3, i, -0.5f);
        }
        rack.processBlock (buffer, midi);
        if (b > 10)
            for (int i = 0; i < block; ++i)
                maxErr = juce::jmax (maxErr, std::abs (buffer.getSample (0, i) - 0.25f),
                                     std::abs (buffer.getSample (1, i) + 0.5f));
    }
    check (maxErr < 1e-4f, "bus mode: inputs 3-4 pass to outputs 1-2 unchanged", maxErr);

    // Switching to another bus (inputs 1-2) crossfades instead of jumping.
    setParam (rack, sr::masterId ("busSrc"), 0.0f);
    float maxStep = 0, last = buffer.getSample (0, block - 1), settled = 0;
    for (int b = 0; b < 30; ++b)
    {
        buffer.clear();
        for (int i = 0; i < block; ++i)
        {
            buffer.setSample (0, i, 0.9f);
            buffer.setSample (1, i, 0.9f);
            buffer.setSample (2, i, 0.25f);
            buffer.setSample (3, i, -0.5f);
        }
        rack.processBlock (buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            maxStep = juce::jmax (maxStep, std::abs (buffer.getSample (0, i) - last));
            last = buffer.getSample (0, i);
        }
        settled = buffer.getSample (0, block - 1);
    }
    check (maxStep < 0.01f, "bus mode: switching buses crossfades (largest sample step)", maxStep);
    check (std::abs (settled - 0.9f) < 1e-4f, "bus mode: switch ends on the new bus", settled);

    // A bus arriving on the left only can be copied to both sides.
    setParam (rack, sr::masterId ("busChannels"), 1.0f);
    float rightPeak = 0.0f;
    for (int b = 0; b < 10; ++b)
    {
        buffer.clear();
        for (int i = 0; i < block; ++i)
            buffer.setSample (0, i, 0.4f);
        rack.processBlock (buffer, midi);
        rightPeak = buffer.getMagnitude (1, 0, block);
    }
    check (std::abs (rightPeak - 0.4f) < 1e-4f, "bus mode: Left only puts the left side on both", rightPeak);
    setParam (rack, sr::masterId ("busChannels"), 0.0f);

    // Monitor A/B: DRY plays the bus as it came in, FX the finished mix; the stream never changes.
    {
        setParam (rack, sr::masterId ("busSrc"), 1.0f);
        setParam (rack, sr::masterId ("busTrim"), -12.0f); // makes the finished mix quieter than the bus
        rack.monitor.setGain (1.0f);
        rack.monitor.setEnabled (true);
        const auto run = [&] (bool dryOn, float& streamOut, float& monitorOut)
        {
            rack.monitorDry = dryOn;
            std::vector<float> l (block), r (block);
            for (int b = 0; b < 150; ++b)
            {
                buffer.clear();
                for (int i = 0; i < block; ++i)
                {
                    buffer.setSample (2, i, 0.5f);
                    buffer.setSample (3, i, 0.5f);
                }
                rack.processBlock (buffer, midi);
                rack.monitor.pull (l.data(), r.data(), block, fs);
            }
            streamOut = buffer.getSample (0, block - 1);
            monitorOut = l[(size_t) block - 1];
        };
        const float trimmed = 0.5f * juce::Decibels::decibelsToGain (-12.0f);
        float stream = 0, heard = 0;
        run (true, stream, heard);
        check (std::abs (heard - 0.5f) < 0.01f, "monitor A/B: DRY hears the bus before trim and effects", heard);
        check (std::abs (stream - trimmed) < 0.01f, "monitor A/B: the stream keeps the finished mix while on DRY", stream);
        run (false, stream, heard);
        check (std::abs (heard - trimmed) < 0.01f, "monitor A/B: FX hears the finished mix", heard);
        rack.monitor.setEnabled (false);
        setParam (rack, sr::masterId ("busTrim"), 0.0f);
    }

    // Pair names survive loading a scene saved before they were set.
    const auto oldScene = rack.createStateTree();
    rack.setPairName (1, "Stream bus");
    rack.restoreStateTree (oldScene);
    check (rack.getPairName (1) == "Stream bus", "bus mode: pair names kept when an older scene loads", 0);
}
//==============================================================================
// A voice-like test tone: a fundamental plus decaying harmonics.
float voiceSample (double& phase, double freq)
{
    float v = 0;
    for (int h = 1; h <= 6; ++h)
        v += (0.5f / (float) h) * (float) std::sin (phase * h);
    phase += juce::MathConstants<double>::twoPi * freq / fs;
    return 0.3f * v;
}

// Sings a sustained note `centsOff` away from A3 (220 Hz) through the tuner and returns the
// pitch of the output (in cents relative to A3), measured with an independent detector.
float tunedOutputCents (float centsOff, float amount, double seconds = 3.0)
{
    sr::PitchCorrector tuner;
    tuner.prepare (fs, 256);
    sr::PitchDetector measure;
    measure.prepare (fs);

    const double freq = 220.0 * std::pow (2.0, centsOff / 1200.0);
    std::vector<float> L (256), R (256);
    double phase = 0, sum = 0;
    int count = 0;
    const int blocks = (int) (seconds * fs / 256);
    for (int b = 0; b < blocks; ++b)
    {
        for (size_t i = 0; i < L.size(); ++i)
            L[i] = R[i] = voiceSample (phase, freq);
        tuner.process (L.data(), R.data(), 256, amount, 20.0f);
        for (size_t i = 0; i < L.size(); ++i)
            if (measure.push (L[i]) && b > blocks / 2 && measure.getMidi() > 0)
            {
                sum += measure.getMidi();
                ++count;
            }
    }
    return count > 0 ? (float) ((sum / count - 57.0) * 100.0) : 9999.0f; // MIDI 57 = A3
}

void testPitchCorrection()
{
    // The detector itself: a 220 Hz voice tone reads as A3 (MIDI 57).
    {
        sr::PitchDetector d;
        d.prepare (fs);
        double phase = 0;
        float midi = -1;
        for (int i = 0; i < 48000; ++i)
            if (d.push (voiceSample (phase, 220.0)))
                midi = d.getMidi();
        check (std::abs (midi - 57.0f) < 0.05f, "tuner: detector reads 220 Hz voice tone as A3", midi);
    }

    const float sharp = tunedOutputCents (40.0f, 1.0f);
    check (std::abs (sharp) < 6.0f, "tuner: +40 cents sharp corrected to within 6 cents", sharp);

    const float flat = tunedOutputCents (-35.0f, 1.0f);
    check (std::abs (flat) < 6.0f, "tuner: -35 cents flat corrected to within 6 cents", flat);

    const float half = tunedOutputCents (40.0f, 0.5f);
    check (std::abs (half - 20.0f) < 6.0f, "tuner: 50% amount takes +40 to about +20 cents", half);

    const float inTune = tunedOutputCents (0.0f, 1.0f);
    check (std::abs (inTune) < 3.0f, "tuner: an in-tune note is left alone", inTune);

    // While it is actively correcting, the level must stay steady (no crossfade "wobble").
    {
        sr::PitchCorrector tuner;
        tuner.prepare (fs, 256);
        const double freq = 196.0 * std::pow (2.0, 45.0 / 1200.0); // G3, 45 cents sharp
        std::vector<float> L (480), R (480);
        double phase = 0;
        float lo = 1e9f, hi = 0;
        for (int b = 0; b < 400; ++b) // 4 s in 10 ms blocks
        {
            for (size_t i = 0; i < L.size(); ++i)
                L[i] = R[i] = voiceSample (phase, freq);
            tuner.process (L.data(), R.data(), 480, 1.0f, 20.0f);
            if (b > 100)
            {
                double e = 0;
                for (float v : L)
                    e += (double) v * v;
                const float rms = (float) std::sqrt (e / 480.0);
                lo = juce::jmin (lo, rms);
                hi = juce::jmax (hi, rms);
            }
        }
        const float wobbleDb = juce::Decibels::gainToDecibels (hi / lo);
        check (wobbleDb < 1.0f, "tuner: level stays steady while correcting (dB swing)", wobbleDb);
    }

    // A singer sliding between notes (with silence gaps) never produces garbage.
    {
        sr::PitchCorrector tuner;
        tuner.prepare (fs, 256);
        std::vector<float> L (256), R (256);
        double phase = 0;
        bool finite = true;
        float peak = 0;
        for (int b = 0; b < 1500; ++b)
        {
            const double t = b * 256.0 / fs;
            const double freq = 150.0 * std::pow (2.0, std::sin (t * 0.7) * 1.5); // slow slides over +/-1.5 octaves
            const bool gap = std::fmod (t, 2.0) > 1.7;
            for (size_t i = 0; i < L.size(); ++i)
                L[i] = R[i] = gap ? 0.0f : voiceSample (phase, freq);
            tuner.process (L.data(), R.data(), 256, 1.0f, 15.0f);
            for (float v : L)
            {
                finite = finite && std::isfinite (v);
                peak = juce::jmax (peak, std::abs (v));
            }
        }
        check (finite && peak < 1.0f, "tuner: sliding notes and gaps stay clean (peak)", peak);
    }

    // Its reported latency matches reality, so delay compensation lines channels up.
    {
        sr::PitchCorrector tuner;
        tuner.prepare (fs, 256);
        std::vector<float> L (256, 0.0f), R (256, 0.0f);
        int peakAt = -1, sample = 0;
        float peak = 0;
        for (int b = 0; b < 40; ++b)
        {
            std::fill (L.begin(), L.end(), 0.0f);
            std::fill (R.begin(), R.end(), 0.0f);
            if (b == 4)
                L[0] = R[0] = 1.0f;
            tuner.process (L.data(), R.data(), 256, 0.0f, 20.0f);
            for (int i = 0; i < 256; ++i, ++sample)
                if (std::abs (L[(size_t) i]) > peak)
                {
                    peak = std::abs (L[(size_t) i]);
                    peakAt = sample;
                }
        }
        const int measured = peakAt - 4 * 256;
        check (std::abs (measured - tuner.getLatencySamples()) < 48, "tuner: reported latency matches (samples)",
               (double) measured - tuner.getLatencySamples());
    }
}

//==============================================================================
// Network audio devices (Dante Virtual Soundcard, Waves SoundGrid Driver) reach the app as an
// ordinary multichannel audio device. This fake device lets the tests drive the real
// device -> AudioProcessorPlayer -> RackProcessor path with different channel counts,
// sample rates and buffer sizes, the way a driver would.
class FakeNetworkDevice : public juce::AudioIODevice
{
public:
    FakeNetworkDevice (int ins, int outs, double rate, int block)
        : AudioIODevice ("Fake network device", "Test"), numIns (ins), numOuts (outs), sampleRate (rate), blockSize (block)
    {
    }

    juce::StringArray getOutputChannelNames() override { return names (numOuts); }
    juce::StringArray getInputChannelNames() override { return names (numIns); }
    juce::Array<double> getAvailableSampleRates() override { return { sampleRate }; }
    juce::Array<int> getAvailableBufferSizes() override { return { blockSize }; }
    int getDefaultBufferSize() override { return blockSize; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return blockSize; }
    double getCurrentSampleRate() override { return sampleRate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return bits (numOuts); }
    juce::BigInteger getActiveInputChannels() const override { return bits (numIns); }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

private:
    static juce::StringArray names (int n)
    {
        juce::StringArray a;
        for (int i = 0; i < n; ++i)
            a.add ("Ch " + juce::String (i + 1));
        return a;
    }

    static juce::BigInteger bits (int n)
    {
        juce::BigInteger b;
        b.setRange (0, n, true);
        return b;
    }

    int numIns, numOuts;
    double sampleRate;
    int blockSize;
};

struct DeviceCase
{
    const char* name;
    int ins, outs;
    double rate;
    int block;
};

void testNetworkDevices()
{
    const DeviceCase cases[] = {
        { "64x64 @ 48 kHz, 128 samples (typical Dante VSC)", 64, 64, 48000.0, 128 },
        { "64x64 @ 48 kHz, 32 samples (low-latency)", 64, 64, 48000.0, 32 },
        { "32x32 @ 96 kHz, 64 samples (SoundGrid at 96k)", 32, 32, 96000.0, 64 },
        { "16x16 @ 44.1 kHz, 512 samples", 16, 16, 44100.0, 512 },
        { "8x8 @ 48 kHz, 1024 samples (large buffer)", 8, 8, 48000.0, 1024 },
        { "4x2 @ 48 kHz, 480 samples (odd buffer, stereo out)", 4, 2, 48000.0, 480 },
    };

    for (const auto& c : cases)
    {
        sr::PluginHost host (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
        sr::RackProcessor rack (host);
        juce::AudioProcessorPlayer player;
        player.setProcessor (&rack);

        // Bus mode, bus on Dante/SoundGrid inputs 3-4, leveler and limiter on (defaults).
        setParam (rack, sr::masterId ("busSrc"), 1.0f);

        FakeNetworkDevice device (c.ins, c.outs, c.rate, c.block);
        player.audioDeviceAboutToStart (&device);

        std::vector<std::vector<float>> in ((size_t) c.ins, std::vector<float> ((size_t) c.block)),
            out ((size_t) c.outs, std::vector<float> ((size_t) c.block));
        std::vector<const float*> inPtrs;
        std::vector<float*> outPtrs;
        for (auto& v : in)
            inPtrs.push_back (v.data());
        for (auto& v : out)
            outPtrs.push_back (v.data());

        // 20 s of a stereo 1 kHz sine at -23 dBFS (= -23 LUFS) on inputs 3-4, noise on inputs 1-2.
        juce::Random rng (7);
        const float amp = juce::Decibels::decibelsToGain (-23.0f);
        double phase = 0;
        float maxOut = 0, pairDiff = 0;
        bool finite = true;
        const int blocks = (int) (20.0 * c.rate / c.block);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < c.block; ++i)
            {
                const float v = amp * (float) std::sin (phase);
                phase += juce::MathConstants<double>::twoPi * 1000.0 / c.rate;
                in[0][(size_t) i] = in[1][(size_t) i] = 0.5f * (rng.nextFloat() - 0.5f);
                in[2][(size_t) i] = in[3][(size_t) i] = v;
            }

            juce::AudioIODeviceCallbackContext context;
            player.audioDeviceIOCallbackWithContext (inPtrs.data(), c.ins, outPtrs.data(), c.outs, c.block, context);

            for (int ch = 0; ch < c.outs; ++ch)
                for (int i = 0; i < c.block; ++i)
                {
                    finite = finite && std::isfinite (out[(size_t) ch][(size_t) i]);
                    maxOut = juce::jmax (maxOut, std::abs (out[(size_t) ch][(size_t) i]));
                    // Every output pair carries the same stream mix.
                    pairDiff = juce::jmax (pairDiff, std::abs (out[(size_t) ch][(size_t) i] - out[(size_t) (ch % 2)][(size_t) i]));
                }
        }
        player.audioDeviceStopped();
        player.setProcessor (nullptr);

        // The leveler should have taken the -23 LUFS bus up toward its -16 LUFS target (+7 dB, within range).
        const float shortTerm = rack.loudness.shortTerm.load();
        const bool ok = finite && maxOut <= juce::Decibels::decibelsToGain (-1.0f) + 1e-5f && pairDiff < 1e-6f
                        && std::abs (shortTerm + 16.0f) < 0.6f;
        check (ok, (juce::String ("device: ") + c.name + "  -> LUFS").toRawUTF8(), shortTerm);
    }

    // A bus pair the device doesn't have (e.g. 5-6 on a 4-input device) gives silence, not a crash.
    {
        sr::PluginHost host (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
        sr::RackProcessor rack (host);
        juce::AudioProcessorPlayer player;
        player.setProcessor (&rack);
        setParam (rack, sr::masterId ("busSrc"), 2.0f);
        FakeNetworkDevice device (4, 2, 48000.0, 256);
        player.audioDeviceAboutToStart (&device);
        std::vector<float> a (256, 0.5f), l (256), r (256);
        const float* ins[] = { a.data(), a.data(), a.data(), a.data() };
        float* outs[] = { l.data(), r.data() };
        juce::AudioIODeviceCallbackContext context;
        float maxOut = 0;
        for (int b = 0; b < 100; ++b)
        {
            player.audioDeviceIOCallbackWithContext (ins, 4, outs, 2, 256, context);
            maxOut = juce::jmax (maxOut, juce::FloatVectorOperations::findMaximum (l.data(), 256));
        }
        player.audioDeviceStopped();
        player.setProcessor (nullptr);
        check (maxOut < 1e-6f, "device: bus pair beyond the device's inputs is silent", maxOut);
    }
}

//==============================================================================
// WING console monitoring: protocol pieces, then the client against the simulated console.
void testWingProtocol()
{
    using namespace sr;

    // OSC round trip.
    osc::Message m { "/ch/12/send/3/lvl", { osc::Arg::ofString ("-6.0"), osc::Arg::ofFloat (0.5f), osc::Arg::ofFloat (-6.0f) } };
    const auto bytes = osc::encode (m);
    osc::Message back;
    const bool ok = osc::decode (bytes.getData(), bytes.getSize(), back);
    check (ok && back.address == m.address && back.args.size() == 3 && juce::exactlyEqual (back.args[2].f, -6.0f),
           "wing: OSC message round trip", (double) bytes.getSize());
    check (bytes.getSize() % 4 == 0, "wing: OSC message padded to 4 bytes", (double) bytes.getSize());

    // Discovery reply.
    const auto d = wing::parseDiscoveryReply ("WING,192.168.1.62,FOH WING,ngc-full,S1234,3.1.0");
    check (d && d->ip == "192.168.1.62" && d->name == "FOH WING" && d->firmware == "3.1.0", "wing: discovery reply parsed", 0);
    check (! wing::parseDiscoveryReply ("X32,1.2.3.4"), "wing: other replies ignored", 0);

    // Values, shadow addresses and the stream target.
    wing::ConsoleState st;
    st.target = { wing::Target::Kind::Bus, 14 };
    wing::apply (st, { "/ch/1/name", { osc::Arg::ofString ("Pastor") } });
    wing::apply (st, { "/ch/1/$mute", { osc::Arg::ofString ("1"), osc::Arg::ofFloat (1.0f), osc::Arg::ofInt (1) } });
    wing::apply (st, { "/ch/1/col", { osc::Arg::ofString ("10"), osc::Arg::ofFloat (0.5f), osc::Arg::ofInt (9) } });
    wing::apply (st, { "/ch/1/send/14/lvl", { osc::Arg::ofString ("-3.0"), osc::Arg::ofFloat (0.6f), osc::Arg::ofFloat (-3.0f) } });
    wing::apply (st, { "/ch/1/send/2/lvl", { osc::Arg::ofString ("5.0"), osc::Arg::ofFloat (0.9f), osc::Arg::ofFloat (5.0f) } });
    wing::apply (st, { "/aux/2/fdr", { osc::Arg::ofString ("-oo"), osc::Arg::ofFloat (0.0f), osc::Arg::ofFloat (-144.0f) } });
    wing::apply (st, { "/bus/14/name", { osc::Arg::ofString ("STREAM") } });
    const auto& s0 = st.sources[0];
    check (s0.name == "Pastor" && s0.mute && s0.colour == 10, "wing: name, mute ($ address) and colour applied", s0.colour);
    check (juce::exactlyEqual (s0.sendLevel, -3.0f), "wing: only the stream bus send is tracked", s0.sendLevel);
    check (st.sources[wing::numChannels + 1].fader <= -144.0f && st.buses[13].name == "STREAM", "wing: aux and bus values applied", 0);

    // Meter setup: a report id containing the escape byte must be escaped.
    const auto setup = wing::meter::setup (50000, 0x11df2233u);
    std::vector<uint8_t> payload;
    wing::meter::Demux demux;
    demux.feed (static_cast<const uint8_t*> (setup.getData()), setup.getSize(), [&] (int ch, uint8_t b) { if (ch == 3) payload.push_back (b); });
    const bool idOk = payload.size() > 8 && payload[3] == 0xd4 && payload[4] == 0x11 && payload[5] == 0xdf && payload[6] == 0x22;
    check (idOk, "wing: meter setup escapes 0xdf and selects channel 3", (double) payload.size());
    const size_t expected = 3 + 5 + 1 + 2 * (size_t) wing::meter::numGroups + 1;
    check (payload.size() == expected, "wing: meter setup asks for every channel, aux, bus, main", (double) payload.size());
}

template <typename Fn>
bool waitFor (Fn&& condition, int timeoutMs = 4000)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (juce::Time::getMillisecondCounter() < end)
    {
        if (condition())
            return true;
        juce::Thread::sleep (20);
    }
    return condition();
}

void testWingClient()
{
    using namespace sr::wing;

    WingSimulator console (false);
    if (! console.start())
    {
        check (false, "wing: simulator started", 0);
        return;
    }
    console.setText ("/ch/1/name", "Pastor");
    console.setInt ("/ch/1/send/14/on", 1);
    console.setFloat ("/ch/1/send/14/lvl", -2.0f);
    console.setText ("/ch/1/send/14/mode", "PRE");
    console.setText ("/bus/14/name", "STREAM");
    console.setText ("$shown/ch/2/name", "Lead Vox"); // channel 2 shows its input source's name
    console.setText ("/ch/3/in/conn/grp", "A");        // channel 3 has no name but is patched to A3,
    console.setText ("/ch/3/in/conn/in", "3");         // which is named
    console.setText ("/io/in/A/3/name", "Choir");
    console.setInputLevel (0, -18.0f);

    WingClient client;
    client.setTarget ({ Target::Kind::Bus, 14 });
    client.connect ("127.0.0.1", console.getPorts());

    const bool connected = waitFor ([&] { return client.getState().status == ConsoleState::Status::Connected; });
    check (connected, "wing client: connects to the console", 0);
    check (waitFor ([&] { return client.getState().consoleName == "StreamRack demo"; }), "wing client: reads the console's name", 0);

    const bool loaded = waitFor ([&]
    {
        const auto s = client.getState();
        return s.sources[0].name == "Pastor" && s.sources[0].sendOn && s.sources[0].sendMode == "PRE" && s.buses[13].name == "STREAM";
    });
    check (loaded, "wing client: names and stream sends loaded", 0);
    check (client.getState().sources[1].name == "Lead Vox", "wing client: shows the name the console screen shows ($name)", 0);
    check (waitFor ([&] { return client.getState().sources[2].name == "Choir"; }, 3000),
           "wing client: unnamed channel shows its patched input's name", 0);
    check (client.getDiagnostics().contains ("Lead Vox"), "wing client: diagnostics list what was understood", 0);

    const bool metered = waitFor ([&]
    {
        const auto s = client.getState();
        return s.metersFlowing && std::abs (s.sources[0].inputDb() + 18.0f) < 0.01f;
    });
    check (metered, "wing client: meters stream in (-18 dB on Pastor)", client.getState().sources[0].inputDb());

    // Someone mutes the pastor on the console: the change is pushed, not polled.
    console.setInt ("/ch/1/mute", 1);
    const bool pushed = waitFor ([&] { return client.getState().sources[0].mute; }, 1500);
    check (pushed, "wing client: console changes arrive within 1.5 s", 0);
    check (! client.getState().sources[0].feedsTarget(), "wing client: a muted source doesn't feed the stream", 0);

    // Meters keep flowing past the console's 5 s meter timeout (keepalive works).
    juce::Thread::sleep (6000);
    const int before = console.getMeterFramesSent();
    juce::Thread::sleep (500);
    check (console.getMeterFramesSent() > before && client.getState().metersFlowing, "wing client: meters still flowing after 6 s",
           console.getMeterFramesSent() - before);
    check (console.hasSubscriber(), "wing client: change subscription kept alive", 0);

    // Watching a different bus re-reads the sends.
    console.setInt ("/ch/1/send/3/on", 1);
    console.setFloat ("/ch/1/send/3/lvl", -9.0f);
    client.setTarget ({ Target::Kind::Bus, 3 });
    const bool retargeted = waitFor ([&]
    {
        const auto s = client.getState();
        return std::abs (s.sources[0].sendLevel + 9.0f) < 0.01f && s.sources[0].sendMode == "POST";
    });
    check (retargeted, "wing client: switching the stream bus re-reads sends", client.getState().sources[0].sendLevel);

    // Pan: the send follows the channel pan until it's moved here, then it's the stream's own.
    console.setFloat ("/ch/1/pan", -40.0f);
    check (waitFor ([&] { auto st = client.getState(); return st.sources[0].panLinked && std::abs (st.sources[0].streamPan() + 40.0f) < 0.01f; }, 2000),
           "wing client: linked send shows the channel's pan", client.getState().sources[0].streamPan());
    client.setSendPan (0, 25.0f);
    check (waitFor ([&] { return console.getInt ("/ch/1/send/3/plink") == 0 && std::abs (console.getFloat ("/ch/1/send/3/pan") - 25.0f) < 0.01f; }, 2000)
               && std::abs (console.getFloat ("/ch/1/pan") + 40.0f) < 0.01f,
           "wing client: moving the stream pan unlinks the send and leaves the house pan alone", console.getFloat ("/ch/1/send/3/pan"));

    // Stream-only changes reach the console; the channel's own fader and mute are left alone.
    client.setSendLevel (0, -12.5f);
    client.setSendOn (0, false);
    client.setTargetFader (-4.0f);
    client.setTargetMute (true);
    const bool changed = waitFor ([&]
    {
        return std::abs (console.getFloat ("/ch/1/send/3/lvl") + 12.5f) < 0.01f && console.getInt ("/ch/1/send/3/on") == 0
               && std::abs (console.getFloat ("/bus/3/fdr") + 4.0f) < 0.01f && console.getInt ("/bus/3/mute") == 1;
    }, 2000);
    check (changed, "wing client: send level/on and stream bus fader/mute reach the console", console.getFloat ("/ch/1/send/3/lvl"));
    check (console.getInt ("/ch/1/mute") == 1 && std::abs (console.getFloat ("/ch/1/fdr")) < 0.01f
               && std::abs (console.getFloat ("/ch/1/send/14/lvl") + 2.0f) < 0.01f,
           "wing client: channel fader, mute and other sends untouched", 0);
    juce::Thread::sleep (300);
    const auto after = client.getState();
    check (std::abs (after.sources[0].sendLevel + 12.5f) < 0.01f && after.targetMix().mute, "wing client: state agrees after the echo", after.sources[0].sendLevel);

    // The stream bus's own EQ: read from the console, follows changes there, and edits go back.
    console.setInt ("/bus/3/eq/on", 1);
    console.setFloat ("/bus/3/eq/lg", 4.0f);
    console.setFloat ("/bus/3/eq/2f", 350.0f);
    check (waitFor ([&]
           {
               const auto eq = client.getState().targetMix().eq;
               return eq.known && eq.on && std::abs (eq.bands[0].gain - 4.0f) < 0.01f && std::abs (eq.bands[2].freq - 350.0f) < 0.5f;
           }, 2000),
           "wing client: reads the stream bus EQ (on, low shelf gain, band 2 frequency)", client.getState().targetMix().eq.bands[0].gain);
    {
        auto band = client.getState().targetMix().eq.bands[6];
        band.gain = -3.5f;
        band.freq = 4000.0f;
        band.q = 20.0f; // beyond the console's range: limited to 10
        client.setTargetEqBand (6, band);
        client.setTargetEqOn (false);
    }
    check (waitFor ([&]
           {
               return std::abs (console.getFloat ("/bus/3/eq/6g") + 3.5f) < 0.01f && std::abs (console.getFloat ("/bus/3/eq/6f") - 4000.0f) < 0.5f
                      && std::abs (console.getFloat ("/bus/3/eq/6q") - 10.0f) < 0.01f && console.getInt ("/bus/3/eq/on") == 0;
           }, 2000),
           "wing client: EQ edits reach the stream bus (band 6, Q limited, EQ off)", console.getFloat ("/bus/3/eq/6g"));
    check (std::abs (console.getFloat ("/bus/14/eq/6g")) < 0.01f && std::abs (console.getFloat ("/bus/3/eq/lg") - 4.0f) < 0.01f,
           "wing client: EQ edits leave other buses and bands alone", console.getFloat ("/bus/14/eq/6g"));

    // Discovery finds the simulated console.
    const auto found = WingClient::discover (800, console.getPorts().discovery, "127.0.0.1");
    check (found.size() == 1 && found[0].name == "StreamRack demo", "wing: discovery finds the console", (double) found.size());

    client.disconnect();
    check (client.getState().status == ConsoleState::Status::Off, "wing client: disconnects cleanly", 0);

    // No console at that address: reports it instead of hanging.
    WingClient lonely;
    lonely.connect ("127.0.0.1", { 9, 9, 9 });
    check (waitFor ([&] { return lonely.getState().status == ConsoleState::Status::NoReply; }, 7000),
           "wing client: says when the console doesn't answer", 0);
    lonely.disconnect();
    console.stop();
}

//==============================================================================
void testRecorder()
{
    sr::PluginHost host (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
    sr::RackProcessor rack (host);
    const int numIn = 4, block = 256;
    rack.setPlayConfigDetails (numIn, 2, fs, block);
    rack.prepareToPlay (fs, block);
    setParam (rack, sr::masterId ("levOn"), 0.0f);
    setParam (rack, sr::masterId ("busTrim"), -6.0f); // so the stream file differs from the raw one

    auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-rec-test");
    folder.deleteRecursively();
    juce::String error;
    const bool started = rack.recorder.start (folder, true, error);
    check (started, "recorder: starts (stream + raw)", 0);

    juce::AudioBuffer<float> buffer (numIn, block);
    juce::MidiBuffer midi;
    double phase = 0;
    const int blocks = (int) (2.0 * fs / block);
    float outPeak = 0.0f;
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        for (int i = 0; i < block; ++i)
        {
            const float v = 0.5f * (float) std::sin (phase);
            phase += juce::MathConstants<double>::twoPi * 440.0 / fs;
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, v);
        }
        rack.processBlock (buffer, midi);
        if (b > blocks / 2)
            outPeak = juce::jmax (outPeak, buffer.getMagnitude (0, 0, block));
    }
    const double seconds = rack.recorder.getSecondsRecorded();
    const auto streamFile = rack.recorder.getStreamFile();
    rack.recorder.stop();
    check (std::abs (seconds - blocks * block / fs) < 0.01, "recorder: counts the recorded time", seconds);

    juce::WavAudioFormat wav;
    const auto readPeak = [&] (const juce::File& f, juce::int64& length)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (f.createInputStream().release(), true));
        if (reader == nullptr)
            return -1.0f;
        length = reader->lengthInSamples;
        juce::AudioBuffer<float> data (2, (int) length);
        reader->read (&data, 0, (int) length, 0, true, true);
        return data.getMagnitude (0, (int) length / 2, (int) length / 2);
    };
    juce::int64 streamLength = 0, rawLength = 0;
    const float streamPeak = readPeak (streamFile, streamLength);
    const auto rawFile = folder.getChildFile (streamFile.getFileName().replace ("stream", "raw"));
    const float rawPeak = readPeak (rawFile, rawLength);
    check (streamLength == (juce::int64) blocks * block && rawLength == streamLength, "recorder: both files hold every sample",
           (double) streamLength);
    check (std::abs (streamPeak - outPeak) < 0.002f, "recorder: stream file matches what went to Wirecast", streamPeak);
    check (std::abs (rawPeak - 0.5f) < 0.002f, "recorder: raw file is the bus before processing", rawPeak);
    folder.deleteRecursively();
}

//==============================================================================
// The monitor feed between two devices on different clocks: 48 kHz in, 44.1 kHz out, with the
// input clock also running 0.1 % fast. The listening side must keep playing without gaps.
void testMonitorFeed()
{
    sr::MonitorFeed feed;
    feed.prepareSource (fs);
    feed.setGain (1.0f);
    feed.setEnabled (true);

    const double inRate = fs * 1.001, outRate = 44100.0;
    const int inBlock = 256, outBlock = 512;
    std::vector<float> inL (inBlock), inR (inBlock), outL (outBlock), outR (outBlock);
    double phase = 0, inClock = 0, outClock = 0;
    int silentBlocks = 0, blocks = 0;
    float peak = 0.0f, maxStep = 0.0f, last = 0.0f;

    for (double t = 0; t < 8.0; t += 0.001)
    {
        while (inClock < t)
        {
            for (int i = 0; i < inBlock; ++i)
            {
                inL[(size_t) i] = inR[(size_t) i] = 0.5f * (float) std::sin (phase);
                phase += juce::MathConstants<double>::twoPi * 220.0 / fs;
            }
            feed.push (inL.data(), inR.data(), inBlock);
            inClock += inBlock / inRate;
        }
        while (outClock < t)
        {
            feed.pull (outL.data(), outR.data(), outBlock, outRate);
            outClock += outBlock / outRate;
            if (t > 1.0) // after the first second (filling up, volume ramp)
            {
                if (blocks++ == 0)
                    last = outL[0];
                float blockPeak = 0.0f;
                for (int i = 0; i < outBlock; ++i)
                {
                    blockPeak = juce::jmax (blockPeak, std::abs (outL[(size_t) i]));
                    maxStep = juce::jmax (maxStep, std::abs (outL[(size_t) i] - last));
                    last = outL[(size_t) i];
                }
                peak = juce::jmax (peak, blockPeak);
                if (blockPeak < 0.1f)
                    ++silentBlocks;
            }
        }
    }
    check (silentBlocks == 0, "monitor: plays without gaps across two clocks (silent blocks)", silentBlocks);
    check (std::abs (peak - 0.5f) < 0.02f, "monitor: same level as the stream mix", peak);
    check (maxStep < 0.05f, "monitor: no clicks (largest sample step)", maxStep);

    // Off: nothing is queued, so turning it back on starts with fresh audio.
    feed.setEnabled (false);
    feed.push (inL.data(), inR.data(), inBlock);
    feed.setEnabled (true);
    feed.pull (outL.data(), outR.data(), outBlock, outRate);
    float afterRestart = 0.0f;
    for (auto v : outL)
        afterRestart = juce::jmax (afterRestart, std::abs (v));
    check (afterRestart < 1e-6f, "monitor: restarts from fresh audio after being off", afterRestart);
}

//==============================================================================
void testAutoRecord()
{
    sr::AutoRecord ar;
    ar.setStopAfterSilenceMs (5 * 60000);
    bool recording = false;
    int starts = 0, stops = 0;
    // Simulates the app's 30 Hz timer: level in dB per tick.
    const auto run = [&] (int64_t fromMs, int64_t toMs, float db)
    {
        for (int64_t t = fromMs; t < toMs; t += 33)
            switch (ar.update (t, db, recording))
            {
                case sr::AutoRecord::Action::Start: recording = true; ++starts; break;
                case sr::AutoRecord::Action::Stop: recording = false; ++stops; break;
                case sr::AutoRecord::Action::None: break;
            }
    };

    run (0, 60000, -90.0f);             // a quiet minute before the service
    run (60000, 61000, -20.0f);         // a one-second bump: no recording
    run (61000, 62000, -90.0f);
    check (starts == 0, "auto record: a short sound doesn't start it", starts);
    run (62000, 66000, -20.0f);         // the service starts
    check (starts == 1 && recording, "auto record: starts after 3 s of sound", starts);
    run (66000, 66000 + 4 * 60000, -90.0f); // a 4-minute pause (prayer, transition)
    check (recording, "auto record: keeps going through a 4-minute pause", 0);
    run (306000, 400000, -20.0f);
    run (400000, 400000 + 5 * 60000 + 1000, -90.0f); // service over
    check (stops == 1 && ! recording, "auto record: stops after 5 minutes of silence", stops);

    // A recording started by hand is never stopped by it.
    recording = true;
    run (800000, 800000 + 10 * 60000, -90.0f);
    check (recording && stops == 1, "auto record: leaves a hand-started recording alone", stops);

    // Stopped by hand while there's sound: no instant restart; re-arms after a quiet minute.
    recording = false;
    run (2000000, 2010000, -20.0f);    // sound: it starts on its own
    recording = false;                 // someone clicks Stop
    ar.stoppedByHand();
    const int before = starts;
    run (2010000, 2020000, -20.0f);    // the sound carries on
    check (starts == before && ! recording, "auto record: no restart right after a hand stop", starts - before);
    run (2020000, 2090000, -90.0f);
    run (2090000, 2095000, -20.0f);
    check (starts > before && recording, "auto record: re-arms after a quiet minute", starts - before);
}

//==============================================================================
void testChannelGroups()
{
    auto g = sr::wing::ChannelGroups::defaults();
    check (g.groups.size() == 2 && g.groups[0].name == "Voices", "groups: Voices and Instruments to start with", (double) g.groups.size());
    g.toggle (0, 0);
    g.toggle (0, 2);
    g.toggle (1, 7);
    g.toggle (1, sr::wing::numChannels); // aux 1
    g.toggle (0, 2);                     // taken out again
    g.groups.push_back ({ sr::wing::ChannelGroups::cleanName ("Band | Keys=1"), {} });
    const auto text = g.toString();
    const auto back = sr::wing::ChannelGroups::fromString (text);
    check (back.groups.size() == 3 && back.contains (0, 0) && ! back.contains (0, 2) && back.contains (1, 7)
               && back.contains (1, sr::wing::numChannels),
           "groups: members survive saving and loading", (double) back.groups.size());
    check (back.groups[2].name == "Band  Keys1", "groups: names can't break the saved format", 0);
    check (sr::wing::ChannelGroups::fromString ("Voices=1,x,999,-3").groups[0].members.size() == 1,
           "groups: bad entries in the saved text are ignored", 0);
}

// Sends one raw HTTP request to the remote's server on this computer and returns the whole reply.
juce::String httpRequest (int port, const juce::String& request)
{
    juce::StreamingSocket socket;
    if (! socket.connect ("127.0.0.1", port, 2000))
        return {};
    socket.write (request.toRawUTF8(), (int) request.getNumBytesAsUTF8());
    juce::MemoryBlock reply;
    char chunk[4096];
    const auto end = juce::Time::getMillisecondCounter() + 3000;
    while (juce::Time::getMillisecondCounter() < end)
    {
        if (socket.waitUntilReady (true, 100) != 1)
            continue;
        const int n = socket.read (chunk, (int) sizeof (chunk), false);
        if (n <= 0)
            break;
        reply.append (chunk, (size_t) n);
    }
    return juce::String::fromUTF8 (static_cast<const char*> (reply.getData()), (int) reply.getSize());
}

void testRemote()
{
    using sr::remote::HttpServer;

    // Requests are pulled apart correctly.
    HttpServer::Request request;
    const bool parsed = HttpServer::parse ("GET /api/listen?from=1200&dry=1 HTTP/1.1\r\nHost: mac\r\nX-StreamRack-Token: abc\r\n\r\n", request);
    check (parsed && request.method == "GET" && request.path == "/api/listen", "remote: request line parsed", 0);
    check (request.queryValue ("from") == "1200" && request.queryValue ("dry") == "1" && request.header ("X-STREAMRACK-TOKEN") == "abc",
           "remote: query and headers read", 0);
    HttpServer::Request bad;
    check (! HttpServer::parse ("hello\r\n\r\n", bad) && ! HttpServer::parse ("GET nothing HTTP/1.1\r\n\r\n", bad),
           "remote: nonsense refused", 0);

    // Listen: nothing is kept until someone listens, then it's sent at about 24 kHz, starting
    // a little behind now, and the next request carries on where the last one stopped.
    {
        sr::ListenFeed feed;
        feed.prepare (48000.0);
        std::vector<float> fx (480, 0.5f), dry (480, -0.25f);
        feed.push (fx.data(), fx.data(), dry.data(), dry.data(), 480);
        juce::MemoryBlock out;
        check (feed.read (0, false, 1.0, out) == 0 && out.getSize() == 0, "listen: nothing kept before anyone listens", (double) out.getSize());
        for (int i = 0; i < 100; ++i) // one second
            feed.push (fx.data(), fx.data(), dry.data(), dry.data(), 480);
        const auto next = feed.read (0, false, 1.0, out);
        const auto frames = (int) out.getSize() / 4;
        const auto* samples = static_cast<const int16_t*> (out.getData());
        check (feed.getSendRate() == 24000 && frames == 6000, "listen: starts a quarter second behind, at 24 kHz", frames);
        check (std::abs (samples[0] / 32767.0 - 0.5) < 0.001 && std::abs (samples[1] / 32767.0 - 0.5) < 0.001, "listen: FX sent", samples[0] / 32767.0);
        for (int i = 0; i < 10; ++i)
            feed.push (fx.data(), fx.data(), dry.data(), dry.data(), 480);
        const auto next2 = feed.read (next, true, 1.0, out);
        samples = static_cast<const int16_t*> (out.getData());
        check (next2 - next == 4800 && (int) out.getSize() / 4 == 2400 && std::abs (samples[0] / 32767.0 + 0.25) < 0.001,
               "listen: carries on with no gap, DRY when asked", (double) (next2 - next));
    }

    sr::PluginHost host (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-test"));
    sr::RackProcessor rack (host);
    rack.setPlayConfigDetails (8, 2, fs, 256);
    rack.prepareToPlay (fs, 256);
    sr::wing::WingClient wing;
    juce::PropertiesFile::Options options;
    options.applicationName = "StreamRackRemoteTest";
    options.filenameSuffix = ".settings";
    options.folderName = "StreamRackTest";
    const auto settingsFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("streamrack-remote-test.settings");
    settingsFile.deleteFile();
    juce::PropertiesFile settings (settingsFile, options);

    bool locked = false;
    int recordCalls = 0;
    sr::remote::RemoteApi::Hooks hooks;
    hooks.isLocked = [&] { return locked; };
    hooks.setRecording = [&] (bool on) { recordCalls += on ? 1 : 100; };
    sr::remote::RemoteApi api (rack, wing, settings, hooks);

    auto call = [&] (const juce::String& method, const juce::String& path, const juce::String& body, const juce::String& token = {})
    {
        HttpServer::Request r;
        r.method = method;
        r.path = path;
        r.body = body;
        if (token.isNotEmpty())
            r.headers["x-streamrack-token"] = token;
        auto response = api.handle (r);
        return std::make_pair (response.status, juce::JSON::parse (response.body.toString()));
    };

    auto [status, state] = call ("GET", "/api/state", {});
    check (status == 200 && ! (bool) state["app"]["canEdit"] && (int) state["inserts"].size() == sr::numMasterSlots,
           "remote: anyone can watch, nobody can change without the PIN", status);
    check (juce::exactlyEqual ((double) state["params"]["levTarget"]["v"], -16.0) && state["params"]["busChannels"]["choices"].size() == 4
               && ! state["params"].hasProperty ("busMode"),
           "remote: StreamRack's controls are reported", (double) state["params"]["levTarget"]["v"]);
    check (call ("POST", "/api/action", R"({"type":"param","id":"levTarget","v":-20})").first == 403, "remote: change without PIN refused", 0);
    check (call ("POST", "/api/unlock", R"({"pin":"1234"})").first == 403, "remote: no PIN set on the Mac: nobody can unlock", 0);

    settings.setValue ("pinHash", sr::remote::hashPin ("1234"));
    check (call ("POST", "/api/unlock", R"({"pin":"9999"})").first == 403, "remote: wrong PIN refused", 0);
    auto [unlockStatus, unlocked] = call ("POST", "/api/unlock", R"({"pin":"1234"})");
    const auto token = unlocked["token"].toString();
    check (unlockStatus == 200 && token.length() >= 16, "remote: right PIN gives this device a key", unlockStatus);
    check ((bool) call ("GET", "/api/state", {}, token).second["app"]["canEdit"], "remote: with the key, changes allowed", 0);

    auto [setStatus, after] = call ("POST", "/api/action", R"({"type":"param","id":"levTarget","v":-20})", token);
    check (setStatus == 200 && std::abs (rack.state.getRawParameterValue (sr::masterId ("levTarget"))->load() + 20.0f) < 0.01f,
           "remote: leveler target changed from the remote", rack.state.getRawParameterValue (sr::masterId ("levTarget"))->load());
    call ("POST", "/api/action", R"({"type":"param","id":"busChannels","v":3})", token);
    check (juce::exactlyEqual (rack.state.getRawParameterValue (sr::masterId ("busChannels"))->load(), 3.0f), "remote: choice changed (Mono sum)", 0);
    check (call ("POST", "/api/action", R"({"type":"param","id":"busMode","v":0})", token).first == 400,
           "remote: controls outside the list refused", 0);
    call ("POST", "/api/action", R"({"type":"insert","i":2,"on":false})", token);
    check (rack.getMasterSlot (2).bypassed.load(), "remote: insert switched off", 0);
    check (call ("POST", "/api/action", R"({"type":"busFader","db":-3})", token).first == 409, "remote: WING changes need a WING", 0);
    call ("POST", "/api/action", R"({"type":"record","on":true})", token);
    check (recordCalls == 1, "remote: recording started on the Mac", recordCalls);

    locked = true;
    check (call ("POST", "/api/action", R"({"type":"param","id":"levTarget","v":-12})", token).first == 403
               && ! (bool) call ("GET", "/api/state", {}, token).second["app"]["canEdit"],
           "remote: locked Mac means look only", 0);
    call ("POST", "/api/action", R"({"type":"record","on":false})", token);
    check (recordCalls == 101, "remote: recording can still be stopped while locked (like on the Mac)", recordCalls);
    locked = false;

    settings.setValue ("pinHash", sr::remote::hashPin ("5678"));
    check (call ("POST", "/api/action", R"({"type":"param","id":"levTarget","v":-12})", token).first == 403,
           "remote: a new PIN signs every device out", 0);
    for (int i = 0; i < 4; ++i)
        call ("POST", "/api/unlock", R"({"pin":"0000"})");
    check (call ("POST", "/api/unlock", R"({"pin":"5678"})").first == 429, "remote: PIN guessing slowed down", 0);

    // Over the network: the page and the audio are served straight from the server's thread.
    if (api.start (0))
    {
        const auto page = httpRequest (api.getPort(), "GET / HTTP/1.1\r\nHost: x\r\n\r\n");
        check (page.startsWith ("HTTP/1.1 200") && page.contains ("StreamRack Remote") && page.contains ("api/listen"),
               "remote: page served over HTTP", page.length());
        const auto listen = httpRequest (api.getPort(), "GET /api/listen?from=0&dry=0 HTTP/1.1\r\n\r\n");
        check (listen.startsWith ("HTTP/1.1 200") && listen.contains ("X-Rate: 24000"), "remote: listen served over HTTP", 0);
        check (httpRequest (api.getPort(), "GET /nothing HTTP/1.1\r\n\r\n").startsWith ("HTTP/1.1 404"), "remote: unknown page is 404", 0);
        check (api.getAddresses().size() >= 0, "remote: addresses listed", api.getAddresses().size());
        api.stop();
    }
    else
    {
        check (false, "remote: server started", 0);
    }
    settingsFile.deleteFile();
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    testLoudness();
    testLimiter();
    testEq();
    testCompressor();
    testLeveler();
    testPitchCorrection();
    testEngine();
    testBusMode();
    testNetworkDevices();
    testRecorder();
    testMonitorFeed();
    testAutoRecord();
    testChannelGroups();
    testWingProtocol();
    testEqCurve();
    testWingClient();
    testRemote();
    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
