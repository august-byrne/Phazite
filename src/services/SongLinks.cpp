// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SongLinks.h"

#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "services/SecretStore.h"
#include "services/Sharing.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <string_view>
#include <utility>

namespace phazite
{
namespace
{
    // The most links kept for a song, and of how many mixes there the version; and the most that is read of the file that keeps
    // them.
    constexpr size_t maxLinks = 10, maxVersions = 200;
    constexpr juce::int64 maxFileBytes = 1024 * 1024;

    // Whether a text is the ID of a song here, or of a version of one (model/base/internal/Schema.h: versionsBaseDigits), by how
    // many hexadecimal digits it has.
    constexpr int songDigits = 32, versionDigits = 64;

    bool isID (const juce::String& text, int digits)
    {
        return text.length() == digits && text.containsOnly ("0123456789abcdef");
    }

    // A song's ID, or nothing where its project has none: a project from someone else may hold anything there, and an ID names
    // a file here.
    juce::String readID (const juce::File& file)
    {
        const auto text = file.getSize() == songDigits ? file.loadFileAsString() : juce::String();
        return isID (text, songDigits) ? text : juce::String();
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
    versions.clear();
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
    const auto record = readJson (json).value.value_or (CommandValue());
    const auto* place = record.find ("project"); // not user text: changed()'s name

    if (const auto* mixes = record.find ("versions"); mixes != nullptr && mixes->isList()) // not user text: the same
        readVersions (*mixes);

    if (place != nullptr && isPathOf (project, place->asText().value_or (juce::String())))
        return;

    // It was moved or renamed, or it is a copy, and has an ID of its own from now on, so that where a copy's next mix goes says
    // nothing of where the other's does. Which of them it is isn't looked into: the other place may be on a network that isn't
    // there now, which can hold up whoever asks for a minute.
    songID = {};
    giveID();
    changed();
}

// Those that read, each on its own.
// not user text in the block below: changed()'s names
void SongLinks::readVersions (const CommandValue& kept)
{
    for (int i = 0; i < kept.size(); ++i)
    {
        const auto *link = kept[i].find ("link"), *mix = kept[i].find ("mix"), *version = kept[i].find ("version");

        if (link == nullptr || mix == nullptr || version == nullptr)
            continue;

        const auto number = mix->asInteger().value_or (0);
        const auto id = version->asText().value_or (juce::String());

        if (number > 0 && number <= std::numeric_limits<int>::max() && isID (id, versionDigits))
            versions.push_back ({ .link = link->asText().value_or (juce::String()), .mix = (int) number, .version = id });
    }

    dropVersions();
}

void SongLinks::dropVersions()
{
    std::erase_if (versions, [this] (const MixVersion& one) { return ! hasLink (one.link); });

    if (versions.size() > maxVersions)
        versions.erase (versions.begin(), versions.end() - (std::ptrdiff_t) maxVersions);
}

bool SongLinks::hasLink (const juce::String& id) const
{
    return std::ranges::find (links.links, id, &SharedLink::id) != links.links.end();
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

    dropVersions();
    giveID();
    changed();
}

void SongLinks::setVersion (const juce::String& link, int mix, const juce::String& version)
{
    if (! hasLink (link) || mix < 1 || ! isID (version, versionDigits) || findVersion (link, mix) == version)
        return;

    std::erase_if (versions, [&link, mix] (const MixVersion& one) { return one.link == link && one.mix == mix; });
    versions.push_back ({ .link = link, .mix = mix, .version = version });
    dropVersions();
    changed();
}

juce::String SongLinks::findVersion (const juce::String& link, int mix) const
{
    const auto found = std::ranges::find_if (versions, [&link, mix] (const MixVersion& one) { return one.link == link && one.mix == mix; });
    return found != versions.end() ? found->version : juce::String();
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

// not user text in the block below: the names in the file
void SongLinks::changed()
{
    const auto file = getKeptFile();
    auto kept = SharingServer::writeLinks (links), mixes = CommandValue::makeList();

    for (const auto& one : versions)
    {
        auto written = CommandValue::makeRecord();
        written.set ("link", one.link);
        written.set ("mix", one.mix);
        written.set ("version", one.version);
        mixes.add (std::move (written));
    }

    kept.set ("versions", std::move (mixes));
    kept.set ("project", project.getFullPathName());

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
