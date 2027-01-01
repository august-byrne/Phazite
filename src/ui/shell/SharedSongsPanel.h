// SPDX-License-Identifier: AGPL-3.0-or-later
// The songs this copy of Phazite shares by links (services/Sharing.h), how many of those that can be at a time, and for each
// the mix its listeners hear first, when it was shared, how many there are and how many stems it has, how many notes they left
// and how many of those are ticked off, and when it ends; with its link to copy, its page to open, and a way to stop sharing it,
// which it asks about first. It asks the sharing server as it opens and after each change, and says why where it can't. The
// Shared Songs window, or a page of the Export window (ExportPanel.h).
#pragma once

#include "services/Sharing.h"
#include "ui/components/WrappedLabel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace phazite::ui
{
class SharedSongsPanel final : public juce::Component,
                               private juce::ListBoxModel,
                               private juce::ChangeListener
{
public:
    // exportPath: where the menus have Export Song, for a user who shares none yet. goBack: what its last button does where it
    // is a page of another window, which knows how to share one; none in a window of its own, which the button closes.
    SharedSongsPanel (Sharing&, const juce::String& exportPath, std::function<void()> goBack = {});
    ~SharedSongsPanel() override;

    static constexpr int width = 560, height = 604; // eight songs in view

    // Asks whether to stop sharing a song, and calls back with the answer: an alert window, unless replaced (tests).
    std::function<void (const SharedLink&, std::function<void (bool stop)>)> askToStop;
    std::function<void (const juce::String&)> copyText;         // to the system's clipboard,
    std::function<void (const juce::String& address)> openPage; // and in its browser, unless replaced (tests)
    std::function<juce::Time()> getNow;                         // when it is, which each song's end is told from

    // For tests: what it says, and of each song, as screen readers say it; its list and its buttons.
    juce::String getSummary() const { return summary.getText(); }
    juce::String getStatus() const { return status.getText(); }
    int getNumSongs() const noexcept { return (int) songs.size(); }
    juce::String describeSong (int row) const;
    juce::ListBox& getList() noexcept { return list; }
    juce::Button& getCopyButton() noexcept { return copyButton; }
    juce::Button& getOpenButton() noexcept { return openButton; }
    juce::Button& getStopButton() noexcept { return stopButton; }
    juce::Button& getAgainButton() noexcept { return againButton; }
    juce::Button& getCloseButton() noexcept { return closeButton; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    Sharing& sharing;
    const juce::String exportPath;
    const std::function<void()> goBack;
    std::vector<SharedLink> songs; // as the list shows them
    SharedLink stopping;           // the one being taken down, if any
    juce::Label title;
    WrappedLabel summary, status;
    juce::ListBox list;
    juce::TextButton copyButton, openButton, stopButton, againButton, closeButton;

    const SharedLink* findChosen() const;
    void refresh(); // as the songs shared are now
    void updateButtons();
    void showStatus (const juce::String&);
    void copyChosen();
    void openChosen();
    void stopChosen();

    int getNumRows() override { return getNumSongs(); }
    void paintListBoxItem (int row, juce::Graphics&, int rowWidth, int rowHeight, bool selected) override;
    void selectedRowsChanged (int) override { updateButtons(); }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { openChosen(); }
    void returnKeyPressed (int) override { openChosen(); }
    void deleteKeyPressed (int) override { stopChosen(); }
    juce::String getNameForRow (int row) override { return describeSong (row); }
    juce::String getTooltipForRow (int row) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    JUCE_DECLARE_NON_COPYABLE (SharedSongsPanel)
};

// When a link ends, seen from now, as its row says it: "Ends in 12 days", "Ends tomorrow at 14:05"...
juce::String describeEnd (juce::Time ends, juce::Time now);
} // namespace phazite::ui
