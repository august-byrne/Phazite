// SPDX-License-Identifier: AGPL-3.0-or-later
#include "KeptSong.h"
#include "model/arrangement/TimelineModel.h"
#include "model/transport/RecordingModel.h"

#include <cmath>
#include <utility>

namespace phazite::ui
{
namespace
{
    bool isNear (const std::optional<BeatRange>& a, const std::optional<BeatRange>& b)
    {
        if (! a.has_value() || ! b.has_value())
            return a.has_value() == b.has_value();

        return std::abs ((a->getStart() - b->getStart()).inBeats()) < 1.0e-6 && std::abs ((a->getEnd() - b->getEnd()).inBeats()) < 1.0e-6;
    }
} // namespace

KeptSong::KeptSong (ProjectContext& projectContext, juce::Component& editorsRuler)
    : context (projectContext),
      ruler (editorsRuler),
      versionTold (projectContext.getSongVersion()) // the song as it is, the editor's timer's to ask of (it is told of changes after)
{
    context.addListener (this);
    readTempoMap();
}

KeptSong::~KeptSong()
{
    context.removeListener (this);
}

void KeptSong::readTempoMap()
{
    auto now = getSongTempoMap (context);
    const auto changed = ! (now == tempoMap);
    tempoMap = std::move (now);

    if (changed)
        ruler.repaint();
}

void KeptSong::readLoop()
{
    const auto loop = getLoop (context), aside = phazite::getLoopSetAside (context);
    const auto punch = context.hasProject() && isPunchOn (context) && canPunch (context);
    const auto changed = ! isNear (loop, shownLoop) || ! isNear (aside, loopSetAside) || punch != shownPunch;
    shownLoop = loop;
    loopSetAside = aside;
    shownPunch = punch;

    if (changed)
        ruler.repaint();
}

bool KeptSong::contentAsked (double end)
{
    contentVersion = context.getSongVersion();
    ++contentAsks;
    return std::abs (end - std::exchange (contentEnd, end)) > 1.0e-6;
}

void KeptSong::projectChanged()
{
    versionTold = context.getSongVersion();
    readTempoMap();
    readLoop();
}

void KeptSong::songChanged (const SongChanges& changes)
{
    versionTold = changes.version;

    if (changes.tempo)
        readTempoMap();

    if (changes.loop)
        readLoop();
}
} // namespace phazite::ui
