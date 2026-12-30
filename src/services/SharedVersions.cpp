// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SharedVersions.h"

#include "model/versions/VersionsModel.h"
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
void SharedVersions::take (const juce::String& mix, std::function<void (bool go)> then)
{
    context.withPluginStates (
        [weak = juce::WeakReference<SharedVersions> (this), mix, then = std::move (then)] (bool go)
        {
            auto* self = weak.get();

            if (self == nullptr)
                return;

            if (go)
            {
                // The song as it is now, not a version open in its place (A/B, pressed in a plug-in's window).
                backToNow (self->context);
                self->last = std::make_shared<Mix> (
                    Mix { .name = mix, .project = self->context.getProjectNumber(), .song = self->context.getSongVersion() });
                self->findVersion (self->last);
            }

            then (go);
        });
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

    const juce::String note (words::saved);
    saveVersionWith (context, mix->name, note, {},
                     [weak = juce::WeakReference<SharedVersions> (this), mix, note, before = getBase()] (const juce::Result& result)
                     {
                         auto* self = weak.get();

                         if (self == nullptr || mix->project != self->context.getProjectNumber())
                             return;

                         const auto foundNothing = result.failed() && didLastSaveFindNothing (self->context);
                         const auto now = self->getBase();

                         // What wasn't saved goes back to where the user types the next one's name and note, which it never was.
                         if (result.failed() && getVersionDraftName (self->context) == mix->name.trim()
                             && getVersionDraftNote (self->context) == note)
                             setVersionDraft (self->context, {}, {});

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
