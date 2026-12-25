// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlayedModulators.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace phazite
{
namespace
{
    // What plays a modulator or a macro while Phazite's engine plays the song, or nullptr.
    engine::ModulatorNode* findPlayedModulator (const Song& song, ModulatorID id)
    {
        auto* session = findPlayingSession (song);
        return session != nullptr ? session->getPlayer().findModulator ((std::int64_t) id.getRaw()) : nullptr;
    }
} // namespace

std::vector<float> getModulatorOutput (const ProjectContext& context, ModulatorID id, double seconds)
{
    // As Phazite's engine played it, while it plays the song.
    if (auto* song = findSong (context))
        if (auto* node = findPlayedModulator (*song, id))
            return node->getHistory (seconds);

    return {};
}

float getModulatorValue (const ProjectContext& context, ModulatorID id)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return 0.0f;

    if (auto* node = findPlayedModulator (*song, id))
        return node->isMacro() ? node->getValue() : juce::jlimit (-1.0f, 1.0f, node->getValue());

    // Without the engine, a macro's value is the one set by hand, and a modulator moves nothing.
    if (const auto value = getModulatorValue (*song, id); value.has_value() && value->isMacro())
        return value->value;

    return 0.0f;
}
} // namespace phazite
