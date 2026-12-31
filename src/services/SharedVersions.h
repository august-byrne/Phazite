// SPDX-License-Identifier: AGPL-3.0-or-later
// Which version of the song each mix sent to a share link is, so that what a listener wrote about it can bring back the song as
// they heard it (docs/design/sharing.md). It is taken as Share is clicked, with the plug-ins' own settings and the automation a
// song that plays was writing: the version the song is, where nothing changed since, or else one saved for the mix and named as
// that is, which leaves alone what the user typed for a version of their own. The sound is made of the song in the same turn, so
// that the two are one, whatever is changed while it is made and sent. Where the song keeps no versions, or can't have one saved
// just then, it is shared all the same, and nothing leads back to it. The song's links keep which it was (SongLinks.h), on this
// computer alone, once the mix is on its link and the version is written, whichever comes last. Message thread.
#pragma once

#include "model/project/ProjectContext.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
struct SharedLink;
class SongLinks;

class SharedVersions final : private ProjectContext::Listener,
                             private juce::AsyncUpdater
{
public:
    SharedVersions (ProjectContext&, SongLinks&); // which outlive this
    ~SharedVersions() override;

    // Whether the project would keep the version of the song that a mix is, were it shared now: it keeps versions, and the song
    // is one, or can be saved as one. Not while a merge waits for its own, say, or its branch has newer versions than the one
    // the song grew from.
    bool canTake() const;

    // The open project's song becomes a mix of this name: takes its version, once the plug-ins that said they changed have given
    // their settings (ProjectContext::withPluginStates()), which is at once where none did, and in the same call runs
    // then (true), which makes the sound. The song stops playing for that, as it does for an export. Or then (false), with
    // nothing taken, where that wait was cancelled or another project opened.
    void take (const juce::String& mix, std::function<void (bool go)> then);

    // The mix taken last is on its link, of which the song's links know: what Sharing::send() told, the link with that mix alone.
    // One that never gets there needs no word.
    void sent (const SharedLink&);

private:
    struct Mix
    {
        juce::String name {};
        int project = 0, song = 0; // whose it is, and the song as it was taken, by the context's numbers for them
        juce::String link {};      // where it is, and its number there: none before it is
        int number = 0;
        juce::String version {}; // none before that is known
    };

    ProjectContext& context;
    SongLinks& links;
    std::shared_ptr<Mix> last;                 // the one taken last, until it is on its link
    std::vector<std::shared_ptr<Mix>> waiting; // for the song's history to have read, or saved, a version

    void takeSong (const juce::String& mix);
    void findVersion (const std::shared_ptr<Mix>&);
    void saveVersion (const std::shared_ptr<Mix>&);
    void tell (const Mix&);
    juce::String getBase() const; // the version the song grew from, or nothing
    void projectChanged() override;
    void versionsChanged() override;
    void handleAsyncUpdate() override;

    JUCE_DECLARE_WEAK_REFERENCEABLE (SharedVersions)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SharedVersions)
};
} // namespace phazite
