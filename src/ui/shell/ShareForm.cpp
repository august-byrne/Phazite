// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ShareForm.h"
#include "ui/components/DayText.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <tuple>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

namespace
{
    constexpr int labelWidth = 112, fieldWidth = 288; // the Export window's: its labels, and its Export box
    constexpr int hintHeight = 72;                    // four lines
    constexpr int maxOldestLetters = 48;              // of the name of a mix that goes, in a sentence
    constexpr int maxChoiceLetters = 38;              // of a link's names, in its box

    // The box's items: a new link, and after it each link that was ever a choice, by its place among those.
    constexpr int newLinkItem = 1, firstLinkItem = 2;

    int getWidthOf (juce::TextButton& button)
    {
        return button.getBestWidthForHeight (controlHeight);
    }

    // A version's name without the number it ends in, and that number, or 1: of one or two digits after a space, as more is a
    // year or a tempo.
    struct NumberedName
    {
        juce::String name {};
        int number = 1;
    };

    NumberedName readNumberedName (const juce::String& version)
    {
        const auto name = version.upToLastOccurrenceOf (" ", false, false).trimEnd();
        const auto digits = version.fromLastOccurrenceOf (" ", false, false);

        if (name.isEmpty() || digits == version || digits.length() > 2 || ! digits.containsOnly ("0123456789"))
            return { version };

        return { name, digits.getIntValue() };
    }

    // A name with no more letters than this, its end cut off.
    juce::String shorten (const juce::String& name, int maxLetters)
    {
        const auto cut = juce::String::charToString (0x2026); // three dots
        return name.length() > maxLetters ? name.substring (0, maxLetters - 1).trimEnd() + cut : name;
    }

    // A link by the title and the version its listeners hear first, with the day they got that and the time of day, or without:
    // the names cut so short that all of it shows in the box.
    enum class When
    {
        unsaid,
        day,
        dayAndTime
    };

    juce::String describeChoice (const SharedLink& link, When when)
    {
        namespace said = words::exportPanel::share;
        const auto& heard = *link.findHeard();
        const auto day = when != When::unsaid ? describeDay (heard.made) : juce::String();
        const auto time = when == When::dayAndTime ? describeTimeOfDay (heard.made) : juce::String();
        const auto room = maxChoiceLetters - (day.length() + time.length()) * 6 / 5; // as digits are wider than most letters
        const auto version = shorten (heard.version, room * 3 / 5);
        const auto title = shorten (heard.title, room - version.length());

        return when == When::unsaid ? juce::String (said::linkOf (title, version))
               : when == When::day  ? juce::String (said::linkOfDay (title, version, day))
                                    : juce::String (said::linkOfTime (title, version, day, time));
    }

    // Each of them, with as much of when that was as tells it from the others.
    juce::StringArray describeChoices (const std::vector<SharedLink>& links)
    {
        juce::StringArray names;

        for (const auto& link : links)
            names.add (describeChoice (link, When::unsaid));

        for (const auto when : { When::day, When::dayAndTime })
        {
            const auto before = names;

            for (int i = 0; i < names.size(); ++i)
                if (std::ranges::count (before, before[i]) > 1)
                    names.set (i, describeChoice (links[(size_t) i], when));
        }

        return names;
    }
} // namespace

juce::String proposeVersion (const juce::String& given, const SharedLink& link)
{
    const auto own = readNumberedName (given);
    const auto isNumbered = own.name != given; // and so meant as it is, unless a mix has that very number
    auto isTaken = false;
    auto highest = 0;

    // Among those that listeners hear: one whose sound never came goes as another is sent.
    for (const auto& mix : link.mixes)
        if (const auto other = readNumberedName (mix.version); mix.isReady && other.name.equalsIgnoreCase (own.name))
        {
            isTaken = isTaken || ! isNumbered || other.number == own.number;
            highest = juce::jmax (highest, other.number);
        }

    if (! isTaken)
        return given;

    constexpr int room = 4; // for a space and three digits
    return words::exportPanel::share::nextVersion (toSharedText (own.name, maxSharedName - room), highest + 1);
}

ShareForm::ShareForm (Sharing& s, const juce::String& title, const juce::String& version, const SharedLinks& links,
                      const juce::String& listName, bool keeps)
    : copyText (&juce::SystemClipboard::copyTextToClipboard),
      openPage ([] (const juce::String& address) { juce::URL (address).launchInDefaultBrowser(); }),
      sharing (s),
      givenTitle (toSharedText (title, maxSharedTitle)),
      givenVersion (
          toSharedText (version.trim().isNotEmpty() ? version : juce::String (words::exportPanel::share::unnamedVersion), maxSharedName)),
      keepsVersion (keeps),
      songLinks (links),
      proposedTitle (givenTitle),
      proposedVersion (givenVersion),
      listButton (listName),
      copyButton (words::exportPanel::share::copyLink),
      openButton (words::exportPanel::share::openPage)
{
    namespace said = words::exportPanel::share;
    linkBoxLabel.setText (said::sendTo, juce::dontSendNotification);
    titleLabel.setText (said::songTitle, juce::dontSendNotification);
    versionLabel.setText (said::version, juce::dontSendNotification);
    stemsLabel.setText (said::stems, juce::dontSendNotification);
    countLabel.setText (said::sharedNow, juce::dontSendNotification);
    linkLabel.setText (said::link, juce::dontSendNotification);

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

    linkBox.setTitle (said::sendTo);
    linkBox.onChange = [this]
    {
        hasChosen = true;

        // One that went from the list while its menu showed.
        if (linkBox.getSelectedId() == 0)
            showChoices ({});

        propose();
        showProblem();

        if (onChange != nullptr)
            onChange();
    };

    stemsBox.setButtonText (said::includeStems);
    stemsBox.setTitle (said::includeStems);
    setButtonIntent (stemsBox, ButtonIntent::toggle);
    stemsBox.onClick = [this]
    {
        hasTicked = true;
        showHint();

        if (onChange != nullptr)
            onChange();
    };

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

    for (auto* component :
         std::initializer_list<juce::Component*> { &linkBoxLabel, &linkBox, &titleLabel, &titleField, &versionLabel, &versionField,
                                                   &stemsLabel, &stemsBox, &hint, &countLabel, &count, &listButton, &problem })
        addAndMakeVisible (component);

    for (auto* component : std::initializer_list<juce::Component*> { &linkLabel, &linkField, &copyButton, &openButton })
        addChildComponent (component); // once there is a link

    // What has ended by now is there no more, whether the server can say so or not.
    std::erase_if (songLinks.links,
                   [now = juce::Time::getCurrentTime()] (SharedLink& link)
                   {
                       std::erase_if (link.mixes, [now] (const SharedMix& mix) { return mix.ends <= now; });
                       return link.mixes.empty();
                   });

    stemsBox.setEnabled (false); // until setStems()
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
    return written.isNotEmpty() ? written : proposedTitle;
}

juce::String ShareForm::getVersionName() const
{
    const auto written = toSharedText (versionField.getText(), maxSharedName);
    return written.isNotEmpty() ? written : proposedVersion;
}

void ShareForm::setStems (int howMany, const juce::String& whyNot)
{
    numStems = whyNot.isEmpty() ? howMany : 0;

    if (numStems == 0)
        stemsBox.setToggleState (false, juce::dontSendNotification);

    stemsBox.setTooltip (whyNot.isEmpty() ? juce::String (words::exportPanel::share::includeStemsHelp (howMany)) : whyNot);
    stemsBox.setEnabled (! busy && numStems > 0);
    propose();
}

bool ShareForm::includesStems() const
{
    return numStems > 0 && stemsBox.getToggleState();
}

juce::String ShareForm::getChosenLink() const
{
    const auto place = linkBox.getSelectedId() - firstLinkItem;
    return juce::isPositiveAndBelow (place, (int) linkIDs.size()) ? linkIDs[(size_t) place] : juce::String();
}

const SharedLink* ShareForm::findChosen() const
{
    const auto found = std::ranges::find (choices, getChosenLink(), &SharedLink::id);
    return found != choices.end() ? &*found : nullptr;
}

const SharedMix* ShareForm::findMixThatGoes() const
{
    const auto* link = findChosen();
    const auto& links = sharing.getLinks();
    const auto mostMixes = (links.has_value() ? *links : songLinks).mostMixes;
    return link != nullptr && mostMixes > 0 && link->getNumHeard() >= mostMixes ? &link->mixes.back() : nullptr;
}

juce::String ShareForm::describe() const
{
    namespace said = words::exportPanel::share;

    if (getChosenLink().isEmpty())
        return said::about (sharedDays);

    if (const auto* oldest = findMixThatGoes())
        return said::aboutMixForOldest (sharedDays, shorten (oldest->version, maxOldestLetters));

    return said::aboutMix (sharedDays);
}

juce::String ShareForm::describeStopping() const
{
    namespace said = words::exportPanel::share;

    if (getChosenLink().isEmpty())
        return said::stopMessage;

    if (const auto* oldest = findMixThatGoes())
        return said::stopMessageMixForOldest (shorten (oldest->version, maxOldestLetters));

    return said::stopMessageMix;
}

juce::String ShareForm::findWhyNot() const
{
    const auto link = getChosenLink();

    if (shared.has_value() && link == shared->id && getSongTitle() == sharedTitle && getVersionName() == sharedVersion)
        return includesStems() && shared->findHeard()->stems == 0 ? words::exportPanel::share::alreadySharedWithoutStems
                                                                  : words::exportPanel::share::alreadyShared;

    return sharing.getProblem (link.isEmpty());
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
    if (std::exchange (busy, isBusy) == isBusy)
        return;

    for (auto* component : std::initializer_list<juce::Component*> { &titleField, &versionField, &listButton })
        component->setEnabled (! busy);

    linkBox.setEnabled (! busy && ! choices.empty());
    stemsBox.setEnabled (! busy && numStems > 0);
    refresh(); // with what the server has said meanwhile
}

void ShareForm::showLink (const SharedLink& link)
{
    sharedTitle = getSongTitle();
    sharedVersion = getVersionName();
    shared = link;
    hasChosen = true;
    songLinks.addMix (link); // for as long as the server can't say
    updateChoices();
    showChoices (link.id);
    linkField.setText (link.page, false);
    linkField.moveCaretToTop (false); // a link longer than its field shows where it starts
    refresh();
}

void ShareForm::setSaidElsewhere (const juce::String& why)
{
    // No more than that: where the song goes stays as the user saw it when they clicked.
    saidElsewhere = why;
    showProblem();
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
    if (shared.has_value() && links.has_value() && ! sharing.isAsking() && sharing.getLinksProblem().isEmpty()
        && std::ranges::find (links->links, shared->id, &SharedLink::id) == links->links.end())
    {
        shared.reset();

        if (onLinkGone != nullptr)
            onLinkGone();
    }

    if (! busy)
    {
        updateChoices();
        showChoices (hasChosen ? getChosenLink() : findOwnLink());
    }

    for (auto* component : std::initializer_list<juce::Component*> { &linkLabel, &linkField, &copyButton, &openButton })
        component->setVisible (shared.has_value());

    showProblem();

    if (onChange != nullptr)
        onChange();
}

void ShareForm::updateChoices()
{
    // The links whose song can be heard, as the server says them; until it does, those this song has.
    const auto& links = sharing.getLinks();
    choices.clear();
    std::ranges::copy_if ((links.has_value() ? *links : songLinks).links, std::back_inserter (choices),
                          [] (const SharedLink& link) { return link.findHeard() != nullptr; });
}

juce::String ShareForm::findOwnLink() const
{
    for (const auto& link : songLinks.links)
        if (std::ranges::find (choices, link.id, &SharedLink::id) != choices.end())
            return link.id;

    return {};
}

void ShareForm::showChoices (const juce::String& chosenID)
{
    namespace said = words::exportPanel::share;

    // Each keeps its item's ID while the form is there: a menu that shows meanwhile gives none of another's.
    linkBox.clear (juce::dontSendNotification);
    linkBox.addItem (said::newLink, newLinkItem);
    auto chosenItem = newLinkItem;
    const auto names = describeChoices (choices);

    for (int i = 0; i < names.size(); ++i)
    {
        const auto& id = choices[(size_t) i].id;
        const auto known = std::ranges::find (linkIDs, id);
        const auto item = firstLinkItem + (int) (known - linkIDs.begin());

        if (known == linkIDs.end())
            linkIDs.push_back (id);

        linkBox.addItem (names[i], item);

        if (id == chosenID)
            chosenItem = item;
    }

    linkBox.setSelectedId (chosenItem, juce::dontSendNotification);
    linkBox.setEnabled (! busy && ! choices.empty());
    linkBox.setTooltip (choices.empty() ? said::sendToHelpFirst : said::sendToHelp);
    propose();
}

void ShareForm::propose()
{
    auto title = givenTitle, version = givenVersion;

    if (const auto* link = findChosen())
    {
        const auto isShared = shared.has_value() && shared->id == link->id; // what it went under, unless the user changes it
        title = link->getTitle().isNotEmpty() ? link->getTitle() : givenTitle;
        version = isShared ? sharedVersion : proposeVersion (givenVersion, *link);
    }

    for (const auto& [field, proposed, now] :
         { std::tuple (&titleField, &proposedTitle, title), std::tuple (&versionField, &proposedVersion, version) })
    {
        if (field->getText() == *proposed) // and so not the user's own
            field->setText (now, false);

        *proposed = now;
    }

    // A link's listeners have the stems of its newest mix alone, so that one sent without any takes them away.
    if (const auto* link = findChosen(); ! hasTicked)
        stemsBox.setToggleState (numStems > 0 && link != nullptr && link->findHeard()->stems > 0, juce::dontSendNotification);

    showHint();
    lookAndFeelChanged();
}

void ShareForm::showHint()
{
    namespace said = words::exportPanel::share;
    juce::String text = keepsVersion ? said::hintWithVersion : said::hint;

    if (includesStems())
        text = keepsVersion ? said::hintStemsWithVersion (numStems) : said::hintStems (numStems);

    hint.setText (text, juce::dontSendNotification);
}

void ShareForm::showProblem()
{
    // Why the song can't be shared; or why the songs shared aren't known, which may be over by the time it is. Not while it is
    // on its way, as it may be the last there is a place for.
    const auto why = sharing.getProblem (getChosenLink().isEmpty());
    problem.setText (why.isNotEmpty() ? why : sharing.getLinksProblem(), juce::dontSendNotification);
    problem.setVisible (! busy && ! shared.has_value() && problem.getText().isNotEmpty() && problem.getText() != saidElsewhere);
    hint.setVisible (! problem.isVisible()); // whose place that takes
}

void ShareForm::lookAndFeelChanged()
{
    const auto muted = getPalette (*this).textMuted;
    titleField.setTextToShowWhenEmpty (proposedTitle, muted);
    versionField.setTextToShowWhenEmpty (proposedVersion, muted);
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

    linkBox.setBounds (row (linkBoxLabel).withWidth (fieldWidth));
    titleField.setBounds (row (titleLabel).withWidth (fieldWidth));
    versionField.setBounds (row (versionLabel).withWidth (fieldWidth));
    stemsBox.setBounds (row (stemsLabel).withWidth (fieldWidth));
    problem.setBounds (area.withHeight (hintHeight + Space::s)); // in the hint's place, as it may name a file by its whole path
    hint.setBounds (area.removeFromTop (hintHeight));
    area.removeFromTop (Space::s);

    auto countRow = row (countLabel);
    listButton.setBounds (countRow.removeFromRight (getWidthOf (listButton)));
    count.setBounds (countRow.withTrimmedRight (Space::s));

    auto linkRow = row (linkLabel);
    openButton.setBounds (linkRow.removeFromRight (getWidthOf (openButton)));
    linkRow.removeFromRight (Space::s);
    copyButton.setBounds (linkRow.removeFromRight (getWidthOf (copyButton)));
    linkField.setBounds (linkRow.withTrimmedRight (Space::s));
}
} // namespace phazite::ui
