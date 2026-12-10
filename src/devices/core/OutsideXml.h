// SPDX-License-Identifier: AGPL-3.0-or-later
// XML from outside Phazite read by JUCE's reader (juce::parseXML()), which every such read goes through: a VST3's state
// as JUCE's block (sandbox/core/Vst3State.h), a keymap, what the settings file holds, a helper's description of a plug-in, a dragged plug-in's text. Here, in
// the layer every other may include, so that the sandbox and the helper read it the same. Phazite's own files (projects,
// versions, DAWprojects) are read by its own reader (model/base/internal/XmlReader.h).
#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <string_view>

namespace phazite::devices
{
// The element a text of XML holds, as juce::parseXML() reads it; none for a text that isn't XML, and none, unread, for one
// that holds a character reference left open (holdsOpenCharacterReference()) or declares a document type
// (holdsDocumentType()). JUCE's reader steps over the character that ends a hexadecimal reference ("&#x41") without
// looking at it, and where that is the text's end it reads on past the text, in memory that isn't the text's, until it
// meets a '<', a '&' or a zero; and it reads an entity's value from a document type as a text of its own, with its
// references expanded first, so one closed as written ("&#38;#x41") can end that text open. Every text these readers get
// is written by JUCE's XmlElement, which writes no document type, no CDATA and no comment, and closes every reference it
// writes. JUCE workaround W71 (docs/juce-workarounds.md). Any thread.
std::unique_ptr<juce::XmlElement> parseOutsideXml (const juce::String& text);

// Whether a text's bytes hold a character reference ("&#" and decimal digits, or "&#x" and hexadecimal ones) that isn't
// ended by its ';': one cut by the text's end or by any other character, one without a digit among them.
bool holdsOpenCharacterReference (std::string_view text) noexcept;

// Whether a text's bytes hold "<!DOCTYPE", in capitals or not, anywhere: a document type declared, whose entities JUCE's
// reader reads as texts of their own.
bool holdsDocumentType (std::string_view text) noexcept;
} // namespace phazite::devices
