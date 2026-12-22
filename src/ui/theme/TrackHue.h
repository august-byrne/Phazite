// SPDX-License-Identifier: AGPL-3.0-or-later
// The hue a component draws a track colour in (a track's, a clip's, a section's, a version branch's): the song holds a
// palette's key (model/arrangement/TrackColours.h), and the look of the component's window, its LookAndFeel's theme, says
// which hue that key is (getTrackHue (key, ThemeName), the theme files' track group: ui/theme/DesignTokens.h). Read it as
// the component paints, or, where a component keeps a colour worked out from it, again in its lookAndFeelChanged(), so that
// a theme switch draws the new look's hues.
#pragma once

#include "DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <optional>

namespace phazite::ui
{
// A key's hue in the theme of the component's LookAndFeel (the dark theme's where it uses none of Phazite's).
juce::Colour getTrackHue (TrackColourKey, const juce::Component&);

// The same, or unknownTrackColour's grey for nothing: a colour a view shows for a track it doesn't know (one gone while the view
// still names it).
juce::Colour getTrackHue (std::optional<TrackColourKey>, const juce::Component&);

// A selected track's header's wash: the surface mixed with the key's hue, TrackTint::selectedWashDark or selectedWashLight
// of the way by the theme's mode, times a share of it (TrackTint::shownWash for the track the lower panel shows). Opaque,
// what a header's ink reads against.
juce::Colour getTrackWash (TrackColourKey, ThemeName, float share = 1.0f);
juce::Colour getTrackWash (TrackColourKey, const juce::Component&, float share = 1.0f); // in its LookAndFeel's theme

// The same over another ground than the surface: a mixer strip's name on its plate; and toward a colour given, the master's,
// which has none of its own.
juce::Colour getTrackWashOver (juce::Colour ground, juce::Colour hue, const juce::Component&, float share = 1.0f);

// The palette's hues in the component's theme, in TrackColourKey's order: what a view that draws many items in their tracks'
// colours (the piano roll's notes) reads once a paint, each item's hue then by its key (hues[(size_t) key]).
using TrackHues = std::array<juce::Colour, 8>;
TrackHues getTrackHues (const juce::Component&);
} // namespace phazite::ui
