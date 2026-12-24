// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackColours.h"

#include <PhaziteText/model-arrangement.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    // A colour in OKLab (Björn Ottosson, "A perceptual color space for image processing", 2020): its lightness and its two
    // opposing axes, from its sRGB components made linear.
    struct Lab
    {
        double l = 0.0, a = 0.0, b = 0.0;
    };

    Lab toOkLab (RgbColour colour)
    {
        const auto linear = [] (std::uint8_t component)
        {
            const auto value = component / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow ((value + 0.055) / 1.055, 2.4);
        };

        const auto r = linear (colour.red), g = linear (colour.green), b = linear (colour.blue);
        const auto l = std::cbrt (0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
        const auto m = std::cbrt (0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
        const auto s = std::cbrt (0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);

        return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
                 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s };
    }

    double getDistanceSquared (const Lab& x, const Lab& y)
    {
        return (x.l - y.l) * (x.l - y.l) + (x.a - y.a) * (x.a - y.a) + (x.b - y.b) * (x.b - y.b);
    }
} // namespace

const std::array<TrackColour, 8>& getTrackColours()
{
    using Key = TrackColourKey;
    namespace names = words::trackColours;

    // not user text in the block below: the colours' words, as the song saves them
    static constexpr std::array<TrackColour, 8> colours { {
        { Key::orange, "orange", names::orange, { 0xe6, 0x9f, 0x00 } },
        { Key::skyBlue, "skyBlue", names::skyBlue, { 0x56, 0xb4, 0xe9 } },
        { Key::bluishGreen, "bluishGreen", names::bluishGreen, { 0x00, 0x9e, 0x73 } },
        { Key::yellow, "yellow", names::yellow, { 0xf0, 0xe4, 0x42 } },
        { Key::blue, "blue", names::blue, { 0x00, 0x72, 0xb2 } },
        { Key::vermilion, "vermilion", names::vermilion, { 0xd5, 0x5e, 0x00 } },
        { Key::reddishPurple, "reddishPurple", names::reddishPurple, { 0xcc, 0x79, 0xa7 } },
        { Key::gray, "gray", names::gray, { 0x99, 0x99, 0x99 } },
    } };

    return colours;
}

namespace
{
    const TrackColour& getEntry (TrackColourKey key)
    {
        const auto& colours = getTrackColours();
        const auto place = (size_t) key;
        jassert (place < colours.size() && colours[place].key == key);
        return colours[std::min (place, colours.size() - 1)];
    }
} // namespace

const char* getTrackColourWord (TrackColourKey key)
{
    return getEntry (key).word;
}

text::Text getTrackColourName (TrackColourKey key)
{
    return getEntry (key).name;
}

RgbColour getExchangeColour (TrackColourKey key)
{
    return getEntry (key).exchange;
}

std::optional<TrackColourKey> findTrackColourKey (const juce::String& word)
{
    for (const auto& colour : getTrackColours())
        if (word.equalsIgnoreCase (colour.word))
            return colour.key;

    return std::nullopt;
}

TrackColourKey getNearestTrackColour (RgbColour colour)
{
    const auto lab = toOkLab (colour);
    const auto& colours = getTrackColours();
    auto nearest = colours.front().key;
    auto least = getDistanceSquared (lab, toOkLab (colours.front().exchange));

    for (const auto& each : colours)
        if (const auto distance = getDistanceSquared (lab, toOkLab (each.exchange)); distance < least)
        {
            least = distance;
            nearest = each.key;
        }

    return nearest;
}

TrackColourKey getTrackColourInTurn (int place)
{
    const auto count = (int) getTrackColours().size();
    return getTrackColours()[(size_t) (((place % count) + count) % count)].key;
}
} // namespace phazite
