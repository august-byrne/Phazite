// SPDX-License-Identifier: AGPL-3.0-or-later
// The pane of the Project view with what listeners wrote about the song on its share links (services/ListenerNotes.h): all of
// it, in the song's order, the notes that were dealt with in their place too, muted, whatever of them the playlist shows. Each
// says which bar it is about, who wrote it and how many replies it has, over its words on one line, with a dot before it while
// there is something in it that the user hasn't seen; its box ticks it off, or takes the tick away; a click on the rest of it,
// or Return, goes to it, which opens it whole above the playlist's tracks (playlist/ListenerNotesLane.h); a right click has its
// commands. The one that is open there is the selected row. The pane is there only while the song has a link that hasn't
// ended, or notes.
#pragma once

#include "services/ListenerNotes.h"
#include "ui/components/ListRowHover.h"
#include "ui/components/SectionHeader.h"
#include "ui/input/CommandBridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace phazite::ui
{
class ListenerNotesPane : public juce::Component,
                          private juce::ListBoxModel,
                          private juce::ChangeListener
{
public:
    explicit ListenerNotesPane (CommandBridge&);
    ~ListenerNotesPane() override;

    // The notes it shows, which outlive this; without them, where Phazite has no sharing server, there is nothing to show.
    void setNotes (ListenerNotes*);

    // Goes to a note that was clicked: the window shows it in the playlist.
    std::function<void (const ListenerNotes::Name&)> onPicked;

    // Whether there is anything to show; how tall it is without its rows, and what they take, which scroll in less room; and
    // who places it is told when any of that changes, as the user folds it too.
    bool hasAny() const noexcept { return isUsed; }
    int getFixedHeight() const;
    int getRowsHeight() const;
    std::function<void()> onChange;

    void refreshTooltips(); // with the commands' keys, after the keymap changed

    // For tests: its header, its list, what a row says to screen readers, where its box is in the list, its menu, and what the
    // pane says without any.
    juce::Button& getSection() noexcept { return section; }
    juce::ListBox& getList() noexcept { return list; }
    int getNumNotes() const noexcept { return (int) rows.size(); }
    juce::String describeNote (int row) const;
    juce::Rectangle<int> getBoxPosition (int row) const;
    juce::PopupMenu getMenuFor (int row);
    juce::String getEmptyText() const { return empty.isVisible() ? empty.getText() : juce::String(); }

    void resized() override;

private:
    CommandBridge& commands;
    ListenerNotes* notes = nullptr;
    bool isUsed = false;
    std::vector<ListenerNotes::Note> rows; // as they were when it was told last, which is what the list has
    ListenerNotes::Name open;              // the one whose row is selected for being open in the playlist

    SectionHeader section;
    juce::ListBox list;
    juce::Label empty;
    ListRowHover hover;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { update(); }
    void update();
    void pick (int row);

    int getNumRows() override { return getNumNotes(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override { pick (row); }
    void deleteKeyPressed (int row) override;
    void selectedRowsChanged (int) override { list.repaint(); }
    juce::String getNameForRow (int row) override { return describeNote (row); }
    juce::String getTooltipForRow (int row) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNotesPane)
};
} // namespace phazite::ui
