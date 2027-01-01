// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GenreGuidePanel.h"
#include "model/base/RealPath.h"
#include "model/chords/ChordModel.h"
#include "model/project/ProjectContext.h"
#include "player/engine/Preview.h"
#include "text/Text.h"
#include "ui/components/ValueText.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace units = ::phazite::text::units;
namespace words = ::phazite::text::ui::shell;

namespace
{
    constexpr int genresWidth = 176;
    constexpr int headingHeight = 32;
    constexpr int titleHeight = 24;
    constexpr int factNameWidth = 64;
    constexpr int stripHeight = 88;
    constexpr int playWidth = 88;
    constexpr int useWidth = 176;

    // A section's row and a progression's: a line for its name and two under it.
    constexpr int nameHeight = 18, lineHeight = 16;
    constexpr int tallRowHeight = nameHeight + 2 * lineHeight + 2 * Space::xs;
    constexpr int swatchWidth = 4;

    juce::Font getBodyFont (int style = juce::Font::plain)
    {
        return juce::FontOptions (TextSize::body, style);
    }

    juce::Font getSmallFont()
    {
        return juce::FontOptions (TextSize::small);
    }

    int getTextWidth (const juce::Font& font, const juce::String& text)
    {
        return (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, text));
    }

    juce::Rectangle<int> getTallRowText (int width)
    {
        return juce::Rectangle<int> (width, tallRowHeight).reduced ((int) ListRow::inset + Space::s, Space::xs);
    }

    juce::TextLayout layOut (const juce::String& text, const juce::Font& font, juce::Colour colour, int width)
    {
        juce::AttributedString string;
        string.append (text, font, colour);
        string.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout layout;
        layout.createLayout (string, (float) juce::jmax (1, width));
        return layout;
    }

    void showText (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
    }

    std::function<void (int, int)> repaintRows (juce::ListBox& list)
    {
        return [&list] (int previous, int row)
        {
            list.repaintRow (previous);
            list.repaintRow (row);
        };
    }
} // namespace

//==============================================================================
class GenreGuidePanel::GenreRows final : public juce::ListBoxModel
{
public:
    explicit GenreRows (GenreGuidePanel& p)
        : panel (p)
    {
    }

    int getNumRows() override { return (int) getBuiltInOutlines().size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return;

        const juce::Rectangle<int> area (width, height);
        g.setColour (
            drawListRow (g, panel, area.toFloat(), selected, row == panel.genreHover.row, panel.genreList.hasKeyboardFocus (true)));
        g.setFont (getBodyFont());
        g.drawText (getNameForRow (row), area.reduced ((int) ListRow::inset + Space::s, 0), juce::Justification::centredLeft, true);
    }

    void selectedRowsChanged (int row) override
    {
        if (juce::isPositiveAndBelow (row, getNumRows()))
            panel.showGenre (getBuiltInOutlines()[(size_t) row]);
    }

    juce::String getNameForRow (int row) override
    {
        return juce::isPositiveAndBelow (row, getNumRows()) ? getBuiltInOutlines()[(size_t) row].name : juce::String();
    }

private:
    GenreGuidePanel& panel;
};

//==============================================================================
// A genre's sections: each with its colour, its name, its length and its tip.
class GenreGuidePanel::SectionRows final : public juce::ListBoxModel
{
public:
    explicit SectionRows (GenreGuidePanel& p)
        : panel (p)
    {
    }

    int getNumRows() override { return panel.genre != nullptr ? (int) panel.genre->sections.size() : 0; }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return;

        const auto& p = getPalette (panel);
        const auto& section = panel.genre->sections[(size_t) row];
        const auto ink = drawListRow (g, panel, juce::Rectangle<int> (width, height).toFloat(), selected, row == panel.sectionHover.row,
                                      panel.sectionList.hasKeyboardFocus (true));
        auto area = getTallRowText (width);
        g.setColour (getTrackHue (section.getColour(), panel));
        g.fillRoundedRectangle (area.removeFromLeft (swatchWidth).toFloat(), SectionTint::corner);
        area.removeFromLeft (Space::s);

        auto line = area.removeFromTop (nameHeight);
        g.setColour (p.textMuted);
        g.setFont (getSmallFont());
        const juce::String length (units::beats::bars (section.bars));
        g.drawText (length, line.removeFromRight (getTextWidth (getSmallFont(), length) + Space::xs), juce::Justification::centredRight,
                    false);
        g.setColour (ink);
        g.setFont (getBodyFont (juce::Font::bold));
        g.drawText (section.name, line, juce::Justification::centredLeft, true);

        layOut (section.tip, getSmallFont(), p.textMuted, area.getWidth()).draw (g, area.toFloat());
    }

    void selectedRowsChanged (int row) override { panel.selectSection (row); }

    juce::String getNameForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return {};

        const auto& section = panel.genre->sections[(size_t) row];
        return words::genreGuidePanel::section (section.name, units::beats::bars (section.bars), section.tip);
    }

    // The whole tip, where the row has no room for it.
    juce::String getTooltipForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return {};

        const auto& tip = panel.genre->sections[(size_t) row].tip;
        const auto width = getTallRowText (panel.sectionList.getVisibleRowWidth()).getWidth() - swatchWidth - Space::s;
        return layOut (tip, getSmallFont(), {}, width).getHeight() > 2.0f * lineHeight ? tip : juce::String();
    }

private:
    GenreGuidePanel& panel;
};

//==============================================================================
// The progressions common in a genre: each with its name and numerals, its chords in the song's key, and how it feels.
class GenreGuidePanel::ProgressionRows final : public juce::ListBoxModel
{
public:
    explicit ProgressionRows (GenreGuidePanel& p)
        : panel (p)
    {
    }

    int getNumRows() override { return (int) panel.progressions.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return;

        const auto& p = getPalette (panel);
        const auto& progression = *panel.progressions[(size_t) row];
        const auto ink = drawListRow (g, panel, juce::Rectangle<int> (width, height).toFloat(), selected, row == panel.progressionHover.row,
                                      panel.progressionList.hasKeyboardFocus (true));
        auto area = getTallRowText (width);
        auto line = area.removeFromTop (nameHeight);
        const auto nameFont = getBodyFont (juce::Font::bold);
        g.setColour (ink);
        g.setFont (nameFont);
        g.drawText (progression.name, line.removeFromLeft (getTextWidth (nameFont, progression.name) + Space::m),
                    juce::Justification::centredLeft, true);
        g.setColour (p.textMuted);
        g.setFont (getSmallFont());
        g.drawText (progression.describeNumerals(), line, juce::Justification::centredRight, true);

        g.setColour (ink);
        g.setFont (getBodyFont());
        g.drawText (describeChords (progression), area.removeFromTop (lineHeight), juce::Justification::centredLeft, true);
        g.setColour (p.textMuted);
        g.setFont (getSmallFont());
        g.drawText (progression.feel, area, juce::Justification::centredLeft, true);
    }

    void selectedRowsChanged (int) override { panel.progressionSelected(); }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        panel.progressionList.selectRow (row);
        panel.play();
    }

    void returnKeyPressed (int) override { panel.isPlaying() ? panel.stop() : panel.play(); }

    juce::String getNameForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return {};

        const auto& progression = *panel.progressions[(size_t) row];
        return words::progressionsPanel::rowName (progression.name, text::joinList (getChordNamesIn (progression, panel.key)),
                                                  progression.feel);
    }

    // All of its chords and numerals and how it feels, where the row has no room for one of them.
    juce::String getTooltipForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows()))
            return {};

        const auto& progression = *panel.progressions[(size_t) row];
        const auto width = getTallRowText (panel.progressionList.getVisibleRowWidth()).getWidth();
        const auto chords = describeChords (progression), numerals = progression.describeNumerals();
        const auto name = getTextWidth (getBodyFont (juce::Font::bold), progression.name) + Space::m;
        const auto fits = getTextWidth (getBodyFont(), chords) <= width && name + getTextWidth (getSmallFont(), numerals) <= width
                          && getTextWidth (getSmallFont(), progression.feel) <= width;
        return fits ? juce::String() : chords + "\n" + numerals + "\n" + progression.feel;
    }

private:
    GenreGuidePanel& panel;

    juce::String describeChords (const Progression& progression) const
    {
        return getChordNamesIn (progression, panel.key).joinIntoString (" - ");
    }
};

//==============================================================================
GenreGuidePanel::GenreGuidePanel (ProjectContext& c, Previewer& p)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 4.0),
      context (c),
      previewer (p),
      previewFile (getTemporaryFolder().getChildFile ("Phazite genre guide.mid")),
      key (getLaneKeyAt (c, {})),
      genreRows (std::make_unique<GenreRows> (*this)),
      sectionRows (std::make_unique<SectionRows> (*this)),
      progressionRows (std::make_unique<ProgressionRows> (*this)),
      genreList (words::genreGuidePanel::titles::genres, genreRows.get()),
      sectionList (words::genreGuidePanel::titles::sections, sectionRows.get()),
      progressionList (words::genreGuidePanel::titles::progressions, progressionRows.get()),
      genreHover (genreList, repaintRows (genreList)),
      sectionHover (sectionList, repaintRows (sectionList)),
      progressionHover (progressionList, repaintRows (progressionList)),
      playButton (words::progressionsPanel::play::play),
      useSectionsButton (words::genreGuidePanel::controls::useSections),
      useProgressionButton (words::genreGuidePanel::controls::useProgression)
{
    setTitle (words::genreGuidePanel::titles::genreGuide);
    setOpaque (true);
    setWantsKeyboardFocus (true); // a click beside its lists keeps the keys here

    heading.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    showText (structureTitle, words::genreGuidePanel::titles::structure);
    showText (sectionsTitle, words::genreGuidePanel::titles::sections);
    showText (progressionsTitle, words::genreGuidePanel::titles::progressions);

    for (auto* title : { &structureTitle, &sectionsTitle, &progressionsTitle })
        title->setFont (getBodyFont (juce::Font::bold));

    for (auto* detail : { &structureLength, &progressionsKey })
        detail->setFont (getBodyFont());

    const std::array<juce::String, 5> names { words::genreGuidePanel::facts::tempo, words::genreGuidePanel::facts::beat,
                                              words::genreGuidePanel::facts::bass, words::genreGuidePanel::facts::chords,
                                              words::genreGuidePanel::facts::sounds };

    for (size_t i = 0; i < facts.size(); ++i)
    {
        showText (facts[i].name, names[i]);
        facts[i].name.setFont (getBodyFont());
        addAndMakeVisible (facts[i].name);
        addAndMakeVisible (facts[i].text);
    }

    for (auto* label : { &heading, &structureTitle, &structureLength, &sectionsTitle, &progressionsTitle, &progressionsKey })
        label->setBorderSize ({});

    for (auto& fact : facts)
        fact.name.setBorderSize ({});

    strip.setTooltip (words::genreGuidePanel::tooltips::structure);
    strip.onSelect = [this] (int section) { selectSection (section); };

    for (auto* list : { &genreList, &sectionList, &progressionList })
    {
        list->setTitle (list->getName());
        list->setMultipleSelectionEnabled (false);
        list->setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    }

    genreList.setRowHeight (ListRow::height);
    sectionList.setRowHeight (tallRowHeight);
    progressionList.setRowHeight (tallRowHeight);

    setButtonIntent (playButton, ButtonIntent::toggle);
    playButton.setTooltip (words::genreGuidePanel::tooltips::plays);
    playButton.onClick = [this] { isPlaying() ? stop() : play(); };

    setButtonIntent (useSectionsButton, ButtonIntent::act);
    useSectionsButton.setTooltip (words::genreGuidePanel::tooltips::useSections);
    useSectionsButton.onClick = [this]
    {
        if (onUseSections != nullptr)
            onUseSections (*genre);
    };

    setButtonIntent (useProgressionButton, ButtonIntent::open);
    useProgressionButton.setTooltip (
        words::genreGuidePanel::tooltips::useProgression (words::progressionsPanel::titles::chordProgressions));
    useProgressionButton.onClick = [this] { useProgression(); };

    for (auto* component : std::initializer_list<juce::Component*> {
             &genreList, &heading, &about, &structureTitle, &structureLength, &strip, &sectionsTitle, &sectionList, &progressionsTitle,
             &progressionsKey, &progressionList, &useSectionsButton, &playButton, &useProgressionButton })
        addAndMakeVisible (component);

    lookAndFeelChanged();
    showText (progressionsKey, words::genreGuidePanel::inKey (describeKey (key)));

    const auto* applied = getAppliedOutline (context);
    showGenre (applied != nullptr ? *applied : getBuiltInOutlines().front());
}

GenreGuidePanel::~GenreGuidePanel()
{
    stop();
}

//==============================================================================
void GenreGuidePanel::showGenre (const Outline& newGenre)
{
    if (std::exchange (genre, &newGenre) == &newGenre)
        return;

    const auto bpm = [] (int tempo) { return formatTempo (tempo); };
    showText (heading, genre->name);
    showText (about, genre->description);
    showText (facts[0].text, words::genreGuidePanel::tempo (bpm (genre->tempo.usual), genre->tempo.slowest, genre->tempo.fastest));
    showText (facts[1].text, genre->beat);
    showText (facts[2].text, genre->bass);
    showText (facts[3].text, genre->chords);
    showText (facts[4].text, genre->sounds);
    showText (structureLength, words::genreGuidePanel::length (units::beats::bars (genre->getLengthInBars()),
                                                               formatDuration (genre->getLengthInSeconds()), bpm (genre->tempo.usual)));

    if (const auto row = (int) (genre - getBuiltInOutlines().data()); genreList.getSelectedRow() != row)
        genreList.selectRow (row);

    strip.setOutline (*genre);
    sectionList.deselectAllRows();
    sectionList.updateContent();
    sectionList.scrollToEnsureRowIsOnscreen (0);
    sectionList.repaint();

    progressions = findCommonProgressions (genre->progressionGenres, genre->typicalProgressions);
    progressionList.deselectAllRows();
    progressionList.updateContent();
    progressionList.selectRow (0); // which plays on, if one was playing
    progressionList.repaint();

    resized(); // what is said of it takes other heights
}

void GenreGuidePanel::selectSection (int section)
{
    strip.setSelected (section);

    if (sectionList.getSelectedRow() != section)
        sectionList.selectRow (section);
}

//==============================================================================
const Progression* GenreGuidePanel::getSelectedProgression() const
{
    const auto row = progressionList.getSelectedRow();
    return juce::isPositiveAndBelow (row, (int) progressions.size()) ? progressions[(size_t) row] : nullptr;
}

void GenreGuidePanel::progressionSelected()
{
    // A progression that plays goes on as the one selected.
    if (isPlaying() && getSelectedProgression() != nullptr)
        play();

    updateButtons();
}

void GenreGuidePanel::play()
{
    if (const auto* progression = getSelectedProgression(); progression != nullptr && context.hasProject())
        if (writeProgressionPreview (context, *progression, {}, previewFile))
            previewer.play (previewFile, context);

    updateButtons();
}

void GenreGuidePanel::stop()
{
    if (isPlaying())
        previewer.stop();

    updateButtons();
}

bool GenreGuidePanel::isPlaying() const
{
    return previewer.isPlaying() && previewer.getFile() == previewFile;
}

void GenreGuidePanel::useProgression()
{
    const auto* progression = getSelectedProgression();

    if (progression == nullptr || onUseProgression == nullptr)
        return;

    stop(); // the window that opens plays its own

    for (const auto& common : genre->progressionGenres)
        if (progression->genres.contains (common))
        {
            onUseProgression (*progression, common);
            return;
        }
}

void GenreGuidePanel::updateButtons()
{
    const auto playing = isPlaying();
    const auto hasOne = getSelectedProgression() != nullptr && context.hasProject();

    if (std::exchange (showsPlaying, playing) != playing)
        playButton.setButtonText (playing ? words::progressionsPanel::play::stop : words::progressionsPanel::play::play);

    playButton.setEnabled (hasOne || playing);
    useProgressionButton.setEnabled (hasOne);
    useSectionsButton.setEnabled (context.hasProject());
}

void GenreGuidePanel::updateKey()
{
    showText (progressionsKey, words::genreGuidePanel::inKey (describeKey (key)));
    progressionList.updateContent(); // what its rows are called
    progressionList.repaint();
}

void GenreGuidePanel::tick()
{
    // The key changed in the chord lane, or another project opened; and the preview stopped elsewhere (the browser plays another
    // sound).
    if (const auto now = getLaneKeyAt (context, {}); now != key)
    {
        key = now;
        updateKey();
    }

    updateButtons();
}

//==============================================================================
void GenreGuidePanel::takeKeys()
{
    genreList.scrollToEnsureRowIsOnscreen (genreList.getSelectedRow());
    genreList.grabKeyboardFocus();
}

void GenreGuidePanel::moveBetweenLists (int by)
{
    const std::array<juce::ListBox*, 3> lists { &genreList, &sectionList, &progressionList };
    const auto from = std::find_if (lists.begin(), lists.end(), [] (const juce::ListBox* list) { return list->hasKeyboardFocus (true); });

    // From elsewhere, to the genres.
    if (from == lists.end())
        genreList.grabKeyboardFocus();
    else if (const auto to = (int) (from - lists.begin()) + by; juce::isPositiveAndBelow (to, (int) lists.size()))
        lists[(size_t) to]->grabKeyboardFocus();
}

bool GenreGuidePanel::keyPressed (const juce::KeyPress& pressed)
{
    if (pressed == juce::KeyPress::escapeKey)
    {
        // What plays stops first, as in the browser.
        if (isPlaying())
            stop();
        else if (onClose != nullptr)
            onClose();

        return true;
    }

    // From list to list; and nothing in the song goes from here. Every other key is the window's.
    if (pressed == juce::KeyPress::leftKey || pressed == juce::KeyPress::rightKey)
    {
        moveBetweenLists (pressed == juce::KeyPress::rightKey ? 1 : -1);
        return true;
    }

    return pressed == juce::KeyPress::deleteKey || pressed == juce::KeyPress::backspaceKey;
}

void GenreGuidePanel::focusOfChildComponentChanged (FocusChangeType)
{
    // A row selected is brighter in the list that has the keys.
    for (auto* list : { &genreList, &sectionList, &progressionList })
        list->repaint();
}

//==============================================================================
void GenreGuidePanel::lookAndFeelChanged()
{
    for (auto* label : { &structureLength, &progressionsKey })
        setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);

    for (auto& fact : facts)
        setThemeColour (fact.name, juce::Label::textColourId, &Palette::textMuted);

    repaint();
}

void GenreGuidePanel::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (genresWidth, 0, 1, getHeight());
}

void GenreGuidePanel::resized()
{
    auto area = getLocalBounds();
    genreList.setBounds (area.removeFromLeft (genresWidth).reduced (0, Space::s));
    area.removeFromLeft (1);
    area.reduce (Space::xl, Space::l);

    heading.setBounds (area.removeFromTop (headingHeight));
    about.setBounds (area.removeFromTop (about.getHeightFor (area.getWidth())));
    area.removeFromTop (Space::m);

    for (auto& fact : facts)
    {
        auto row = area.removeFromTop (fact.text.getHeightFor (area.getWidth() - factNameWidth));
        fact.name.setBounds (row.removeFromLeft (factNameWidth).removeFromTop (nameHeight));
        fact.text.setBounds (row);
        area.removeFromTop (Space::xs);
    }

    // A title, with what is said beside it.
    const auto placeTitle = [] (juce::Rectangle<int> row, juce::Label& title, juce::Label* detail)
    {
        title.setBounds (row.removeFromLeft (getTextWidth (title.getFont(), title.getText()) + Space::xs));

        if (detail != nullptr)
            detail->setBounds (row.withTrimmedLeft (Space::xs));
    };

    area.removeFromTop (Space::s);
    placeTitle (area.removeFromTop (titleHeight), structureTitle, &structureLength);
    area.removeFromTop (Space::xs);
    strip.setBounds (area.removeFromTop (stripHeight));
    area.removeFromTop (Space::m);

    // The sections and the progressions side by side, each list with its buttons under it.
    auto sections = area.removeFromLeft ((area.getWidth() - Space::l) / 2);
    area.removeFromLeft (Space::l);
    placeTitle (sections.removeFromTop (titleHeight), sectionsTitle, nullptr);
    placeTitle (area.removeFromTop (titleHeight), progressionsTitle, &progressionsKey);

    auto sectionButtons = sections.removeFromBottom (controlHeight), progressionButtons = area.removeFromBottom (controlHeight);
    sections.removeFromBottom (Space::s);
    area.removeFromBottom (Space::s);

    // Their rows' text under their titles: a list's rows start further in.
    const auto inset = (int) ListRow::inset + Space::s;
    sectionList.setBounds (sections.withLeft (sections.getX() - inset));
    progressionList.setBounds (area.withLeft (area.getX() - inset));

    useSectionsButton.setBounds (sectionButtons.removeFromLeft (useWidth));
    playButton.setBounds (progressionButtons.removeFromLeft (playWidth));
    useProgressionButton.setBounds (progressionButtons.removeFromRight (useWidth));
}
} // namespace phazite::ui
