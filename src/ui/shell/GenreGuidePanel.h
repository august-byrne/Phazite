// SPDX-License-Identifier: AGPL-3.0-or-later
// The Genre Guide (docs/design/getting-started.md): how the songs of a genre are usually built, to look up beside the song
// being made. A list of the genres; and of the one chosen, how fast its songs are, what their beat, bass and chords do and
// what sounds they use, a song's usual sections, drawn along it (OutlineStrip.h) and with a tip each, and the chord
// progressions common in it, the most typical first, in the song's key. Play plays the one selected in the song's tempo, over
// and over.
//
// It is for ideas (the owner, 2026-12-31): nothing here changes the song unless one of its two buttons is pressed. Use These
// Sections lays the sections out in the song, and Use These Chords... opens the Chord Progressions window at the progression
// selected; whoever makes the panel says how (app/GenreGuideWindow.h).
#pragma once

#include "OutlineStrip.h"
#include "model/base/NoteValues.h"
#include "model/chords/Progressions.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ListRowHover.h"
#include "ui/mixer/InspectorPage.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
class Previewer;
class ProjectContext;
} // namespace phazite

namespace phazite::ui
{
class GenreGuidePanel : public juce::Component,
                        private DisplayTicker::Display
{
public:
    GenreGuidePanel (ProjectContext&, Previewer&);
    ~GenreGuidePanel() override;

    // The genre shown, one of getBuiltInOutlines(): at first the one whose outline the song was laid out from last, or the
    // first. A progression that plays goes on as the new genre's first.
    void showGenre (const Outline&);
    const Outline& getGenre() const noexcept { return *genre; }

    // The progressions common in it, and the one selected.
    const std::vector<const Progression*>& getProgressions() const noexcept { return progressions; }
    const Progression* getSelectedProgression() const;

    // Plays the progression selected, in the song's key and tempo, or stops it.
    void play();
    void stop();
    bool isPlaying() const;

    std::function<void (const Outline&)> onUseSections;
    std::function<void (const Progression&, const juce::String& genre)> onUseProgression; // and one of the genres it is common in
    std::function<void()> onClose;                                                        // Escape, while nothing plays

    void takeKeys(); // the keys go to the list of genres, at the one shown

    // The size it opens at, with every genre in view, and the least that shows everything in it.
    static constexpr int defaultWidth = 1000, defaultHeight = 744;
    static constexpr int leastWidth = 860, leastHeight = 600;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;

    // For tests.
    juce::ListBox& getGenreList() noexcept { return genreList; }
    juce::ListBox& getSectionList() noexcept { return sectionList; }
    juce::ListBox& getProgressionList() noexcept { return progressionList; }
    OutlineStrip& getStrip() noexcept { return strip; }
    juce::TextButton& getPlayButton() noexcept { return playButton; }
    juce::TextButton& getUseSectionsButton() noexcept { return useSectionsButton; }
    juce::TextButton& getUseProgressionButton() noexcept { return useProgressionButton; }

private:
    class GenreRows;
    class SectionRows;
    class ProgressionRows;

    // One of the things said of a genre: its name ("Bass") and a sentence, on as many lines as it needs.
    struct Fact
    {
        juce::Label name;
        Paragraph text;
    };

    ProjectContext& context;
    Previewer& previewer;
    juce::File previewFile;
    const Outline* genre = nullptr;
    std::vector<const Progression*> progressions;
    Key key;                   // the song's, which the progressions show in
    bool showsPlaying = false; // what playButton says: Stop while the progression plays

    std::unique_ptr<juce::ListBoxModel> genreRows, sectionRows, progressionRows; // before the lists, which ask them
    juce::ListBox genreList, sectionList, progressionList;
    ListRowHover genreHover, sectionHover, progressionHover;

    juce::Label heading, structureTitle, structureLength, sectionsTitle, progressionsTitle, progressionsKey;
    Paragraph about;
    std::array<Fact, 5> facts; // the tempo, the beat, the bass, the chords and the sounds
    OutlineStrip strip;
    juce::TextButton playButton, useSectionsButton, useProgressionButton;

    void selectSection (int section); // in the list and in the picture
    void progressionSelected();
    void updateKey();
    void updateButtons();
    void useProgression();
    void moveBetweenLists (int by);

    // The song's key and whether the preview plays: about four times a second while it shows.
    void tick() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GenreGuidePanel)
};
} // namespace phazite::ui
