// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixer (docs/design/mixer.md): a channel strip for every track, in the playlist's order and colors, so folders come with
// their tracks after them, but for those in a folder folded away, here as in the playlist; after them a slim column whose "+"
// adds a track; and the master on the right, with its effects and its loudness. Every strip's fader stands level with the
// master's, whose decibels they are all read by: a line runs across to them from a fader while it is held. Selecting a channel
// outlines the ones it feeds and those that feed it, through sends, buses and sidechains: routing is set on the strips and
// shows from the selection, with no view apart (the owner, 2026-11-01, after an audit of how DAWs route: docs/design.md,
// section 8). It has no row of its own (the owner, 2026-11-01: the row took height the strips need).
//
// A song can have hundreds of channels, so only those in view have strips, and one more at either end, which the Tab key
// goes on to (scrolling it into view), as a list that shows a window of its rows: a strip is made as its channel comes into
// view and goes as it leaves, but not while it is in use (it has the keyboard focus, or the mouse is pressed on it). A screen
// reader hears the strips in view, and from the channels' view how many there are and which show.
#pragma once

#include "ChannelStrip.h"
#include "MasterStrip.h"
#include "model/project/ProjectContext.h"
#include "ui/components/KeptComponents.h"
#include "ui/components/SightWatcher.h"
#include "ui/theme/Icons.h"

#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace phazite::ui
{
class MixerView : public juce::Component,
                  public juce::DragAndDropContainer, // an effect dragged by its name in a strip, to move it
                  private juce::ChangeListener,
                  private ProjectContext::Listener,
                  private juce::Timer
{
public:
    // Shows the open project's channels, and none while no project is open.
    MixerView (CommandBridge&, ProjectContext&);
    ~MixerView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    CommandBridge& commands;
    ProjectContext& context;

    // The channels' view, which tells the mixer when it scrolls.
    struct StripsView : public juce::Viewport
    {
        std::function<void()> onScroll;
        void visibleAreaChanged (const juce::Rectangle<int>&) override
        {
            if (onScroll != nullptr)
                onScroll();
        }
    };

    // The tracks' strips side by side in a view that scrolls sideways, and the master on the right. When the mixer is
    // shorter than the strips need, the whole of it scrolls up and down.
    juce::Viewport verticalView;
    StripsView viewport;
    juce::Component content;                                       // in verticalView: viewport and master
    juce::Component stripHolder;                                   // in viewport: the tracks' strips, as wide as every channel's would be
    std::vector<TrackID> channels;                                 // those that have strips, in the song's order
    std::unordered_map<TrackID, int> channelIndex;                 // channels[i] by its ID
    KeptComponents<TrackID, ChannelStrip> strips;                  // of the channels in view (layOutStrips()), by their tracks
    std::unordered_set<TrackID> selectedChannels, relatedChannels; // as updateSelection() found them, for strips made later
    std::optional<TrackID> shownChannel;                           // whose devices the lower panel shows, likewise
    MasterStrip master;

    // A slim column after the strips, a place for another: a click adds a track.
    struct NewTrackColumn : public juce::Button
    {
        NewTrackColumn();
        void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

    private:
        TintedIcon plus { Icon::plus };
    };

    NewTrackColumn newTrackColumn;

    // The line from the thumb of a fader held to the master's scale, over everything in content; it takes no clicks.
    struct FaderLine : public juce::Component
    {
        FaderLine();
        void paint (juce::Graphics&) override;
    };

    FaderLine faderLine;
    void showFaderLine (const ChannelStrip&, std::optional<float> thumbY);

    void showProject();  // the open project's channels, or none while no project is open
    void rebuild();      // after tracks changed
    bool showChannels(); // those there are now, but the folded-away: laid out where they differ, and whether they did
    void updateSelection();
    void showSelectionOn (ChannelStrip&) const;

    int getChannelX (int index) const;            // where a channel's strip goes, in stripHolder
    void layOutStrips();                          // a strip for each channel in view, and one more at either end, where it goes
    static constexpr double makingBudgetMs = 6.0; // what part of a frame a jump makes strips for (layOutStrips())
    bool restPosted = false;                      // the strips a jump left are made a turn of the message loop later
    void showWhole (std::vector<TrackID>);        // scrolls the first of the channels' strips whole into view, unless one is

    // The tracks selected anew by anything but a press on their strips (another view, a key, a command): one of them comes
    // whole into view, as its row does in the playlist, once the mixer is in sight and has its strip (a track added is
    // selected before the song tells of it); until then they wait, each while it is selected.
    std::vector<TrackID> selectedBefore, toReveal;
    TrackID pressed {}; // whose strip was pressed since the selection told of a change last
    void revealSelected();
    SightWatcher sight { *this, [this] { revealSelected(); } }; // its tab chosen, or the panel it is in shown again

    void projectChanged() override { showProject(); }
    void songChanged (const SongChanges&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed

    void timerCallback() override // a while after devices changed
    {
        stopTimer();
        updateSelection();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerView)
};
} // namespace phazite::ui
