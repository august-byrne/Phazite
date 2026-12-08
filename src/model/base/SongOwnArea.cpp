// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongOwnArea.h"
#include "Song.h"
#include "internal/Schema.h"
#include "internal/SongOwnValue.h"
#include "internal/SongValues.h"
#include "internal/WholeState.h"

#include <cstdint>
#include <optional>
#include <utility>

namespace phazite
{
namespace
{
    // Whether two optional ends of a loop differ, exactly (GCC: no == between floating-point values).
    bool loopEndsDiffer (const std::optional<double>& a, const std::optional<double>& b)
    {
        return a.has_value() != b.has_value() || (a.has_value() && ! juce::exactlyEqual (*a, *b));
    }
} // namespace

//==============================================================================
void setSongOwn (Song& song, SongOwnValue next)
{
    song.getValues()->setOwn (song, std::move (next));
}

void setSongStanding (Song& song, SongStanding next)
{
    song.getValues()->setStanding (song, std::move (next));
}

void storeStandingOutsideHistory (Song& song, SongStanding next)
{
    song.getValues()->setStandingOutsideHistory (std::move (next));
}

void setSongOutside (Song& song, SongOutside next)
{
    song.getValues()->setOutside (std::move (next));
}

//==============================================================================
bool SongValues::setOwn (Song& song, SongOwnValue next)
{
    JUCE_ASSERT_MESSAGE_THREAD
    jassert (song.getValues() == this);

    if (next == songOwn.get())
        return false;

    if (song.isWritingOutsideHistory())
        songOwn.setOutsideHistory (std::move (next));
    else
        songOwn.set (std::move (next));

    return true;
}

bool SongValues::setStanding (Song& song, SongStanding next)
{
    JUCE_ASSERT_MESSAGE_THREAD
    jassert (song.getValues() == this);

    if (next == songStanding.get())
        return false;

    if (song.isWritingOutsideHistory())
        songStanding.setOutsideHistory (std::move (next));
    else
        songStanding.set (std::move (next));

    return true;
}

bool SongValues::setStandingOutsideHistory (SongStanding next)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (next == songStanding.get())
        return false;

    songStanding.setOutsideHistory (std::move (next));
    return true;
}

bool SongValues::setOutside (SongOutside next)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (next == songOutside.get())
        return false;

    songOutside.set (std::move (next));
    return true;
}

//==============================================================================
SongValues::SongOwnTeller::SongOwnTeller (ValueArea<SongOwnValue>& a, juce::ListenerList<SongValues::Listener>& l)
    : area (a),
      listeners (l)
{
    area.addListener (this);
}

SongValues::SongOwnTeller::~SongOwnTeller()
{
    area.removeListener (this);
}

void SongValues::SongOwnTeller::valueAreaChanged (const SongOwnValue& before, const SongOwnValue& after)
{
    SongOwnChange change;
    const auto partIf = [&change] (bool differs, SongOwnChange::Part part)
    {
        if (differs)
            change.parts = (std::uint8_t) (change.parts | part);
    };

    partIf (before.outline != after.outline, SongOwnChange::outline);
    partIf (before.notes != after.notes, SongOwnChange::notes);
    partIf (before.idNumbering != after.idNumbering, SongOwnChange::idNumbering);
    partIf (before.patternsKeepTheirSpeed != after.patternsKeepTheirSpeed, SongOwnChange::patterns);
    partIf (before.merging != after.merging, SongOwnChange::merging);

    if (change.parts != 0)
        listeners.call ([&change] (SongValues::Listener& listener) { listener.songOwnChanged (change); });
}

SongValues::SongStandingTeller::SongStandingTeller (ValueArea<SongStanding>& a, juce::ListenerList<SongValues::Listener>& l)
    : area (a),
      listeners (l)
{
    area.addListener (this);
}

SongValues::SongStandingTeller::~SongStandingTeller()
{
    area.removeListener (this);
}

void SongValues::SongStandingTeller::valueAreaChanged (const SongStanding& before, const SongStanding& after)
{
    const auto lastKey = before.lastKey != after.lastKey;
    const auto names = before.versionsBranch != after.versionsBranch || before.versionsBase != after.versionsBase;

    if (lastKey || names)
        listeners.call ([lastKey, names] (SongValues::Listener& listener) { listener.songStandingChanged (lastKey, names); });
}

SongValues::SongOutsideTeller::SongOutsideTeller (OutsideValue<SongOutside>& a, juce::ListenerList<SongValues::Listener>& l)
    : area (a),
      listeners (l)
{
    area.addListener (this);
}

SongValues::SongOutsideTeller::~SongOutsideTeller()
{
    area.removeListener (this);
}

void SongValues::SongOutsideTeller::outsideValueChanged (const SongOutside& before, const SongOutside& after)
{
    if (before == after)
        return;

    // What plays (SongPlayer.h: a plan's loop and metronome): the loop's four and the metronome.
    const auto plays = before.loop != after.loop || before.metronome != after.metronome || before.loopFollowsSong != after.loopFollowsSong
                       || loopEndsDiffer (before.loopStart, after.loopStart) || loopEndsDiffer (before.loopEnd, after.loopEnd);

    listeners.call ([plays] (SongValues::Listener& listener) { listener.songOutsideChanged (plays); });
}

template <ElementView View>
void readHeldSongOwnIn (const View& song, SongState& into)
{
    // The root's own read as the song holds it (SongOwnValue.h: readHeldSongOwn() and its two others, the one rule), and its
    // count of IDs.
    into.songOwn = readHeldSongOwn (song);
    into.songStanding = readHeldSongStanding (song);
    into.songOutside = readHeldSongOutside (song);
    into.nextID = song[schema::nextID].id();
}

template void readHeldSongOwnIn (const NodeView&, SongState&);
template void readHeldSongOwnIn (const TreeView&, SongState&);
template void readHeldSongOwnIn (const ElementTree&, SongState&);

//==============================================================================
bool holdSameSongOwn (const SongState& kept, const SongState& otherKept)
{
    return kept.songOwn == otherKept.songOwn && kept.songStanding.lastKey == otherKept.songStanding.lastKey;
}
} // namespace phazite
