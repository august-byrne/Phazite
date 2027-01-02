// SPDX-License-Identifier: AGPL-3.0-or-later
// A decoder of AAC as phones record it and most M4A files hold it: AAC-LC, its "low complexity" form (ISO/IEC 14496-3,
// subpart 4), in one channel to 5.1. A packet holds 1024 lines of a spectrum for each channel, coded band by band, and its
// sound lies over the half of the packet's before. Phazite's own, so that every system reads a file the same, and so that it
// stays within a damaged one.
#pragma once

#include "PacketDecoder.h"

#include <cstdint>
#include <memory>
#include <span>

namespace phazite
{
// A decoder for a track of AAC, by what its file says of it (MPEG-4's AudioSpecificConfig). None, and why, for another form of
// AAC, for more channels, or where what the file says can't be made out.
std::unique_ptr<PacketDecoder> makeAacDecoder (std::span<const std::uint8_t> setup, M4aProblem&);
} // namespace phazite
