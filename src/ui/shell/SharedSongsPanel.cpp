// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SharedSongsPanel.h"
#include "ui/components/DayText.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int buttonWidth = 96; // as the export window's
    constexpr int summaryHeight = 48, rowHeightOfTwoLines = 48;

    // The day on the calendar where the user is, to count from: days are of 23 or 25 hours too, where the clocks change.
    std::chrono::sys_days getDay (juce::Time time)
    {
        return std::chrono::year (time.getYear()) / (time.getMonth() + 1) / time.getDayOfMonth();
    }

    bool isHeard (const SharedLink& song)
    {
        return song.findHeard() != nullptr;
    }

    // How many notes a song has, and how many of them are ticked off; empty while the server can't say.
    juce::String describeNotes (const SharedLink& song)
    {
        namespace said = words::sharedSongsPanel::rows;

        if (! song.notes.has_value())
            return {};

        const auto done = *song.notes - song.openNotes.value_or (*song.notes);

        if (done <= 0)
            return said::notes (*song.notes);

        return done < *song.notes ? juce::String (said::notesSomeDone (*song.notes, done))
                                  : juce::String (said::notesAllDone (*song.notes));
    }

    // A song's row, in its parts: of the mix its listeners hear first. One whose sound didn't arrive has neither notes nor the
    // end it would have had.
    struct Row
    {
        juce::String title {}, version {}, made {}, stems {}, notes {}, ends {};
    };

    Row describeRow (const SharedLink& song, juce::Time now)
    {
        namespace said = words::sharedSongsPanel::rows;
        const auto* heard = song.findHeard();

        if (heard == nullptr)
            return { .title = song.getTitle(),
                     .version = song.mixes.empty() ? juce::String() : song.mixes.front().version,
                     .made = said::silent };

        const auto day = describeDay (heard->made);
        const auto numMixes = song.getNumHeard();
        return { .title = heard->title,
                 .version = heard->version,
                 .made = numMixes > 1 ? juce::String (said::mixes (numMixes, day)) : juce::String (said::made (day)),
                 .stems = heard->stems > 0 ? juce::String (said::stems (heard->stems)) : juce::String(),
                 .notes = describeNotes (song),
                 .ends = describeEnd (song.ends, now) };
    }
} // namespace

juce::String describeEnd (juce::Time ends, juce::Time now)
{
    namespace said = words::sharedSongsPanel::rows;

    if (ends <= now)
        return said::ended;

    const auto days = (int) (getDay (ends) - getDay (now)).count();

    if (days == 0)
        return said::endsToday (describeTimeOfDay (ends));

    return days == 1 ? juce::String (said::endsTomorrow (describeTimeOfDay (ends))) : juce::String (said::endsIn (days));
}

SharedSongsPanel::SharedSongsPanel (Sharing& s, const juce::String& path, std::function<void()> back)
    : copyText (&juce::SystemClipboard::copyTextToClipboard),
      openPage ([] (const juce::String& address) { juce::URL (address).launchInDefaultBrowser(); }),
      getNow (&juce::Time::getCurrentTime),
      sharing (s),
      exportPath (path),
      goBack (std::move (back)),
      list (words::sharedSongsPanel::title, this),
      copyButton (words::exportPanel::share::copyLink),
      openButton (words::exportPanel::share::openPage),
      stopButton (words::sharedSongsPanel::controls::stopSharing),
      againButton (words::shared::tryAgain),
      closeButton (goBack != nullptr ? words::sharedSongsPanel::controls::back : buttons::close)
{
    setTitle (words::sharedSongsPanel::title);
    title.setText (words::sharedSongsPanel::title, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));

    for (auto* label : { &summary, &status })
    {
        label->setFont (juce::FontOptions (TextSize::body));
        label->setJustificationType (juce::Justification::topLeft);
        setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);
    }

    list.setTitle (list.getName());
    list.setRowHeight (rowHeightOfTwoLines);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);

    const std::pair<juce::TextButton*, ButtonIntent> intents[] { { &copyButton, ButtonIntent::act },
                                                                 { &openButton, ButtonIntent::open },
                                                                 { &stopButton, ButtonIntent::act },
                                                                 { &againButton, ButtonIntent::act },
                                                                 { &closeButton, ButtonIntent::act } };

    for (const auto& [button, intent] : intents)
        setButtonIntent (*button, intent);

    copyButton.setTooltip (words::sharedSongsPanel::tooltips::copyLink);
    copyButton.onClick = [this] { copyChosen(); };
    openButton.setTooltip (words::sharedSongsPanel::tooltips::openPage);
    openButton.onClick = [this] { openChosen(); };
    stopButton.setTooltip (words::sharedSongsPanel::tooltips::stopSharing);
    stopButton.onClick = [this] { stopChosen(); };
    againButton.onClick = [this] { sharing.askForLinks(); };
    closeButton.onClick = [this]
    {
        if (goBack != nullptr)
            goBack();
        else if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0); // which deletes it
    };

    askToStop = [this] (const SharedLink& song, std::function<void (bool)> callback)
    {
        namespace asks = words::sharedSongsPanel::stop;
        const auto notes = song.notes.value_or (0);
        juce::AlertWindow::showAsync (
            juce::MessageBoxOptions()
                .withIconType (juce::MessageBoxIconType::QuestionIcon)
                .withTitle (asks::title (song.getTitle()))
                .withMessage (notes > 0 ? juce::String (asks::messageWithNotes (notes)) : juce::String (asks::message))
                .withButton (asks::stopSharing, 1)
                .withButton (asks::keepSharing, 0)
                .withAssociatedComponent (this),
            [answer = std::move (callback)] (int result) { answer (result == 1); });
    };

    for (auto* component : std::initializer_list<juce::Component*> { &title, &summary, &list, &status, &copyButton, &openButton,
                                                                     &stopButton, &againButton, &closeButton })
        addAndMakeVisible (component);

    sharing.addChangeListener (this);
    sharing.askForLinks();
    refresh();
    setSize (width, height);
}

SharedSongsPanel::~SharedSongsPanel()
{
    sharing.removeChangeListener (this);
}

const SharedLink* SharedSongsPanel::findChosen() const
{
    const auto row = list.getSelectedRow();
    return juce::isPositiveAndBelow (row, getNumSongs()) ? &songs[(size_t) row] : nullptr;
}

void SharedSongsPanel::refresh()
{
    namespace said = words::sharedSongsPanel::status;
    const auto* chosen = findChosen();
    const auto chosenID = chosen != nullptr ? chosen->id : juce::String();
    const auto chosenRow = list.getSelectedRow();
    const auto& links = sharing.getLinks();
    songs = links.has_value() ? links->links : std::vector<SharedLink>();
    list.updateContent();
    list.repaint();

    // The song chosen stays so, or the one that took its place in the list; at first the newest.
    const auto isChosen = [&chosenID] (const SharedLink& song) { return song.id == chosenID; };
    const auto found = std::find_if (songs.begin(), songs.end(), isChosen);
    const auto row = found != songs.end() ? (int) (found - songs.begin()) : juce::jlimit (0, juce::jmax (0, getNumSongs() - 1), chosenRow);

    if (! songs.empty())
        list.selectRow (row);

    const auto& why = sharing.getLinksProblem();
    juce::String text;

    if (why.isNotEmpty())
        text = why;
    else if (! links.has_value())
        text = said::looking;
    else if (songs.empty())
        text =
            goBack != nullptr ? juce::String (said::noneYet) : juce::String (said::none (exportPath, words::exportPanel::menu::shareLink));
    else
        text = said::summary (getNumSongs(), links->most);

    summary.setText (text, juce::dontSendNotification);
    setThemeColour (summary, juce::Label::textColourId, why.isNotEmpty() ? &Palette::danger : &Palette::textMuted);
    againButton.setVisible (why.isNotEmpty() && ! sharing.isAsking());
    resized(); // which gives it its place

    if (stopping.id.isNotEmpty() && ! sharing.isAsking())
    {
        const auto isStopping = [this] (const SharedLink& song) { return song.id == stopping.id; };
        const auto isThere = std::any_of (songs.begin(), songs.end(), isStopping);
        showStatus (isThere ? juce::String() : juce::String (said::stopped (stopping.getTitle())));
        stopping = {};
    }

    updateButtons();
}

void SharedSongsPanel::updateButtons()
{
    const auto* chosen = findChosen();
    copyButton.setEnabled (chosen != nullptr && isHeard (*chosen));
    openButton.setEnabled (chosen != nullptr && isHeard (*chosen));
    stopButton.setEnabled (chosen != nullptr && stopping.id.isEmpty());
}

void SharedSongsPanel::showStatus (const juce::String& text)
{
    status.setText (text, juce::dontSendNotification);
    resized(); // which gives it the lines it needs
}

void SharedSongsPanel::copyChosen()
{
    if (const auto* chosen = findChosen())
    {
        copyText (chosen->page);
        showStatus (words::sharedSongsPanel::status::copied (chosen->getTitle()));
    }
}

void SharedSongsPanel::openChosen()
{
    if (const auto* chosen = findChosen(); chosen != nullptr && isHeard (*chosen))
        openPage (chosen->page);
}

void SharedSongsPanel::stopChosen()
{
    const auto* chosen = findChosen();

    if (chosen == nullptr || stopping.id.isNotEmpty())
        return;

    askToStop (*chosen,
               [safeThis = juce::Component::SafePointer<SharedSongsPanel> (this), song = *chosen] (bool stop)
               {
                   if (safeThis == nullptr || ! stop || safeThis->stopping.id.isNotEmpty())
                       return;

                   safeThis->stopping = song;
                   safeThis->showStatus (words::sharedSongsPanel::status::stopping (song.getTitle()));
                   safeThis->sharing.stopSharing (song.id);
                   safeThis->updateButtons();
               });
}

juce::String SharedSongsPanel::describeSong (int row) const
{
    if (! juce::isPositiveAndBelow (row, getNumSongs()))
        return {};

    const auto [name, version, made, stems, notes, ends] = describeRow (songs[(size_t) row], getNow());
    juce::StringArray parts { name, version, made, stems, notes, ends };
    parts.removeEmptyStrings();
    return parts.joinIntoString (", ");
}

juce::String SharedSongsPanel::getTooltipForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, getNumSongs()))
        return {};

    namespace said = words::sharedSongsPanel::rows;
    const auto& song = songs[(size_t) row];
    return isHeard (song) ? juce::String (said::endsOn (describeDay (song.ends), describeTimeOfDay (song.ends)))
                          : juce::String (said::silentHelp);
}

void SharedSongsPanel::paintListBoxItem (int row, juce::Graphics& g, int rowWidth, int rowHeight, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumSongs()))
        return;

    const auto& p = getPalette (*this);
    auto area = juce::Rectangle<int> (rowWidth, rowHeight);

    if (selected)
    {
        g.setColour (p.accent.withAlpha (selectionWash));
        g.fillRect (area);
    }

    const auto said = describeRow (songs[(size_t) row], getNow());
    area.reduce (Space::s, Space::xs);
    auto upper = area.removeFromTop (area.getHeight() / 2);
    const juce::Font small { juce::FontOptions (TextSize::small) }, body { juce::FontOptions (TextSize::body) };

    // A text at the right end of a line, and at its left end, which is taken from it with a gap.
    const auto getWidth = [] (const juce::Font& font, const juce::String& text)
    { return juce::roundToInt (std::ceil (juce::TextLayout::getStringWidth (font, text))); };
    const auto drawRight = [&] (const juce::String& text, juce::Rectangle<int>& line)
    {
        g.drawText (text, line.removeFromRight (getWidth (small, text)), juce::Justification::centredRight, false);
        line.removeFromRight (text.isNotEmpty() ? Space::m : 0);
    };

    g.setFont (small);
    g.setColour (p.textMuted);
    drawRight (said.ends, upper);
    drawRight (said.notes, area);
    drawRight (said.stems, area);
    g.drawText (said.made, area, juce::Justification::centredLeft, true);
    const auto titleWidth = juce::jmin (upper.getWidth(), getWidth (body, said.title));
    g.drawText (said.version, upper.withTrimmedLeft (titleWidth + Space::s), juce::Justification::centredLeft, true);
    g.setFont (body);
    g.setColour (p.text);
    g.drawText (said.title, upper.withWidth (titleWidth), juce::Justification::centredLeft, true);
}

void SharedSongsPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void SharedSongsPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    title.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);

    auto footer = area.removeFromBottom (controlHeight);
    closeButton.setBounds (footer.removeFromRight (buttonWidth));

    for (auto* button : { &copyButton, &openButton, &stopButton })
    {
        button->setBounds (footer.removeFromLeft (juce::jmax (buttonWidth, button->getBestWidthForHeight (controlHeight))));
        footer.removeFromLeft (Space::s);
    }

    area.removeFromBottom (Space::s);
    status.setBounds (area.removeFromBottom (juce::jmax (controlHeight, status.getHeightFor (area.getWidth()))));
    area.removeFromBottom (Space::xs);

    // Why the songs can't be listed may name a file by its whole path: it gets the lines it needs.
    const auto besideSummary = againButton.isVisible() ? buttonWidth + Space::s : 0;
    auto top = area.removeFromTop (juce::jmax (summaryHeight, summary.getHeightFor (area.getWidth() - besideSummary)));
    againButton.setBounds (top.withHeight (controlHeight).removeFromRight (buttonWidth));
    summary.setBounds (top.withTrimmedRight (besideSummary));
    area.removeFromTop (Space::s);
    list.setBounds (area);
}
} // namespace phazite::ui
