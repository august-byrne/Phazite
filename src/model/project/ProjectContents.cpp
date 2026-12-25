// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ProjectContents.h"
#include "internal/ProjectContext.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/devices/internal/SamplerInstruments.h"
#include "model/mixer/internal/Mixer.h"
#include "model/plugins/PluginState.h"
#include "model/plugins/internal/PluginInstances.h"

#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-project.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::project;
namespace arrangement = ::phazite::text::model::arrangement;

namespace
{
    // Each channel, the tracks top to bottom (a folder before its tracks), then the master, by its ID, with its name. What
    // each holds is read by its ID: its clips (Clips.h, getClipValues()) and its devices (Mixer.h: getDeviceOutline(),
    // getDeviceSoundFiles()).
    struct Channel
    {
        TrackID id;
        juce::String name;
    };

    std::vector<Channel> getChannels (const Song& song)
    {
        std::vector<Channel> channels;

        for (const auto id : getTrackIDs (song))
            channels.push_back ({ id, getTrackName (song, id) });

        if (const auto master = getMasterID (song); hasTrack (song, master))
            channels.push_back ({ master, arrangement::names::master });

        return channels;
    }

    PluginState toState (std::optional<PluginInstances::Status> status)
    {
        switch (status.value_or (PluginInstances::Status::playing))
        {
            case PluginInstances::Status::crashed:
            case PluginInstances::Status::crashedWhileLoading:
                return PluginState::crashed;
            case PluginInstances::Status::failedToLoad:
                return PluginState::didntLoad;
            case PluginInstances::Status::missing:
                return PluginState::missing;
            case PluginInstances::Status::off:
                return PluginState::off;
            case PluginInstances::Status::loading:
                return PluginState::loading;
            case PluginInstances::Status::playing:
            default:
                return PluginState::playing;
        }
    }
} // namespace

juce::String getProjectNotes (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? getSongOwn (*song).notes : juce::String();
}

void setProjectNotes (ProjectContext& context, const juce::String& text)
{
    auto* song = findSong (context);

    if (song == nullptr || text == getProjectNotes (context))
        return;

    const UndoStep step (*song, words::steps::changeNotes);
    auto own = getSongOwn (*song);
    own.notes = text; // written only while not empty (SongOwnValue.h: writeSongOwnProperties())
    setSongOwn (*song, std::move (own));
}

std::vector<ProjectAudioFile> getProjectAudioFiles (const ProjectContext& context, const std::set<juce::File>& missing)
{
    std::vector<ProjectAudioFile> files;
    const auto* song = findSong (context);

    if (song == nullptr)
        return files;

    std::map<juce::String, size_t> places; // each path's place among the files

    for (const auto& channel : getChannels (*song))
    {
        const auto use = [&] (const juce::String& path)
        {
            auto [place, isNew] = places.try_emplace (path, files.size());

            if (isNew)
            {
                const auto file = findProjectFile (*song, path);
                files.push_back ({ .path = path, .file = file, .missing = missing.count (file) > 0 });
            }

            auto& used = files[place->second];
            used.channels.addIfNotAlreadyThere (channel.name);
            ++used.uses;
        };

        // Its clips' files, in its clips' order, then its devices' sounds (a track that plays audio clips has no instrument).
        for (const auto& clip : getClipValues (*song, channel.id))
            if (clip.sound.file.isNotEmpty())
                use (clip.sound.file);

        for (const auto& sound : getDeviceSoundFiles (*song, channel.id))
            use (sound.path);
    }

    return files;
}

//==============================================================================
namespace
{
    std::atomic<int> diskQueriesOnMessageThread { 0 }, checksUnderWay { 0 };
} // namespace

void noteProjectDiskQuery() noexcept
{
    if (juce::MessageManager::existsAndIsCurrentThread())
        ++diskQueriesOnMessageThread;
}

int getProjectDiskQueriesOnMessageThread() noexcept
{
    return diskQueriesOnMessageThread.load();
}

// A check under way: told that its answer isn't wanted (a newer check waits: it stops at its next file, and says so), or
// that what asked for it has gone (it stops, and posts nothing).
struct MissingAudioCheck::Running
{
    std::atomic<bool> superseded { false }, gone { false };
};

MissingAudioCheck::MissingAudioCheck() = default;

MissingAudioCheck::~MissingAudioCheck()
{
    if (running != nullptr)
        running->gone = true; // left to end by itself
}

int MissingAudioCheck::getChecksUnderWay() noexcept
{
    return checksUnderWay.load();
}

void MissingAudioCheck::check (const juce::Array<juce::File>& files)
{
    checking = true;

    // One at a time: the one under way is asked to stop, and this one, the newest, waits for it.
    if (running != nullptr)
    {
        running->superseded = true;
        next = files;
        return;
    }

    start (files);
}

void MissingAudioCheck::start (const juce::Array<juce::File>& files)
{
    running = std::make_shared<Running>();
    ++started;
    ++checksUnderWay;

    // On a thread of its own, which nothing waits for: it owns what it uses (the files, the tests' hook, its state), and
    // once what asked for it has gone it posts nothing.
    auto checkFiles = [files, state = running, before = beforeChecking, weak = juce::WeakReference<MissingAudioCheck> (this)]
    {
        std::set<juce::File> found;
        auto stopped = false;

        for (const auto& file : files)
        {
            if (before != nullptr)
                before (file);

            if (state->superseded.load() || state->gone.load())
            {
                stopped = true;
                break;
            }

            if (file != juce::File() && ! file.existsAsFile())
                found.insert (file);
        }

        if (! state->gone.load())
            juce::MessageManager::callAsync (
                [weak, stopped, missingFound = std::move (found)]() mutable
                {
                    if (auto* self = weak.get())
                        self->ended (stopped, std::move (missingFound));
                });

        --checksUnderWay;
    };

    if (! runLeftBehind ("Phazite missing files", std::move (checkFiles))) // not user text: a thread's name
    {
        --checksUnderWay;
        running = nullptr;
        next.reset();
        checking = false;
    }
}

void MissingAudioCheck::ended (bool stopped, std::set<juce::File> found)
{
    running = nullptr;

    // The newest asked for while it ran, started now.
    if (next.has_value())
    {
        const auto files = std::move (*next);
        next.reset();
        start (files);
        return;
    }

    if (! stopped)
        missing = std::move (found);

    checking = false;

    if (onChecked != nullptr)
        onChecked();
}

//==============================================================================
bool locateAudioFile (ProjectContext& context, const juce::String& path, const juce::File& found)
{
    auto* song = findSong (context);

    noteProjectDiskQuery(); // the file found: one question, as the user chose it

    if (song == nullptr || path.isEmpty() || ! found.existsAsFile())
        return false;

    // Nothing to copy for a path the song doesn't play.
    const auto files = getProjectAudioFiles (context);

    if (std::none_of (files.begin(), files.end(), [&path] (const ProjectAudioFile& file) { return file.path == path; }))
        return false;

    // Copied into the project in the background, as an import copies a file (known bug 123); the path replaced once it is.
    return bringFilesIntoProject (*song, { .files = { found },
                                           .title = words::locating::copying (found.getFileName()),
                                           .problem = words::locating::projectChanged (found.getFileName()),
                                           .apply = [&context, path, found] { return locateAudioFileNow (context, path, found); } });
}

bool locateAudioFileNow (ProjectContext& context, const juce::String& path, const juce::File& found)
{
    auto* song = findSong (context);

    noteProjectDiskQuery();

    if (song == nullptr || path.isEmpty() || ! found.existsAsFile())
        return false;

    // Where the song plays the path now: its clips and its devices' sounds, by their IDs.
    std::vector<ClipID> clips;
    std::vector<DeviceSoundFile> uses;

    for (const auto& channel : getChannels (*song))
    {
        for (const auto& clip : getClipValues (*song, channel.id))
            if (clip.sound.file == path)
                clips.push_back (clip.id);

        for (const auto& sound : getDeviceSoundFiles (*song, channel.id))
            if (sound.path == path)
                uses.push_back (sound);
    }

    if (clips.empty() && uses.empty())
        return false;

    // The project's own copy of the file found, by the path the song keeps for it.
    const auto newPath = getProjectPath (*song, copyIntoProject (*song, found));

    if (newPath == path)
        return false;

    const UndoStep step (*song, words::steps::locateAudioFile);

    setClipFiles (*song, path, newPath);

    for (const auto& sound : uses)
        setDeviceSound (*song, sound.device, sound.property, newPath);

    return true;
}

//==============================================================================
namespace
{
    // A sampler that names an instrument: its channel's name, the path the song keeps for it, and the file that names.
    struct NamedInstrument
    {
        DeviceID device;
        juce::String channel, path;
        juce::File file;
    };

    // In the channels' order, top to bottom, each channel's samplers in its outline's order (its containers' chains' too).
    std::vector<NamedInstrument> getNamedInstruments (const Song& song)
    {
        std::vector<NamedInstrument> named;

        for (const auto& channel : getChannels (song))
            for (const auto& outline : getDeviceOutline (song, channel.id))
                if (const auto* device = findDevice (song, outline.id))
                    if (auto path = getDeviceSound (*device, schema::samplerInstrument); path.isNotEmpty())
                        named.push_back ({ outline.id, channel.name, std::move (path), findSamplerInstrument (song, *device) });

        return named;
    }
} // namespace

std::vector<ProjectAudioFile> getProjectInstruments (const ProjectContext& context, const std::set<juce::File>& missing)
{
    std::vector<ProjectAudioFile> instruments;
    const auto* song = findSong (context);

    if (song == nullptr)
        return instruments;

    std::map<juce::String, size_t> places; // each path's place among the instruments

    for (const auto& named : getNamedInstruments (*song))
    {
        auto [place, isNew] = places.try_emplace (named.path, instruments.size());

        if (isNew)
            instruments.push_back (
                { .path = named.path, .file = named.file, .missing = missing.count (named.file) > 0, .instrument = true });

        auto& used = instruments[place->second];
        used.channels.addIfNotAlreadyThere (named.channel);
        ++used.uses;
    }

    return instruments;
}

bool locateInstrument (ProjectContext& context, const juce::String& path, const juce::File& found)
{
    auto* song = findSong (context);

    noteProjectDiskQuery(); // the file found: one question, as the user chose it

    if (song == nullptr || path.isEmpty() || ! isInstrumentFile (found) || ! found.existsAsFile())
        return false;

    // Named where it is, as every instrument is (never copied): by the path the song would keep for it.
    const auto folder = song->getFile() != juce::File() ? song->getFile().getParentDirectory() : juce::File();
    const auto newPath = writeInstrumentPath (found, folder);

    if (newPath.isEmpty() || newPath == path || readInstrumentPath (newPath, folder) != found)
        return false;

    std::vector<DeviceID> samplers;

    for (const auto& named : getNamedInstruments (*song))
        if (named.path == path)
            samplers.push_back (named.device);

    if (samplers.empty())
        return false;

    // Each sampler keeps its mode: one that plays its sample now plays the instrument found once it is in Instrument mode.
    const UndoStep step (*song, words::steps::locateInstrument);

    for (const auto id : samplers)
        setDeviceSound (*song, id, schema::samplerInstrument, newPath);

    return true;
}

int reloadPackInstruments (ProjectContext& context, const juce::String& pack)
{
    auto* song = findSong (context);

    if (song == nullptr || pack.isEmpty())
        return 0;

    // One reload for each path: it reads the files again for every sampler that names them (reloadSamplerInstrument()).
    std::set<juce::String> reloaded;
    auto samplers = 0;

    for (const auto& named : getNamedInstruments (*song))
    {
        if (findInstrumentPack (named.path) != pack)
            continue;

        ++samplers;

        if (reloaded.insert (named.path).second)
            reloadSamplerInstrument (*song, named.device);
    }

    return samplers;
}

bool usesPack (const ProjectContext& context, const juce::String& pack)
{
    const auto* song = findSong (context);

    if (song == nullptr || pack.isEmpty())
        return false;

    const auto named = getNamedInstruments (*song);
    return std::any_of (named.begin(), named.end(),
                        [&pack] (const NamedInstrument& each) { return findInstrumentPack (each.path).equalsIgnoreCase (pack); });
}

std::vector<ProjectPlugin> getProjectPlugins (const ProjectContext& context)
{
    std::vector<ProjectPlugin> plugins;
    const auto* song = findSong (context);

    if (song == nullptr)
        return plugins;

    for (const auto& channel : getChannels (*song))
    {
        for (const auto& device : getDeviceOutline (*song, channel.id))
        {
            if (device.form != DeviceValue::Form::plugin)
                continue;

            plugins.push_back ({ .device = device.id,
                                 .channel = channel.id,
                                 .channelName = channel.name,
                                 .name = device.plugin.name,
                                 .maker = device.plugin.maker,
                                 .format = device.plugin.format,
                                 .isInstrument = device.plugin.instrument,
                                 .state = toState (getPluginStatus (*song, device.id)),
                                 .why = getPluginError (*song, device.id) });
        }
    }

    return plugins;
}

int countPluginsLoading (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? getPluginsLoading (*song).size() : 0;
}
} // namespace phazite
