// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackColours.h"

#include <PhaziteText/model-arrangement.h>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

const std::array<TrackColour, 8>& getTrackColours()
{
    namespace keys = trackColourKeys;
    namespace names = words::trackColours;

    static const std::array<TrackColour, 8> colours { { { juce::Colour (0xffe69f00), keys::orange, names::orange },
                                                        { juce::Colour (0xff56b4e9), keys::skyBlue, names::skyBlue },
                                                        { juce::Colour (0xff009e73), keys::bluishGreen, names::bluishGreen },
                                                        { juce::Colour (0xfff0e442), keys::yellow, names::yellow },
                                                        { juce::Colour (0xff0072b2), keys::blue, names::blue },
                                                        { juce::Colour (0xffd55e00), keys::vermilion, names::vermilion },
                                                        { juce::Colour (0xffcc79a7), keys::reddishPurple, names::reddishPurple },
                                                        { juce::Colour (0xff999999), keys::gray, names::gray } } };
    return colours;
}

std::optional<juce::Colour> findTrackColour (const juce::String& key)
{
    for (const auto& colour : getTrackColours())
        if (key.equalsIgnoreCase (colour.key))
            return colour.colour;

    return std::nullopt;
}
} // namespace phazite
