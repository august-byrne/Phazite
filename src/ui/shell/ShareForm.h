// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Export window shows while Share link is chosen (ExportPanel.h): the title and the version's name that the link's
// page shows, how many songs are shared of those that can be, with a button for their list (SharedSongsPanel.h), and once the
// song is shared its link, to copy or open.
#pragma once

#include "services/Sharing.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class ShareForm final : public juce::Component,
                        private juce::ChangeListener
{
public:
    // What the song is called, and its version ("Mix" for an empty one), unless the user says otherwise; and the name of the
    // command that opens the list of the songs shared, which its button has. It asks for them once it first shows.
    ShareForm (Sharing&, const juce::String& title, const juce::String& version, const juce::String& listName);
    ~ShareForm() override;

    std::function<void()> onChange;                             // canShare() may say something else
    std::function<void()> onLinkGone;                           // the link shown was taken down, or ended: it shows none now
    std::function<void()> onShowSharedSongs;                    // the button for the songs' list
    std::function<void (const juce::String&)> copyText;         // to the system's clipboard,
    std::function<void (const juce::String& address)> openPage; // and in its browser, unless replaced (tests)

    // As a link takes them (toSharedText()): as written, or as they were where nothing is.
    juce::String getSongTitle() const;
    juce::String getVersionName() const;

    // Why the song can't be shared, or nothing where it can: there is no place for it, or it has a link under these names.
    juce::String findWhyNot() const;
    bool canShare() const { return findWhyNot().isEmpty(); }

    void setBusy (bool);                             // while it is being shared
    void showLink (const SharedLink&);               // the song was shared under the names it has here; shown until it is taken down
    void setSaidElsewhere (const juce::String& why); // why the last try failed, which the window says: not said twice
    void copyLink();

    static constexpr int height = 252;
    void visibilityChanged() override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests.
    juce::TextEditor& getTitleField() noexcept { return titleField; }
    juce::TextEditor& getVersionField() noexcept { return versionField; }
    juce::TextEditor& getLinkField() noexcept { return linkField; }
    juce::Button& getListButton() noexcept { return listButton; }
    juce::Button& getCopyButton() noexcept { return copyButton; }
    juce::Button& getOpenButton() noexcept { return openButton; }
    juce::String getCount() const { return count.getText(); }
    juce::String getProblem() const { return problem.isVisible() ? problem.getText() : juce::String(); }

private:
    Sharing& sharing;
    const juce::String givenTitle, givenVersion;
    juce::String sharedID, sharedTitle, sharedVersion; // the link shown, and the names it was made under; none before
    juce::String saidElsewhere;
    bool hasAsked = false; // for the songs shared
    bool busy = false;
    juce::Label titleLabel, versionLabel, hint, countLabel, count, problem, linkLabel;
    juce::TextEditor titleField, versionField, linkField;
    juce::TextButton listButton, copyButton, openButton;

    void refresh(); // as the songs shared are now
    void showProblem();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    JUCE_DECLARE_NON_COPYABLE (ShareForm)
};

// A day as the sharing windows write it: "28 Jan 2027".
juce::String describeDay (juce::Time);
} // namespace phazite::ui
