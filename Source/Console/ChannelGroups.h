#pragma once

#include "WingProtocol.h"
#include <set>

namespace sr::wing
{
// Virtual groups for the WING Mix view ("Voices", "Instruments", ...): named sets of console
// channels chosen by hand. They only decide which strips are shown together; nothing on the
// console changes. Saved as text such as "Voices=0,1,2|Instruments=7,8" (0-based source numbers:
// channels 1-40 are 0-39, aux 1-8 are 40-47).
struct ChannelGroup
{
    juce::String name;
    std::set<int> members;
};

class ChannelGroups
{
public:
    std::vector<ChannelGroup> groups;

    static ChannelGroups defaults()
    {
        ChannelGroups g;
        g.groups = { { "Voices", {} }, { "Instruments", {} } };
        return g;
    }

    static juce::String cleanName (const juce::String& name)
    {
        return name.removeCharacters ("|=,").trim().substring (0, 24);
    }

    juce::String toString() const
    {
        juce::StringArray parts;
        for (const auto& g : groups)
        {
            juce::StringArray members;
            for (int m : g.members)
                members.add (juce::String (m));
            parts.add (cleanName (g.name) + "=" + members.joinIntoString (","));
        }
        return parts.joinIntoString ("|");
    }

    static ChannelGroups fromString (const juce::String& text)
    {
        ChannelGroups g;
        for (const auto& part : juce::StringArray::fromTokens (text, "|", {}))
        {
            const auto name = cleanName (part.upToFirstOccurrenceOf ("=", false, false));
            if (name.isEmpty())
                continue;
            ChannelGroup group { name, {} };
            for (const auto& m : juce::StringArray::fromTokens (part.fromFirstOccurrenceOf ("=", false, false), ",", {}))
                if (const int index = m.trim().getIntValue(); m.trim().containsOnly ("0123456789") && index >= 0 && index < numSources)
                    group.members.insert (index);
            g.groups.push_back (std::move (group));
        }
        return g;
    }

    bool contains (int group, int source) const
    {
        return juce::isPositiveAndBelow (group, (int) groups.size()) && groups[(size_t) group].members.count (source) > 0;
    }

    void toggle (int group, int source)
    {
        if (! juce::isPositiveAndBelow (group, (int) groups.size()))
            return;
        auto& members = groups[(size_t) group].members;
        if (members.count (source) > 0)
            members.erase (source);
        else
            members.insert (source);
    }
};
} // namespace sr::wing
