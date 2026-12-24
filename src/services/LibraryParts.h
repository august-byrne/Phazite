// SPDX-License-Identifier: AGPL-3.0-or-later
// What Library.cpp and the files with parts of it (LibraryTags.cpp, LibraryKeptIndex.cpp, LibraryFavorites.cpp) share that
// Library.h doesn't show: the tags that aren't a sound's type, what a sound's name, folders and loop data say of it, a text in
// lowercase as search has it, and the start of a file, which a set knows it by.
#pragma once

#include "model/engine/AudioFiles.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <string>

namespace phazite
{
struct SoundFacts; // Library.h

namespace libraryInternal
{
    // Tags (LibraryItem::tags) besides a sound's type and Library::loopTag: what search matches, the filters compare and the
    // kept index saves, never shown as they are.
    inline constexpr const char* oneShotTag = "One-shot";      // not user text: a tag
    inline constexpr const char* presetTag = "Preset";         // not user text: a tag
    inline constexpr const char* instrumentTag = "Instrument"; // not user text: a tag
    inline constexpr const char* effectTag = "Effect";         // not user text: a tag

    std::string toLowerText (const juce::String& text);

    //==============================================================================
    // A sound's tags and key: what it is, from the words of its name and folders; a loop or a one-shot, its tempo and its
    // key, from them or from its loop data.
    struct SoundDescription
    {
        juce::StringArray tags;
        std::optional<SoundKey> key;
    };

    SoundDescription describeSound (const juce::File& file, const juce::File& root, const SoundFacts* facts);
    juce::String readStart (const juce::File& file);
} // namespace libraryInternal
} // namespace phazite
