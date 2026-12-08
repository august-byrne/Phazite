// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModulationValues.h"

#include <PhaziteText/model-modulation.h>

namespace phazite
{
namespace words = ::phazite::text::model::modulation;

juce::String getModulatorTypeName (ModulatorType type)
{
    switch (type)
    {
        case ModulatorType::envelopeFollower:
            return words::modulators::envelopeFollower;
        case ModulatorType::steps:
            return words::modulators::stepSequencer;
        case ModulatorType::random:
            return words::modulators::random;
        case ModulatorType::breakpoints:
            return words::modulators::breakpoints;
        case ModulatorType::noteFollower:
            return words::modulators::noteFollower;
        case ModulatorType::macro:
            return words::modulators::macro;
        case ModulatorType::lfo:
        default:
            return words::modulators::lfo;
    }
}
} // namespace phazite
