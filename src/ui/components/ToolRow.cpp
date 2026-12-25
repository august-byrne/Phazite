// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ToolRow.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

RowMenuButton::RowMenuButton (const juce::String& title)
    : juce::Button (title),
      arrow (createIcon (Icon::expanded))
{
    setButtonIntent (*this, ButtonIntent::open);
    setTitle (title);
}

void RowMenuButton::setText (const juce::String& newText, const juce::String& quieter, const juce::String& spoken)
{
    if (text == newText && quieterWord == quieter)
        return;

    text = newText;
    quieterWord = quieter;
    // In words: what the More menu calls it where it doesn't fit the row (its button text), and what a screen reader says
    // after its title (its description: JUCE reads a button's title where it has one, never its text).
    setButtonText (spoken.isNotEmpty() ? spoken : text);
    setDescription (getButtonText());
    repaint();
}

void RowMenuButton::setChosen (bool isChosen)
{
    if (chosen != isChosen)
    {
        chosen = isChosen;
        repaint();
    }
}

int RowMenuButton::getIdealWidth() const
{
    // As paintButton() lays it out: each text with a pixel to spare, as a text drawn in less room than it measures loses its
    // last letters ("2 bars aut").
    const auto main = juce::Font (juce::FontOptions (TextSize::body)), small = juce::Font (juce::FontOptions (TextSize::small));
    auto width = 2.0f * (float) Space::s + juce::GlyphArrangement::getStringWidth (main, text) + 1.0f + (float) RowMenuButtonTint::arrowGap
                 + RowMenuButtonTint::arrowSize;

    if (quieterWord.isNotEmpty())
        width += (float) Space::xs + juce::GlyphArrangement::getStringWidth (small, quieterWord) + 1.0f;

    return (int) std::ceil (width);
}

void RowMenuButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    // A quiet button, as the row's others: the hover wash under the pointer, the focus outline with the keyboard.
    const auto& p = getPalette (*this);
    const auto bounds = getLocalBounds().toFloat();

    drawKey (g, getLook (*this), p,
             { .intent = getButtonIntent (*this),
               .face = KeyFace::quiet,
               .state = { .enabled = isEnabled(), .over = isHighlighted, .down = isDown, .focused = hasKeyboardFocus (false) },
               .shape = MaterialShape::rounded (bounds, cornerRadius),
               .bounds = bounds });

    // Its text, the quieter word after it, and the arrow of a menu at the right.
    const auto alpha = isEnabled() ? 1.0f : 0.5f;
    const auto main = juce::Font (juce::FontOptions (TextSize::body)), small = juce::Font (juce::FontOptions (TextSize::small));
    auto area = bounds.reduced ((float) Space::s, 0.0f);
    const auto arrowArea = area.removeFromRight (RowMenuButtonTint::arrowSize)
                               .withSizeKeepingCentre (RowMenuButtonTint::arrowSize, RowMenuButtonTint::arrowSize);
    area.removeFromRight ((float) RowMenuButtonTint::arrowGap);

    g.setColour ((chosen ? p.text : p.textMuted).withMultipliedAlpha (alpha));
    g.setFont (main);
    const auto textWidth = juce::GlyphArrangement::getStringWidth (main, text);
    g.drawText (text, area.removeFromLeft (textWidth + 1.0f), juce::Justification::centredLeft, false);

    if (quieterWord.isNotEmpty())
    {
        area.removeFromLeft ((float) Space::xs);
        g.setColour (p.textMuted.withMultipliedAlpha (alpha));
        g.setFont (small);
        g.drawText (quieterWord, area, juce::Justification::centredLeft, false);
    }

    if (arrow != nullptr)
    {
        if (const auto colour = p.textMuted.withMultipliedAlpha (alpha); arrowColour != colour)
        {
            arrow->replaceColour (arrowColour, colour);
            arrowColour = colour;
        }

        drawIconWithin (g, *arrow, arrowArea);
    }
}

//==============================================================================
juce::Component* PastToolsTraverser::getDefaultComponent (juce::Component* parent)
{
    for (auto* each : getAllComponents (parent))
        if (each->findParentComponentOfClass<ToolRow>() == nullptr)
            return each;

    return nullptr;
}

ToolRow::ToolRow()
    : moreButton (words::toolRow::more, Icon::moreActions)
{
    // Clicks between the controls go to what is behind the row: its area's tab bar.
    setInterceptsMouseClicks (false, true);

    setButtonIntent (moreButton, ButtonIntent::open);
    moreButton.setQuiet (true);
    moreButton.setTooltip (words::toolRow::moreTooltip);
    moreButton.setMouseClickGrabsKeyboardFocus (false);
    moreButton.onClick = [this] { showMoreMenu(); };
    addChildComponent (moreButton);
}

void ToolRow::add (Item item)
{
    jassert (item.control != nullptr && item.getWidth != nullptr);
    addChildComponent (*item.control);
    items.push_back (std::move (item));
    inRow.push_back (false);
    cutShort.push_back (false);
    resized();
}

void ToolRow::setMoreItems (std::function<void (juce::PopupMenu&)> addItems, const juce::String& moreTooltip)
{
    moreItems = std::move (addItems);
    moreButton.setTooltip (moreTooltip);
    resized();
}

void ToolRow::update()
{
    resized();
}

bool ToolRow::isWanted (size_t index) const
{
    return items[index].isWanted == nullptr || items[index].isWanted();
}

bool ToolRow::isInRow (const juce::Component& control) const
{
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].control == &control)
            return inRow[i] && control.isVisible();

    return false;
}

bool ToolRow::isInMoreMenu (const juce::Component& control) const
{
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].control == &control)
            return i < inRow.size() && ! inRow[i] && isWanted (i);

    return false;
}

bool ToolRow::isCutShort (const juce::Component& control) const
{
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].control == &control)
            return i < inRow.size() && inRow[i] && cutShort[i];

    return false;
}

int ToolRow::getIdealWidth() const
{
    auto width = 0;
    auto first = true;

    for (size_t i = 0; i < items.size(); ++i)
    {
        if (! isWanted (i))
            continue;

        width += (first ? 0 : items[i].gapBefore) + std::max (0, items[i].getWidth());
        first = false;
    }

    if (moreItems != nullptr)
        width += (first ? 0 : ToolRowTint::gap) + ToolRowTint::button;

    return width;
}

void ToolRow::resized()
{
    // Every control it wants; then, while they and the More button don't fit, what can narrow first does, the least needed
    // first (the rightmost of equals first), then what narrows next; then the least needed leaves the row for the More menu;
    // then what narrows last does, and then what leaves last leaves. The room left over goes back to what narrowed.
    const auto count = items.size();
    std::vector<bool> wanted (count);
    std::vector<int> widths (count);
    std::vector<size_t> narrowedInTurn;
    inRow.assign (count, false);
    cutShort.assign (count, false);

    for (size_t i = 0; i < count; ++i)
    {
        wanted[i] = isWanted (i);
        inRow[i] = wanted[i];
        widths[i] = wanted[i] ? std::max (0, items[i].getWidth()) : 0;
    }

    const auto isNarrowed = [&narrowedInTurn] (size_t i)
    { return std::find (narrowedInTurn.begin(), narrowedInTurn.end(), i) != narrowedInTurn.end(); };

    const auto narrowsNow = [&] (size_t i, int stage)
    {
        return inRow[i] && ! isNarrowed (i) && items[i].narrows == stage && items[i].getLeastWidth != nullptr
               && items[i].getLeastWidth() < widths[i];
    };

    const auto needsMore = [&]
    {
        if (moreItems != nullptr)
            return true;

        for (size_t i = 0; i < count; ++i)
            if (wanted[i] && ! inRow[i])
                return true;

        return false;
    };

    const auto rowWidth = [&]
    {
        auto width = 0;
        auto first = true;

        for (size_t i = 0; i < count; ++i)
        {
            if (! inRow[i])
                continue;

            width += (first ? 0 : items[i].gapBefore) + widths[i];
            first = false;
        }

        return needsMore() ? width + (first ? 0 : ToolRowTint::gap) + ToolRowTint::button : width;
    };

    // The least needed of those that may, the rightmost of equals first; one in use is needed most, as the row says so.
    const auto getPriority = [this] (size_t i)
    { return items[i].isInUse != nullptr && items[i].isInUse() ? std::numeric_limits<int>::max() : items[i].priority; };
    const auto findLeast = [&] (auto&& may)
    {
        std::optional<size_t> found;

        for (size_t i = 0; i < count; ++i)
            if (may (i) && (! found.has_value() || getPriority (i) <= getPriority (*found)))
                found = i;

        return found;
    };

    const auto narrowAll = [&] (int stage)
    {
        while (rowWidth() > getWidth())
        {
            const auto next = findLeast ([&] (size_t i) { return narrowsNow (i, stage); });

            if (! next.has_value())
                break;

            widths[*next] = std::max (0, items[*next].getLeastWidth());
            narrowedInTurn.push_back (*next);
        }
    };

    const auto leaveAll = [&] (bool last)
    {
        while (rowWidth() > getWidth())
        {
            const auto out =
                findLeast ([&] (size_t i) { return inRow[i] && items[i].addToMenu != nullptr && items[i].leavesLast == last; });

            if (! out.has_value())
                break;

            inRow[*out] = false;
        }
    };

    narrowAll (narrowsFirst);
    narrowAll (narrowsNext);
    leaveAll (false);
    narrowAll (narrowsLast);
    leaveAll (true);

    // The room left over: back to what narrowed, the last to narrow first, each up to its own width; then to what fills.
    for (auto turn = narrowedInTurn.rbegin(); turn != narrowedInTurn.rend(); ++turn)
    {
        if (! inRow[*turn])
            continue;

        const auto missing = std::max (0, items[*turn].getWidth() - widths[*turn]);
        const auto spare = std::max (0, getWidth() - rowWidth());

        if (! items[*turn].narrowsWhole || spare >= missing)
            widths[*turn] += std::min (spare, missing);
    }

    for (size_t i = 0; i < count; ++i)
        if (inRow[i] && items[i].fills)
            widths[i] += std::max (0, getWidth() - rowWidth());

    // From the left, each in the middle of the row's height, the More button after them; one that can't leave where nothing
    // more can give way is cut short, before the More button where that shows, so that what went into its menu can still be
    // reached, and at the row's end otherwise, rather than drawn past it.
    const auto y = (getHeight() - ToolRowTint::button) / 2;
    const auto moreShows = needsMore() && getWidth() >= ToolRowTint::button;
    const auto controlsEnd = moreShows ? std::max (0, getWidth() - ToolRowTint::gap - ToolRowTint::button) : getWidth();
    auto x = 0;
    auto first = true;

    for (size_t i = 0; i < count; ++i)
    {
        auto& control = *items[i].control;
        control.setVisible (inRow[i]);

        if (! inRow[i])
            continue;

        x += first ? 0 : items[i].gapBefore;
        const auto placed = std::clamp (controlsEnd - x, 0, widths[i]);
        control.setBounds (std::min (x, controlsEnd), y, placed, ToolRowTint::button);
        cutShort[i] = placed < widths[i];
        x += widths[i];
        first = false;
    }

    const auto moreX = x + (first ? 0 : ToolRowTint::gap);
    moreButton.setBounds (std::min (moreX, getWidth() - ToolRowTint::button), y, ToolRowTint::button, ToolRowTint::button);
    moreButton.setVisible (moreShows);

    // The control at its right end in the card's corner, where the row runs on to one: its corner concentric with the card's.
    juce::Component* last = moreButton.isVisible() ? &moreButton : nullptr;

    for (size_t i = 0; i < count && last == nullptr; ++i)
        if (inRow[count - 1 - i])
            last = items[count - 1 - i].control;

    for (auto* control : getChildren())
    {
        const auto inCorner = cardCorner.has_value() && control == last;
        setCardCornerGaps (*control, inCorner
                                         ? std::optional (juce::Point<float> (cardCorner->x + (float) (getWidth() - control->getRight()),
                                                                              cardCorner->y + (float) control->getY()))
                                         : std::nullopt);
    }

    // Its ideal width changed (a control's, or what is wanted): its area lays it out again.
    const auto ideal = getIdealWidth();

    if (const auto was = std::exchange (lastIdealWidth, ideal); was >= 0 && was != ideal && onIdealWidthChanged != nullptr)
        onIdealWidthChanged();
}

void ToolRow::setCardCorner (std::optional<juce::Point<float>> fromRowEnd)
{
    const auto same = fromRowEnd.has_value() == cardCorner.has_value()
                      && (! fromRowEnd.has_value()
                          || (juce::exactlyEqual (fromRowEnd->x, cardCorner->x) && juce::exactlyEqual (fromRowEnd->y, cardCorner->y)));

    if (same)
        return;

    cardCorner = fromRowEnd;
    resized();
}

juce::PopupMenu ToolRow::getMoreMenu() const
{
    // What doesn't fit, each as the menu offers it, then what the owner always offers here.
    juce::PopupMenu menu;

    for (size_t i = 0; i < items.size(); ++i)
        if (! inRow[i] && isWanted (i) && items[i].addToMenu != nullptr)
            items[i].addToMenu (menu);

    if (moreItems != nullptr)
    {
        if (menu.getNumItems() > 0)
            menu.addSeparator();

        moreItems (menu);
    }

    return menu;
}

void ToolRow::showMoreMenu()
{
    getMoreMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton));
}
} // namespace phazite::ui
