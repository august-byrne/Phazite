// SPDX-License-Identifier: AGPL-3.0-or-later
// How ui::LookAndFeel draws the windows beside the main one: their frame, and their title bar where they wear Phazite's; and what JUCE
// puts in one of them, a table's headings and a question's icon.
#include "Icons.h"
#include "LookAndFeel.h"
#include "Materials.h"
#include "WindowButton.h"
#include "WindowHints.h"

#include <algorithm>

namespace phazite::ui
{
bool LookAndFeel::drawsTitleBars() const noexcept
{
#if JUCE_WINDOWS
    return true;
#elif JUCE_LINUX || JUCE_BSD
    return titleBarsDrawn;
#else
    return false;
#endif
}

void LookAndFeel::setTitleBarsDrawn (bool shouldBeDrawn) noexcept
{
    titleBarsDrawn = shouldBeDrawn; // a lifted look is never a window's
}

bool drawsTitleBars (const juce::Component& component)
{
    const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
    return lookAndFeel != nullptr && lookAndFeel->drawsTitleBars();
}

//==============================================================================
void LookAndFeel::fillResizableWindowBackground (juce::Graphics& g, int width, int height, const juce::BorderSize<int>&,
                                                 juce::ResizableWindow& window)
{
    const juce::Rectangle<int> whole (width, height);
    const auto shown = window.getContentComponentBorder().subtractedFrom (whole);

    if (shown != whole)
        drawPlate (g, getLook (theme), palette, { .kind = PlateKind::frame, .area = whole.toFloat(), .fill = palette.surface });

    g.setColour (window.getBackgroundColour());
    g.fillRect (shown);
}

void LookAndFeel::drawResizableWindowBorder (juce::Graphics& g, int width, int height, const juce::BorderSize<int>& border,
                                             juce::ResizableWindow& window)
{
    if (! window.isUsingNativeTitleBar())
        drawResizableFrame (g, width, height, border);
}

void LookAndFeel::drawResizableFrame (juce::Graphics& g, int width, int height, const juce::BorderSize<int>&)
{
#if JUCE_LINUX || JUCE_BSD
    g.setColour (palette.border);
    g.drawRect (0, 0, width, height);
#else
    juce::ignoreUnused (g, width, height);
#endif
}

void LookAndFeel::drawDocumentWindowTitleBar (juce::DocumentWindow& window, juce::Graphics& g, int width, int height, int, int,
                                              const juce::Image*, bool)
{
    if (height <= 0)
        return; // the system's title bar, or one of the window's own content (the main window's)

    // From the window's own edge, past a border beside the bar, whose left end the graphics start at.
    const auto edge = window.getBorderThickness().getLeft();
    auto bar = juce::Rectangle<int> (width, height).withLeft (-edge);
    const auto alpha = window.isActiveWindow() ? 1.0f : Shell::inactiveAlpha;

    if (logo == nullptr)
        logo = createLogo();

    if (const auto slot = bar.removeFromLeft (Shell::logoSlotWidth); logo != nullptr)
        logo->drawWithin (g, slot.withSizeKeepingCentre (Shell::logoSize, Shell::logoSize).toFloat(), juce::RectanglePlacement::centred,
                          alpha);

    for (const auto* button : { window.getMinimiseButton(), window.getMaximiseButton(), window.getCloseButton() })
        if (button != nullptr)
            bar.setRight (std::min (bar.getRight(), button->getX() - edge - Space::s));

    g.setColour (palette.text.withMultipliedAlpha (alpha));
    g.setFont (juce::FontOptions (TextSize::body));
    g.drawText (window.getName(), bar, juce::Justification::centredLeft, true);
}

juce::Button* LookAndFeel::createDocumentWindowButton (int buttonType)
{
    using Kind = WindowButton::Kind;
    return new WindowButton (buttonType == juce::DocumentWindow::minimiseButton   ? Kind::minimise
                             : buttonType == juce::DocumentWindow::maximiseButton ? Kind::maximise
                                                                                  : Kind::close);
}

void LookAndFeel::positionDocumentWindowButtons (juce::DocumentWindow& window, int, int y, int, int height, juce::Button* minimise,
                                                 juce::Button* maximise, juce::Button* close, bool)
{
    // To the window's own edge, past a border beside the bar, as the main window's are.
    auto x = window.getWidth();

    for (auto* button : { close, maximise, minimise })
    {
        if (button == nullptr)
            continue;

        x -= Shell::windowButtonWidth;
        button->setBounds (x, y, Shell::windowButtonWidth, height);
    }
}

//==============================================================================
void LookAndFeel::drawTableHeaderBackground (juce::Graphics& g, juce::TableHeaderComponent& header)
{
    auto area = header.getLocalBounds();
    g.setColour (palette.surfaceRaised);
    g.fillRect (area);
    g.setColour (palette.border);
    g.fillRect (area.removeFromBottom (1));

    for (int i = 0; i < header.getNumColumns (true); ++i)
        g.fillRect (header.getColumnPosition (i).removeFromRight (1));
}

void LookAndFeel::drawTableHeaderColumn (juce::Graphics& g, juce::TableHeaderComponent&, const juce::String& columnName, int, int width,
                                         int height, bool isMouseOver, bool isMouseDown, int columnFlags)
{
    using Header = juce::TableHeaderComponent;

    if (isMouseOver || isMouseDown)
        g.fillAll (palette.hover);

    auto area = juce::Rectangle<int> (width, height).reduced (Space::xs, 0);
    g.setColour (palette.text);

    if ((columnFlags & (Header::sortedForwards | Header::sortedBackwards)) != 0)
    {
        // Pointing up from the first to the last, as JUCE's.
        const auto place = area.removeFromRight (Space::m).toFloat().withSizeKeepingCentre ((float) Space::s, (float) Space::xs);
        const auto up = (columnFlags & Header::sortedForwards) != 0;
        const auto base = up ? place.getBottom() : place.getY(), tip = up ? place.getY() : place.getBottom();
        juce::Path arrow;
        arrow.addTriangle (place.getX(), base, place.getRight(), base, place.getCentreX(), tip);
        g.fillPath (arrow);
    }

    g.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
    g.drawText (columnName, area, juce::Justification::centredLeft, true);
}

//==============================================================================
void LookAndFeel::drawAlertBox (juce::Graphics& g, juce::AlertWindow& box, const juce::Rectangle<int>&, juce::TextLayout& text)
{
    // Where JUCE leaves room for them: a column for an icon, the text from so far down, and the buttons below it.
    // JUCE workaround W108 (docs/juce-workarounds.md)
    constexpr int iconColumn = 80, textTop = 30;
    const auto whole = box.getLocalBounds();

    g.fillAll (box.findColour (juce::AlertWindow::backgroundColourId));
    g.setColour (box.findColour (juce::AlertWindow::outlineColourId));
    g.drawRect (whole);

    auto textArea = whole.withTrimmedTop (textTop);

    if (const auto kind = box.getAlertType(); kind != juce::MessageBoxIconType::NoIcon)
    {
        const auto isWarning = kind == juce::MessageBoxIconType::WarningIcon;
        const auto place = textArea.removeFromLeft (iconColumn).removeFromTop (QuestionBoxTint::iconSize);
        TintedIcon icon (isWarning ? Icon::warning : kind == juce::MessageBoxIconType::InfoIcon ? Icon::info : Icon::question);
        icon.draw (g, place.withSizeKeepingCentre (QuestionBoxTint::iconSize, QuestionBoxTint::iconSize).toFloat(),
                   isWarning ? palette.warning : palette.focus);
    }

    text.draw (g, textArea.toFloat());
}

juce::Array<int> LookAndFeel::getWidthsForTextButtons (juce::AlertWindow& box, const juce::Array<juce::TextButton*>& buttons)
{
    giveWindowHints (box);
    return juce::LookAndFeel_V4::getWidthsForTextButtons (box, buttons);
}
} // namespace phazite::ui
