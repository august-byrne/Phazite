// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ToolRow.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>

#include <algorithm>
#include <cmath>
#include <optional>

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
    // Every control it wants; then, while they and the More button don't fit, the least needed leaves the row (the rightmost
    // of equals first), for the More menu.
    const auto count = items.size();
    std::vector<bool> wanted (count);
    std::vector<int> widths (count);
    inRow.assign (count, false);

    for (size_t i = 0; i < count; ++i)
    {
        wanted[i] = isWanted (i);
        inRow[i] = wanted[i];
        widths[i] = wanted[i] ? std::max (0, items[i].getWidth()) : 0;
    }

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

    while (rowWidth() > getWidth())
    {
        std::optional<size_t> out;

        for (size_t i = 0; i < count; ++i)
            if (inRow[i] && (! out.has_value() || items[i].priority <= items[*out].priority))
                out = i;

        if (! out.has_value())
            break;

        inRow[*out] = false;
    }

    // From the left, each in the middle of the row's height, the More button after them.
    const auto y = (getHeight() - ToolRowTint::button) / 2;
    auto x = 0;
    auto first = true;

    for (size_t i = 0; i < count; ++i)
    {
        auto& control = *items[i].control;
        control.setVisible (inRow[i]);

        if (! inRow[i])
            continue;

        x += first ? 0 : items[i].gapBefore;
        control.setBounds (x, y, widths[i], ToolRowTint::button);
        x += widths[i];
        first = false;
    }

    const auto moreX = x + (first ? 0 : ToolRowTint::gap);
    moreButton.setBounds (moreX, y, ToolRowTint::button, ToolRowTint::button);
    moreButton.setVisible (needsMore() && moreX + ToolRowTint::button <= getWidth());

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
