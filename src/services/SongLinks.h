// SPDX-License-Identifier: AGPL-3.0-or-later
// The links the open project's song was shared on (services/Sharing.h; docs/design/sharing.md), the one its last mix went to
// first, as the sharing server said them last: so that the song's next mix can go to the same link. And which version of the
// song each mix there was made of, and which track each of its stems was, so that what a listener wrote about one leads back
// there. None of it is the song's own: no Undo, no version and no unsaved change has to do with it. Nor does the project hold
// it, as whoever has a link can hear the song, and a project's folder is passed on: this computer keeps it, and the project an
// ID made at random alone, by which it is found again once it was moved or renamed. Message thread.
#pragma once

#include "model/base/IDs.h"
#include "player/project/SharedSong.h"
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
    // link with that mix alone, and the stems that went with it.
    void addMix (const SharedLink& sent, const std::vector<SharedSong::Stem>& stems = {});

    // The track that a stem of a mix was, by the name it has there; or none, as for a mix that another computer sent.
    TrackID findTrack (const juce::String& link, int mix, const juce::String& stem) const;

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

    // What is known of a mix that was sent from here.
    struct Mix
    {
        juce::String link;
        int number = 0;
        juce::String version {};                // none while it isn't known
        std::vector<SharedSong::Stem> stems {}; // their names there, and the tracks they were
    };

    std::vector<Mix> mixes; // the last told last

    juce::File getKeptFile() const;
    bool hasLink (const juce::String& id) const;
    void read();
    void readMixes (const CommandValue& kept);
    const Mix* findMix (const juce::String& link, int number) const;
    Mix& tellOf (const juce::String& link, int number); // what is known of it, which goes last
    void dropMixes();                                   // of the links that went, and the oldest of too many
    void giveID();
    void changed();
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the server said how the links are

    JUCE_DECLARE_NON_COPYABLE (SongLinks)
};
} // namespace phazite
