// SPDX-License-Identifier: AGPL-3.0-or-later
// A decoder of Apple Lossless, which phones record as their lossless choice: whole numbers of 16, 20, 24 or 32 bits, in one
// channel to 5.1, each as what it differs by from what those before it say. Every sample comes out as it went in. Phazite's
// own, as AAC's is (AacDecoder.h), and it stays within a damaged packet too.
#pragma once

#include "PacketDecoder.h"

#include <cstdint>
#include <memory>
#include <span>

namespace phazite
{
// A decoder for a track of Apple Lossless, by what its file says of it (ALACSpecificConfig, as Apple calls it). None, and why,
// for more channels, or where what the file says can't be made out.
std::unique_ptr<PacketDecoder> makeAlacDecoder (std::span<const std::uint8_t> setup, M4aProblem&);
} // namespace phazite
