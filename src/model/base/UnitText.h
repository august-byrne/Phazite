// SPDX-License-Identifier: AGPL-3.0-or-later
// What a value typed with a unit may end in, from the strings table's units (resources/strings/en/units.json), so that a
// value is read in the words it is shown in, in one place: its unit as shown ("{{value}} dB" gives "db"), in any case, and
// the other endings the unit's typed list holds ("cents, cent"). The typed values' readers, the model's
// (src/model/devices/ParameterHandle.cpp) and the controls' (src/ui/components/ValueText.cpp), drop them with dropUnit().
#pragma once

#include "text/Text.h"

#include <juce_core/juce_core.h>

namespace phazite
{
// The endings, in lower case, longest first: the unit's own, as a pattern shows it without its parts, then the typed list's.
// Either may be empty (Text()).
juce::StringArray getUnitEndings (text::Text shown, text::Text typed = {});

// Whether the text (in lower case) ends in one of them; if it does, the text without it, trimmed.
bool dropUnit (juce::String& text, text::Text shown, text::Text typed = {});

// Whether the text (in lower case) holds one of them anywhere; if it does, the text before the first, trimmed, whatever
// follows it: a level's "-6 dBFS" or "-6 dB(A)" reads as "-6 dB" did, as the controls' decibels always read.
bool cutAtUnit (juce::String& text, text::Text shown, text::Text typed = {});

// Whether the text (in lower case, trimmed) is one of a typed list's words, or the word shown, in any case.
bool isTypedWord (const juce::String& text, text::Text shown, text::Text typed = {});
} // namespace phazite
