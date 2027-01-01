// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Sound Generator's window shows (docs/design/sound-generator.md), which stands beside the song (app/SideWindow.h):
// what to make, in words or from a list and switches, and the set of sounds made, each a card: a click plays it, by itself or
// in its place in the song, a drag puts it on a track or a pad, and its buttons keep it, make it a favorite, lock it and make
// more like it. The sets are the generator's (services/SoundGenerator.h), and sound.generate, an assistant's command, makes
// them too.
#pragma once

#include "model/generator/SoundSets.h"
#include "model/generator/SoundTarget.h"
#include "services/SoundGenerator.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/SightWatcher.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class Previewer;
class ProjectContext;
class Settings;
class Swap;
} // namespace phazite

namespace phazite::ui
{
class SoundGeneratorPanel : public juce::Component,
                            public juce::DragAndDropContainer,
                            private juce::ChangeListener,
                            private DisplayTicker::Display
{
public:
    SoundGeneratorPanel (ProjectContext&, SoundGenerator&, Settings&, Previewer&);
    ~SoundGeneratorPanel() override; // which puts back what it tries in the song

    // Makes a set of what the window asks for.
    void generate();

    // Plays a sound of the set by itself, or where Try in the Song is on, on its pad there; and keeps it: where it is tried,
    // as the pad's sound, or else as a file of the project's.
    void play (std::size_t place);
    void keep (std::size_t place);

    void stop();                   // what it plays, and what it tries in the song, which goes back
    void takeKeys();               // the keys go to the words
    std::function<void()> onClose; // Escape, while it plays and tries nothing

    // The size its window opens at, and the least that shows everything in it.
    static constexpr int defaultWidth = 840, defaultHeight = 640;
    static constexpr int leastWidth = 720, leastHeight = 480;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    bool keyPressed (const juce::KeyPress&) override;

    // One sound of the set. Its waveform is a button; the rest are under it.
    class Card;

    // For tests.
    juce::TextEditor& getWordsField() noexcept { return wordsField; }
    juce::ComboBox& getKindBox() noexcept { return kindBox; }
    NumberField& getCountField() noexcept { return countField; }
    juce::TextButton& getGenerateButton() noexcept { return generateButton; }
    juce::TextButton& getBackButton() noexcept { return backButton; }
    juce::TextButton& getForwardButton() noexcept { return forwardButton; }
    juce::TextButton& getCharacterButton (SoundCharacter);
    juce::TextButton& getHoldButton (devices::drums::Trait);
    juce::ToggleButton& getTryButton() noexcept { return tryButton; }
    juce::String getMessage() const { return message.getText(); }
    int getNumCards() const noexcept { return (int) cards.size(); }
    Card& getCard (std::size_t place) { return *cards[place]; }

private:
    ProjectContext& context;
    SoundGenerator& generator;
    Settings& settings;
    Previewer& previewer;

    juce::TextEditor wordsField;
    juce::ComboBox kindBox;
    NumberField countField;
    juce::TextButton generateButton, backButton, forwardButton;
    juce::ToggleButton fitButton, tryButton;
    juce::Label countLabel, holdLabel, distanceLabel, setLabel, message;
    Fader distanceFader;
    std::array<std::unique_ptr<juce::TextButton>, allSoundCharacters.size()> characterButtons;
    std::array<std::unique_ptr<juce::TextButton>, devices::drums::numTraits> holdButtons;
    juce::Component grid;
    juce::Viewport viewport;
    std::vector<std::unique_ptr<Card>> cards;
    std::vector<devices::drums::DrumRecipe> shownRecipes; // the cards', in order

    std::optional<std::size_t> selected; // the sound played last, whose traits Hold holds
    std::optional<SoundTarget> target;   // where a sound would be tried now
    std::unique_ptr<Swap> swap;          // while one is
    std::optional<devices::drums::DrumRecipe> tried;
    juce::String triedOn;          // the track it is tried on: the selection may have moved to another since
    std::optional<int> playedLast; // the sound of this window's that the previewer played last (Previewer::getPlayNumber())
    bool showsNewSet = false;      // the set to come is one this window asked for
    SightWatcher sight { *this, [this] { sightChanged(); } };

    devices::drums::DrumKind getKind() const;
    const devices::drums::DrumRecipe* findRecipe (std::size_t place) const;
    void say (const juce::String&);
    void updateMessageTip(); // the whole message, where its line cuts it short
    void showPlaceholder();
    void showSet();      // the generator's set, its cards made again where its sounds are others
    void updateCards();  // which is selected, locked and a favorite
    void updateHolds();  // Hold's switches
    void updateTarget(); // Try in the Song's name, and whether it can
    void holdClicked (devices::drums::Trait);
    void moreLike (std::size_t place);
    void setFavorite (std::size_t place, bool);
    void startDrag (std::size_t place, juce::Component& source);
    bool tryInSong (std::size_t place);
    void putBack(); // what is tried, and nothing tried from then on
    bool isPlaying() const;
    void stopPlaying(); // this window's sound, never the browser's or another window's
    void escape();
    void sightChanged();
    void layOutCards();

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void tick() override; // where a sound would be tried, as the selection moves: about four times a second while it shows

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundGeneratorPanel)
};

class SoundGeneratorPanel::Card final : public juce::Component
{
public:
    Card (SoundGeneratorPanel&, std::size_t place, const SetSound&);

    // What of it changes while it shows.
    void update (bool isSelected, bool isLocked, bool isFavorite);

    void resized() override;

    // For tests.
    juce::Button& getPlayButton() noexcept { return wave; }
    juce::TextButton& getKeepButton() noexcept { return keepButton; }
    juce::TextButton& getLockButton() noexcept { return lockButton; }
    juce::TextButton& getMoreButton() noexcept { return moreButton; }
    juce::TextButton& getFavoriteButton() noexcept { return favoriteButton; }

private:
    // The waveform and what the sound is, which a click plays and a drag drags.
    class Wave final : public juce::Button
    {
    public:
        Wave (const juce::String& description, const SoundOutline&);

        std::function<void()> onDragOut;
        void setSelected (bool);

        void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        const SoundOutline outline;
        bool selected = false, draggedOut = false;
    };

    Wave wave;
    juce::TextButton keepButton, lockButton, moreButton, favoriteButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Card)
};
} // namespace phazite::ui
