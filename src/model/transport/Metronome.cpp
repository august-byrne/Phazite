// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Metronome.h"
#include "model/base/internal/SongOwnValue.h"

#include <utility>

namespace phazite
{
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
} // namespace phazite
