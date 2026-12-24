// SPDX-License-Identifier: AGPL-3.0-or-later
// What a time line editor keeps of the song (docs/architecture.md, "The time line's editors paint from what they keep"): the
// tempo map and time signatures, the loop as its ruler shows it, and the song's versions it was told of and asked at, by
// which it keeps, or reads again, what it reads lazily.
#pragma once

#include "model/base/Beats.h"
#include "model/project/ProjectContext.h"
#include "model/transport/SongTempoMap.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
class KeptSong final : private ProjectContext::Listener
{
public:
    // Listens to the context from now on: made before the editor that holds it adds itself as the context's listener, it is
    // told of each change before that editor, which works out what it shows of the tempo map as it is told, from the map
    // taken here (the context tells its listeners in the order they were added, juce::ListenerList::call()). It repaints the
    // editor's ruler, which shows the bars and the loop, where they changed.
    KeptSong (ProjectContext&, juce::Component& ruler);
    ~KeptSong() override;

    // The song's tempo map and time signatures as it keeps them (model/transport/SongTempoMap.h), which the editor's ruler,
    // its grid's lines and the parts that draw its time line paint from: taken as another project opens and as the song's
    // tempo map changes (SongChanges::tempo), and again by what changes it and shows it at once (the tempo lane's own edits).
    const SongTempoMap& getTempoMap() const noexcept { return tempoMap; }
    void readTempoMap();

    // The loop as the ruler shows it (none while playback doesn't loop), the range set aside while looping is off (none where
    // that is the song's), and whether Record punches into the loop: taken as another project opens and as the song's changes
    // tell of them (SongChanges::loop), and at once by what changes them in the editor (the ruler's own drags and clicks, a
    // selected range that loops): readLoop() repaints the ruler where they changed.
    const std::optional<BeatRange>& getLoopShown() const noexcept { return shownLoop; }
    const std::optional<BeatRange>& getLoopSetAside() const noexcept { return loopSetAside; }
    bool isPunchShown() const noexcept { return shownPunch; }
    void readLoop();

    // The one rule for what an editor keeps of the song by the song's version it read it at (ProjectContext::getSongVersion()),
    // read again where it is used next once the version differs: told of changes that alter nothing of what it read, what was
    // read at or after the version the changes told before these ended at (heardBefore) holds at the version these end at
    // (now: SongChanges::version), as every change between is one of these; what was read before that is left as it is, to be
    // read again where it is used next, whether or not a change told since concerned it. So what isn't kept by this rule is
    // read again, never kept stale.
    static void keepIfReadSince (int& readAt, int heardBefore, int now) noexcept
    {
        if (readAt >= heardBefore)
            readAt = now;
    }

    // Where the content ends (TimelineEditor::getContentRange()), in beats, as it was asked last: of the whole song, so due
    // again only once the editor was told of a change of the song since it was asked, and not before it is told (a tick
    // between a change and its telling would ask what the telling may then find unchanged). contentAsked() keeps the end
    // asked, at the song's version now, and says whether it moved; keepContentAsAsked() keeps the last ask by the rule
    // above, for a change that alters nothing the content depends on.
    double getContentEnd() const noexcept { return contentEnd; }
    bool isContentDue() const noexcept { return contentVersion < versionTold; }
    bool contentAsked (double end);
    void keepContentAsAsked (int heardBefore, int now) noexcept { keepIfReadSince (contentVersion, heardBefore, now); }
    int getContentAsks() const noexcept { return contentAsks; } // how many times it was asked (for tests)

private:
    ProjectContext& context;
    juce::Component& ruler;
    SongTempoMap tempoMap;
    std::optional<BeatRange> shownLoop, loopSetAside;
    bool shownPunch = false;
    int versionTold = -1; // the song's version told last (SongChanges::version), or another project's as it opened
    double contentEnd = 0.0;
    int contentVersion = -1; // the song's version when the content's end was asked
    int contentAsks = 0;

    void projectChanged() override;
    void songChanged (const SongChanges&) override;

    JUCE_DECLARE_NON_COPYABLE (KeptSong)
};
} // namespace phazite::ui
