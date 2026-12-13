// SPDX-License-Identifier: AGPL-3.0-or-later
// The palette tracks get their colours from, which sections, version branches, song outlines and imported files use too:
// eight colours, each known by its key (TrackColourKey), which the song saves as its word ("skyBlue": Schema.h's
// trackColour and sectionColour, a branch's colour in the versions' store, a track preset's). A user picks one of the eight
// (the window offers no colour of its own), so what the song means is the key, and each look of the window draws a key in a
// hue of its own (ui::getTrackHue(), from the theme files' track group): the window never draws the exchange colour.
#pragma once

#include "text/Text.h"

#include <juce_graphics/juce_graphics.h>

#include <array>
#include <optional>

namespace phazite
{
// The palette's colours, in the order tracks get them in turn: Okabe and Ito's (2008), which colour-blind users can tell
// apart, with grey instead of black so that it shows on dark backgrounds.
enum class TrackColourKey
{
    orange,
    skyBlue,
    bluishGreen,
    yellow,
    blue,
    vermilion,
    reddishPurple,
    gray
};

// A colour of the palette: its key; its word, as the song saves it ("skyBlue"), never shown; its name, for menus and screen
// readers, from the strings table; and its exchange colour, Classic's hue (Okabe and Ito's value), for where another program
// needs a colour (a DAWproject's export) and to find the key nearest to a colour from outside (getNearestTrackColour()).
struct TrackColour
{
    TrackColourKey key;
    const char* word;
    text::Text name;
    juce::Colour exchange;
};

// The palette, in TrackColourKey's order.
const std::array<TrackColour, 8>& getTrackColours();

// A key's word, name and exchange colour (getTrackColours()).
const char* getTrackColourWord (TrackColourKey);
text::Text getTrackColourName (TrackColourKey);
juce::Colour getExchangeColour (TrackColourKey);

// The key of a word ("skyBlue"), in any case ("SKYBLUE" too); nothing for a word that is none of the palette's.
std::optional<TrackColourKey> findTrackColourKey (const juce::String& word);

// The key whose exchange colour is nearest to a colour from outside (a DAWproject's track), by their distance in OKLab, a
// perceptual space (Björn Ottosson, 2020); of two as near, the first in the palette's order. Its alpha counts for nothing.
TrackColourKey getNearestTrackColour (juce::Colour);

// The palette's key at a place in its order, counted round: the colour the track at that row takes when it has none of its
// own, a new track's after the one above it, a new branch's.
TrackColourKey getTrackColourInTurn (int place);
} // namespace phazite
