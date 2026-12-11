#pragma once

#include "MonitorFeed.h"
#include <juce_audio_devices/juce_audio_devices.h>

namespace sr
{
// Plays the monitor feed on the computer's own output: whatever macOS is using right now, so the
// built-in speakers, or the headphones as soon as they're plugged in. It's a separate device from
// the main output, which keeps going to the stream computer whether the monitor is on or off.
class MonitorOutput : private juce::AudioIODeviceCallback, private juce::ChangeListener
{
public:
    explicit MonitorOutput (MonitorFeed&);
    ~MonitorOutput() override;

    void setOn (bool);
    bool isOn() const { return on; }
    juce::String getDeviceName() const;
    juce::String getError() const { return error; }

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void followSystemOutput();

    MonitorFeed& feed;
    juce::AudioDeviceManager manager;
    bool on = false, opened = false;
    std::atomic<double> outputRate { 48000.0 };
    juce::String error;
};
} // namespace sr
