// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerNotesPane.h"

#include "text/Text.h"
#include "ui/components/ListenerNoteText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-playlist.h>
#include <PhaziteText/ui-project.h>
#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::project::listenerNotesPane;
namespace lane = ::phazite::text::ui::playlist::listenerNotesLane;

namespace
{
    constexpr int mostLettersInRow = 200, mostLettersInTip = 600;
    constexpr int emptyHeight = 2 * ListRow::height; // as the view's other panes say that there is nothing

    // A row's parts: the dot of one that is new, before its box, in the column where the view's other panes have their icons,
    // and its two lines.
    struct RowParts
    {
        juce::Rectangle<int> dot, box, place, words;
    };

    RowParts getRowParts (juce::Rectangle<int> row)
    {
        RowParts parts;
        parts.dot = row.withWidth (SideBar::rowChevron);
        parts.box = row.removeFromLeft (SideBar::rowChevron + SideBar::chevronSize + SideBar::gap);
        row = row.withTrimmedRight (Space::s).reduced (0, Space::xs);
        parts.words = row.removeFromBottom (row.getHeight() * 5 / 9); // the larger letters
        parts.place = row;
        return parts;
    }
} // namespace

ListenerNotesPane::ListenerNotesPane (CommandBridge& bridge)
    : commands (bridge),
      section (::phazite::text::ui::components::listenerNote::title, SectionHeader::Style::pane),
      list (section.getName(), this),
      hover (list,
             [this] (int previous, int row)
             {
                 list.repaintRow (previous);
                 list.repaintRow (row);
             })
{
    section.set (section.getName(), {}, 0);
    section.addAction (Icon::reload, ::phazite::text::ui::playlist::commands::project::lookForListenerNotes::name,
                       [this] { commands.invoke ("project.lookForListenerNotes"); });
    section.onClick = [this]
    {
        resized();

        if (onChange != nullptr)
            onChange();
    };
    addAndMakeVisible (section);

    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setTitle (section.getName());
    list.setRowHeight (ListenerNoteTint::rowHeight);
    addAndMakeVisible (list);

    empty.setFont (juce::FontOptions (TextSize::small));
    empty.setJustificationType (juce::Justification::topLeft);
    empty.setText (words::empty, juce::dontSendNotification);
    setThemeColour (empty, juce::Label::textColourId, &Palette::textMuted);
    addChildComponent (empty);
    refreshTooltips();
}

ListenerNotesPane::~ListenerNotesPane()
{
    if (notes != nullptr)
        notes->removeChangeListener (this);
}

void ListenerNotesPane::refreshTooltips()
{
    section.setTooltip (words::sectionTip);
    list.setTooltip (words::listTip);
}

void ListenerNotesPane::setNotes (ListenerNotes* now)
{
    if (notes != nullptr)
        notes->removeChangeListener (this);

    notes = now;

    if (notes != nullptr)
        notes->addChangeListener (this);

    update();
}

//==============================================================================
void ListenerNotesPane::update()
{
    auto now = notes != nullptr ? notes->getAll() : std::vector<ListenerNotes::Note>();
    const auto canLook = notes != nullptr && notes->canLook();
    const auto numBefore = getNumNotes();
    const auto hasOther = now != rows;
    const auto wasUsed = std::exchange (isUsed, canLook || ! now.empty());
    rows = std::move (now);

    const auto numOpen = notes != nullptr ? notes->getNumOpen() : 0;
    section.set (section.getName(), numOpen == 0 && ! rows.empty() ? juce::String (words::allDone) : juce::String(), numOpen);
    section.setActionsAllowed (canLook);

    if (hasOther)
    {
        list.updateContent();
        list.repaint();
    }

    // The row of the note that is open, wherever it was opened; what the arrow keys selected stays otherwise.
    const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr;
    const auto name = chosen != nullptr ? chosen->name : ListenerNotes::Name();

    if (const auto isOther = std::exchange (open, name) != name; isOther || hasOther)
    {
        if (const auto row = std::ranges::find (rows, name, &ListenerNotes::Note::name); row != rows.end())
            list.selectRow ((int) std::distance (rows.begin(), row), ! isOther); // brought into view as it opens
        else
            list.deselectAllRows();
    }

    if (isUsed != wasUsed || getNumNotes() != numBefore)
    {
        resized();

        if (onChange != nullptr)
            onChange();
    }
}

int ListenerNotesPane::getFixedHeight() const
{
    return section.getPreferredHeight() + (section.getToggleState() && rows.empty() ? emptyHeight : 0);
}

int ListenerNotesPane::getRowsHeight() const
{
    return section.getToggleState() ? getNumNotes() * ListenerNoteTint::rowHeight : 0;
}

void ListenerNotesPane::resized()
{
    auto area = getLocalBounds();
    section.setBounds (area.removeFromTop (section.getPreferredHeight()));
    list.setVisible (section.getToggleState() && ! rows.empty());
    list.setBounds (area);
    empty.setVisible (section.getToggleState() && rows.empty());
    empty.setBounds (area.withTrimmedLeft (SideBar::fieldLeft - empty.getBorderSize().getLeft()).withTrimmedRight (SideBar::fieldRight));
}

//==============================================================================
juce::String ListenerNotesPane::describeNote (int row) const
{
    if (! juce::isPositiveAndBelow (row, getNumNotes()))
        return {};

    const auto& note = rows[(size_t) row];
    juce::String said (lane::placeAndWords (describeListenerNote (note.said), getWordsOnOneLine (note.said.text, mostLettersInRow)));

    if (note.said.isDone)
        said = words::doneNote (said);

    return note.isNew ? juce::String (words::newNote (said)) : said;
}

juce::String ListenerNotesPane::getTooltipForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, getNumNotes()))
        return {};

    const auto& note = rows[(size_t) row].said;
    return describeListenerNoteWithTime (note) + "\n" + getWordsOnOneLine (note.text, mostLettersInTip);
}

juce::Rectangle<int> ListenerNotesPane::getBoxPosition (int row) const
{
    return getRowParts (list.getRowPosition (row, true)).box;
}

void ListenerNotesPane::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumNotes()))
        return;

    const auto& p = getPalette (*this);
    const auto& note = rows[(size_t) row].said;
    const auto bounds = juce::Rectangle<int> (width, height);
    const auto isUnderPointer = row == hover.row;
    const auto textColour = drawListRow (g, *this, bounds.toFloat(), selected, isUnderPointer);
    const auto parts = getRowParts (bounds);

    auto column = parts.box;
    column.removeFromLeft (SideBar::rowChevron);
    const auto box =
        column.removeFromLeft (SideBar::chevronSize).toFloat().withSizeKeepingCentre (ButtonTint::tickBoxSize, ButtonTint::tickBoxSize);
    getLookAndFeel().drawTickBox (g, *this, box.getX(), box.getY(), box.getWidth(), box.getHeight(), note.isDone, true, isUnderPointer,
                                  false);

    if (rows[(size_t) row].isNew)
    {
        g.setColour (p.warning); // as its mark in the playlist
        g.fillEllipse (parts.dot.toFloat().withSizeKeepingCentre (ListenerNoteTint::newDot, ListenerNoteTint::newDot));
    }

    g.setColour (p.textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (describeListenerNote (note), parts.place, juce::Justification::centredLeft, true);
    g.setColour (note.isDone ? p.textMuted : textColour);
    g.setFont (juce::FontOptions (TextSize::body));
    g.drawText (getWordsOnOneLine (note.text, mostLettersInRow), parts.words, juce::Justification::centredLeft, true);
}

void ListenerNotesPane::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (row, getNumNotes()))
        return;

    if (e.mods.isPopupMenu())
    {
        getMenuFor (row).showMenuAsync (juce::PopupMenu::Options());
    }
    else if (getBoxPosition (row).contains (e.getEventRelativeTo (&list).getPosition()))
    {
        notes->setDone (ListenerNotes::Name (rows[(size_t) row].name), ! rows[(size_t) row].said.isDone);
        update(); // the tick shows with the click
    }
    else
    {
        pick (row);
    }
}

void ListenerNotesPane::pick (int row)
{
    if (juce::isPositiveAndBelow (row, getNumNotes()) && onPicked != nullptr)
        onPicked (ListenerNotes::Name (rows[(size_t) row].name));
}

void ListenerNotesPane::deleteKeyPressed (int row)
{
    if (! juce::isPositiveAndBelow (row, getNumNotes()))
        return;

    notes->choose (rows[(size_t) row].name);
    commands.invoke ("project.deleteListenerNote"); // which asks first
}

juce::PopupMenu ListenerNotesPane::getMenuFor (int row)
{
    juce::PopupMenu menu;

    if (juce::isPositiveAndBelow (row, getNumNotes()))
    {
        notes->choose (rows[(size_t) row].name); // the one its commands are about
        addCommandItems (
            menu, commands,
            { "project.listenerNoteDone", "project.replyToListenerNote", "project.openListenerNoteVersion", "project.deleteListenerNote" });
        menu.addSeparator();
    }

    addCommandItems (menu, commands, { "project.lookForListenerNotes", "project.allListenerNotesDone", "project.sharedSongs" });
    menu.addSeparator();
    addCommandItem (menu, commands, "view.listenerNotes");
    return menu;
}
} // namespace phazite::ui
