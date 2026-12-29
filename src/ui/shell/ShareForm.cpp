// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ShareForm.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>

#include <algorithm>
#include <initializer_list>
#include <tuple>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

namespace
{
    constexpr int labelWidth = 112, fieldWidth = 288; // the Export window's: its labels, and its Export box
    constexpr int hintHeight = 56;

    int getWidthOf (juce::TextButton& button)
    {
        return button.getBestWidthForHeight (controlHeight);
    }
} // namespace

juce::String describeDay (juce::Time time)
{
    return time.formatted ("%d %b %Y"); // not user text: a day's format
}

ShareForm::ShareForm (Sharing& s, const juce::String& title, const juce::String& version, const juce::String& listName)
    : copyText (&juce::SystemClipboard::copyTextToClipboard),
      openPage ([] (const juce::String& address) { juce::URL (address).launchInDefaultBrowser(); }),
      sharing (s),
      givenTitle (toSharedText (title, maxSharedTitle)),
      givenVersion (
          toSharedText (version.trim().isNotEmpty() ? version : juce::String (words::exportPanel::share::unnamedVersion), maxSharedName)),
      listButton (listName),
      copyButton (words::exportPanel::share::copyLink),
      openButton (words::exportPanel::share::openPage)
{
    namespace said = words::exportPanel::share;
    titleLabel.setText (said::songTitle, juce::dontSendNotification);
    versionLabel.setText (said::version, juce::dontSendNotification);
    countLabel.setText (said::sharedNow, juce::dontSendNotification);
    linkLabel.setText (said::link, juce::dontSendNotification);
    hint.setText (said::hint, juce::dontSendNotification);

    for (auto* label : { &hint, &problem })
    {
        label->setJustificationType (juce::Justification::topLeft);
        label->setMinimumHorizontalScale (1.0f); // onto another line rather than squeezed
    }

    setThemeColour (hint, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (problem, juce::Label::textColourId, &Palette::danger);

    // Empty, a field shows the name that is taken then; Escape and Return go to the window.
    for (const auto& [field, name, given, most] : { std::tuple (&titleField, juce::String (said::songTitle), givenTitle, maxSharedTitle),
                                                    std::tuple (&versionField, juce::String (said::version), givenVersion, maxSharedName),
                                                    std::tuple (&linkField, juce::String (said::link), juce::String(), 0) })
    {
        field->setTitle (name);
        field->setFont (juce::FontOptions (TextSize::body));
        field->setJustification (juce::Justification::centredLeft);
        field->setIndents (Space::s - 2, 0); // its text under the text of the box above
        field->setEscapeAndReturnKeysConsumed (false);
        field->setSelectAllWhenFocused (true);
        field->setInputRestrictions (most);
        field->setText (given, false);
        field->onTextChange = [this]
        {
            if (onChange != nullptr)
                onChange();
        };
    }

    versionField.setTooltip (said::versionHelp);
    linkField.setReadOnly (true);

    setButtonIntent (listButton, ButtonIntent::open);
    listButton.onClick = [this]
    {
        if (onShowSharedSongs != nullptr)
            onShowSharedSongs();
    };
    setButtonIntent (copyButton, ButtonIntent::act);
    copyButton.onClick = [this] { copyLink(); };
    setButtonIntent (openButton, ButtonIntent::open);
    openButton.onClick = [this] { openPage (linkField.getText()); };

    for (auto* component : std::initializer_list<juce::Component*> { &titleLabel, &titleField, &versionLabel, &versionField, &hint,
                                                                     &countLabel, &count, &listButton, &problem })
        addAndMakeVisible (component);

    for (auto* component : std::initializer_list<juce::Component*> { &linkLabel, &linkField, &copyButton, &openButton })
        addChildComponent (component); // once there is a link

    lookAndFeelChanged();
    sharing.addChangeListener (this);
    refresh();
}

ShareForm::~ShareForm()
{
    sharing.removeChangeListener (this);
}

juce::String ShareForm::getSongTitle() const
{
    const auto written = toSharedText (titleField.getText(), maxSharedTitle);
    return written.isNotEmpty() ? written : givenTitle;
}

juce::String ShareForm::getVersionName() const
{
    const auto written = toSharedText (versionField.getText(), maxSharedName);
    return written.isNotEmpty() ? written : givenVersion;
}

juce::String ShareForm::findWhyNot() const
{
    const auto why = sharing.getProblem();

    if (why.isEmpty() && sharedID.isNotEmpty() && getSongTitle() == sharedTitle && getVersionName() == sharedVersion)
        return words::exportPanel::share::alreadyShared;

    return why;
}

void ShareForm::visibilityChanged()
{
    // Not before: a window that writes a file has nothing to ask of a server.
    if (isVisible() && ! std::exchange (hasAsked, true))
    {
        sharing.askForLinks();
        refresh();
    }
}

void ShareForm::setBusy (bool isBusy)
{
    busy = isBusy;

    for (auto* component : std::initializer_list<juce::Component*> { &titleField, &versionField, &listButton })
        component->setEnabled (! busy);

    showProblem();
}

void ShareForm::showLink (const SharedLink& link)
{
    sharedID = link.id;
    sharedTitle = getSongTitle();
    sharedVersion = getVersionName();
    linkField.setText (link.page, false);
    linkField.moveCaretToTop (false); // a link longer than its field shows where it starts
    refresh();
}

void ShareForm::setSaidElsewhere (const juce::String& why)
{
    saidElsewhere = why;
    refresh();
}

void ShareForm::copyLink()
{
    copyText (linkField.getText());
}

void ShareForm::refresh()
{
    namespace said = words::exportPanel::share;
    const auto& links = sharing.getLinks();
    juce::String counted;

    if (! links.has_value())
        counted = sharing.isAsking() ? said::looking : said::notKnown;
    else if (links->most > 0)
        counted = said::howMany ((int) links->links.size(), links->most);
    else
        counted = said::none;

    count.setText (counted, juce::dontSendNotification);

    // The link just made goes once it is taken down in the list, so that the song can be shared again.
    if (sharedID.isNotEmpty() && links.has_value() && ! sharing.isAsking() && sharing.getLinksProblem().isEmpty()
        && std::none_of (links->links.begin(), links->links.end(), [this] (const SharedLink& link) { return link.id == sharedID; }))
    {
        sharedID = {};

        if (onLinkGone != nullptr)
            onLinkGone();
    }

    for (auto* component : std::initializer_list<juce::Component*> { &linkLabel, &linkField, &copyButton, &openButton })
        component->setVisible (sharedID.isNotEmpty());

    showProblem();

    if (onChange != nullptr)
        onChange();
}

void ShareForm::showProblem()
{
    // Why the song can't be shared; or why the songs shared aren't known, which may be over by the time it is. Not while it is
    // on its way, as it may be the last there is a place for.
    const auto why = sharing.getProblem();
    problem.setText (why.isNotEmpty() ? why : sharing.getLinksProblem(), juce::dontSendNotification);
    problem.setVisible (! busy && sharedID.isEmpty() && problem.getText() != saidElsewhere);
}

void ShareForm::lookAndFeelChanged()
{
    const auto muted = getPalette (*this).textMuted;
    titleField.setTextToShowWhenEmpty (givenTitle, muted);
    versionField.setTextToShowWhenEmpty (givenVersion, muted);
}

void ShareForm::resized()
{
    auto area = getLocalBounds();
    const auto row = [&area] (juce::Label& label)
    {
        auto line = area.removeFromTop (controlHeight);
        label.setBounds (line.removeFromLeft (labelWidth));
        area.removeFromTop (Space::s);
        return line;
    };

    titleField.setBounds (row (titleLabel).withWidth (fieldWidth));
    versionField.setBounds (row (versionLabel).withWidth (fieldWidth));
    hint.setBounds (area.removeFromTop (hintHeight));
    area.removeFromTop (Space::s);

    auto countRow = row (countLabel);
    listButton.setBounds (countRow.removeFromRight (getWidthOf (listButton)));
    count.setBounds (countRow.withTrimmedRight (Space::s));

    problem.setBounds (area); // all there is, as it may name a file by its whole path
    auto linkRow = row (linkLabel);
    openButton.setBounds (linkRow.removeFromRight (getWidthOf (openButton)));
    linkRow.removeFromRight (Space::s);
    copyButton.setBounds (linkRow.removeFromRight (getWidthOf (copyButton)));
    linkField.setBounds (linkRow.withTrimmedRight (Space::s));
}
} // namespace phazite::ui
