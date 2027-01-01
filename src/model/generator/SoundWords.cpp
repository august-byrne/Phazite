// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundWords.h"
#include "text/Text.h"

#include <PhaziteText/model-generator.h>

#include <algorithm>
#include <cstddef>
#include <span>

namespace phazite
{
namespace words = ::phazite::text::model::generator;

using devices::drums::DrumKind;
using devices::drums::Trait;

namespace
{
    // The table of words, each kind's and each character's, in lower case and with a space where a word may have a hyphen or
    // be two. It is what the generator listens for, in English, and is never shown.
    struct KindWords
    {
        DrumKind kind = DrumKind::kick;
        std::array<std::string_view, 13> listened {};
    };

    struct CharacterWords
    {
        SoundCharacter character = SoundCharacter::punchy;
        std::array<std::string_view, 12> listened {};
    };

    // not user text in the block below: the words the generator listens for
    constexpr std::array<KindWords, 9> kindTable {
        { { DrumKind::kick, { "kick", "kicks", "kick drum", "kick drums", "bass drum", "bass drums", "bd" } },
          { DrumKind::bass808, { "808", "808s", "808 bass", "808 kick", "808 kicks", "sub", "sub bass", "sub kick" } },
          { DrumKind::snare, { "snare", "snares", "snare drum", "snare drums", "sd" } },
          { DrumKind::clap, { "clap", "claps", "hand clap", "hand claps", "handclap", "handclaps" } },
          { DrumKind::closedHat,
            { "closed hat", "closed hats", "closed hi hat", "closed hi hats", "closed hihat", "closed hihats", "hat", "hats", "hi hat",
              "hi hats", "hihat", "hihats", "ch" } },
          { DrumKind::openHat, { "open hat", "open hats", "open hi hat", "open hi hats", "open hihat", "open hihats", "oh" } },
          { DrumKind::tom, { "tom", "toms", "tom tom", "tom toms", "tomtom", "tomtoms" } },
          { DrumKind::rim, { "rim", "rims", "rim shot", "rim shots", "rimshot", "rimshots", "side stick", "sidestick", "cross stick" } },
          { DrumKind::percussion, { "percussion", "percussive", "perc", "percs" } } }
    };

    // not user text in the block below: the words the generator listens for
    constexpr std::array<CharacterWords, 9> characterTable {
        { { SoundCharacter::punchy, { "punchy", "punchier", "punch", "hard", "harder", "hard hitting", "snappy", "knocking" } },
          { SoundCharacter::boomy, { "boomy", "boomier", "boom", "booming", "deep", "deeper", "big", "fat", "heavy", "round" } },
          { SoundCharacter::tight, { "tight", "tighter", "dry", "controlled" } },
          { SoundCharacter::dirty,
            { "dirty", "dirtier", "distorted", "distortion", "driven", "overdriven", "saturated", "crunchy", "gritty", "nasty" } },
          { SoundCharacter::dark, { "dark", "darker", "dull", "warm", "warmer", "mellow", "muffled" } },
          { SoundCharacter::bright, { "bright", "brighter", "crisp", "sharp", "sizzling", "shiny" } },
          { SoundCharacter::shortSound, { "short", "shorter", "quick", "stubby" } },
          { SoundCharacter::longSound, { "long", "longer", "ringing", "sustained", "lingering" } },
          { SoundCharacter::loFi, { "lo fi", "lofi", "low fi", "dusty", "vintage", "crushed", "bitcrushed", "bit crushed" } } }
    };

    // Words that ask for nothing by themselves, left out without a word about them, and those that turn the next one round.
    // not user text in the block below: the words the generator listens for
    constexpr std::array<std::string_view, 7> joiningWords { "a", "an", "the", "and", "with", "but", "some" };

    // not user text in the block below: the words the generator listens for
    constexpr std::array<std::string_view, 4> refusingWords { "not", "no", "without", "never" };

    constexpr std::size_t mostWordsInEntry = 3; // "closed hi hat"

    // One word as typed, in lower case, and which piece of the text between spaces and commas it came from.
    struct Token
    {
        juce::String word {};
        int piece = 0;
        bool used = false;
    };

    bool isAmong (const juce::String& word, std::span<const std::string_view> list)
    {
        return std::any_of (list.begin(), list.end(), [&word] (std::string_view each)
                            { return ! each.empty() && word == juce::String::fromUTF8 (each.data(), (int) each.size()); });
    }

    // Every run of letters and digits is a word: a hyphen parts two, as a space does.
    std::vector<Token> split (const juce::StringArray& pieces)
    {
        std::vector<Token> tokens;

        for (int piece = 0; piece < pieces.size(); ++piece)
        {
            juce::String word;

            const auto end = [&tokens, &word, piece]
            {
                if (word.isNotEmpty())
                    tokens.push_back ({ word.toLowerCase(), piece });

                word.clear();
            };

            for (auto letter = pieces[piece].getCharPointer(); ! letter.isEmpty(); ++letter)
            {
                if (juce::CharacterFunctions::isLetterOrDigit (*letter))
                    word << juce::String::charToString (*letter);
                else
                    end();
            }

            end();
        }

        return tokens;
    }

    juce::String joinWords (const std::vector<Token>& tokens, std::size_t start, std::size_t count)
    {
        juce::StringArray parts;

        for (std::size_t i = start; i < start + count; ++i)
            parts.add (tokens[i].word);

        return parts.joinIntoString (" ");
    }

    // A piece of the text as the generator says it back: without the marks around it.
    juce::String trimMarks (const juce::String& piece)
    {
        auto start = 0, end = piece.length();

        while (start < end && ! juce::CharacterFunctions::isLetterOrDigit (piece[start]))
            ++start;

        while (end > start && ! juce::CharacterFunctions::isLetterOrDigit (piece[end - 1]))
            --end;

        return piece.substring (start, end);
    }
} // namespace

//==============================================================================
std::string_view getSoundCharacterID (SoundCharacter character)
{
    // not user text in the block below: the names scripts give them by
    switch (character)
    {
        case SoundCharacter::punchy:
            return "punchy";
        case SoundCharacter::boomy:
            return "boomy";
        case SoundCharacter::tight:
            return "tight";
        case SoundCharacter::dirty:
            return "dirty";
        case SoundCharacter::dark:
            return "dark";
        case SoundCharacter::bright:
            return "bright";
        case SoundCharacter::shortSound:
            return "short";
        case SoundCharacter::longSound:
            return "long";
        case SoundCharacter::loFi:
            return "lo-fi";
    }

    return {};
}

std::optional<SoundCharacter> findSoundCharacter (std::string_view id)
{
    for (const auto character : allSoundCharacters)
        if (getSoundCharacterID (character) == id)
            return character;

    return std::nullopt;
}

juce::String getDrumKindName (DrumKind kind)
{
    switch (kind)
    {
        case DrumKind::kick:
            return words::kinds::kick;
        case DrumKind::bass808:
            return words::kinds::bass808;
        case DrumKind::snare:
            return words::kinds::snare;
        case DrumKind::clap:
            return words::kinds::clap;
        case DrumKind::closedHat:
            return words::kinds::closedHat;
        case DrumKind::openHat:
            return words::kinds::openHat;
        case DrumKind::tom:
            return words::kinds::tom;
        case DrumKind::rim:
            return words::kinds::rim;
        case DrumKind::percussion:
            return words::kinds::percussion;
    }

    return {};
}

juce::String getSoundCharacterName (SoundCharacter character)
{
    switch (character)
    {
        case SoundCharacter::punchy:
            return words::characters::punchy;
        case SoundCharacter::boomy:
            return words::characters::boomy;
        case SoundCharacter::tight:
            return words::characters::tight;
        case SoundCharacter::dirty:
            return words::characters::dirty;
        case SoundCharacter::dark:
            return words::characters::dark;
        case SoundCharacter::bright:
            return words::characters::bright;
        case SoundCharacter::shortSound:
            return words::characters::shortSound;
        case SoundCharacter::longSound:
            return words::characters::longSound;
        case SoundCharacter::loFi:
            return words::characters::loFi;
    }

    return {};
}

juce::String getTraitName (Trait trait)
{
    switch (trait)
    {
        case Trait::pitch:
            return words::traits::pitch;
        case Trait::bend:
            return words::traits::bend;
        case Trait::length:
            return words::traits::length;
        case Trait::attack:
            return words::traits::attack;
        case Trait::noise:
            return words::traits::noise;
        case Trait::tone:
            return words::traits::tone;
        case Trait::drive:
            return words::traits::drive;
        case Trait::grit:
            return words::traits::grit;
    }

    return {};
}

//==============================================================================
SoundWords readSoundWords (const juce::String& typed)
{
    const auto pieces = juce::StringArray::fromTokens (typed, " \t\r\n,;/+&", "");
    auto tokens = split (pieces);
    SoundWords read;
    std::size_t kindStart = 0, kindCount = 0; // the words the kind was read from

    for (std::size_t at = 0; at < tokens.size();)
    {
        if (isAmong (tokens[at].word, refusingWords))
        {
            ++at; // it and the word it refuses, both said back: "not a dark kick" refuses dark

            while (at < tokens.size() && isAmong (tokens[at].word, joiningWords))
                tokens[at++].used = true;

            ++at;
            continue;
        }

        if (isAmong (tokens[at].word, joiningWords))
        {
            tokens[at++].used = true;
            continue;
        }

        // The longest entry that starts here: "closed hat" rather than "hat".
        std::size_t taken = 0;

        for (auto count = std::min (mostWordsInEntry, tokens.size() - at); count > 0 && taken == 0; --count)
        {
            const auto phrase = joinWords (tokens, at, count);

            for (const auto& entry : kindTable)
            {
                if (! isAmong (phrase, entry.listened))
                    continue;

                // One set is of one kind: the first named, and the same one named twice is no other. But "808 snare" asks
                // for a snare: 808 gives way to another kind, and is said back.
                if (read.kind == DrumKind::bass808 && entry.kind != DrumKind::bass808)
                {
                    for (auto i = kindStart; i < kindStart + kindCount; ++i)
                        tokens[i].used = false;

                    read.kind.reset();
                }

                if (! read.kind.has_value())
                {
                    read.kind = entry.kind;
                    kindStart = at;
                    kindCount = count;
                }

                if (read.kind == entry.kind)
                    taken = count;

                break;
            }

            for (const auto& entry : characterTable)
            {
                if (taken > 0 || ! isAmong (phrase, entry.listened))
                    continue;

                if (std::find (read.characters.begin(), read.characters.end(), entry.character) == read.characters.end())
                    read.characters.push_back (entry.character);

                taken = count;
            }
        }

        for (std::size_t i = at; i < at + taken; ++i)
            tokens[i].used = true;

        at += std::max (taken, (std::size_t) 1);
    }

    // What wasn't used, a piece whole where nothing of it was ("glass-like"), else its words.
    for (int piece = 0; piece < pieces.size(); ++piece)
    {
        const auto isOfPiece = [piece] (const Token& token) { return token.piece == piece; };

        if (std::none_of (tokens.begin(), tokens.end(), isOfPiece))
            continue;

        if (std::none_of (tokens.begin(), tokens.end(), [&isOfPiece] (const Token& token) { return isOfPiece (token) && token.used; }))
        {
            read.unused.addIfNotAlreadyThere (trimMarks (pieces[piece]), true);
            continue;
        }

        for (const auto& token : tokens)
            if (isOfPiece (token) && ! token.used)
                read.unused.addIfNotAlreadyThere (token.word, true);
    }

    return read;
}
} // namespace phazite
