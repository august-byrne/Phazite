// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixCheckView.h"
#include "player/transport/RecordingModel.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer::mixCheckView;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int looksPerSecond = 2;

    // Each target by the word the settings keep it by (Settings::mixCheckTarget), in the order of the box's choices: a
    // choice's ID is its place here, from 1.
    constexpr std::pair<MixTarget, const char*> targetWords[] { { MixTarget::streaming, "streaming" },
                                                                { MixTarget::broadcast, "broadcast" },
                                                                { MixTarget::loud, "loud" },
                                                                { MixTarget::none, "none" } };

    constexpr bool areTargetWordsTaken()
    {
        for (const auto& entry : targetWords)
            if (! Settings::mixCheckTarget.allows (entry.second))
                return false;

        return std::size (targetWords) == std::size (Settings::mixCheckTargetWords);
    }

    static_assert (areTargetWordsTaken(), "each target's word is one Settings::mixCheckTarget takes, and each of its words a target's");

    MixTarget targetFromWord (const juce::String& word)
    {
        for (const auto& entry : targetWords)
            if (word == entry.second)
                return entry.first;

        return MixTarget::streaming;
    }

    int getTargetID (MixTarget target)
    {
        for (int i = 0; i < (int) std::size (targetWords); ++i)
            if (targetWords[i].first == target)
                return i + 1;

        return 0;
    }

    juce::String getTargetName (MixTarget target)
    {
        const auto level = getTargetLevel (target).value_or (MixTargetLevel {});
        const juce::String loudness = units::loudness (juce::roundToInt (level.loudness));

        switch (target)
        {
            case MixTarget::streaming:
                return words::targets::streaming (loudness);
            case MixTarget::broadcast:
                return words::targets::broadcast (loudness);
            case MixTarget::loud:
                return words::targets::loud (loudness);
            case MixTarget::none:
                return words::targets::none;
        }

        return {};
    }

    // The mix's own figures, or nothing for a mix that can't be heard.
    juce::String describeFigures (const MixCheckStatus& status)
    {
        if (! status.loudness.has_value() || ! status.truePeak.has_value())
            return {};

        const juce::String loudness = units::loudness (juce::String (*status.loudness, 1));
        const juce::String peak = units::truePeak (juce::String (*status.truePeak, 1));

        if (! status.loudnessRange.has_value())
            return words::figuresWithoutRange (loudness, peak);

        return words::figures (loudness, units::loudnessUnits (juce::String (*status.loudnessRange, 1)), peak);
    }

    juce::Font getBodyFont()
    {
        return juce::FontOptions (TextSize::body);
    }

    juce::Font getSmallFont()
    {
        return juce::FontOptions (TextSize::small);
    }

    // How tall a text is, wrapped to a width, in a font.
    int measureHeight (const juce::String& text, const juce::Font& font, int width)
    {
        if (text.isEmpty() || width <= 0)
            return 0;

        juce::AttributedString attributed;
        attributed.append (text, font);
        attributed.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout layout;
        layout.createLayout (attributed, (float) width);
        return (int) std::ceil (layout.getHeight());
    }

    int measureHeight (const juce::Label& label, int width)
    {
        return measureHeight (label.getText(), label.getFont(), width);
    }

    void setUpLabel (juce::Label& label, const juce::Font& font)
    {
        label.setFont (font);
        label.setBorderSize ({});
        label.setJustificationType (juce::Justification::topLeft);
        label.setMinimumHorizontalScale (1.0f);
        label.setInterceptsMouseClicks (false, false);
    }

    int getButtonWidth (const juce::Button& button)
    {
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (getBodyFont(), button.getButtonText())) + 2 * Space::m;
    }

    // Whether two problems read the same in their rows, and show the same place.
    bool readsTheSame (const MixFinding& a, const MixFinding& b)
    {
        return a.kind == b.kind && a.tracks == b.tracks && a.bars == b.bars && a.problem == b.problem && a.trackNames == b.trackNames
               && a.barNames == b.barNames && a.why == b.why && a.range == b.range;
    }
} // namespace

//==============================================================================
// One problem: what it is, where, why it might matter, and its buttons under them, so that the words have the panel's whole
// width.
class MixCheckView::Row : public juce::Component
{
public:
    Row (MixCheckView& v, MixFinding found)
        : view (v),
          finding (std::move (found)),
          showButton (words::showMe),
          dismissButton (words::dismiss)
    {
        const juce::String place = words::where (finding.trackNames, finding.barNames);
        setTitle (finding.problem);
        setDescription (words::rowDescription (place, finding.why));
        setUpLabel (problem, juce::FontOptions (TextSize::body, juce::Font::bold));
        setUpLabel (where, getBodyFont());
        setUpLabel (why, getSmallFont());
        problem.setText (finding.problem, juce::dontSendNotification);
        where.setText (place, juce::dontSendNotification);
        why.setText (finding.why, juce::dontSendNotification);

        setButtonIntent (showButton, ButtonIntent::act);
        showButton.setTitle (words::showMeTitle (finding.problem));
        showButton.setTooltip (words::showMeTip);
        showButton.onClick = [this] { view.show (finding); };

        // The row goes a message later (mixCheckChanged()), not inside its own button's click.
        setButtonIntent (dismissButton, ButtonIntent::act);
        dismissButton.setTitle (words::dismissTitle (finding.problem));
        dismissButton.setTooltip (words::dismissTip);
        dismissButton.onClick = [this] { dismissMixFinding (view.context, finding); };

        for (auto* child : std::initializer_list<juce::Component*> { &problem, &where, &why, &showButton, &dismissButton })
            addAndMakeVisible (child);

        applyColours();
    }

    const MixFinding& getFinding() const noexcept { return finding; }

    // Why it can't be shown now, as a take is recorded, or empty.
    void setWhyNotShown (const juce::String& reason)
    {
        showButton.setEnabled (reason.isEmpty());
        showButton.setTooltip (reason.isEmpty() ? juce::String (words::showMeTip) : reason);
    }

    juce::TextButton& getShowButton() noexcept { return showButton; }
    juce::TextButton& getDismissButton() noexcept { return dismissButton; }
    juce::String getText() const { return problem.getText() + "\n" + where.getText() + "\n" + why.getText(); }

    int getHeightFor (int width) const
    {
        const auto textWidth = width - SideBar::fieldLeft - SideBar::fieldRight;
        return Space::s + measureHeight (problem, textWidth) + Space::xs + measureHeight (where, textWidth) + Space::xs
               + measureHeight (why, textWidth) + Space::s + SideBar::controlHeight + Space::m;
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedLeft (SideBar::fieldLeft).withTrimmedRight (SideBar::fieldRight);
        const auto textWidth = area.getWidth();
        area.removeFromTop (Space::s);
        problem.setBounds (area.removeFromTop (measureHeight (problem, textWidth)));
        area.removeFromTop (Space::xs);
        where.setBounds (area.removeFromTop (measureHeight (where, textWidth)));
        area.removeFromTop (Space::xs);
        why.setBounds (area.removeFromTop (measureHeight (why, textWidth)));
        area.removeFromTop (Space::s);

        auto line = area.removeFromTop (SideBar::controlHeight);
        showButton.setBounds (line.removeFromLeft (getButtonWidth (showButton)));
        line.removeFromLeft (Space::s);
        dismissButton.setBounds (line.removeFromLeft (getButtonWidth (dismissButton)));
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (getPalette (*this).border);
        g.fillRect (getLocalBounds().removeFromBottom (1));
    }

    void lookAndFeelChanged() override { applyColours(); }

    // A control of it that takes the keys shows it whole.
    void focusOfChildComponentChanged (FocusChangeType) override
    {
        if (hasKeyboardFocus (true))
            view.scrollToShow (*this);
    }

private:
    MixCheckView& view;
    const MixFinding finding;
    juce::Label problem, where, why;
    juce::TextButton showButton, dismissButton;

    void applyColours() { setThemeColour (why, juce::Label::textColourId, &Palette::textMuted); }
};

//==============================================================================
MixCheckView::MixCheckView (CommandBridge& bridge, ProjectContext& projectContext, Settings& s)
    : commands (bridge),
      context (projectContext),
      settings (s),
      title (words::title),
      checkButton (words::check),
      bringBackButton (words::bringBack)
{
    setTitle (words::title);
    setWantsKeyboardFocus (true); // its icon gives it the keys, and Tab goes on into its parts

    for (const auto& entry : targetWords)
        targetBox.addItem (getTargetName (entry.first), getTargetID (entry.first));

    setMixTarget (context, targetFromWord (settings.get (Settings::mixCheckTarget)));
    targetBox.setTitle (words::target);
    targetBox.setTooltip (words::targetTip);
    targetBox.onChange = [this] { targetChosen(); };

    setButtonIntent (checkButton, ButtonIntent::act);
    checkButton.onClick = [this] { commands.invoke ("mix.check"); };

    setButtonIntent (bringBackButton, ButtonIntent::act);
    bringBackButton.setTooltip (words::bringBackTip);
    bringBackButton.onClick = [this] { restoreMixFindings (context); };

    setUpLabel (figures, getSmallFont());
    setUpLabel (note, getBodyFont());
    setUpLabel (message, getBodyFont());
    setUpLabel (dismissedText, getSmallFont());
    dismissedText.setJustificationType (juce::Justification::centredLeft);
    note.setText (words::changedSince, juce::dontSendNotification);

    for (auto* child : std::initializer_list<juce::Component*> { &title, &targetBox, &checkButton, &listView })
        addAndMakeVisible (child);

    for (auto* child : std::initializer_list<juce::Component*> { &figures, &note })
        addChildComponent (child);

    for (auto* child : std::initializer_list<juce::Component*> { &message, &dismissedText, &bringBackButton })
        list.addChildComponent (child);

    listView.setViewedComponent (&list, false);
    listView.setScrollBarsShown (true, false);
    listView.setWantsKeyboardFocus (false);

    lookAndFeelChanged();
    context.addListener (this);
    update();
}

MixCheckView::~MixCheckView()
{
    context.removeListener (this);
    listView.setViewedComponent (nullptr, false);
}

juce::String MixCheckView::getRowText (int row) const
{
    return rows[(std::size_t) row]->getText();
}

juce::Button& MixCheckView::getShowButton (int row) const
{
    return rows[(std::size_t) row]->getShowButton();
}

juce::Button& MixCheckView::getDismissButton (int row) const
{
    return rows[(std::size_t) row]->getDismissButton();
}

void MixCheckView::refreshTooltips()
{
    checkButton.setTooltip (whyNot.isEmpty() ? withShortcut (commands, words::checkTip, "mix.check") : whyNot);
}

void MixCheckView::refreshNow()
{
    update();
}

//==============================================================================
void MixCheckView::update()
{
    using Stage = MixCheckStatus::Stage;
    cancelPendingUpdate();

    const auto status = getMixCheckStatus (context);
    const auto isChecked = status.stage == Stage::checked;
    wasCurrent = status.isCurrent;
    whyNot = getWhyNotCheckMix (context);

    targetBox.setSelectedId (getTargetID (getMixTarget (context)), juce::dontSendNotification);
    checkButton.setEnabled (whyNot.isEmpty() && status.stage != Stage::running);
    refreshTooltips();

    const auto said = isChecked ? describeFigures (status) : juce::String();
    figures.setText (said, juce::dontSendNotification);
    figures.setVisible (said.isNotEmpty());
    note.setVisible (isChecked && ! status.isCurrent);

    std::vector<MixFinding> toShow;
    auto numDismissed = 0;

    if (isChecked)
    {
        for (const auto& finding : status.findings)
        {
            if (finding.dismissed)
                ++numDismissed;
            else
                toShow.push_back (finding);
        }
    }

    juce::String instead; // of the rows

    switch (status.stage)
    {
        case Stage::unchecked:
            instead = words::unchecked;
            break;
        case Stage::running:
            instead = words::running;
            break;
        case Stage::failed:
            instead = status.whyFailed;
            break;
        case Stage::checked:
            if (toShow.empty())
                instead = numDismissed > 0 ? words::restDismissed : words::clean;
            break;
    }

    message.setText (instead, juce::dontSendNotification);
    message.setVisible (instead.isNotEmpty());
    dismissedText.setText (numDismissed > 0 ? juce::String (words::dismissed (numDismissed)) : juce::String(), juce::dontSendNotification);
    dismissedText.setVisible (numDismissed > 0);
    bringBackButton.setVisible (numDismissed > 0);

    showRows (toShow);

    for (const auto& row : rows)
        row->setWhyNotShown (isRecording (context) ? whyNot : juce::String());

    resized();
}

void MixCheckView::showRows (const std::vector<MixFinding>& found)
{
    if (std::equal (rows.begin(), rows.end(), found.begin(), found.end(),
                    [] (const auto& row, const MixFinding& finding) { return readsTheSame (row->getFinding(), finding); }))
        return;

    // The keys stay in the list as a row goes: at the same button of the row in its place, or else at Check Mix.
    const auto focused = std::find_if (rows.begin(), rows.end(), [] (const auto& row) { return row->hasKeyboardFocus (true); });
    const auto hadKeys = focused != rows.end();
    const auto wasAtShow = hadKeys && (*focused)->getShowButton().hasKeyboardFocus (false);
    const auto place = (std::size_t) std::distance (rows.begin(), focused);
    rows.clear();

    for (const auto& finding : found)
    {
        rows.push_back (std::make_unique<Row> (*this, finding));
        list.addAndMakeVisible (*rows.back());
    }

    layOutList();

    if (hadKeys && rows.empty())
    {
        checkButton.grabKeyboardFocus();
    }
    else if (hadKeys)
    {
        auto& row = *rows[std::min (place, rows.size() - 1)];
        (wasAtShow ? row.getShowButton() : row.getDismissButton()).grabKeyboardFocus();
    }
}

void MixCheckView::targetChosen()
{
    const auto chosen = targetBox.getSelectedId() - 1;

    if (! juce::isPositiveAndBelow (chosen, (int) std::size (targetWords)))
        return;

    settings.set (Settings::mixCheckTarget, targetWords[chosen].second);
    setMixTarget (context, targetWords[chosen].first);
}

void MixCheckView::show (const MixFinding& finding)
{
    showMixFinding (context, finding);

    if (onShown != nullptr)
        onShown();
}

//==============================================================================
void MixCheckView::projectChanged()
{
    wasRunning = false; // a check of the project before is forgotten without a word (MixCheck::forget())

    if (inSight)
        triggerAsyncUpdate();
}

void MixCheckView::songChanged (const SongChanges&)
{
    // A track renamed or gone, or what the check heard changed.
    if (inSight)
        triggerAsyncUpdate();
}

void MixCheckView::mixCheckChanged()
{
    const auto running = getMixCheckStatus (context).stage == MixCheckStatus::Stage::running;
    const auto started = running && ! wasRunning;
    wasRunning = running;

    if (started && onCheckStarted != nullptr)
        onCheckStarted();

    if (inSight)
        triggerAsyncUpdate();
}

void MixCheckView::handleAsyncUpdate()
{
    update();
}

void MixCheckView::timerCallback()
{
    if (isMixCheckCurrent (context) != wasCurrent || getWhyNotCheckMix (context) != whyNot)
        update();
}

void MixCheckView::sightChanged()
{
    const auto seen = isInSight (*this);

    if (seen == inSight)
        return;

    inSight = seen;

    if (seen)
    {
        update();
        startTimerHz (looksPerSecond);
    }
    else
    {
        stopTimer();
    }
}

//==============================================================================
void MixCheckView::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void MixCheckView::lookAndFeelChanged()
{
    setThemeColour (figures, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (dismissedText, juce::Label::textColourId, &Palette::textMuted);
}

void MixCheckView::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (SideBar::titleHeight));
    const auto fromSides = [] (juce::Rectangle<int> line)
    { return line.withTrimmedLeft (SideBar::fieldLeft).withTrimmedRight (SideBar::fieldRight); };

    auto line = fromSides (area.removeFromTop (SideBar::inputRowHeight));
    targetBox.setBounds (line.withSizeKeepingCentre (line.getWidth(), SideBar::controlHeight));
    line = fromSides (area.removeFromTop (SideBar::buttonRowHeight));
    checkButton.setBounds (line.withSizeKeepingCentre (line.getWidth(), SideBar::controlHeight));

    for (auto* label : { &figures, &note })
    {
        if (! label->isVisible())
            continue;

        area.removeFromTop (Space::xs);
        label->setBounds (fromSides (area.removeFromTop (measureHeight (*label, line.getWidth()))));
    }

    area.removeFromTop (Space::s);
    listView.setBounds (area);
    layOutList();
}

void MixCheckView::layOutList()
{
    // As wide as the viewport, less its scroll bar where the rows don't fit without one.
    const auto layOut = [this] (int width)
    {
        const auto textWidth = width - SideBar::fieldLeft - SideBar::fieldRight;
        auto y = 0;

        if (message.isVisible())
        {
            const auto height = measureHeight (message, textWidth);
            message.setBounds (SideBar::fieldLeft, y, textWidth, height);
            y += height + Space::s;
        }

        for (const auto& row : rows)
        {
            const auto height = row->getHeightFor (width);
            row->setBounds (0, y, width, height);
            y += height;
        }

        if (dismissedText.isVisible())
        {
            juce::Rectangle<int> line (SideBar::fieldLeft, y, textWidth, SideBar::buttonRowHeight);
            const auto buttonWidth = getButtonWidth (bringBackButton);
            bringBackButton.setBounds (line.removeFromRight (buttonWidth).withSizeKeepingCentre (buttonWidth, SideBar::controlHeight));
            line.removeFromRight (Space::s);
            dismissedText.setBounds (line);
            y += SideBar::buttonRowHeight;
        }

        return y;
    };

    auto width = listView.getWidth();
    auto height = layOut (width);

    if (height > listView.getHeight())
    {
        width -= listView.getScrollBarThickness();
        height = layOut (width);
    }

    list.setSize (width, height);
}

void MixCheckView::scrollToShow (const juce::Component& row)
{
    const auto shownArea = listView.getViewArea();
    const auto bounds = row.getBounds();

    if (bounds.getY() < shownArea.getY())
        listView.setViewPosition (0, bounds.getY());
    else if (bounds.getBottom() > shownArea.getBottom())
        listView.setViewPosition (0, juce::jmin (bounds.getY(), bounds.getBottom() - shownArea.getHeight()));
}
} // namespace phazite::ui
