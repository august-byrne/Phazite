// SPDX-License-Identifier: AGPL-3.0-or-later
// The links the open project's song was shared on (services/Sharing.h; docs/design/sharing.md), the one its last mix went to
// first, as the sharing server said them last: so that the song's next mix can go to the same link. And which version of the
// song each mix there was made of, so that what a listener wrote about one leads back to it. None of it is the song's own: no
// Undo, no version and no unsaved change has to do with it. Nor does the project hold it, as whoever has a link can hear the
// song, and a project's folder is passed on: this computer keeps it, and the project an ID made at random alone, by which it is
// found again once it was moved or renamed. Message thread.
#pragma once

#include "services/SharingServer.h"

#include <juce_events/juce_events.h>

#include <vector>

namespace phazite
{
class CommandValue;
class Sharing;

class SongLinks final : public juce::ChangeBroadcaster,
                        private juce::ChangeListener
{
public:
    explicit SongLinks (Sharing&); // which outlives this
    ~SongLinks() override;

    // Where the open project is: told as one opens, as it closes (nothing then), and as it was saved. Straight from one place to
    // another it is the same project, whose first save moved it out of the folder it began in: its links go along.
    void setProjectFile (const juce::File&);

    // The links, and how many mixes one of them holds, as the server said last. A change message follows every change of these.
    const SharedLinks& getLinks() const noexcept { return links; }

    // A mix of the open project's song was sent, to a link of its own or to one that is there: what Sharing::send() told, the
    // link with that mix alone.
    void addMix (const SharedLink& sent);

    // The version of the song that a mix was made of (model/versions/VersionsModel.h), by its link and its number there, once
    // that is known (SharedVersions.h): nothing the server is told, and none of a link that isn't the song's. Nothing for a mix
    // whose version isn't known, as one that another computer sent.
    void setVersion (const juce::String& link, int mix, const juce::String& version);
    juce::String findVersion (const juce::String& link, int mix) const;

    // The file with the song's ID in the project's folder, once the song was shared: 32 lowercase hexadecimal digits.
    static juce::File getIDFile (const juce::File& projectFile);

private:
    Sharing& sharing;
    juce::File project;  // none while none is open
    juce::String songID; // none before the song is shared
    bool hasID = false;  // whether its project's folder holds that
    SharedLinks links;

    struct MixVersion
    {
        juce::String link;
        int mix = 0;
        juce::String version;
    };

    std::vector<MixVersion> versions; // the last told last

    juce::File getKeptFile() const;
    bool hasLink (const juce::String& id) const;
    void read();
    void readVersions (const CommandValue& kept);
    void dropVersions(); // of the links that went, and the oldest of too many
    void giveID();
    void changed();
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the server said how the links are

    JUCE_DECLARE_NON_COPYABLE (SongLinks)
};
} // namespace phazite
