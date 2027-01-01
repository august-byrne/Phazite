// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Export window shows while Share link is chosen (ExportPanel.h): which link the song goes to, a new one or one that
// is there, whose listeners get it as its newest mix; the title and the version's name that the link's page shows; whether the
// song's stems go along, for its listeners to switch on and off; how many songs are shared of those that can be, with a button
// for their list (SharedSongsPanel.h); and once the song is shared its link, to copy or open.
#pragma once

#include "services/Sharing.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
#include <vector>

namespace phazite::ui
{
class ShareForm final : public juce::Component,
                        private juce::ChangeListener
{
public:
    // What the song is called, its version ("Mix" for an empty one) and the links it has as far as is known here, the one its
    // last mix went to first: its next goes to the first of them that is still there. Each unless the user says otherwise. And
    // the name of the command that opens the list of the songs shared, which its button has. It asks for them once it first
    // shows. And whether the project keeps the version of the song that is shared, which it says then.
    ShareForm (Sharing&, const juce::String& title, const juce::String& version, const SharedLinks& links, const juce::String& listName,
               bool keepsVersion);
    ~ShareForm() override;

    std::function<void()> onChange;                             // canShare() or describe() may say something else
    std::function<void()> onLinkGone;                           // the link shown was taken down, or ended: it shows none now
    std::function<void()> onShowSharedSongs;                    // the button for the songs' list
    std::function<void (const juce::String&)> copyText;         // to the system's clipboard,
    std::function<void (const juce::String& address)> openPage; // and in its browser, unless replaced (tests)

    // As a link takes them (toSharedText()): as written, or, where nothing is, as proposed: the song's own, or on a link that
    // is there its title, and a version's name that no mix on it has ("Mix 2").
    juce::String getSongTitle() const;
    juce::String getVersionName() const;

    // How many stems the song has, and why a link can't have them, or nothing where it can (findWhyNoStems()): told before the
    // form first shows. And whether they go along: no, but for a link whose listeners have some now, which a mix without any
    // would take from them; unless the user says otherwise.
    void setStems (int howMany, const juce::String& whyNot);
    bool includesStems() const;

    // The link chosen, by its ID, or nothing for a new one. Once the server says that it has it no more, another of the song's
    // is chosen in its place, or a new one where the user had chosen it; but not while the song is on its way there, which then
    // fails.
    juce::String getChosenLink() const;

    // What sharing the song does, for the window to say above; and what stopping that does, for the question that asks.
    juce::String describe() const;
    juce::String describeStopping() const;

    // Why the song can't be shared, or nothing where it can: there is no place for it, or it went to that link under these names.
    juce::String findWhyNot() const;
    bool canShare() const { return findWhyNot().isEmpty(); }

    void setBusy (bool);                             // while it is being shared: where and under which names stays as it is
    void showLink (const SharedLink&);               // the song was shared there under the names it has here; shown until it is taken down
    void setSaidElsewhere (const juce::String& why); // why the last try failed, which the window says: not said twice
    void copyLink();

    static constexpr int height = 288;
    void visibilityChanged() override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests.
    juce::TextEditor& getTitleField() noexcept { return titleField; }
    juce::TextEditor& getVersionField() noexcept { return versionField; }
    juce::ComboBox& getLinkBox() noexcept { return linkBox; }
    juce::ToggleButton& getStemsBox() noexcept { return stemsBox; }
    juce::TextEditor& getLinkField() noexcept { return linkField; }
    juce::Button& getListButton() noexcept { return listButton; }
    juce::Button& getCopyButton() noexcept { return copyButton; }
    juce::Button& getOpenButton() noexcept { return openButton; }
    juce::String getHint() const { return hint.isVisible() ? hint.getText() : juce::String(); }
    juce::String getCount() const { return count.getText(); }
    juce::String getProblem() const { return problem.isVisible() ? problem.getText() : juce::String(); }

private:
    Sharing& sharing;
    const juce::String givenTitle, givenVersion;
    const bool keepsVersion;
    SharedLinks songLinks;                       // those the song has, with the mixes sent from here
    juce::String proposedTitle, proposedVersion; // what the fields hold, or show while empty, unless the user writes another

    // The link the song was just shared on, with that mix, and the names it went under; none before, or once it has gone.
    std::optional<SharedLink> shared;
    juce::String sharedTitle, sharedVersion;

    std::vector<SharedLink> choices;   // the links to choose from, beside a new one
    std::vector<juce::String> linkIDs; // of each link that was ever a choice: its place here gives its item in the box its ID
    bool hasChosen = false;            // the user, or a song that was shared: what is chosen stays, while it is there
    int numStems = 0;                  // none where a link can't have them
    bool hasTicked = false;            // the user, their box, or taken its tick away
    juce::String saidElsewhere;
    bool hasAsked = false; // for the songs shared
    bool busy = false;
    juce::Label titleLabel, versionLabel, linkBoxLabel, stemsLabel, hint, countLabel, count, problem, linkLabel;
    juce::TextEditor titleField, versionField, linkField;
    juce::ComboBox linkBox;
    juce::ToggleButton stemsBox;
    juce::TextButton listButton, copyButton, openButton;

    const SharedLink* findChosen() const;
    const SharedMix* findMixThatGoes() const;        // the oldest on the link chosen where it holds no more, or nullptr
    void updateChoices();                            // from the songs shared, as they are now
    juce::String findOwnLink() const;                // the last of the song's that is a choice, or nothing
    void showChoices (const juce::String& chosenID); // and that one chosen, or a new link where it is none of them
    void propose();                                  // the names for the link chosen, and its stems
    void showHint();                                 // what goes
    void refresh();                                  // as the songs shared are now
    void showProblem();                              // in the place of that
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    JUCE_DECLARE_NON_COPYABLE (ShareForm)
};

// What the next mix on a link is called: the name given, or, where a mix there has it, in any case, the same with the next
// number: "Mix 2" after "Mix", and "Mix 7" after "Mix 6", though "Mix" itself has gone by then.
juce::String proposeVersion (const juce::String& given, const SharedLink&);
} // namespace phazite::ui
