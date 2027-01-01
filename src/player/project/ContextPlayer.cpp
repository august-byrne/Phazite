// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ContextPlayer.h"
#include "Export.h"
#include "internal/DawProjectExport.h"
#include "internal/Export.h"
#include "model/base/Progress.h"
#include "player/mixer/internal/MixCheck.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginHost.h"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    // What a version's bounce is written as (ProjectPlayer.h: renderBounce()), for a song that plays at a rate.
    ExportSettings getBounceSettings (double playedRate)
    {
        ExportSettings settings;
        settings.format = ExportSettings::Format::flac;
        settings.bitDepth = 16;
        settings.sampleRate = 48000.0;

        for (const auto offered : exportSampleRates)
            if (juce::exactlyEqual (offered, playedRate))
                settings.sampleRate = offered;

        return settings;
    }

    // A version's bounce in progress: its export, with a title.
    class Bounce final : public ProgressItem
    {
    public:
        Bounce (juce::String t, std::unique_ptr<SongExport> e)
            : title (std::move (t)),
              exporting (std::move (e))
        {
        }

        float getProgress() const override { return exporting->getProgress(); }
        juce::String getTitle() const override { return title; }

    private:
        const juce::String title;
        const std::unique_ptr<SongExport> exporting;
    };
} // namespace

ContextPlayer::ContextPlayer (PlaybackHost& h, PlayerListener& l)
    : host (h),
      listener (l)
{
    host.getPluginHost().addChangeListener (this);
}

ContextPlayer::~ContextPlayer()
{
    host.getPluginHost().removeChangeListener (this);
}

void ContextPlayer::setSong (Song* song)
{
    if (mixCheck != nullptr)
        mixCheck->forget(); // of the song before, and what a render on its way would bring

    session = nullptr;

    if (song == nullptr)
        return;

    session = std::make_unique<PlaybackSession> (*song, host);
    session->onProblem = [this] (const juce::String& title, const juce::String& message) { listener.playerHasProblem (title, message); };
    session->onMidiController = [this] (int channel, int number, int value) { listener.controllerMoved (channel, number, value); };
}

std::vector<PluginIdentity> ContextPlayer::getKnownPlugins() const
{
    return host.getPluginHost().getIdentities();
}

MixCheck& ContextPlayer::getMixCheck (const ProjectContext& context)
{
    if (mixCheck == nullptr)
        mixCheck = std::make_shared<MixCheck> (context);

    return *mixCheck;
}

bool ContextPlayer::isGiven (const Song& song) const
{
    return session != nullptr && &session->getSong() == &song;
}

std::unique_ptr<ProgressItem> ContextPlayer::renderBounce (Song& song, const juce::File& file, const juce::String& title,
                                                           std::function<void (const juce::Result&)> onFinished)
{
    const auto settings = getBounceSettings (host.getEngine().getSampleRate());
    const auto finished = [done = std::move (onFinished)] (const ExportReport& report) { done (report.result); };
    return std::make_unique<Bounce> (title, isGiven (song) ? startExport (song, file, settings, finished)
                                                           : startBackgroundExport (song, host.getPluginHost(), file, settings, finished));
}

std::unique_ptr<ProgressItem> ContextPlayer::exportDawProject (Song& song, const juce::File& file, const juce::String& title,
                                                               const juce::String& comment,
                                                               std::function<void (const juce::Result&)> onFinished)
{
    return startDawProjectExport (song, isGiven (song) ? nullptr : &host.getPluginHost(), file, title, comment, std::move (onFinished));
}
} // namespace phazite
