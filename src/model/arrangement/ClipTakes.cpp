// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ClipTakes.h"
#include "internal/AudioClips.h"
#include "internal/ClipTakes.h"
#include "internal/Clips.h"
#include "model/commands/internal/Undo.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-transport.h>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::transport;

namespace
{
    // The selected audio clips with takes.
    std::vector<ClipID> getClipsWithTakes (const Selection& selection)
    {
        std::vector<ClipID> clips;

        if (auto* song = selection.getSong())
            for (const auto clip : getSelectedClips (selection))
                if (getClipTakeCount (*song, clip) > 1)
                    clips.push_back (clip);

        return clips;
    }
} // namespace

bool canStepTakes (const Selection& selection)
{
    return ! getClipsWithTakes (selection).empty();
}

void stepTakes (const Selection& selection, int direction)
{
    // The takes lie one after another in the clip's file, each as long as the range they were recorded round.
    if (auto* song = selection.getSong())
        for (const auto clip : getClipsWithTakes (selection))
            playTake (*song, clip, juce::jlimit (1, getClipTakeCount (*song, clip), getClipTake (*song, clip) + direction));
}

ClipTakes getClipTakes (const ProjectContext& context, ClipID id)
{
    auto* song = findSong (context);

    if (song == nullptr || getClipTakeCount (*song, id) < 2)
        return {};

    return { getClipTakeCount (*song, id), getClipTake (*song, id) };
}

void setClipTake (ProjectContext& context, ClipID id, int take)
{
    auto* song = findSong (context);
    const auto takes = getClipTakes (context, id);

    if (song == nullptr || takes.count < 2 || take < 1 || take > takes.count || take == takes.playing)
        return;

    const UndoStep step (*song, words::steps::chooseTake);
    playTake (*song, id, take);
}
} // namespace phazite
