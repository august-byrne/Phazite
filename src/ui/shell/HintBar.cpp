// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HintBar.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/timeline/TimelineEditor.h"

#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

HintBar::HintBar()
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), hintHz)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::hintBar::titles::hintBar);
    juce::Desktop::getInstance().addGlobalMouseListener (&dragWatch);
}

HintBar::~HintBar()
{
    juce::Desktop::getInstance().removeGlobalMouseListener (&dragWatch);
}

void HintBar::setDefaultHint (std::function<juce::String()> getText)
{
    defaultHint = std::move (getText);
    tick();
}

void HintBar::paint (juce::Graphics& g)
{
    // On the status bar's background, the window's frame.
    const auto& p = getPalette (*this);
    // Its ground, a plate (ui/theme/Materials.h).
    drawPlate (g, getLook (*this), p, { .kind = PlateKind::ground, .area = getLocalBounds().toFloat(), .fill = p.surface });

    g.setColour (alert.isNotEmpty() ? p.warning : p.textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (alert.isNotEmpty() ? alert : hint, getLocalBounds().reduced (Space::s, 0), juce::Justification::centredLeft, true);
}

void HintBar::setAlert (const juce::String& text, std::function<void()> fix)
{
    if (text == alert)
        return;

    alert = text;
    fixAlert = std::move (fix);
    setMouseCursor (alert.isNotEmpty() && fixAlert != nullptr ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    setDescription (alert);

    // Screen readers say it as it comes.
    if (alert.isNotEmpty())
        if (auto* handler = getAccessibilityHandler())
            handler->postAnnouncement (alert, juce::AccessibilityHandler::AnnouncementPriority::high);

    repaint();
}

void HintBar::showOutcome (const juce::String& text)
{
    outcome = text;
    outcomeUntil = juce::Time::getMillisecondCounterHiRes() + outcomeSeconds * 1000.0;

    if (outcome.isNotEmpty())
        if (auto* handler = getAccessibilityHandler())
            handler->postAnnouncement (outcome, juce::AccessibilityHandler::AnnouncementPriority::medium);

    tick();
}

void HintBar::mouseUp (const juce::MouseEvent& e)
{
    if (! e.mouseWasClicked())
        return;

    if (alert.isNotEmpty())
    {
        if (fixAlert != nullptr)
            fixAlert();
    }
    else if (onClick != nullptr)
    {
        onClick();
    }
}

void HintBar::tick()
{
    juce::String text;
    auto& desktop = juce::Desktop::getInstance();
    auto* under = desktop.getMainMouseSource().getComponentUnderMouse();

    // While a button is held JUCE keeps as under the pointer the component the press began on, not the one the pointer is over
    // now (it follows the pointer only while no button is down): a drag from the browser is read where its last move left
    // the pointer (dragWatch). The image a drag shows takes no clicks, so it is never what is found there.
    auto* atPointer = dragWatch.held && desktop.getMainMouseSource().isDragging() ? desktop.findComponentAt (dragWatch.at) : under;

    // While a drag in an editor moves something, where it is now (TimelineEditor::getDragReadout()), followed more often than
    // the hints, as the drag goes: from the editor the press began in (its own drags), or else the one under the pointer (an
    // item from the browser held over it). Or what a drop would do where an item from the browser is held (DropReadout,
    // ui/input/LibraryDrag.h).
    for (auto* start : { under, atPointer })
    {
        for (auto* c = start; c != nullptr && text.isEmpty(); c = c->getParentComponent())
        {
            if (auto* editor = dynamic_cast<TimelineEditor*> (c))
                text = editor->getDragReadout();
            else if (auto* place = dynamic_cast<DropReadout*> (c))
                text = place->getDropReadout();
        }

        if (text.isNotEmpty() || atPointer == under)
            break;
    }

    if (const auto dragging = text.isNotEmpty(); dragging != readingDrag)
    {
        readingDrag = dragging;
        setTimesPerSecond (dragging ? dragReadoutHz : hintHz);
    }

    // Else what a command just made, for a while.
    if (outcome.isNotEmpty() && juce::Time::getMillisecondCounterHiRes() >= outcomeUntil)
        outcome.clear();

    if (text.isEmpty())
        text = outcome;

    // The nearest component under the pointer that explains itself.
    for (auto* c = under; c != nullptr && text.isEmpty(); c = c->getParentComponent())
    {
        if (auto* client = dynamic_cast<juce::TooltipClient*> (c))
            text = client->getTooltip();

        if (text.isEmpty() && c->getDescription().isNotEmpty())
            text = c->getTitle().isNotEmpty() ? juce::String (words::hintBar::described (c->getTitle(), c->getDescription()))
                                              : c->getDescription();
    }

    if (text.isEmpty() && defaultHint != nullptr)
        text = defaultHint();

    if (text != hint)
    {
        hint = text;

        if (alert.isEmpty())
            repaint();
    }
}
} // namespace phazite::ui
