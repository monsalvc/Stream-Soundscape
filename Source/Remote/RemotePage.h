#pragma once

#include "StreamRackRemotePage.h"
#include <juce_core/juce_core.h>

namespace sr::remote
{
// The remote's web page (Resources/remote.html, built into the app).
inline juce::String remotePageHtml()
{
    return juce::String::fromUTF8 (RemotePageData::remote_html, RemotePageData::remote_htmlSize);
}
} // namespace sr::remote
