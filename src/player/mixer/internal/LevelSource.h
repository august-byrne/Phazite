// SPDX-License-Identifier: AGPL-3.0-or-later
// Making LevelSources (player/mixer/LevelSource.h) of Phazite's engine's meters, for the player and tests. Not for the UI,
// which gets them by IDs (player/mixer/PlayedLevels.h).
#pragma once

#include "engine/nodes/LevelMeter.h"

#include <array>
#include <functional>

namespace phazite
{
class LevelSource;

// A source that reads whichever meter find gives now (nullptr for none): a channel's, while Phazite's engine plays it.
LevelSource makeLevelSource (std::function<engine::LevelMeter*()> find);

// And of a sound whose two sides have a meter each (a pair of the audio device's inputs), or of one that has the first alone.
using LevelMeterPair = std::array<engine::LevelMeter*, 2>;
LevelSource makePairLevelSource (std::function<LevelMeterPair()> find);
} // namespace phazite
