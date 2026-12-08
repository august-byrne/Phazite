// SPDX-License-Identifier: AGPL-3.0-or-later
#include "NoteValues.h"

#include <PhaziteText/devices-dsp.h>

namespace phazite::devices::dsp
{
namespace bars = ::phazite::text::devices::dsp::noteValues;
constexpr std::string_view noteValueNames[17] = { "1/32", "1/16T", "1/16", "1/16D", "1/8T",     "1/8",       "1/8D",      "1/4T",     "1/4",
                                                  "1/4D", "1/2T",  "1/2",  "1/2D",  bars::bar1, bars::bars2, bars::bars4, bars::bars8 };
} // namespace phazite::devices::dsp
