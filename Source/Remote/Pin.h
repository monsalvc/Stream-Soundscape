#pragma once

#include <juce_cryptography/juce_cryptography.h>

namespace sr::remote
{
// The Lock PIN is stored only as this hash (settings key "pinHash").
inline juce::String hashPin (const juce::String& pin)
{
    return juce::SHA256 (("streamrack:" + pin).toUTF8()).toHexString();
}
} // namespace sr::remote
