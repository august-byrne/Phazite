// SPDX-License-Identifier: AGPL-3.0-or-later
// A song exported as a DAWproject, with its progress (internal/DawProjectExport.h): its bounces rendered by Phazite's engine,
// then its archive written (model/project/internal/DawProject.h: writeDawProject()).
#include "internal/DawProjectExport.h"
#include "Export.h"
#include "model/base/Progress.h"
#include "model/base/RealPath.h"
#include "model/project/internal/DawProject.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/playback/internal/OfflineRender.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/playback/internal/SongPlayer.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/transport/internal/Playback.h"

#include <PhaziteText/model-project.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::project;

//==============================================================================
namespace
{
    constexpr int bounceBlockSize = 512;

    // A song exported as a DAWproject: its bounces rendered into a temporary folder, then the zip written, on the render's
    // thread; what came of it told on the message thread.
    class DawProjectExport final : public ProgressItem
    {
    public:
        DawProjectExport (Song& s, juce::File f, juce::String t, std::function<void (const juce::Result&)> callback)
            : song (s),
              file (std::move (f)),
              title (std::move (t)),
              onFinished (std::move (callback)),
              alive (std::make_shared<DawProjectExport*> (this))
        {
        }

        ~DawProjectExport() override
        {
            alive = nullptr;  // no call back from here on
            cancelled = true; // an archive being written stops soon
            render = nullptr; // cancels what is left, and waits for its thread
            ownPlugins = nullptr;
            ownInstruments = nullptr;
            bouncesFolder.deleteRecursively();
        }

        void start (PluginHost* pluginHost, const juce::String& comment)
        {
            JUCE_ASSERT_MESSAGE_THREAD
            auto* session = findSession (song);
            PluginInstances* instances = session != nullptr ? &session->getPlugins() : nullptr;

            // The plug-ins' states as they are now, which the song's VST3s go in with as their preset files. An old
            // version's song holds them as they were then.
            if (session != nullptr)
                song.storeDeviceStates();

            // A song no session plays (an old version's): its samplers' instruments loaded first, in the background, by loads of
            // its own (the message thread reads no recording: SamplerInstruments.h, OwnInstrumentLoads), then its plug-ins.
            if (session == nullptr)
            {
                ownInstruments = std::make_unique<OwnInstrumentLoads> (song);
                ownInstruments->whenLoaded ([this, pluginHost, comment] { openPlugins (pluginHost, comment); });
                return;
            }

            begin (instances, comment);
        }

        void openPlugins (PluginHost* pluginHost, const juce::String& comment)
        {
            // Its plug-ins in instances of its own, in the background, opened there too (the review of known bug 166: the
            // render's start opened each while the message thread waited), the export begun once they are in, each played
            // whole from its first block (not faded in as live playback does one that comes in late).
            if (pluginHost != nullptr)
            {
                ownPlugins = std::make_unique<PluginInstances> (song, *pluginHost, bounceRate);
                ownPlugins->sync();
                ownPlugins->whenLoaded (
                    [this, comment]
                    {
                        ownPlugins->forgetJoinsLate();
                        begin (ownPlugins.get(), comment);
                    });
                return;
            }

            begin (nullptr, comment);
        }

        void begin (PluginInstances* instances, const juce::String& comment)
        {
            auto* session = findSession (song);
            content = describeDawProject (song, title, comment);
            std::vector<OfflineRender::Job> jobs;
            const auto end = toSeconds (song, getSongEnd (song));

            // Refused before anything is rendered, where it wouldn't fit what the zip writer holds (JUCE workaround W41).
            if (const auto fits = checkDawProjectFits (content, end + tailSeconds); fits.failed())
            {
                juce::MessageManager::callAsync (
                    [weakAlive = std::weak_ptr<DawProjectExport*> (alive), fits]
                    {
                        if (const auto locked = weakAlive.lock())
                            (*locked)->finish (fits);
                    });
                return;
            }

            for (const auto& [track, clip] : content.bounces)
                jobs.push_back ({ bouncesFolder.getChildFile (juce::String ((juce::int64) track.getRaw()) + ".wav"), end, tailSeconds,
                                  SongPlayer::RenderOf { (std::int64_t) track.getRaw(), true, std::nullopt } });

            if (! jobs.empty())
            {
                bouncesFolder.createDirectory();

                if (session != nullptr && isSongPlaying (song))
                    stopAndReturn (song);
            }

            // The bounces' clips' renders that aren't there yet made on the render's thread first (OfflineRender.h).
            const OfflineRender::Setup setup { .session = jobs.empty() ? nullptr : session,
                                               .makePlayer = [this, instances] { return std::make_unique<SongPlayer> (song, instances); },
                                               .clipsOf = jobs.empty() ? nullptr : &song,
                                               .numThreads = session != nullptr ? session->getHost().getNumThreads() : 1,
                                               .sampleRate = bounceRate,
                                               .blockSize = bounceBlockSize,
                                               .background = session == nullptr,
                                               .notices =
                                                   ownInstruments != nullptr ? ownInstruments->describeFailed() : juce::StringArray() };

            render = std::make_unique<OfflineRender> (
                setup, jobs, OfflineRender::Rendered(),
                [this, weakAlive = std::weak_ptr<DawProjectExport*> (alive)] (const juce::Result& rendered)
                {
                    // On the render's thread, once the bounces are: the zip, which
                    // stops between two parts of a file once this is cancelled.
                    const auto result =
                        rendered.wasOk() ? writeDawProject (content, bouncesFolder, file, [this] { return cancelled.load(); }) : rendered;
                    juce::MessageManager::callAsync (
                        [weakAlive, result]
                        {
                            if (const auto locked = weakAlive.lock())
                                (*locked)->finish (result);
                        });
                });
        }

        float getProgress() const override { return render != nullptr ? render->getProgress() : 0.0f; }
        juce::String getTitle() const override { return words::dawProject::exporting (title); }
        std::optional<RenderWait> getWait() const override { return render != nullptr ? render->findWait() : std::nullopt; }

    private:
        Song& song;
        const juce::File file;
        const juce::String title;
        const std::function<void (const juce::Result&)> onFinished;
        std::shared_ptr<DawProjectExport*> alive;
        const juce::File bouncesFolder = getTemporaryFolder().getNonexistentChildFile ("Phazite DAWproject", {}, false);
        DawProjectContent content;
        std::atomic<bool> cancelled { false };              // what the archive's write asks, on the render's thread
        std::unique_ptr<OwnInstrumentLoads> ownInstruments; // an old version's: what it loads, which goes after the render
        std::unique_ptr<PluginInstances> ownPlugins;        // goes after the render that plays them
        std::unique_ptr<OfflineRender> render;

        void finish (const juce::Result& result)
        {
            render = nullptr; // the project plays its plug-ins again
            ownPlugins = nullptr;

            if (const auto callback = onFinished; callback != nullptr)
                callback (result); // last: it may delete this
        }
    };
} // namespace

std::unique_ptr<ProgressItem> startDawProjectExport (Song& song, PluginHost* pluginHost, const juce::File& file, const juce::String& title,
                                                     const juce::String& comment, std::function<void (const juce::Result&)> onFinished)
{
    auto exporting = std::make_unique<DawProjectExport> (song, file, title, std::move (onFinished));
    exporting->start (pluginHost, comment);
    return exporting;
}
} // namespace phazite
