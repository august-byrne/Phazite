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

juce::Colour getTrackWash (TrackColourKey key, ThemeName theme, float share)
{
    const auto wash = isLightTheme (theme) ? TrackTint::selectedWashLight : TrackTint::selectedWashDark;
    return getPalette (theme).surface.interpolatedWith (getTrackHue (key, theme), wash * share);
}

juce::Colour getTrackWash (TrackColourKey key, const juce::Component& component, float share)
{
    const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
    return getTrackWash (key, lookAndFeel != nullptr ? lookAndFeel->getTheme() : ThemeName::dark, share);
}

TrackHues getTrackHues (const juce::Component& component)
{
    static_assert (std::tuple_size_v<TrackHues> == std::tuple_size_v<std::remove_cvref_t<decltype (getTrackColours())>>);
    const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
    const auto theme = lookAndFeel != nullptr ? lookAndFeel->getTheme() : ThemeName::dark;
    TrackHues hues;

    for (const auto& colour : getTrackColours())
        hues[(size_t) colour.key] = getTrackHue (colour.key, theme);

    return hues;
}
} // namespace phazite::ui
