// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SongLinks.h"

#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "services/SecretStore.h"
#include "services/Sharing.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace phazite
{
namespace
{
    // The most links kept for a song, and the most that is read of the file that keeps them.
    constexpr size_t maxLinks = 10;
    constexpr juce::int64 maxFileBytes = 1024 * 1024;

    // A song's ID, or nothing where its project has none: a project from someone else may hold anything there, and an ID names
    // a file here.
    juce::String readID (const juce::File& file)
    {
        const auto text = file.getSize() == 32 ? file.loadFileAsString() : juce::String();
        return text.length() == 32 && text.containsOnly ("0123456789abcdef") ? text : juce::String();
    }

    // Whether a path that a song's file here holds is this one's, compared as juce::File compares two: no juce::File is made of
    // it, as a damaged file may hold anything there.
    bool isPathOf (const juce::File& file, const juce::String& path)
    {
        const auto own = file.getFullPathName();
        return juce::File::areFileNamesCaseSensitive() ? path == own : path.equalsIgnoreCase (own);
    }
} // namespace

SongLinks::SongLinks (Sharing& s)
    : sharing (s)
{
    sharing.addChangeListener (this);
}

SongLinks::~SongLinks()
{
    sharing.removeChangeListener (this);
}

juce::File SongLinks::getIDFile (const juce::File& projectFile)
{
    return projectFile.getSiblingFile ("Renders").getChildFile ("Shared song.id"); // not user text: a folder's and a file's name
}

juce::File SongLinks::getKeptFile() const
{
    return sharing.getLinksFolder().getChildFile (songID + ".json"); // not user text: a file's name
}

//==============================================================================
void SongLinks::setProjectFile (const juce::File& file)
{
    if (file == project)
        return;

    const auto before = std::exchange (project, file);

    if (before != juce::File() && project != juce::File())
    {
        if (songID.isEmpty())
            return;

        // The folder it began in keeps no ID, which would make that look like a project worth opening again after a crash
        // (model/project/UnsavedProjects.h).
        giveID();

        if (const auto left = getIDFile (before); left != getIDFile (project))
            left.deleteFile();

        changed();
        return;
    }

    links = {};
    songID = project != juce::File() ? readID (getIDFile (project)) : juce::String();
    hasID = songID.isNotEmpty();

    if (hasID)
        read();

    sendChangeMessage();
}

void SongLinks::read()
{
    const auto file = getKeptFile();
    juce::MemoryBlock bytes;

    // Shared on another computer, or copied from a project that was: known to be this one's from now on, so that a copy of it
    // has an ID of its own.
    if (! file.existsAsFile())
    {
        changed();
        return;
    }

    if (file.getSize() > maxFileBytes || ! file.loadFileAsData (bytes))
        return;

    const std::string_view json { static_cast<const char*> (bytes.getData()), bytes.getSize() };
    auto kept = SharingServer::readLinks (json, sharing.getServer());

    if (! kept.has_value())
        return;

    links = *std::move (kept);
    const auto record = readJson (json).value;
    const auto* place = record.has_value() ? record->find ("project") : nullptr; // not user text: changed()'s name

    if (place != nullptr && isPathOf (project, place->asText().value_or (juce::String())))
        return;

    // It was moved or renamed, or it is a copy, and has an ID of its own from now on, so that where a copy's next mix goes says
    // nothing of where the other's does. Which of them it is isn't looked into: the other place may be on a network that isn't
    // there now, which can hold up whoever asks for a minute.
    songID = {};
    giveID();
    changed();
}

// The song's ID, a new one where it has none, in the project's folder: a new project's folder that went as it closed isn't made
// again.
void SongLinks::giveID()
{
    if (songID.isEmpty())
        songID = juce::Uuid().toString();

    const auto file = getIDFile (project);
    hasID = readID (file) == songID
            || (project.getParentDirectory().isDirectory() && file.getParentDirectory().createDirectory().wasOk()
                && writeWholeFile (file, songID.toRawUTF8(), songID.getNumBytesAsUTF8()));
}

//==============================================================================
void SongLinks::addMix (const SharedLink& sent)
{
    if (project == juce::File())
        return;

    if (const auto& said = sharing.getLinks(); said.has_value())
        links.mostMixes = said->mostMixes;

    links.addMix (sent);

    if (links.links.size() > maxLinks)
        links.links.resize (maxLinks);

    giveID();
    changed();
}

void SongLinks::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const auto& said = sharing.getLinks();

    // Not what it said before a mix was sent, or before it had trouble.
    if (! said.has_value() || sharing.isAsking() || sharing.getLinksProblem().isNotEmpty())
        return;

    auto now = links;
    now.mostMixes = said->mostMixes;

    // One that it doesn't have any more stays as it was: it ended, or it is under another key.
    for (auto& link : now.links)
        if (const auto found = std::ranges::find (said->links, link.id, &SharedLink::id); found != said->links.end())
            link = *found;

    if (now == links)
        return;

    links = std::move (now);
    changed();
}

void SongLinks::changed()
{
    const auto file = getKeptFile();
    auto kept = SharingServer::writeLinks (links);
    kept.set ("project", project.getFullPathName()); // not user text: a name in the file

    // Nobody else on this computer reads them. What can't be written is known until the project closes, as is what the project
    // couldn't be given an ID for: nothing would find it again.
    if (hasID && makePrivateFolder (file.getParentDirectory()))
    {
        const auto json = writeJson (kept);
        writeWholeFile (file, json.data(), json.size());
    }

    sendChangeMessage();
}
} // namespace phazite
