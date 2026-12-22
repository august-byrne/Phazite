// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixerView.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/MixerModel.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;
namespace menuWords = ::phazite::text::ui::input;

namespace
{
    constexpr int newTrackColumnWidth = 32; // its plate and half the gap between two strips at either side
} // namespace

MixerView::NewTrackColumn::NewTrackColumn()
    : juce::Button (words::mixerView::newTrack)
{
    setTitle (words::mixerView::newTrack);
    setButtonIntent (*this, ButtonIntent::add);
}

void MixerView::NewTrackColumn::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    // A slot (ui/theme/Materials.h), as the playlist's row that adds a track is: a place for a strip to be.
    const auto& p = getPalette (*this);
    const auto area = getLocalBounds().reduced (strip::plateInset, 0).toFloat();
    const auto ink = highlighted || down ? p.text : p.textMuted;
    drawSlot (g, getLook (*this), p,
              { .state = { .enabled = isEnabled(), .over = highlighted, .down = down, .focused = isDrawnFocused (*this) },
                .shape = MaterialShape::rounded (area.reduced (0.5f), getNestedCorner (getLook (*this), (float) strip::plateInset)),
                .bounds = getLocalBounds().toFloat(),
                .edge = ink,
                .origin = getWindowOrigin (*this) });
    plus.draw (g, area.withSizeKeepingCentre (16.0f, 16.0f), ink);
}

MixerView::FaderLine::FaderLine()
{
    setInterceptsMouseClicks (false, false);
    setAccessible (false);
}

void MixerView::FaderLine::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).textBright);
}

//==============================================================================
MixerView::MixerView (CommandBridge& bridge, ProjectContext& projectContext)
    : commands (bridge),
      context (projectContext),
      master (bridge, projectContext)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::mixerView::mixer);
    setWantsKeyboardFocus (true); // F9 gives it the keys (and a screen reader its name), and Tab goes on into its strips
    setComponentID ("mixer");     // what lessons point at (Lessons::Step::target)
    setDescription (words::mixerView::description);

    viewport.setTitle (words::mixerView::channels); // what screen readers say as the keys go to them, to scroll them
    viewport.onScroll = [this] { layOutStrips(); };
    verticalView.setTitle (words::mixerView::channelsAndMaster);
    viewport.setViewedComponent (&stripHolder, false);
    viewport.setScrollBarsShown (false, true);
    verticalView.setViewedComponent (&content, false);
    verticalView.setScrollBarsShown (true, false);
    content.addAndMakeVisible (viewport);
    content.addAndMakeVisible (master);
    content.addChildComponent (faderLine);
    newTrackColumn.onClick = [this] { addTrackAtEnd (context, false); }; // where the column stands
    newTrackColumn.setEnabled (false);
    stripHolder.addAndMakeVisible (newTrackColumn);
    addAndMakeVisible (verticalView);

    context.getSongSelection().addChangeListener (this);
    context.addListener (this);
    showProject();
}

MixerView::~MixerView()
{
    context.removeListener (this);
    context.getSongSelection().removeChangeListener (this);
    strips.clear(); // before stripHolder, which holds them
}

void MixerView::showProject()
{
    // The strips of another project's channels go, even those with the same IDs, and its channels are laid out anew.
    strips.clear();
    channels.clear();
    selectedBefore.clear();
    toReveal.clear();
    pressed = {};
    faderLine.setVisible (false);
    newTrackColumn.setEnabled (context.hasProject());
    newTrackColumn.setTooltip (words::mixerView::newTrackTooltip);
    rebuild();
    repaint(); // the hint while there are no tracks, or none
}

void MixerView::songChanged (const SongChanges& changes)
{
    if (changes.tracks)
        rebuild();
    else if (changes.view)
        showChannels(); // a folder folded or unfolded, here or in the playlist: a row's height dragged changes nothing here

    if (! changes.tracks && changes.devices && ! isTimerRunning())
        startTimer (250); // sends added or removed change what is related; a fader's drag changes devices many times a second

    // The track the lower panel shows may be another with the selection as it was (a selected clip or device moved to another
    // track, the clip editor's clip moved): its strip is the one lit as shown.
    if (! changes.tracks && (changes.clips || changes.devices) && getShownChannel (context) != shownChannel)
        updateSelection();
}

void MixerView::rebuild()
{
    // The same channels in the same places (a track renamed, recoloured or muted, which its own strip shows) lay out nothing
    // again; what is related to the selection can still differ (a folder made a bus).
    if (! showChannels())
        updateSelection();
}

bool MixerView::showChannels()
{
    // The tracks in the playlist's order, but for those in a folder folded away.
    const auto shownInPlaylist = getPlaylistRows (context);
    std::unordered_set<TrackID> unfolded;

    for (const auto& row : shownInPlaylist)
        unfolded.insert (row.id);

    auto now = getMixerChannels (context);
    std::erase_if (now, [&unfolded] (TrackID track) { return ! unfolded.contains (track); });

    if (now == channels)
        return false;

    const auto wasEmpty = channels.empty();
    channels = std::move (now);
    channelIndex.clear();

    for (int i = 0; i < (int) channels.size(); ++i)
        channelIndex[channels[(size_t) i]] = i;

    // The strips of channels that are still there are kept, where their channels are now (layOutStrips()); those of deleted
    // ones go.
    strips.dropIf ([this] (TrackID track, const ChannelStrip&) { return ! channelIndex.contains (track); });
    updateSelection();
    resized();

    if (channels.empty() != wasEmpty)
        repaint(); // the hint while there are no tracks

    return true;
}

void MixerView::updateSelection()
{
    const auto& selection = context.getSongSelection();
    const auto selected = selection.getTracks();
    selectedChannels.clear();
    relatedChannels.clear();
    shownChannel = getShownChannel (context);

    // What links two channels: the sound of one reaching the other (a send, a bus), or a sidechain of one listening to the
    // other, either way round, so that a kick shows the bass that ducks under it. Every channel's, for the strips made as they
    // come into view.
    if (! selected.empty())
    {
        const auto connections = getConnections (context);
        const auto linked = [this, &connections] (TrackID a, TrackID b)
        {
            const auto listens = [a, b] (const Connection& c)
            { return c.kind == Connection::Kind::sidechain && ((c.from == a && c.to == b) || (c.from == b && c.to == a)); };

            return feeds (context, a, b) || feeds (context, b, a) || std::any_of (connections.begin(), connections.end(), listens);
        };

        for (const auto id : channels)
        {
            if (selection.isSelected (id))
                selectedChannels.insert (id);
            else if (std::any_of (selected.begin(), selected.end(), [&linked, id] (TrackID s) { return linked (s, id); }))
                relatedChannels.insert (id);
        }
    }

    for (auto [track, strip] : strips)
        showSelectionOn (strip);

    master.setSelected (selection.isSelected (getMasterTrack (context)));
    master.setShownBelow (shownChannel.has_value() && ! shownChannel->isValid()); // the master's channel is an empty ID
}

void MixerView::showSelectionOn (ChannelStrip& strip) const
{
    strip.setSelected (selectedChannels.contains (strip.getTrack()));
    strip.setShownBelow (shownChannel.has_value() && shownChannel->isValid() && *shownChannel == strip.getTrack());
    strip.setRelated (relatedChannels.contains (strip.getTrack()));
}

int MixerView::getChannelX (int index) const
{
    return index * ChannelStrip::width;
}

void MixerView::layOutStrips()
{
    // The channels in view, and one more at either end, which the Tab key goes on to.
    const auto view = viewport.getViewArea();
    auto first = -1, last = -1;

    for (int i = 0; i < (int) channels.size(); ++i)
    {
        if (const auto x = getChannelX (i); x + ChannelStrip::width > view.getX() && x < view.getRight())
        {
            first = first < 0 ? i : first;
            last = i;
        }
    }

    if (first >= 0)
    {
        first = std::max (0, first - 1);
        last = std::min ((int) channels.size() - 1, last + 1);
    }

    // A jump (a scroll bar's thumb dragged far) makes and deletes at most what part of a frame can bear, the rest a turn of the
    // message loop later, and so on, so that it never stalls a frame; two strips at least each time, as a step of a scroll
    // brings into view and takes out of it.
    // Deleting a strip takes about as long as making one, so both count against the budget, the drops first.
    MakingBudget budget (makingBudgetMs, 2);

    // The strips of channels that left go, but not while they are in use: one with the keyboard focus (a value being typed),
    // or the mouse pressed on it (a fader dragged while the mixer scrolls). Out of view, one left for later shows nothing.
    const auto inRange = [first, last] (int index) { return index >= first && index <= last; };
    strips.dropUnwanted ([&] (TrackID track) { return inRange (channelIndex.at (track)); }, [&] (TrackID, const ChannelStrip& strip)
                         { return strip.hasKeyboardFocus (true) || strip.isMouseButtonDown (true) || ! budget.allowsOneMore(); });

    // A strip made as its channel comes into view shows it as it is, and nothing of another.
    for (auto i = first; i >= 0 && i <= last; ++i)
    {
        const auto id = channels[(size_t) i];
        strips.keepOrMake (id, budget,
                           [&]
                           {
                               auto strip = std::make_unique<ChannelStrip> (commands, context, id);
                               strip->onFocusedByKeys = [this, id] { showWhole ({ id }); };
                               strip->onPressed = [this, id] { pressed = id; };
                               strip->onFaderHeld = [this, held = strip.get()] (std::optional<float> thumbY)
                               { showFaderLine (*held, thumbY); };
                               showSelectionOn (*strip);
                               stripHolder.addAndMakeVisible (*strip);
                               return strip;
                           });
    }

    if (budget.leftSome() && ! std::exchange (restPosted, true))
    {
        juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<MixerView> (this)]
            {
                if (safe != nullptr)
                {
                    safe->restPosted = false;
                    safe->layOutStrips();
                }
            });
    }

    const auto height = stripHolder.getHeight();

    for (auto [track, strip] : strips)
        strip.setBounds (getChannelX (channelIndex.at (track)), 0, ChannelStrip::width, height);

    // What a screen reader hears of the channels' view: how many there are, and which have strips.
    const auto shown = channels.empty() ? juce::String (words::mixerView::noChannels)
                                        : juce::String (words::mixerView::channelsShown (first + 1, last + 1, channels.size()));

    if (viewport.getDescription() != shown)
        viewport.setDescription (shown);
}

void MixerView::showFaderLine (const ChannelStrip& strip, std::optional<float> thumbY)
{
    faderLine.setVisible (thumbY.has_value());

    if (! thumbY.has_value())
        return;

    // From the strip's right edge to where the master's numbers begin, on the thumb's row of pixels: level with it there, as
    // every fader stands as the master's does (StripParts.h: StripLayout).
    const auto from =
        content.getLocalPoint (&strip, juce::Point<int> (strip.getWidth() - strip::plateInset, juce::roundToInt (std::floor (*thumbY))));
    faderLine.setBounds (from.x, from.y, std::max (0, master.getX() + master.getScaleX() - from.x), 1);
    faderLine.toFront (false);
}

void MixerView::showWhole (std::vector<TrackID> tracks)
{
    // After what this is called in the middle of: the focus moving, so that no strip goes meanwhile, or the mixer's tab chosen,
    // so that it is laid out.
    juce::MessageManager::callAsync (
        [safe = juce::Component::SafePointer<MixerView> (this), tracks = std::move (tracks)]
        {
            if (safe == nullptr)
                return;

            const auto view = safe->viewport.getViewArea();
            std::optional<int> first; // where the first one's strip is, along the strips

            for (const auto track : tracks)
            {
                const auto found = safe->channelIndex.find (track);

                if (found == safe->channelIndex.end())
                    continue;

                const auto x = safe->getChannelX (found->second);

                if (x >= view.getX() && x + ChannelStrip::width <= view.getRight())
                    return;

                first = std::min (first.value_or (x), x);
            }

            if (first.has_value())
                safe->viewport.setViewPosition (*first < view.getX() ? *first : *first + ChannelStrip::width - view.getWidth(),
                                                view.getY());
        });
}

void MixerView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    updateSelection();
    const auto selected = context.getSongSelection().getTracks();
    const auto pressedHere = std::exchange (pressed, {});
    const auto isAmong = [] (const std::vector<TrackID>& tracks, TrackID track)
    { return std::find (tracks.begin(), tracks.end(), track) != tracks.end(); };
    std::erase_if (toReveal, [&] (TrackID track) { return ! isAmong (selected, track); });

    for (const auto track : selected)
        if (track != pressedHere && ! isAmong (selectedBefore, track) && ! isAmong (toReveal, track))
            toReveal.push_back (track);

    selectedBefore = selected;
    revealSelected();
}

void MixerView::revealSelected()
{
    const auto hasStrip = [this] (TrackID track) { return channelIndex.contains (track); };

    if (isInSight (*this) && std::any_of (toReveal.begin(), toReveal.end(), hasStrip))
        showWhole (std::exchange (toReveal, {}));
}

void MixerView::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.background);

    if (channels.empty() && context.hasProject())
    {
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::body));
        const auto where = menuWords::menuPath (menuWords::menus::add, getCommandName (commands, "track.add"));
        g.drawText (words::mixerView::noTracksYet (where), verticalView.getBounds().withTrimmedRight (MasterStrip::width),
                    juce::Justification::centred);
    }
}

void MixerView::resized()
{
    const auto area = getLocalBounds();

    // At least as tall as the strips need to be; a shorter mixer scrolls up and down.
    verticalView.setBounds (area);
    const auto minimum = std::max (ChannelStrip::getMinimumHeight() + viewport.getScrollBarThickness(), MasterStrip::getMinimumHeight());
    const auto scrolls = area.getHeight() < minimum;
    content.setSize (area.getWidth() - (scrolls ? verticalView.getScrollBarThickness() : 0), std::max (area.getHeight(), minimum));

    auto inside = content.getLocalBounds();
    const auto height = inside.getHeight() - viewport.getScrollBarThickness();

    // The master as tall as the strips, so that its fader stands level with theirs.
    master.setBounds (inside.removeFromRight (MasterStrip::width).withHeight (height));
    viewport.setBounds (inside);

    // The strips fill the height, leaving room for the scroll bar along the bottom, and after them stands the column that adds a
    // track.
    const auto stripsWidth = getChannelX ((int) channels.size());
    stripHolder.setSize (stripsWidth + newTrackColumnWidth, height);
    layOutStrips();
    newTrackColumn.setBounds (stripsWidth, 0, newTrackColumnWidth, height);
    revealSelected(); // a track added has its strip now
}
} // namespace phazite::ui
