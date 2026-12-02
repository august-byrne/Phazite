// SPDX-License-Identifier: AGPL-3.0-or-later
// The inspector, the panel on the right (docs/design.md, section 4; roadmap step 2.5): the properties of what is
// selected, as Bitwig's, Studio Pro's, Logic Pro's and Cubase's inspectors show them, a name and a value on each row so
// that it uses its width. Notes, clips, automation points, a section, or a track (also the track of a selected device);
// with nothing selected, the song. It isn't a copy of a mixer channel: the mixer shows those. Several notes, clips or
// points show and change together, as Logic Pro's inspector edits several regions: a value shows the range of theirs
// while they differ ("64 to 100"); dragged, scrolled or stepped, each changes by as much; typed, each length, velocity,
// gain or value becomes it, and the earliest start and the lowest pitch go there, the others with them.
#pragma once

#include "model/devices/ParameterRef.h"
#include "model/project/ProjectContext.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/SightWatcher.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace phazite::ui
{
class CommandBridge;

class Inspector : public juce::Component,
                  private ProjectContext::Listener,
                  private juce::ChangeListener,
                  private DisplayTicker::Display
{
public:
    Inspector (CommandBridge&, ProjectContext&);
    ~Inspector() override;

    // What it shows: "Track", "Clip", "Clips", "Note", "Notes", "Automation", "Section" or "Song"; nothing without a
    // project. For tests.
    juce::String getShown() const;

    void paint (juce::Graphics&) override;
    void resized() override;

    // The row its title is in, across its width: the shell puts the panel's X at its right end (PanelButtons, in
    // ui/shell/PanelLayout.h), and the title leaves it that much room from its right edge (none while the inspector is in a
    // window of its own, which has no X).
    juce::Rectangle<int> getTitleRow() const;
    void setTitleRoom (int);

    // What is shown for one kind of thing: a title, then rows of a name and a value.
    struct Page;

    // What the selection points to, to show it again only when that changes.
    struct Target
    {
        enum class Kind
        {
            none,
            song,
            track,
            clips,
            notes,
            automation,
            section
        };

        Kind kind = Kind::none;
        TrackID track {};
        std::vector<ClipID> clips {};
        std::vector<NoteRef> notes {};
        ParameterRef parameter {}; // the automation points' (their indices in time order: points)
        std::vector<int> points {};
        SectionID section {};

        bool operator== (const Target&) const = default;
    };

private:
    CommandBridge& commands;
    ProjectContext& context;
    juce::Viewport view; // scrolls the page up and down when the panel is shorter than it
    std::unique_ptr<Page> page;
    Target shown;
    int titleRoom = 0;  // setTitleRoom()
    bool stale = false; // the selection or the song changed while it couldn't be seen: shown as it shows again

    // While it can't be seen (its panel hidden, or in a window of its own that is), it makes nothing: a rubber band's
    // selection made a whole page at each turn of the drag, with the panel closed too. It shows what is selected and the song
    // as they are when it is seen again (isInSight(), SightWatcher.h).
    SightWatcher sight { *this, [this] { showWhereStale(); } };

    Target getTarget() const;
    void showTarget();     // a new page if the selection points to something else, or the page of its kind takes it
    void showWhereStale(); // what changed while it couldn't be seen, once it can
    void layOutPage();

    void projectChanged() override;
    void songChanged (const SongChanges&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed
    void tick() override;                                            // the faders' and switches' values, 10 a second
};
} // namespace phazite::ui
