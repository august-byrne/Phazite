// SPDX-License-Identifier: AGPL-3.0-or-later
// How Phazite writes a song as text, the same in a project file (model/project/internal/Project.h) and in a version's
// pieces (model/versions/internal/SongPieces.h), so that the same song always writes the same text (docs/project-format.md):
// each value in one way, bytes in standard base 64, and elements as XML that any XML reader takes. Plain functions, for any
// thread.
#pragma once

#include "model/base/Beats.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Held.h"

#include <juce_data_structures/juce_data_structures.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
namespace schema
{
    class PropertyDescription; // SchemaDescription.h
}

// A value's text. A string as it is, without the characters XML 1.0 can't hold (the controls below 32 but tab, line feed
// and carriage return); true and false as 1 and 0; a whole number below 10^15 in its digits, without ".0", whatever type
// holds it; a float's value in the fewest digits that read back as that float ("0.3", not "0.300000011920929"); and any
// other number in 15 significant digits, as C's printf writes "%.15g" ("0.3" for 0.1 + 0.2), so that what arithmetic
// leaves past them is no change. std::to_chars writes both, the same on every computer.
juce::String writeValue (const juce::var&);

// A number's text as writeValue() writes a double's, into a buffer of the caller's (no String made: a song's text writes
// many, and isSameValue() compares many).
using NumberText = std::array<char, 48>;
std::string_view writeNumber (double, NumberText&);

// Whether two values write the same text: a number read from a file as text, and the same number set by the model, are the
// same value, and so are two numbers that differ only past what is written.
bool isSameValue (const juce::var&, const juce::var&);
bool isSameValue (const Held&, const juce::var&);

// A value's number as the song reads one, the one reading of a number an element holds, the same wherever the song reads
// one: the loader's (model/project/internal/SongLoader.h: makeDocumentConsistent()), and every reader of an element's numbers into the
// song's values (ClipsValue.h, ClipNotesValue.h, TempoMapValue.h, CurveValues.h). A number's own value (a switch's as 1 or
// 0); text that is a number and nothing else, trimmed, as std::from_chars reads it, which reads every double's text as that
// double (a subnormal's too, "1e-321", which juce::String::getDoubleValue() reads as 0), "nan" and "inf" as those; infinity
// for text that is a number past what a double holds or too near 0 for one ("1e999", "1e-400"); none for anything else
// ("0x10", "4abc", an empty text). What is no finite number each reader then takes as its description's fallback.
std::optional<double> readValueNumber (const juce::var&);

// A number of an element (a note's, a controller's value's, a clip's, a warp marker's) as its value holds it: the property's own,
// read as the loader reads it (readValueNumber(), so that a text reads as the same number wherever it is read: "1e-321" as that
// subnormal, never as 0), kept within what its description gives (model/base/internal/Schema.h); and where the element has none,
// or what it has is no finite number, what the description gives for one that is no number (a velocity of 100, a pitch of 60, a
// length of a beat), else 0. A value always has one, so a note without a velocity in a file from others reads with its fallback
// (tests/FuzzTests.cpp found one). What the notes' and the clips' conversions read their numbers with (ClipNotesValue.h,
// ClipsValue.h).
double readDescribed (const Held& held, const schema::PropertyDescription&);
double readDescribed (const juce::var& held, const schema::PropertyDescription&);
double readDescribed (const juce::ValueTree& element, const schema::PropertyDescription&);

template <ElementView View>
double readDescribed (const View& element, const schema::PropertyDescription& property)
{
    return readDescribed (element[property], property);
}

// A finite number kept as a range (Schema.h) gives: made whole where the range is whole, brought within its ends, and where it
// is one of powers of two (a time signature's note value), the nearest of them. The one rule of ranges: the loader keeps a
// file's numbers by it (SongLoader.h: makeDocumentConsistent()), the readers read theirs by it (readDescribed()) and the edits
// keep theirs by it (keepDescribed()).
double keepRanged (double, const schema::Range&);

// Whether a finite number lies outside a range, made whole first where the range is whole: what goes where the description
// says one outside it goes (Range::outsideGoes: a MIDI link's controller). The loader's rule and the readers' alike.
bool isOutsideRange (double, const schema::Range&);

// A number an edit sets, kept within what its description gives (Schema.h), as readDescribed() keeps a finite number it reads:
// the one rule of the readers and the writers, so that an edit never leaves a value the song can't hold, and a writer writes
// what the song holds (a beat past schema::maxBeats was saved where it was made and opened at maxBeats: known bug 247 until
// 2026-11-24). A beat the same, in its own type: what each area's writer keeps a beat it sets within, where its next value is
// made (ClipsValue.h: keepClipNumbersDescribed(); SectionsValue.h: keepSectionsHeld(); model/transport/Tempo.cpp,
// model/chords/Chords.cpp, model/automation/Automation.cpp, model/notes/Notes.cpp).
double keepDescribed (double, const schema::PropertyDescription&);
BeatPosition keepDescribed (BeatPosition, const schema::PropertyDescription&);
BeatDuration keepDescribed (BeatDuration, const schema::PropertyDescription&);

// How far an edit that moves a group of items together moves them: the distance given, as far as the earliest and the latest
// of what it moves (the beats one description bounds) can go within its range, so that the distances inside the group are
// kept rather than piled up at an end (a nudge, a paste, a duplicate past the song's last beat), as the edits keep a group
// from going before beat 0. A group already past an end goes no farther past it.
BeatDuration keepDistanceDescribed (BeatDuration distance, BeatPosition earliest, BeatPosition latest, const schema::PropertyDescription&);

// Bytes as text, in base 64 as RFC 4648 has it (with "=" to fill the last group); and back, nothing for text that isn't
// base 64 of some bytes.
juce::String writeBytes (const juce::MemoryBlock&);
std::optional<juce::MemoryBlock> readBytes (const juce::String&);

// A value as an XML attribute holds it: & < > and " as entities, a tab and the line ends as character references (so that
// they come back), the characters XML can't hold left out, and everything else as it is, in UTF-8.
void writeEscaped (juce::OutputStream&, const juce::String&);
void appendEscaped (std::string&, const juce::String&); // the same, appended to a text's bytes

// An element's properties as text, in the order of their names (the bytes of their UTF-8, which for Phazite's names is
// their alphabetical order).
using PropertyTexts = std::vector<std::pair<juce::String, juce::String>>;
PropertyTexts getPropertyTexts (const juce::ValueTree&);
void sortByName (PropertyTexts&);

// An element's start tag, "<TYPE" with its properties, as a version's piece writes it: on one line, a space before each
// property. The caller ends it ("/>" or ">").
void writeStartTag (juce::OutputStream&, const juce::String& type, const PropertyTexts& sortedProperties);

// An element and everything in it as a project file holds it: an XML declaration, then each element on a line of its own,
// indented two spaces a level; each property on a line of its own, the first beside the element's type and the others
// under it; lines ending in a line feed.
void writeProjectText (juce::OutputStream&, const juce::ValueTree&);

} // namespace phazite
