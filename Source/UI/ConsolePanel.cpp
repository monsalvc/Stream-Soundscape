#include "ConsolePanel.h"

namespace sr::ui
{
namespace
{
    // WING channel colours 1-18.
    juce::Colour wingColour (int index)
    {
        static const juce::uint32 table[] = { 0xff3b6fd8, 0xff2f9bd6, 0xff5b4fd0, 0xff2ab3a6, 0xff3fae4f, 0xff9ccc3a,
                                              0xffe5c92e, 0xff9b6b3d, 0xffd9413a, 0xffec8a78, 0xffc93fa8, 0xff8e4fc9,
                                              0xffe89a2c, 0xff7cc4ef, 0xffe8602c, 0xff7fd6b0, 0xff8c8c8c, 0xffe8e8e8 };
        return index >= 1 && index <= 18 ? juce::Colour (table[index - 1]) : colours::outline;
    }

    juce::String formatDb (float db)
    {
        if (db <= -90.0f)
            return "-oo";
        return (db > 0.05f ? "+" : "") + juce::String (db, 1);
    }

    constexpr float talkingDb = -45.0f; // input above this counts as someone talking or playing

    // Follows peaks up at once and falls back slowly, like a meter's ballistics.
    float ballistics (float current, float target) { return target > current ? target : juce::jmax (target, current - 1.2f); }

    void drawMeterBar (juce::Graphics& g, juce::Rectangle<float> r, float db, bool active)
    {
        g.setColour (colours::background);
        g.fillRoundedRectangle (r, 2.0f);
        const float proportion = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        if (proportion <= 0.0f)
            return;
        const auto fill = r.withTop (r.getBottom() - r.getHeight() * proportion);
        auto colour = db > -3.0f ? colours::red : (db > -12.0f ? colours::amber : colours::green);
        g.setColour (active ? colour : colour.withAlpha (0.35f));
        g.fillRoundedRectangle (fill, 2.0f);
    }

    // The WING's own fader scale: 10, 5, 0, -5, -10, -20, -30 evenly spaced (an eighth of the travel
    // each), then -40, -50, -60 and -oo at half that spacing.
    float faderPosition (float db)
    {
        static const std::pair<float, float> points[] = { { -144.0f, 0.0f },  { -60.0f, 0.0625f }, { -50.0f, 0.125f },
                                                          { -40.0f, 0.1875f }, { -30.0f, 0.25f },   { -20.0f, 0.375f },
                                                          { -10.0f, 0.5f },    { -5.0f, 0.625f },   { 0.0f, 0.75f },
                                                          { 5.0f, 0.875f },    { 10.0f, 1.0f } };
        if (db <= points[0].first)
            return 0.0f;
        for (size_t i = 1; i < std::size (points); ++i)
            if (db <= points[i].first)
            {
                const auto [d0, p0] = points[i - 1];
                const auto [d1, p1] = points[i];
                return p0 + (p1 - p0) * (db - d0) / (d1 - d0);
            }
        return 1.0f;
    }

    float dbForPosition (float position)
    {
        if (position <= 0.0f)
            return wing::minusInf;
        float lo = -144.0f, hi = 10.0f;
        for (int i = 0; i < 40; ++i) // the law is monotonic: bisect
        {
            const float mid = 0.5f * (lo + hi);
            (faderPosition (mid) < position ? lo : hi) = mid;
        }
        return std::round (hi * 10.0f) / 10.0f;
    }

    // Dragging a fader: the new level for a drag of dy pixels on a fader drawn in this area.
    float draggedDb (float startDb, int dy, juce::Rectangle<int> faderArea)
    {
        const float travel = juce::jmax (20.0f, (float) faderArea.getHeight() - 16.0f);
        return dbForPosition (juce::jlimit (0.0f, 1.0f, faderPosition (startDb) - (float) dy / travel));
    }

    // Fader track with a scale and a cap, like a console strip.
    void drawFader (juce::Graphics& g, juce::Rectangle<int> area, float db, juce::Colour capLine, bool active, bool scale)
    {
        auto r = area.toFloat().reduced (0.0f, 8.0f); // room for half a cap at each end
        constexpr float labelW = 12.0f; // room for the 0 mark
        const float trackX = scale ? r.getX() + labelW + (r.getWidth() - labelW) * 0.5f : r.getCentreX();
        g.setColour (colours::background);
        g.fillRoundedRectangle (trackX - 2.5f, r.getY() - 2.0f, 5.0f, r.getHeight() + 4.0f, 2.5f);

        if (scale)
        {
            // Tick marks at the WING's steps, without numbers.
            g.setColour (colours::dim.withAlpha (0.6f));
            for (float mark : { 10.0f, 5.0f, -5.0f, -10.0f, -20.0f, -30.0f, -40.0f, -50.0f, -60.0f, -144.0f })
            {
                const float y = r.getBottom() - r.getHeight() * faderPosition (mark);
                g.drawHorizontalLine ((int) y, trackX - 11.0f, trackX - 4.0f);
            }

            // Only unity (0 dB) is numbered: bold, with a line right across the track.
            // The exact level is shown in numbers under the fader.
            const float y = r.getBottom() - r.getHeight() * faderPosition (0.0f);
            g.setColour (colours::text);
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText ("0", juce::Rectangle<float> ((float) area.getX(), y - 6.0f, labelW - 2.0f, 12.0f), juce::Justification::centredRight);
            g.drawHorizontalLine ((int) y, area.getX() + labelW, (float) area.getRight());
        }

        // Cap: a raised block with a line across the middle.
        const float y = r.getBottom() - r.getHeight() * faderPosition (db);
        const float capW = juce::jlimit (16.0f, 26.0f, (float) area.getWidth() - (scale ? labelW + 6.0f : 6.0f));
        const juce::Rectangle<float> cap (trackX - capW * 0.5f, y - 7.0f, capW, 14.0f);
        juce::ColourGradient grad (juce::Colour (0xffd9e2e3), cap.getX(), cap.getY(), juce::Colour (0xff8c9c9b), cap.getX(), cap.getBottom(), false);
        g.setGradientFill (grad);
        g.setOpacity (active ? 1.0f : 0.45f);
        g.fillRoundedRectangle (cap, 3.0f);
        g.setOpacity (1.0f);
        g.setColour (colours::background.withAlpha (0.6f));
        g.drawRoundedRectangle (cap, 3.0f, 1.0f);
        g.setColour (active ? capLine : colours::dim);
        g.fillRect (cap.getX() + 3.0f, cap.getCentreY() - 1.0f, cap.getWidth() - 6.0f, 2.0f);
    }

    void drawButtonLight (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& text, bool lit, juce::Colour litColour)
    {
        g.setColour (lit ? litColour : colours::background);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        g.setColour (lit ? litColour.brighter (0.3f) : colours::outline);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, 1.0f);
        g.setColour (lit ? colours::text : colours::dim);
        g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
        g.drawFittedText (text, r, juce::Justification::centred, 1);
    }
} // namespace

//==============================================================================
void SourceTile::update (const wing::SourceState& s, int sourceIndex)
{
    source = s;
    index = sourceIndex;
    meterDb = ballistics (meterDb, s.inputDb());
    repaint();
}

void SourceTile::paint (juce::Graphics& g)
{
    const bool inMix = source.sendOn && source.sendLevel > -90.0f;
    const bool feeds = source.feedsTarget();
    const bool talking = meterDb > talkingDb;
    const bool warning = talking && inMix && ! feeds;
    const auto colour = wingColour (source.colour);

    auto r = getLocalBounds().reduced (2, 0).toFloat();
    g.setColour (feeds ? colours::panelRaised : colours::panel);
    g.fillRoundedRectangle (r, 5.0f);

    // Outline: amber when someone is heard on the console but not on the stream, green when live.
    if (warning || (feeds && talking))
    {
        g.setColour (warning ? colours::amber : colours::green.withAlpha (0.8f));
        g.drawRoundedRectangle (r.reduced (1.0f), 5.0f, warning ? 2.0f : 1.5f);
    }

    auto content = r.reduced (3.0f, 4.0f).toNearestInt();

    // Scribble strip: console colour, name, channel number.
    auto scribble = content.removeFromTop (34);
    g.setColour (colour.withAlpha (feeds ? 0.9f : 0.45f));
    g.fillRoundedRectangle (scribble.toFloat(), 3.0f);
    const bool lightInk = colour.getPerceivedBrightness() < 0.55f;
    g.setColour (lightInk ? juce::Colours::white : juce::Colour (0xff10201a));
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    const auto number = index < wing::numChannels ? "CH " + juce::String (index + 1) : "AUX " + juce::String (index - wing::numChannels + 1);
    g.drawText (number, scribble.removeFromTop (14).reduced (3, 0), juce::Justification::centredLeft);
    g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
    g.drawFittedText (source.name.isNotEmpty() ? source.name : number, scribble.reduced (2, 0), juce::Justification::centred, 1, 0.75f);
    content.removeFromTop (4);

    // Send mode and a signal light.
    auto modeRow = content.removeFromTop (16);
    g.setColour (talking ? (warning ? colours::amber : colours::green) : colours::background);
    g.fillEllipse (modeRow.removeFromRight (10).withSizeKeepingCentre (7, 7).toFloat());
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
    g.drawText (source.sendMode.isNotEmpty() ? source.sendMode : juce::String ("SEND"), modeRow, juce::Justification::centredLeft);

    // Pan knob, like BoxCast's: the channel's position left-right in the stream bus.
    panArea = {};
    if (panAvailable)
    {
        content.removeFromTop (2);
        panArea = content.removeFromTop (38);
        auto knobArea = panArea.withHeight (24).toFloat();
        const float d = 22.0f;
        const auto knob = knobArea.withSizeKeepingCentre (d, d);
        const float pan = juce::jlimit (-100.0f, 100.0f, source.streamPan());
        const float range = juce::MathConstants<float>::pi * 0.75f; // 135 degrees each way
        const float angle = pan / 100.0f * range;

        juce::Path track, value;
        track.addCentredArc (knob.getCentreX(), knob.getCentreY(), d * 0.5f, d * 0.5f, 0.0f, -range, range, true);
        g.setColour (colours::background);
        g.strokePath (track, juce::PathStrokeType (3.0f));
        if (std::abs (pan) > 0.5f)
        {
            value.addCentredArc (knob.getCentreX(), knob.getCentreY(), d * 0.5f, d * 0.5f, 0.0f, 0.0f, angle, true);
            g.setColour (inMix ? colours::peach : colours::dim);
            g.strokePath (value, juce::PathStrokeType (3.0f));
        }
        const auto cap = knob.reduced (4.0f);
        juce::ColourGradient grad (juce::Colour (0xffd9e2e3), cap.getX(), cap.getY(), juce::Colour (0xff8c9c9b), cap.getX(), cap.getBottom(), false);
        g.setGradientFill (grad);
        g.fillEllipse (cap);
        const auto tip = knob.getCentre() + juce::Point<float> (std::sin (angle), -std::cos (angle)) * (cap.getWidth() * 0.45f);
        g.setColour (colours::background);
        g.drawLine (knob.getCentreX(), knob.getCentreY(), tip.x, tip.y, 2.0f);

        juce::String label = "C";
        if (pan <= -0.5f)
            label = "L" + juce::String (juce::roundToInt (-pan)) + "%";
        else if (pan >= 0.5f)
            label = "R" + juce::String (juce::roundToInt (pan)) + "%";
        g.setColour (inMix ? colours::text : colours::dim);
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText (label, panArea.withTrimmedTop (25), juce::Justification::centred);
    }

    // Bottom: the channel's mute light (the console's) and the send's ON button (the stream only).
    auto muteLight = content.removeFromBottom (17);
    content.removeFromBottom (2);
    onArea = content.removeFromBottom (17);
    drawButtonLight (g, muteLight, warning && source.mute ? "MUTE!" : "MUTE", source.mute, colours::red);
    drawButtonLight (g, onArea, "ON", source.sendOn, colours::green.darker (0.5f));
    content.removeFromBottom (3);
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (9.0f));
    g.drawFittedText ("Ch " + formatDb (source.fader), content.removeFromBottom (12), juce::Justification::centred, 1);
    g.setColour (inMix ? colours::text : colours::dim);
    g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
    g.drawText (source.sendOn ? formatDb (source.sendLevel) : juce::String ("OFF"), content.removeFromBottom (16), juce::Justification::centred);
    content.removeFromBottom (2);

    // The send to the stream bus as a fader, with the channel's input meter beside it.
    auto meter = content.removeFromRight (5).reduced (0, 6);
    drawMeterBar (g, meter.toFloat(), meterDb, feeds);
    content.removeFromRight (1);
    faderArea = content;
    drawFader (g, content, source.sendLevel, colour, inMix, content.getHeight() > 90 && content.getWidth() >= 40);

    // Choosing channels for a group: members get an orange frame and a tick, the rest are dimmed.
    if (groupMode)
    {
        auto all = getLocalBounds().reduced (2, 0).toFloat();
        if (groupMember)
        {
            g.setColour (colours::accent);
            g.drawRoundedRectangle (all.reduced (1.0f), 5.0f, 3.0f);
        }
        else
        {
            g.setColour (colours::background.withAlpha (0.55f));
            g.fillRoundedRectangle (all, 5.0f);
        }
        auto badge = all.removeFromTop (all.getHeight() * 0.5f).withSizeKeepingCentre (30.0f, 30.0f);
        g.setColour (groupMember ? colours::accent : colours::panelRaised);
        g.fillEllipse (badge);
        g.setColour (groupMember ? colours::onAccent : colours::text);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (groupMember ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")) : juce::String ("+"), badge,
                    juce::Justification::centred);
    }
}

void SourceTile::setGroupMode (bool shouldChoose, bool member)
{
    if (groupMode == shouldChoose && groupMember == member)
        return;
    groupMode = shouldChoose;
    groupMember = member;
    repaint();
}

void SourceTile::setPanAvailable (bool available)
{
    if (available == panAvailable)
        return;
    panAvailable = available;
    repaint();
}

void SourceTile::setEditable (bool shouldEdit)
{
    editable = shouldEdit;
    dragging = dragging && editable;
}

void SourceTile::mouseDown (const juce::MouseEvent& e)
{
    if (groupMode)
    {
        if (onGroupToggle)
            onGroupToggle();
        return;
    }
    if (! editable)
    {
        if (onLockedClick && (faderArea.contains (e.getPosition()) || onArea.contains (e.getPosition()) || panArea.contains (e.getPosition())))
            onLockedClick();
        return;
    }
    if (panArea.contains (e.getPosition()))
    {
        panDragging = true;
        dragStartPan = source.streamPan();
    }
    else if (onArea.contains (e.getPosition()))
    {
        if (onSendOn)
            onSendOn (! source.sendOn);
    }
    else if (faderArea.contains (e.getPosition()))
    {
        dragging = true;
        dragStartDb = source.sendLevel;
    }
}

void SourceTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging && editable && onSendLevel)
        onSendLevel (draggedDb (dragStartDb, e.getDistanceFromDragStartY(), faderArea));
    if (panDragging && editable && onSendPan)
    {
        // Drag right or up for right, left or down for left; about 1 % per pixel.
        const float moved = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY());
        onSendPan (juce::jlimit (-100.0f, 100.0f, std::round (dragStartPan + moved)));
    }
}

void SourceTile::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
    panDragging = false;
}

void SourceTile::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (editable && faderArea.contains (e.getPosition()) && onSendLevel)
        onSendLevel (0.0f);
    if (editable && panArea.contains (e.getPosition()) && onSendPan)
        onSendPan (0.0f); // centre
}

//==============================================================================
void MixTile::update (const wing::MixState& m, const wing::Target& t, bool metersFlowing)
{
    mix = m;
    target = t;
    meters = metersFlowing;
    meterL = ballistics (meterL, m.outL);
    meterR = ballistics (meterR, m.outR);
    repaint();
}

void MixTile::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().reduced (2, 0).toFloat();
    g.setColour (colours::panelRaised);
    g.fillRoundedRectangle (r, 5.0f);
    if (mix.mute)
    {
        g.setColour (colours::red);
        g.drawRoundedRectangle (r.reduced (1.0f), 5.0f, 2.0f);
    }

    auto content = r.reduced (6.0f, 4.0f).toNearestInt();
    auto scribble = content.removeFromTop (34);
    g.setColour (colours::accent);
    g.fillRoundedRectangle (scribble.toFloat(), 3.0f);
    g.setColour (colours::onAccent);
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    g.drawText (target.label().toUpperCase(), scribble.removeFromTop (14).reduced (4, 0), juce::Justification::centredLeft);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawFittedText (mix.name.isNotEmpty() ? mix.name : juce::String ("Stream"), scribble.reduced (3, 0), juce::Justification::centred, 1);
    content.removeFromTop (4);

    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    g.drawText (meters ? "BUS OUT" : "NO METERS", content.removeFromTop (16), juce::Justification::centredLeft);

    // The bus's own EQ on the console: lit when it's on; click to open it.
    eqArea = content.removeFromTop (20);
    drawButtonLight (g, eqArea, mix.eq.known ? "EQ" : "EQ ...", mix.eq.on, colours::green.darker (0.3f));
    content.removeFromTop (4);

    muteArea = content.removeFromBottom (20);
    drawButtonLight (g, muteArea, "MUTE", mix.mute, colours::red);
    content.removeFromBottom (3 + 12);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText (formatDb (mix.fader), content.removeFromBottom (16), juce::Justification::centred);
    content.removeFromBottom (2);

    auto meters2 = content.removeFromRight (15).reduced (0, 6);
    drawMeterBar (g, meters2.removeFromLeft (6).toFloat(), meterL, ! mix.mute);
    meters2.removeFromLeft (3);
    drawMeterBar (g, meters2.toFloat(), meterR, ! mix.mute);
    content.removeFromRight (2);
    faderArea = content;
    drawFader (g, content, mix.fader, colours::accent, ! mix.mute, content.getHeight() > 90);
}

void MixTile::setEditable (bool shouldEdit)
{
    editable = shouldEdit;
    dragging = dragging && editable;
}

void MixTile::mouseDown (const juce::MouseEvent& e)
{
    if (eqArea.contains (e.getPosition()))
    {
        if (onEqClick)
            onEqClick();
        return;
    }
    if (! editable)
    {
        if (onLockedClick && (faderArea.contains (e.getPosition()) || muteArea.contains (e.getPosition())))
            onLockedClick();
        return;
    }
    if (muteArea.contains (e.getPosition()))
    {
        if (onMute)
            onMute (! mix.mute);
    }
    else if (faderArea.contains (e.getPosition()))
    {
        dragging = true;
        dragStartDb = mix.fader;
    }
}

void MixTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging && editable && onFader)
        onFader (draggedDb (dragStartDb, e.getDistanceFromDragStartY(), faderArea));
}

void MixTile::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
}

void MixTile::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (editable && faderArea.contains (e.getPosition()) && onFader)
        onFader (0.0f);
}

//==============================================================================
ConsolePanel::ConsolePanel (wing::WingClient& c, juce::PropertiesFile& s) : client (c), settings (s)
{
    targetBox.setTooltip ("The WING bus (or main) that feeds the stream");
    targetBox.onChange = [this] { targetChosen(); };
    addAndMakeVisible (targetBox);

    // Sidebar, like BoxCast's: Channels (banks) or Virtual Groups, the mix target, then tiles.
    for (auto* b : { &channelsButton, &groupsButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (2002);
        addAndMakeVisible (b);
    }
    channelsButton.setConnectedEdges (juce::Button::ConnectedOnBottom);
    groupsButton.setConnectedEdges (juce::Button::ConnectedOnTop);
    channelsButton.onClick = [this] { setGroupsView (false); };
    groupsButton.onClick = [this] { setGroupsView (true); };
    mixTargetLabel.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    mixTargetLabel.setColour (juce::Label::textColourId, colours::dim);
    addAndMakeVisible (mixTargetLabel);

    // Virtual groups: tabs on the left.
    groups = settings.containsKey ("wingGroups") ? wing::ChannelGroups::fromString (settings.getValue ("wingGroups"))
                                                 : wing::ChannelGroups::defaults();
    addGroupButton.setTooltip ("Make a new group, then choose its channels");
    addGroupButton.onClick = [this] { addGroup(); };
    addChildComponent (addGroupButton);
    chooseButton.setTooltip ("Click strips to add them to this group or take them out");
    chooseButton.onClick = [this] { setChoosing (! choosing); };
    addChildComponent (chooseButton);
    groupMenuButton.onClick = [this] { showGroupMenu(); };
    addChildComponent (groupMenuButton);

    mixTile.onFader = [this] (float db) { client.setTargetFader (db); };
    mixTile.onMute = [this] (bool mute) { client.setTargetMute (mute); };
    mixTile.onLockedClick = [this] { showLockedReason(); };
    mixTile.onEqClick = [this]
    {
        eqEditor.setVisible (! eqEditor.isVisible());
        if (eqEditor.isVisible())
            eqEditor.toFront (false);
    };
    eqEditor.onBandChange = [this] (int band, wing::EqBand b) { client.setTargetEqBand (band, b); };
    eqEditor.onEqOn = [this] (bool on) { client.setTargetEqOn (on); };
    eqEditor.onClose = [this] { eqEditor.setVisible (false); };
    eqEditor.onLockedClick = [this] { showLockedReason(); };
    addChildComponent (eqEditor);

    lockedNote.setJustificationType (juce::Justification::centred);
    lockedNote.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    lockedNote.setColour (juce::Label::backgroundColourId, colours::amber);
    lockedNote.setColour (juce::Label::textColourId, colours::onAccent);
    addChildComponent (lockedNote);
    addAndMakeVisible (mixTile);
    for (int i = 0; i < wing::numSources; ++i)
    {
        auto* tile = tiles.add (new SourceTile());
        tile->onSendLevel = [this, i] (float db) { client.setSendLevel (i, db); };
        tile->onSendOn = [this, i] (bool on) { client.setSendOn (i, on); };
        tile->onSendPan = [this, i] (float pan) { client.setSendPan (i, pan); };
        tile->onLockedClick = [this] { showLockedReason(); };
        tile->onGroupToggle = [this, i]
        {
            groups.toggle (currentGroup, i);
            saveGroups();
            tiles[i]->setGroupMode (true, groups.contains (currentGroup, i));
        };
        tileContainer.addChildComponent (tile);
    }
    shown.assign ((size_t) wing::numSources, false);
    viewport.setViewedComponent (&tileContainer, false);
    viewport.setScrollBarsShown (true, true);
    addAndMakeVisible (viewport);

    client.setTarget (wing::Target::fromString (settings.getValue ("wingTarget", "bus1")));
    refreshTargets();
    currentBank = juce::jlimit (0, 3, settings.getIntValue ("wingBank", 0));
    currentGroup = settings.getIntValue ("wingGroupTab", groups.groups.empty() ? -1 : 0);
    setGroupsView (settings.getBoolValue ("wingGroupsView", false));
    startTimerHz (20);
}

ConsolePanel::~ConsolePanel()
{
    stopTimer();
}

void ConsolePanel::setLocked (bool shouldLock)
{
    locked = shouldLock;
    targetBox.setEnabled (! locked);
    if (locked)
        setChoosing (false);
    setGroupsView (groupsView); // refreshes the group buttons
    updateEditable();
}

void ConsolePanel::updateEditable()
{
    // Everything in the WING Mix can be changed while connected; only Lock mode stops it.
    const bool edit = ! locked && ! choosing && state.status == wing::ConsoleState::Status::Connected;
    for (auto* t : tiles)
        t->setEditable (edit);
    mixTile.setEditable (edit);
    eqEditor.setEditable (edit);
}

juce::String ConsolePanel::lockedReason() const
{
    using Status = wing::ConsoleState::Status;
    if (locked)
        return "Faders are locked: StreamRack is in Lock mode. Unlock with the PIN first.";
    if (state.status != Status::Connected)
        return "Faders are locked: the WING isn't answering right now (" + statusText() + ").";
    return {};
}

void ConsolePanel::showLockedReason()
{
    const auto reason = lockedReason();
    if (reason.isEmpty())
        return;
    lockedNote.setText (reason, juce::dontSendNotification);
    lockedNote.setVisible (true);
    lockedNote.toFront (false);
    lockedNoteUntil = juce::Time::getMillisecondCounter() + 5000;
}

namespace
{
    struct Bank
    {
        const char* name;
        int first, count;
    };
    const Bank banks[] = { { "Input 1-16", 0, 16 }, { "Input 17-32", 16, 16 }, { "Input 33-40", 32, 8 }, { "Aux 1-8", 40, 8 } };
} // namespace

void ConsolePanel::setGroupsView (bool showGroups)
{
    if (showGroups != groupsView)
        setChoosing (false);
    groupsView = showGroups;
    settings.setValue ("wingGroupsView", groupsView);
    channelsButton.setToggleState (! groupsView, juce::dontSendNotification);
    groupsButton.setToggleState (groupsView, juce::dontSendNotification);
    rebuildNav();
}

void ConsolePanel::rebuildNav()
{
    navTiles.clear();
    const int count = groupsView ? (int) groups.groups.size() : (int) std::size (banks);
    for (int n = 0; n < count; ++n)
    {
        auto* tile = navTiles.add (new NavTile (groupsView ? groups.groups[(size_t) n].name : juce::String (banks[n].name)));
        tile->onClick = [this, n] { selectNav (n); };
        addAndMakeVisible (tile);
    }
    selectNav (groupsView ? currentGroup : currentBank);
}

void ConsolePanel::selectNav (int index)
{
    if (groupsView)
    {
        if (! juce::isPositiveAndBelow (index, (int) groups.groups.size()))
            index = groups.groups.empty() ? -1 : 0;
        if (index != currentGroup)
            setChoosing (false);
        currentGroup = index;
        settings.setValue ("wingGroupTab", currentGroup);
    }
    else
    {
        currentBank = juce::jlimit (0, (int) std::size (banks) - 1, index);
        settings.setValue ("wingBank", currentBank);
    }
    for (int n = 0; n < navTiles.size(); ++n)
        navTiles[n]->setSelected (n == (groupsView ? currentGroup : currentBank));

    addGroupButton.setVisible (groupsView && ! locked);
    chooseButton.setVisible (groupsView && currentGroup >= 0 && ! locked);
    groupMenuButton.setVisible (groupsView && currentGroup >= 0 && ! locked);
    resized();
}

std::vector<int> ConsolePanel::sourcesOf (int navIndex) const
{
    std::vector<int> result;
    if (groupsView)
    {
        if (juce::isPositiveAndBelow (navIndex, (int) groups.groups.size()))
            result.assign (groups.groups[(size_t) navIndex].members.begin(), groups.groups[(size_t) navIndex].members.end());
    }
    else if (juce::isPositiveAndBelow (navIndex, (int) std::size (banks)))
    {
        for (int i = 0; i < banks[navIndex].count; ++i)
            result.push_back (banks[navIndex].first + i);
    }
    return result;
}

//==============================================================================
void NavTile::setLevels (std::vector<float> levelsDb)
{
    if (levels.size() != levelsDb.size())
        levels.assign (levelsDb.size(), -100.0f);
    for (size_t i = 0; i < levels.size(); ++i)
        levels[i] = levelsDb[i] > levels[i] ? levelsDb[i] : juce::jmax (levelsDb[i], levels[i] - 1.2f);
    repaint();
}

void NavTile::setSelected (bool shouldBeSelected)
{
    selected = shouldBeSelected;
    repaint();
}

void NavTile::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (selected ? colours::panelRaised.brighter (0.15f) : (highlighted ? colours::panelRaised : colours::panel));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (selected ? colours::accent : colours::outline);
    g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, selected ? 2.0f : 1.0f);

    auto content = r.reduced (8.0f, 6.0f);
    auto label = content.removeFromBottom (16.0f);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
    g.drawFittedText (getButtonText(), label.toNearestInt(), juce::Justification::centred, 1);
    content.removeFromBottom (3.0f);

    // One mini meter per channel.
    const int n = juce::jmax (1, (int) levels.size());
    const float barW = content.getWidth() / (float) n;
    for (int i = 0; i < n; ++i)
    {
        auto bar = juce::Rectangle<float> (content.getX() + barW * (float) i, content.getY(), juce::jmax (1.0f, barW - 1.5f), content.getHeight());
        g.setColour (colours::background);
        g.fillRect (bar);
        if (i >= (int) levels.size())
            continue;
        const float db = levels[(size_t) i];
        const float p = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        if (p <= 0.0f)
            continue;
        g.setColour (db > -3.0f ? colours::red : (db > -12.0f ? colours::amber : colours::green));
        g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * p));
    }
    if (levels.empty())
    {
        g.setColour (colours::dim);
        g.setFont (juce::FontOptions (10.0f));
        g.drawFittedText ("empty", content.toNearestInt(), juce::Justification::centred, 1);
    }
}

void ConsolePanel::saveGroups()
{
    settings.setValue ("wingGroups", groups.toString());
    settings.saveIfNeeded(); // straight to disk: a group someone just built shouldn't depend on a clean quit
}

void ConsolePanel::setChoosing (bool shouldChoose)
{
    choosing = shouldChoose && currentGroup >= 0 && ! locked;
    chooseButton.setButtonText (choosing ? "Done" : "Choose channels");
    chooseButton.setColour (juce::TextButton::buttonColourId, choosing ? colours::accent : colours::panelRaised);
    chooseButton.setColour (juce::TextButton::textColourOffId, choosing ? colours::onAccent : colours::text);
    for (int i = 0; i < tiles.size(); ++i)
        tiles[i]->setGroupMode (choosing, groups.contains (currentGroup, i));
    updateEditable();
    resized();
}

void ConsolePanel::addGroup()
{
    auto* window = new juce::AlertWindow ("New group", "Name the group, e.g. Band, Choir or Speakers.", juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor ("name", {});
    window->addButton ("Create", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<juce::AlertWindow> safeWindow (window);
    juce::Component::SafePointer<ConsolePanel> safeThis (this);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([safeWindow, safeThis] (int result)
    {
        if (result != 1 || safeWindow == nullptr || safeThis == nullptr)
            return;
        const auto name = wing::ChannelGroups::cleanName (safeWindow->getTextEditorContents ("name"));
        if (name.isEmpty())
            return;
        auto& self = *safeThis;
        self.groups.groups.push_back ({ name, {} });
        self.saveGroups();
        self.currentGroup = (int) self.groups.groups.size() - 1;
        self.setGroupsView (true);
        self.setChoosing (true); // go straight to picking its channels
    }), true);
}

void ConsolePanel::showGroupMenu()
{
    if (currentGroup < 0)
        return;
    juce::PopupMenu menu;
    menu.addItem (1, "Rename " + groups.groups[(size_t) currentGroup].name + "...");
    menu.addItem (2, "Delete " + groups.groups[(size_t) currentGroup].name);
    juce::Component::SafePointer<ConsolePanel> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&groupMenuButton), [safeThis] (int result)
    {
        if (safeThis == nullptr || safeThis->currentGroup < 0)
            return;
        auto& self = *safeThis;
        const int g = self.currentGroup;
        if (result == 2)
        {
            self.groups.groups.erase (self.groups.groups.begin() + g);
            self.saveGroups();
            self.currentGroup = 0;
            self.rebuildNav();
        }
        else if (result == 1)
        {
            auto* window = new juce::AlertWindow ("Rename group", {}, juce::MessageBoxIconType::NoIcon, &self);
            window->addTextEditor ("name", self.groups.groups[(size_t) g].name);
            window->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<juce::AlertWindow> safeWindow (window);
            window->enterModalState (true, juce::ModalCallbackFunction::create ([safeWindow, safeThis, g] (int r)
            {
                if (r != 1 || safeWindow == nullptr || safeThis == nullptr)
                    return;
                const auto name = wing::ChannelGroups::cleanName (safeWindow->getTextEditorContents ("name"));
                if (name.isEmpty() || ! juce::isPositiveAndBelow (g, (int) safeThis->groups.groups.size()))
                    return;
                safeThis->groups.groups[(size_t) g].name = name;
                safeThis->saveGroups();
                safeThis->currentGroup = g;
                safeThis->rebuildNav();
            }), true);
        }
    });
}

bool ConsolePanel::showsSource (int i) const
{
    if (! state.sources[(size_t) i].known)
        return false;
    if (choosing)
        return true; // every channel, so any can be added to the group
    if (! groupsView)
        return i >= banks[currentBank].first && i < banks[currentBank].first + banks[currentBank].count;
    return groups.contains (currentGroup, i);
}

void ConsolePanel::refreshTargets()
{
    juce::StringArray names;
    for (const auto& b : state.buses)
        names.add (b.name);
    for (const auto& m : state.mains)
        names.add (m.name);
    if (names == targetNames && targetBox.getNumItems() > 0)
        return;
    targetNames = names;

    targetBox.clear (juce::dontSendNotification);
    for (int b = 1; b <= wing::numBuses; ++b)
    {
        const auto& n = state.buses[(size_t) (b - 1)].name;
        targetBox.addItem ("Bus " + juce::String (b) + (n.isNotEmpty() ? ":  " + n : juce::String()), b);
    }
    for (int m = 1; m <= wing::numMains; ++m)
    {
        const auto& n = state.mains[(size_t) (m - 1)].name;
        targetBox.addItem ("Main " + juce::String (m) + (n.isNotEmpty() ? ":  " + n : juce::String()), 100 + m);
    }

    // First time on this console: pick the bus named like a stream bus.
    if (settings.getValue ("wingTarget").isEmpty())
        for (int b = 0; b < wing::numBuses; ++b)
            if (state.buses[(size_t) b].name.containsIgnoreCase ("stream"))
            {
                settings.setValue ("wingTarget", wing::Target { wing::Target::Kind::Bus, b + 1 }.toString());
                client.setTarget ({ wing::Target::Kind::Bus, b + 1 });
                break;
            }

    const auto t = wing::Target::fromString (settings.getValue ("wingTarget", "bus1"));
    targetBox.setSelectedId (t.kind == wing::Target::Kind::Bus ? t.index : 100 + t.index, juce::dontSendNotification);
}

void ConsolePanel::targetChosen()
{
    const int id = targetBox.getSelectedId();
    if (id <= 0)
        return;
    const wing::Target t { id > 100 ? wing::Target::Kind::Main : wing::Target::Kind::Bus, id > 100 ? id - 100 : id };
    settings.setValue ("wingTarget", t.toString());
    client.setTarget (t);
}

void ConsolePanel::timerCallback()
{
    state = client.getState();
    refreshTargets();

    bool changed = false;
    for (int i = 0; i < wing::numSources; ++i)
    {
        const bool show = showsSource (i);
        changed = changed || show != shown[(size_t) i];
        shown[(size_t) i] = show;
        if (show)
        {
            tiles[i]->setPanAvailable (state.target.kind == wing::Target::Kind::Bus);
            tiles[i]->update (state.sources[(size_t) i], i);
        }
    }
    if (changed || state.status != lastStatus)
    {
        resized();
        updateEditable();
    }
    lastStatus = state.status;

    if (lockedNote.isVisible() && juce::Time::getMillisecondCounter() > lockedNoteUntil)
        lockedNote.setVisible (false);

    for (int n = 0; n < navTiles.size(); ++n)
    {
        std::vector<float> levels;
        for (int source : sourcesOf (n))
            if (levels.size() < 16)
                levels.push_back (state.sources[(size_t) source].inputDb());
        navTiles[n]->setLevels (std::move (levels));
    }

    mixTile.update (state.targetMix(), state.target, state.metersFlowing);
    mixTile.setVisible (state.status == wing::ConsoleState::Status::Connected);
    eqEditor.update (state.targetMix().eq, state.target, state.targetMix().name);
    if (! mixTile.isVisible())
        eqEditor.setVisible (false);
    repaint (statusArea);
    repaint (hintArea);
}

juce::String ConsolePanel::statusText() const
{
    using Status = wing::ConsoleState::Status;
    switch (state.status)
    {
        case Status::Off:
            return "Not connected";
        case Status::Connecting:
            return "Connecting to " + state.host + "...";
        case Status::NoReply:
            return "No answer from " + state.host;
        case Status::Connected:
        {
            auto text = (state.consoleName.isNotEmpty() ? state.consoleName : juce::String ("WING")) + "  (" + state.host + ")";
            if (! state.metersFlowing)
                text << "  -  no meters yet";
            return text;
        }
    }
    return {};
}

void ConsolePanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::panel);
    g.fillRect (getLocalBounds().withBottom (statusArea.getBottom() + 6));

    using Status = wing::ConsoleState::Status;
    const auto dotColour = state.status == Status::Connected ? (state.metersFlowing ? colours::green : colours::amber)
                                                             : (state.status == Status::NoReply ? colours::red : colours::dim);
    auto s = statusArea;
    g.setColour (dotColour);
    g.fillEllipse (s.removeFromLeft (12).withSizeKeepingCentre (9, 9).toFloat());
    s.removeFromLeft (6);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
    g.drawFittedText (statusText(), s, juce::Justification::centredLeft, 1);

    if (hintArea.isEmpty())
        return;

    juce::String hint;
    if (state.status == Status::Off)
        hint = "Choose Audio > Connect to WING... to find the WING on the network. The console and this Mac need to be on the same "
               "network (the WING's Ethernet port, by cable or through a Wi-Fi router). StreamRack only changes "
               "the stream sends and the stream bus, never the house mix.";
    else if (state.status == Status::NoReply)
        hint = "Check the network cable and the WING's IP address (on the WING: Setup > Network). If macOS asked "
               "whether StreamRack may find devices on your local network, it needs Allow (System Settings > "
               "Privacy & Security > Local Network).";
    else if (state.status == Status::Connected)
    {
        const bool any = std::any_of (shown.begin(), shown.end(), [] (bool b) { return b; });
        if (! any && groupsView && currentGroup >= 0 && ! choosing)
            hint = "No channels in " + groups.groups[(size_t) currentGroup].name
                   + " yet. Click Choose channels (bottom left), then click the strips that belong in it.";
        else if (! any && groupsView)
            hint = "No groups yet. Click + New group on the left.";
        else if (! any)
            hint = "The console hasn't sent any channels for this bank yet.";
    }
    if (hint.isNotEmpty())
    {
        g.setColour (colours::dim);
        g.setFont (juce::FontOptions (11.5f));
        g.drawFittedText (hint, hintArea.reduced (8), juce::Justification::topLeft, 4);
    }
}

void ConsolePanel::resized()
{
    auto r = getLocalBounds().reduced (10, 8);

    // Header: status, then the controls (on their own row when the window is narrow).
    auto header = r.removeFromTop (28);
    const bool twoRows = getWidth() < 640;
    if (twoRows)
    {
        statusArea = header;
        r.removeFromTop (6);
        header = r.removeFromTop (28);
    }
    if (! twoRows)
    {
        header.removeFromRight (8);
        statusArea = header;
    }
    r.removeFromTop (12);

    // Sidebar down the left: view switch, mix target, then the bank or group tiles.
    navArea = r.removeFromLeft (getWidth() < 600 ? 112 : 150);
    {
        auto t = navArea;
        channelsButton.setBounds (t.removeFromTop (28));
        groupsButton.setBounds (t.removeFromTop (28));
        t.removeFromTop (10);
        mixTargetLabel.setBounds (t.removeFromTop (16));
        targetBox.setBounds (t.removeFromTop (26));
        t.removeFromTop (12);

        auto bottom = t;
        if (groupMenuButton.isVisible())
            groupMenuButton.setBounds (bottom.removeFromBottom (26));
        bottom.removeFromBottom (4);
        if (chooseButton.isVisible())
            chooseButton.setBounds (bottom.removeFromBottom (30));
        if (groupsView)
            t.setBottom (bottom.getBottom() - 6);

        for (auto* tile : navTiles)
        {
            tile->setVisible (t.getHeight() >= 52);
            tile->setBounds (t.removeFromTop (juce::jmin (64, juce::jmax (52, t.getHeight()))));
            t.removeFromTop (6);
        }
        if (addGroupButton.isVisible())
            addGroupButton.setBounds (t.removeFromTop (26));
    }
    r.removeFromLeft (8);

    const bool connected = state.status == wing::ConsoleState::Status::Connected;
    hintArea = connected ? r.removeFromBottom (0) : r.removeFromTop (90);
    if (connected && std::none_of (shown.begin(), shown.end(), [] (bool b) { return b; }))
        hintArea = r.removeFromTop (60);

    // Like a console: the channels feeding the stream in a row (scrolling sideways), the stream
    // bus as a master strip on the right.
    mixTile.setBounds (r.removeFromRight (88));
    r.removeFromRight (6);
    lockedNote.setBounds (r.withHeight (32).reduced (40, 0).withY (r.getY() + 40));
    viewport.setBounds (r);
    eqEditor.setBounds (r);
    layoutTiles();
}

void ConsolePanel::layoutTiles()
{
    const int needed = (int) std::count (shown.begin(), shown.end(), true) * SourceTile::width;
    const int height = juce::jmax (SourceTile::minHeight,
                                   viewport.getHeight() - (needed > viewport.getWidth() ? viewport.getScrollBarThickness() : 0));
    int x = 0;
    for (int i = 0; i < wing::numSources; ++i)
    {
        const bool show = showsSource (i);
        tiles[i]->setVisible (show);
        if (show)
        {
            tiles[i]->setBounds (x, 0, SourceTile::width, height);
            x += SourceTile::width;
        }
    }
    tileContainer.setSize (juce::jmax (1, x), height);
}

//==============================================================================
ConnectPanel::ConnectPanel (const juce::String& currentHost, bool connected)
{
    searchButton.onClick = [this] { search(); };
    connectButton.onClick = [this]
    {
        if (address.getText().trim().isNotEmpty() && onConnect)
            onConnect (address.getText().trim());
        close();
    };
    demoButton.setTooltip ("A pretend WING on this computer, for learning the screen away from the booth");
    demoButton.onClick = [this]
    {
        if (onDemo)
            onDemo();
        close();
    };
    disconnectButton.onClick = [this]
    {
        if (onDisconnect)
            onDisconnect();
        close();
    };
    disconnectButton.setEnabled (connected);
    diagnosticsButton.setTooltip ("Copy what the console has been answering, to send to whoever looks after StreamRack");
    diagnosticsButton.onClick = [this]
    {
        if (getDiagnostics)
        {
            juce::SystemClipboard::copyTextToClipboard (getDiagnostics());
            diagnosticsButton.setButtonText ("Copied");
        }
    };

    address.setText (currentHost == "demo" ? juce::String() : currentHost, false);
    address.setTextToShowWhenEmpty ("e.g. 192.168.1.62", colours::dim);
    address.setJustification (juce::Justification::centredLeft);
    address.onReturnKey = [this] { connectButton.triggerClick(); };

    for (auto* c : std::initializer_list<juce::Component*> { &searchButton, &connectButton, &demoButton, &disconnectButton,
                                                             &diagnosticsButton, &address })
        addAndMakeVisible (c);
    setSize (440, 250);
}

ConnectPanel::~ConnectPanel()
{
    *alive = false;
}

void ConnectPanel::close()
{
    if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
        dw->exitModalState (0);
}

void ConnectPanel::search()
{
    searchButton.setEnabled (false);
    searchMessage = "Searching...";
    found.clear();
    repaint();

    juce::Component::SafePointer<ConnectPanel> safeThis (this);
    juce::Thread::launch ([safeThis]
    {
        auto consoles = wing::WingClient::discover (1500);
        juce::MessageManager::callAsync ([safeThis, consoles]
        {
            if (safeThis == nullptr)
                return;
            auto& self = *safeThis;
            self.searchButton.setEnabled (true);
            self.searchMessage = consoles.empty() ? "No WING found. Check the cable, or type its IP address below."
                                                  : juce::String ("Found:");
            for (const auto& c : consoles)
            {
                auto* b = self.found.add (new juce::TextButton (c.name + "   " + c.ip + "   (" + c.model + ", fw " + c.firmware + ")"));
                const auto ip = c.ip;
                b->onClick = [safe = juce::Component::SafePointer<ConnectPanel> (&self), ip]
                {
                    if (safe == nullptr)
                        return;
                    if (safe->onConnect)
                        safe->onConnect (ip);
                    safe->close();
                };
                self.addAndMakeVisible (b);
            }
            self.setSize (self.getWidth(), 250 + self.found.size() * 32);
            if (auto* dw = self.findParentComponentOfClass<juce::DialogWindow>())
                dw->setSize (dw->getWidth(), dw->getHeight() + self.found.size() * 32);
            self.resized();
            self.repaint();
        });
    });
}

void ConnectPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (11.5f));
    auto r = getLocalBounds().reduced (16);
    g.drawFittedText ("StreamRack reads the channel names, sends and meters from the WING over the network "
                      "(it never changes anything on the console).",
                      r.removeFromTop (36), juce::Justification::topLeft, 2);
    r.removeFromTop (44);
    g.drawText (searchMessage, r.removeFromTop (20), juce::Justification::centredLeft);
    r.removeFromTop (found.size() * 32);
    g.drawText ("Or type the WING's IP address (WING: Setup > Network):", r.removeFromTop (22), juce::Justification::centredLeft);
}

void ConnectPanel::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (44);
    searchButton.setBounds (r.removeFromTop (32).removeFromLeft (180));
    r.removeFromTop (20 + 4);
    for (auto* b : found)
        b->setBounds (r.removeFromTop (32).reduced (0, 2));
    r.removeFromTop (22);
    auto row = r.removeFromTop (30);
    connectButton.setBounds (row.removeFromRight (90));
    row.removeFromRight (6);
    address.setBounds (row);
    auto bottom = getLocalBounds().reduced (16).removeFromBottom (30);
    demoButton.setBounds (bottom.removeFromLeft (120));
    disconnectButton.setBounds (bottom.removeFromRight (100));
    bottom.reduce (8, 0);
    diagnosticsButton.setBounds (bottom.withSizeKeepingCentre (juce::jmin (bottom.getWidth(), 150), bottom.getHeight()));
}
} // namespace sr::ui
