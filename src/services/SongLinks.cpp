// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SongLinks.h"

#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "services/SecretStore.h"
#include "services/Sharing.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>

namespace phazite
{
namespace
{
    // The most links kept for a song, and mixes there, and of how many of those the stems, whose names are most of the file that
    // keeps them: as many as there can be on so many links. And the most that is read of that file.
    constexpr size_t maxLinks = 10, maxMixes = 200, maxWithStems = 50;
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
    mixes.clear();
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

    if (const auto* sent = record.find ("mixes"); sent != nullptr && sent->isList()) // not user text: the same
        readMixes (*sent);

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
void SongLinks::readMixes (const CommandValue& kept)
{
    for (int i = 0; i < kept.size(); ++i)
    {
        const auto *link = kept[i].find ("link"), *number = kept[i].find ("mix");
        const auto *version = kept[i].find ("version"), *stems = kept[i].find ("stems");
        const auto read = number != nullptr ? number->asInteger().value_or (0) : 0;

        if (link == nullptr || read < 1 || read > std::numeric_limits<int>::max())
            continue;

        Mix mix { .link = link->asText().value_or (juce::String()), .number = (int) read };

        if (const auto id = version != nullptr ? version->asText().value_or (juce::String()) : juce::String(); isID (id, versionDigits))
            mix.version = id;

        for (int place = 0; stems != nullptr && stems->isList() && place < std::min (stems->size(), maxSharedStems); ++place)
        {
            const auto *name = (*stems)[place].find ("name"), *track = (*stems)[place].find ("track");
            const auto shown = name != nullptr ? toSharedText (name->asText().value_or (juce::String()), maxSharedName) : juce::String();
            const auto id = track != nullptr ? track->asInteger().value_or (0) : 0;

            if (shown.isNotEmpty() && id > 0)
                mix.stems.push_back ({ .name = shown, .track = TrackID::fromRaw ((std::uint64_t) id) });
        }

        if (mix.version.isNotEmpty() || ! mix.stems.empty())
            mixes.push_back (std::move (mix));
    }

    dropMixes();
}

const SongLinks::Mix* SongLinks::findMix (const juce::String& link, int number) const
{
    const auto found = std::ranges::find_if (mixes, [&] (const Mix& mix) { return mix.link == link && mix.number == number; });
    return found != mixes.end() ? &*found : nullptr;
}

SongLinks::Mix& SongLinks::tellOf (const juce::String& link, int number)
{
    auto told = Mix { .link = link, .number = number };

    if (const auto* known = findMix (link, number))
    {
        told = *known;
        mixes.erase (mixes.begin() + (known - mixes.data()));
    }

    return mixes.emplace_back (std::move (told));
}

void SongLinks::dropMixes()
{
    std::erase_if (mixes, [this] (const Mix& mix) { return ! hasLink (mix.link); });

    if (mixes.size() > maxMixes)
        mixes.erase (mixes.begin(), mixes.end() - (std::ptrdiff_t) maxMixes);

    auto numWithStems = (size_t) std::ranges::count_if (mixes, [] (const Mix& mix) { return ! mix.stems.empty(); });

    for (auto& mix : mixes)
        if (numWithStems > maxWithStems && ! mix.stems.empty())
        {
            mix.stems.clear();
            --numWithStems;
        }

    std::erase_if (mixes, [] (const Mix& mix) { return mix.version.isEmpty() && mix.stems.empty(); });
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
void SongLinks::addMix (const SharedLink& sent, const std::vector<SharedSong::Stem>& stems)
{
    if (project == juce::File())
        return;

    if (const auto& said = sharing.getLinks(); said.has_value())
        links.mostMixes = said->mostMixes;

    links.addMix (sent);

    if (links.links.size() > maxLinks)
        links.links.resize (maxLinks);

    for (const auto& mix : sent.mixes)
        tellOf (sent.id, mix.number).stems = stems;

    dropMixes();
    giveID();
    changed();
}

void SongLinks::setVersion (const juce::String& link, int mix, const juce::String& version)
{
    if (! hasLink (link) || mix < 1 || ! isID (version, versionDigits) || findVersion (link, mix) == version)
        return;

    tellOf (link, mix).version = version;
    dropMixes();
    changed();
}

juce::String SongLinks::findVersion (const juce::String& link, int mix) const
{
    const auto* known = findMix (link, mix);
    return known != nullptr ? known->version : juce::String();
}

TrackID SongLinks::findTrack (const juce::String& link, int mix, const juce::String& stem) const
{
    if (const auto* known = findMix (link, mix))
        if (const auto found = std::ranges::find (known->stems, stem, &SharedSong::Stem::name); found != known->stems.end())
            return found->track;

    return {};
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
    auto kept = SharingServer::writeLinks (links), sent = CommandValue::makeList();

    for (const auto& mix : mixes)
    {
        auto written = CommandValue::makeRecord(), stems = CommandValue::makeList();

        for (const auto& stem : mix.stems)
        {
            auto one = CommandValue::makeRecord();
            one.set ("name", stem.name);
            one.set ("track", (std::int64_t) stem.track.getRaw());
            stems.add (std::move (one));
        }

        written.set ("link", mix.link);
        written.set ("mix", mix.number);
        written.set ("version", mix.version);
        written.set ("stems", std::move (stems));
        sent.add (std::move (written));
    }

    kept.set ("mixes", std::move (sent));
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
