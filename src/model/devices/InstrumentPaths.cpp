// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/InstrumentPaths.h"
#include "SamplerInstrumentModel.h"
#include "devices/sampler/Sampler.h"
#include "internal/Parameters.h"
#include "internal/SamplerSound.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/MeasuredInstrumentFile.h"
#include "model/devices/Sfz.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-devices.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string_view>
#include <system_error>

namespace phazite
{
namespace words = ::phazite::text::model::devices;

namespace
{
    constexpr auto instrumentMode = (float) static_cast<int> (devices::Sampler::Mode::instrument); // the "mode" parameter's value

    // A file's path as the file system takes it, and a name it gives back as text.
    std::filesystem::path toPath (const juce::File& file)
    {
#if JUCE_WINDOWS
        return std::filesystem::path (file.getFullPathName().toWideCharPointer());
#else
        const auto* utf8 = file.getFullPathName().toRawUTF8();
        return std::filesystem::path (std::u8string (reinterpret_cast<const char8_t*> (utf8)));
#endif
    }

    juce::String toName (const std::filesystem::path& path)
    {
#if JUCE_WINDOWS
        return juce::String (path.wstring().c_str());
#else
        const auto text = path.u8string();
        return juce::String::fromUTF8 (reinterpret_cast<const char*> (text.data()), (int) text.size());
#endif
    }
} // namespace

//==============================================================================
namespace
{
    // The folders the app set (setPacksFolder(), setOwnInstrumentsFolder()), under their lock: instruments' names are read and
    // written on any thread.
    std::mutex foldersLock;
    juce::File packsFolder, ownInstrumentsFolder;

    constexpr const char* packPrefix = "pack:"; // not user text: how a saved name says its instrument is a pack's

    // The pieces of a name in the pack's form after "pack:", where the judge takes it (isPackInstrumentPath()).
    std::optional<juce::StringArray> splitPackPath (const juce::String& path)
    {
        if (! path.startsWith (packPrefix))
            return std::nullopt;

        const auto rest = path.substring (juce::String (packPrefix).length());
        juce::StringArray pieces;

        for (auto start = 0;;)
        {
            const auto slash = rest.indexOfChar (start, '/');
            pieces.add (rest.substring (start, slash < 0 ? rest.length() : slash));

            if (slash < 0)
                break;

            start = slash + 1;
        }

        const auto isRefused = [] (const juce::String& piece)
        {
            if (piece.isEmpty() || piece.containsOnly (". ") || piece.startsWithChar ('~') || piece.containsAnyOf ("\\:"))
                return true;

            for (const auto character : piece)
                if (character < 32 || character == 127)
                    return true;

            return false;
        };

        if (pieces.size() < 2 || std::any_of (pieces.begin(), pieces.end(), isRefused))
            return std::nullopt;

        return pieces;
    }
} // namespace

void setPacksFolder (const juce::File& folder)
{
    const std::scoped_lock lock (foldersLock);
    packsFolder = folder;
}

juce::File getPacksFolder()
{
    const std::scoped_lock lock (foldersLock);
    return packsFolder;
}

void setOwnInstrumentsFolder (const juce::File& folder)
{
    const std::scoped_lock lock (foldersLock);
    ownInstrumentsFolder = folder;
}

juce::File getOwnInstrumentsFolder()
{
    const std::scoped_lock lock (foldersLock);
    return ownInstrumentsFolder;
}

bool isOwnInstrumentPath (const juce::String& path)
{
    const auto pieces = splitPackPath (path);
    return pieces.has_value() && (*pieces)[0] == ownInstrumentsPack;
}

bool endsAsInstrument (const juce::String& path)
{
    return path.endsWithIgnoreCase (".sfz") || path.endsWithIgnoreCase (measuredInstrumentExtension);
}

bool isPackInstrumentPath (const juce::String& path)
{
    return splitPackPath (path).has_value();
}

juce::String findInstrumentInPack (const juce::String& path)
{
    auto pieces = splitPackPath (path);

    if (! pieces.has_value())
        return {};

    pieces->remove (0);
    return pieces->joinIntoString ("/");
}

bool isInPackForm (const juce::String& path)
{
    return path.startsWithIgnoreCase (packPrefix);
}

juce::String findInstrumentPack (const juce::String& path)
{
    const auto pieces = splitPackPath (path);
    return pieces.has_value() && (*pieces)[0] != ownInstrumentsPack ? (*pieces)[0] : juce::String();
}

juce::File getSongFolder (const Song& song)
{
    return song.getFile() != juce::File() ? song.getFile().getParentDirectory() : juce::File();
}

juce::String showInstrumentName (const juce::File& file)
{
    return toString (sfz::makeShowable (file.getFileNameWithoutExtension().toStdString()));
}

juce::String writeInstrumentPath (const juce::File& file, const juce::File& folder)
{
    if (! isInstrumentFile (file))
        return {};

    // In a pack: by the pack's form, which another computer reads from its own packs' folder, and Phazite's own from the app's.
    const auto writeWithin = [&file] (const juce::File& packs, const juce::String& before)
    {
        const auto path = packs != juce::File() && file.isAChildOf (packs)
                              ? packPrefix + before + file.getRelativePathFrom (packs).replaceCharacter ('\\', '/')
                              : juce::String();
        return isPackInstrumentPath (path) ? path : juce::String();
    };

    if (const auto path = writeWithin (getOwnInstrumentsFolder(), juce::String (ownInstrumentsPack) + "/"); path.isNotEmpty())
        return path;

    // But one in a pack's folder called as Phazite's own are, which would name one of those: where it is, as any other file.
    if (const auto path = writeWithin (getPacksFolder(), {}); path.isNotEmpty() && ! isOwnInstrumentPath (path))
        return path;

    return writeSongPath (file, folder);
}

juce::File readInstrumentPath (const juce::String& path, const juce::File& folder)
{
    if (! endsAsInstrument (path))
        return {};

    // The pack's form: within the app's own instruments, or this computer's packs' folder, or none.
    if (isInPackForm (path))
    {
        const auto isOwn = isOwnInstrumentPath (path);
        const auto packs = isOwn ? getOwnInstrumentsFolder() : getPacksFolder();

        if (packs == juce::File() || ! isPackInstrumentPath (path))
            return {};

        const auto file = packs.getChildFile (isOwn ? findInstrumentInPack (path) : path.substring (juce::String (packPrefix).length()));
        return file.isAChildOf (packs) && isInstrumentFile (file) ? file : juce::File();
    }

    const auto file = readSongPath (path, folder);
    return isInstrumentFile (file) ? file : juce::File();
}

bool isInstrumentFile (const juce::File& file)
{
    return file != juce::File() && getFileKind (file) == FileKind::instrument;
}

juce::File findSamplerInstrument (const Song& song, const DeviceValue& device)
{
    return isSampler (device) ? readInstrumentPath (getDeviceSound (device, schema::samplerInstrument), getSongFolder (song))
                              : juce::File();
}

juce::File findSamplerInstrument (const Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);
    return device != nullptr ? findSamplerInstrument (song, *device) : juce::File();
}

bool setSamplerInstrument (Song& song, DeviceID id, const juce::File& file)
{
    const auto folder = getSongFolder (song);
    const auto path = writeInstrumentPath (file, folder);

    // Only a file the song can name back (never a network path: readInstrumentPath()).
    if (! isSampler (song, id) || path.isEmpty() || readInstrumentPath (path, folder) != file)
        return false;

    const UndoStep step (song, words::steps::putOnSampler (showInstrumentName (file)));
    setDeviceSound (song, id, schema::samplerInstrument, path);
    setDeviceSoundName (song, id, showInstrumentName (file));
    setValueSetByHand (song, { id, "mode" }, instrumentMode);
    return true;
}

void clearSamplerInstrument (Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);

    if (device == nullptr || ! isSampler (*device) || getDeviceSound (*device, schema::samplerInstrument).isEmpty())
        return;

    // Called by its sample again, but for the one it comes with.
    const auto isAsAdded = ! hasSampleFile (song, id) && getFactorySampleIndex (song, id) == 0;
    const UndoStep step (song, words::steps::takeInstrumentOff);
    setDeviceSound (song, id, schema::samplerInstrument, {});
    setDeviceSoundName (song, id, isAsAdded ? juce::String() : getSampleName (song, id));
}

DeviceID addInstrumentTrack (ProjectContext& context, const juce::File& file, TrackID target)
{
    auto* song = findSong (context);
    const auto folder = song != nullptr ? getSongFolder (*song) : juce::File();
    const auto path = song != nullptr ? writeInstrumentPath (file, folder) : juce::String();

    if (path.isEmpty() || readInstrumentPath (path, folder) != file || (target.isValid() && ! hasTrack (*song, target)))
        return {};

    const auto name = showInstrumentName (file);
    const UndoStep step (*song, words::steps::addDevice (name));
    auto made = makeOwnDevice (*song, devices::Sampler::typeID, { { "mode", instrumentMode } });
    auto& device = made.devices.front();
    device.sounds =
        device.sounds.set ((std::uint16_t) findSoundIndex (std::string_view (devices::Sampler::typeID), schema::samplerInstrument), path);
    device.name = name; // which a new track made for it is called and coloured by
    return placeDevice (*song, target, std::move (made), &getSelection (context));
}

//==============================================================================
FolderNames::FolderNames (const std::vector<juce::String>& names)
{
    for (const auto& name : names)
    {
        exact.insert (name);
        byLowered[name.toLowerCase()].push_back (name);
    }
}

FolderNames::Found FolderNames::find (const juce::String& piece) const
{
    if (exact.contains (piece))
        return { Found::Kind::one, piece };

    const auto found = byLowered.find (piece.toLowerCase());

    if (found == byLowered.end())
        return {};

    if (found->second.size() > 1)
        return { Found::Kind::alike, {} };

    return { Found::Kind::one, found->second.front() };
}

SoundFinder::SoundFinder (const juce::File& sfz)
    : main (sfz)
{
}

std::pair<std::optional<juce::File>, SoundProblem> SoundFinder::find (const std::string& path)
{
    if (auto exact = sfz::findFileInTree (main, path))
        return { std::move (exact), SoundProblem::none };

    const auto pieces = juce::StringArray::fromTokens (toString (path), "/", "");
    juce::String relative;

    for (int i = 0; i < pieces.size(); ++i)
    {
        const auto& piece = pieces[i];
        const auto last = i == pieces.size() - 1;

        if (piece.isEmpty() || piece == ".")
            continue;

        if (piece == "..")
        {
            relative += "../";
            continue;
        }

        const auto* listing = list (relative);

        if (listing == nullptr)
            return { std::nullopt, SoundProblem::outsideFolder };

        const auto found = (last ? listing->files : listing->folders).find (piece);

        if (found.kind == FolderNames::Found::Kind::alike)
            return { std::nullopt, SoundProblem::namesAlike };

        if (found.kind == FolderNames::Found::Kind::none)
            return { std::nullopt, SoundProblem::notFound };

        relative += found.name + (last ? "" : "/");
    }

    if (auto found = sfz::findFileInTree (main, relative.toStdString()))
        return { std::move (found), SoundProblem::none };

    return { std::nullopt, SoundProblem::outsideFolder };
}

const SoundFinder::Listing* SoundFinder::list (const juce::String& relative)
{
    if (const auto found = listings.find (relative); found != listings.end())
        return found->second.get();

    auto& listing = listings[relative];
    const auto folder = sfz::findPathInTree (main, relative.trimCharactersAtEnd ("/").toStdString());

    if (! folder.has_value())
        return nullptr;

    std::vector<juce::String> files, folders;
    std::error_code error;

    for (std::filesystem::directory_iterator entries (toPath (*folder), error), end; ! error && entries != end; entries.increment (error))
    {
        const auto kind = entries->symlink_status (error).type();

        if (error)
            break;

        // A link or a junction (whatever else it is: never asked) in both.
        const auto name = toName (entries->path().filename());

        if (kind != std::filesystem::file_type::regular)
            folders.push_back (name);

        if (kind != std::filesystem::file_type::directory)
            files.push_back (name);
    }

    listing = std::make_unique<Listing> (Listing { FolderNames (files), FolderNames (folders) });
    return listing.get();
}

SongState nameInstrumentsForCopy (SongState state, const juce::File& fromFolder, const juce::File& toFolder,
                                  const juce::Array<juce::File>& copied)
{
    const auto index = findSoundIndex (std::string_view (devices::Sampler::typeID), schema::samplerInstrument);
    const auto held = state.devices.devices; // walked whole while the state's is set

    for (const auto& entry : held)
    {
        const auto& device = entry.second;

        if (! isSampler (device))
            continue;

        const auto file = readInstrumentPath (getDeviceSound (device, schema::samplerInstrument), fromFolder);

        if (file == juce::File() || ! file.isAChildOf (fromFolder)
            || std::any_of (copied.begin(), copied.end(), [&file] (const juce::File& folder) { return file.isAChildOf (folder); }))
            continue;

        auto named = device;
        named.sounds = named.sounds.set ((std::uint16_t) index, writeInstrumentPath (file, toFolder));
        state.devices.devices = state.devices.devices.set (entry.first, std::move (named));
    }

    return state;
}

std::optional<std::vector<juce::File>> findInstrumentRecordings (const juce::File& instrument, const std::function<bool()>& stopped)
{
    const auto read = sfz::readFile (instrument, {}, stopped);

    if (read.problem != sfz::Problem::none)
        return std::nullopt;

    std::vector<juce::File> recordings;
    SoundFinder finder (instrument);

    // Each from the instrument's folder as the load's rule spells it (where its links lead, its long names), spelt again
    // from the folder as the file given spells it.
    const auto folder = sfz::findPathInTree (instrument, {});
    const auto given = instrument.getParentDirectory();

    for (const auto& sample : read.samples)
    {
        if (stopped != nullptr && stopped())
            return std::nullopt;

        if (const auto found = finder.find (sample).first)
            recordings.push_back (folder.has_value() ? given.getChildFile (found->getRelativePathFrom (*folder)) : *found);
    }

    return recordings;
}
} // namespace phazite
