// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SharedVersions.h"

#include "model/versions/VersionsModel.h"
#include "player/transport/PlaybackModel.h"
#include "player/transport/RecordingModel.h"
#include "services/SharingServer.h"
#include "services/SongLinks.h"

#include <PhaziteText/services.h>

#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services::sharedVersions;

SharedVersions::SharedVersions (ProjectContext& c, SongLinks& l)
    : context (c),
      links (l)
{
    context.addListener (this);
}

SharedVersions::~SharedVersions()
{
    context.removeListener (this);
}

//==============================================================================
bool SharedVersions::canTake() const
{
    if (! keepsVersions (context))
        return false;

    // While one is being saved, more can't be known yet: the mix's may be had once that is over (findVersion()). So it is while
    // they are still being read, when no change is known of.
    return isSavingVersion (context) || ! mayHaveChangesSinceLastVersion (context) || (canSaveVersion (context) && ! isMerging (context));
}

void SharedVersions::take (const juce::String& mix, std::function<void (bool go)> then)
{
    context.withPluginStates (
        [weak = juce::WeakReference<SharedVersions> (this), mix, then = std::move (then)] (bool go)
        {
            auto* self = weak.get();

            if (self == nullptr)
                return;

            if (go)
                self->takeSong (mix);

            then (go);
        });
}

void SharedVersions::takeSong (const juce::String& mix)
{
    last = nullptr;

    // The song as it is now, not a version open in its place (A/B, pressed in a plug-in's window meanwhile). Where that can't go
    // back to it, the mix isn't of the song as it is, and of a song that records there will be none.
    if (! backToNow (context) || isRecording (context))
        return;

    // The sound is made of a song that has stopped (player/project/Export.h), with the automation in it that it was writing as
    // it played: so is the version.
    stopPlayback (context);
    last = std::make_shared<Mix> (Mix { .name = mix, .project = context.getProjectNumber(), .song = context.getSongVersion() });
    findVersion (last);
}

void SharedVersions::sent (const SharedLink& link)
{
    const auto mix = std::exchange (last, nullptr);

    if (mix == nullptr || link.mixes.empty())
        return;

    mix->link = link.id;
    mix->number = link.mixes.front().number;
    tell (*mix);
}

//==============================================================================
void SharedVersions::findVersion (const std::shared_ptr<Mix>& mix)
{
    if (! keepsVersions (context))
        return;

    // Which it is, or whether it has changes, is known only once that is over.
    if (isReadingVersions (context) || isSavingVersion (context))
    {
        waiting.push_back (mix);
        return;
    }

    if (mayHaveChangesSinceLastVersion (context))
    {
        saveVersion (mix);
        return;
    }

    mix->version = getBase();
    tell (*mix);
}

void SharedVersions::saveVersion (const std::shared_ptr<Mix>& mix)
{
    // It would be the merge's, which the user saves once the song is as they want it.
    if (isMerging (context))
        return;

    saveVersionWith (context, mix->name, words::saved, {},
                     [weak = juce::WeakReference<SharedVersions> (this), mix, before = getBase()] (const juce::Result& result)
                     {
                         auto* self = weak.get();

                         if (self == nullptr || mix->project != self->context.getProjectNumber())
                             return;

                         const auto foundNothing = result.failed() && didLastSaveFindNothing (self->context);
                         const auto now = self->getBase();

                         // Where nothing had changed after all, the one it was; and the song grows from one that was saved, unless
                         // its project was saved elsewhere meanwhile.
                         if (foundNothing || (result.wasOk() && now != before))
                             mix->version = now;

                         self->tell (*mix);
                     });
}

void SharedVersions::tell (const Mix& mix)
{
    if (mix.number > 0 && mix.version.isNotEmpty())
        links.setVersion (mix.link, mix.number, mix.version);
}

juce::String SharedVersions::getBase() const
{
    const auto base = getBaseVersion (context);
    return base.has_value() ? base->id : juce::String();
}

//==============================================================================
void SharedVersions::projectChanged()
{
    last = nullptr;
    waiting.clear();
}

void SharedVersions::versionsChanged()
{
    // Not before what is told of has ended: whoever saved a version is still to hear of it.
    if (! waiting.empty())
        triggerAsyncUpdate();
}

void SharedVersions::handleAsyncUpdate()
{
    // A song that has changed since is no longer the one that was shared, which no version holds then.
    for (const auto& mix : std::exchange (waiting, {}))
        if (mix->song == context.getSongVersion())
            findVersion (mix);
}
} // namespace phazite
