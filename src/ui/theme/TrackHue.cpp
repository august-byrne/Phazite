// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackHue.h"
#include "LookAndFeel.h"

#include <type_traits>

namespace phazite::ui
{
juce::Colour getTrackHue (TrackColourKey key, const juce::Component& component)
{
    const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
    return getTrackHue (key, lookAndFeel != nullptr ? lookAndFeel->getTheme() : ThemeName::dark);
}

juce::Colour getTrackHue (std::optional<TrackColourKey> key, const juce::Component& component)
{
    return key.has_value() ? getTrackHue (*key, component) : juce::Colour (unknownTrackColour);
}

namespace
{
    ThemeName getThemeOf (const juce::Component& component)
    {
        const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
        return lookAndFeel != nullptr ? lookAndFeel->getTheme() : ThemeName::dark;
    }
} // namespace

TrackHues getTrackHues (const juce::Component& component)
{
    static_assert (std::tuple_size_v<TrackHues> == std::tuple_size_v<std::remove_cvref_t<decltype (getTrackColours())>>);
    const auto theme = getThemeOf (component);
    TrackHues hues;

    for (const auto& colour : getTrackColours())
        hues[(size_t) colour.key] = getTrackHue (colour.key, theme);

    return hues;
}
} // namespace phazite::ui
