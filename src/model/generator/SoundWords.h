// SPDX-License-Identifier: AGPL-3.0-or-later
// The words the sound generator knows (docs/design/sound-generator.md): the kinds of drum, and the words for their
// character. Text typed is looked up in a table (SoundWords.cpp), word by word: what it names is used, and every other word
// is given back, so that the generator can say which words it didn't use. No model reads it.
#pragma once

#include "devices/drums/DrumRecipe.h"

#include <juce_core/juce_core.h>

#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace phazite
{
enum class SoundCharacter
{
    punchy,
    boomy,
    tight,
    dirty,
    dark,
    bright,
    shortSound,
    longSound,
    loFi
};

inline constexpr std::array<SoundCharacter, 9> allSoundCharacters {
    SoundCharacter::punchy, SoundCharacter::boomy,      SoundCharacter::tight,     SoundCharacter::dirty, SoundCharacter::dark,
    SoundCharacter::bright, SoundCharacter::shortSound, SoundCharacter::longSound, SoundCharacter::loFi
};

// The names scripts give them by ("punchy", "short", "lo-fi"), never shown, and back.
std::string_view getSoundCharacterID (SoundCharacter);
std::optional<SoundCharacter> findSoundCharacter (std::string_view id);

// As they are shown, from the strings table: "Closed Hat", "Lo-fi", "Attack".
juce::String getDrumKindName (devices::drums::DrumKind);
juce::String getSoundCharacterName (SoundCharacter);
juce::String getTraitName (devices::drums::Trait);

// What a text asks for: the first kind of drum it names, the characters it names, each once, in the order they were typed,
// and the words nothing came of, as they were typed: those the table doesn't have, a second kind of drum, and a "not"
// with the word after it, since the generator can't ask for a sound without something.
struct SoundWords
{
    std::optional<devices::drums::DrumKind> kind {};
    std::vector<SoundCharacter> characters {};
    juce::StringArray unused {};
};

SoundWords readSoundWords (const juce::String& typed);
} // namespace phazite
