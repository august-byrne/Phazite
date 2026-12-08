// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Metronome.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/internal/AudioIO.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-transport.h>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::transport;
namespace categories = ::phazite::text::model::commands::categories;

bool isMetronomeOn (const Song& song)
{
    return getSongOutside (song).metronome;
}

void setMetronomeOn (Song& song, bool on)
{
    // How the song plays, outside the history (written only while it is on: SongOwnValue.h, writeSongOwnProperties()).
    auto outside = getSongOutside (song);
    outside.metronome = on;
    setSongOutside (song, std::move (outside));
}

void toggleMetronome (Song& song)
{
    setMetronomeOn (song, ! isMetronomeOn (song));
}

bool isCountInOn (const AudioIO& audio)
{
    return audio.isCountInOn();
}

void setCountInOn (AudioIO& audio, bool on)
{
    audio.setCountInOn (on);
}

void toggleCountIn (AudioIO& audio)
{
    setCountInOn (audio, ! isCountInOn (audio));
}

void addMetronomeCommands (CommandRegistry& registry, Selection& selection, AudioIO& audio)
{
    const auto hasSong = [&selection] { return selection.getSong() != nullptr; };

    registry.add ({ .id = "transport.metronome",
                    .name = words::commands::transport::metronome::name,
                    .category = categories::transport,
                    .description = words::commands::transport::metronome::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::metronome::synonyms),
                    .perform = withSong (selection, toggleMetronome),
                    .isEnabled = hasSong,
                    .isTicked = ifSong (selection, isMetronomeOn) });

    registry.add ({ .id = "transport.countIn",
                    .name = words::commands::transport::countIn::name,
                    .category = categories::transport,
                    .description = words::commands::transport::countIn::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::countIn::synonyms),
                    .perform = [&audio] { toggleCountIn (audio); },
                    .isEnabled = hasSong,
                    .isTicked = [&audio] { return isCountInOn (audio); } });
}
} // namespace phazite
