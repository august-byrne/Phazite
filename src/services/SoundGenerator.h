// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound generator as the app owns it (docs/design/sound-generator.md): the set of sounds shown now and those before it,
// which of them are locked, the traits held, and what a sound is kept as. Its window (ui/shell/SoundGeneratorPanel.h) and
// the command an assistant runs (sound.generate, below) make their sets with the same generate(), so that both give the same
// sounds. The sounds themselves are the model's (model/generator/SoundSets.h). Message thread only.
#pragma once

#include "model/generator/SoundRecipes.h"
#include "model/generator/SoundSets.h"
#include "model/generator/SoundWords.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
class CommandRegistry;
class Library;
class ProjectContext;
class Settings;

// Tells its listeners (juce::ChangeBroadcaster) when the set shown, a lock, a held trait or a favorite changes.
class SoundGenerator final : public juce::ChangeBroadcaster
{
public:
    // The favorites' files go in favoritesFolder, which is made with the first of them.
    SoundGenerator (Settings&, Library&, const juce::File& favoritesFolder);
    ~SoundGenerator() override; // and the files made for dragging (getTemporaryFile())

    // Documents/Phazite/Generated Sounds, beside the presets.
    static juce::File getDefaultFavoritesFolder();

    //==============================================================================
    struct Ask
    {
        std::optional<devices::drums::DrumKind> kind {}; // used where the words name none
        std::vector<SoundCharacter> characters {};       // and those the words name
        juce::String words {};
        std::optional<int> seed {};  // none: the next one, which the settings count
        std::optional<int> count {}; // none: as many as the settings say (Settings::soundsPerSet)
        bool fitToSong = true;       // to the open project's key and tempo at its start

        // A sound to vary by a distance (SoundSets.h), in place of a kind, characters and words.
        std::optional<devices::drums::DrumRecipe> around {};
        int distance = defaultDistance;
    };

    static constexpr int defaultDistance = 200;

    struct Set
    {
        devices::drums::DrumKind kind = devices::drums::DrumKind::kick;
        std::vector<SoundCharacter> characters {};
        juce::StringArray unusedWords {}; // of those typed, the words nothing came of (SoundWords.h)
        int seed = 1;
        std::vector<SetSound> sounds {};
    };

    // Makes a set, which is shown now, after every other: the sounds locked in the set shown until now stay in it, and the
    // traits held are as they are held in each sound made. Fails, making none, where neither the kind nor the words say what
    // drum to make. The same ask gives the same sounds while the same are locked and held, and the song's key and tempo stay.
    juce::Result generate (const Ask&, const ProjectContext&);

    // "More like this": a set that varies a sound of the set shown, by a distance from 0 to devices::drums::traitMost.
    juce::Result generateLike (std::size_t place, int distance, bool fitToSong, const ProjectContext&);

    // The set shown now, or nullptr before the first; and back and forth through the sets of this run, the newest last. The
    // oldest go once there are more than mostSets.
    static constexpr std::size_t mostSets = 100;
    const Set* getSet() const noexcept;
    bool canGoBack() const noexcept { return shown > 0; }
    bool canGoForward() const noexcept { return shown + 1 < sets.size(); }
    void goBack();
    void goForward();

    //==============================================================================
    // A locked sound stays while the rest are made again.
    void setLocked (std::size_t place, bool);

    // A trait held at a value in every sound made from then on, or let go.
    void setHeld (devices::drums::Trait, std::optional<int>);
    std::optional<int> getHeld (devices::drums::Trait) const;

    // The sound's file in the open project's Generated folder, listed first in the browser's Recent, for the user to use when
    // they want it: a change to no song.
    SavedSound keep (std::size_t place, const ProjectContext&);

    // A favorite is a file in the favorites' folder with the browser's star. No longer a favorite, its file stays, as any
    // sound's does. The error, or empty.
    juce::String setFavorite (std::size_t place, bool);
    bool isFavorite (std::size_t place) const;

    // The sound as a file that lasts until Phazite closes, for dragging it into the song, which copies it, and for trying it
    // there.
    SavedSound getTemporaryFile (std::size_t place);

private:
    Settings& settings;
    Library& library;
    juce::File favoritesFolder, temporaryFolder;
    std::vector<Set> sets; // the oldest first
    std::size_t shown = 0;
    std::array<std::optional<int>, devices::drums::numTraits> held {};
    std::vector<std::pair<devices::drums::DrumRecipe, juce::File>> favorites; // those starred in this run

    const devices::drums::DrumRecipe* findRecipe (std::size_t place) const noexcept;
    int takeNextSeed();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundGenerator)
};

// Registers sound.generate, for scripts and an assistant: it makes a set as the window does, which then shows it, and gives
// the set back, each sound with its recipe and what it is, and the words it didn't use. It changes nothing of the song.
void addSoundGeneratorCommands (CommandRegistry&, SoundGenerator&, const ProjectContext&);
} // namespace phazite
