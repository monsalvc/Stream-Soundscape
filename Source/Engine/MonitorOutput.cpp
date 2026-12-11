#include "MonitorOutput.h"

namespace sr
{
MonitorOutput::MonitorOutput (MonitorFeed& f) : feed (f) {}

MonitorOutput::~MonitorOutput()
{
    setOn (false);
}

void MonitorOutput::setOn (bool shouldBeOn)
{
    if (shouldBeOn == on)
        return;
    on = shouldBeOn;

    if (on)
    {
        error = manager.initialise (0, 2, nullptr, true);
        if (error.isEmpty() && ! opened)
        {
            manager.addChangeListener (this);
            opened = true;
        }
        followSystemOutput();
        feed.setEnabled (true);
        manager.addAudioCallback (this);
    }
    else
    {
        // The speakers are released while the monitor is off.
        manager.removeAudioCallback (this);
        feed.setEnabled (false);
        if (opened)
            manager.removeChangeListener (this);
        opened = false;
        manager.closeAudioDevice();
    }
}

juce::String MonitorOutput::getDeviceName() const
{
    if (auto* device = manager.getCurrentAudioDevice())
        return device->getName();
    return {};
}

void MonitorOutput::followSystemOutput()
{
    // Use the output macOS is using now (speakers, or headphones once they're plugged in).
    auto* type = manager.getCurrentDeviceTypeObject();
    if (type == nullptr)
        return;
    type->scanForDevices();
    const auto names = type->getDeviceNames (false);
    const int index = type->getDefaultDeviceIndex (false);
    if (! juce::isPositiveAndBelow (index, names.size()))
        return;

    auto setup = manager.getAudioDeviceSetup();
    if (setup.outputDeviceName == names[index] && manager.getCurrentAudioDevice() != nullptr)
        return;
    setup.outputDeviceName = names[index];
    setup.inputDeviceName = {};
    setup.useDefaultOutputChannels = true;
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    error = manager.setAudioDeviceSetup (setup, true);
}

void MonitorOutput::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Devices came or went (headphones plugged in or out): follow the system output.
    if (on)
        followSystemOutput();
}

void MonitorOutput::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    outputRate = device->getCurrentSampleRate();
}

void MonitorOutput::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputs, int numOutputs,
                                                      int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    if (numOutputs <= 0)
        return;
    float* left = outputs[0];
    float* right = numOutputs > 1 ? outputs[1] : nullptr;
    if (right == nullptr)
    {
        // Mono output: play the left side (the mix is usually the same on both).
        feed.pull (left, left, numSamples, outputRate.load());
        return;
    }
    feed.pull (left, right, numSamples, outputRate.load());
    for (int ch = 2; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            juce::FloatVectorOperations::clear (outputs[ch], numSamples);
}
} // namespace sr
