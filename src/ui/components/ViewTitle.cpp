// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ViewTitle.h"
#include "ui/theme/LookAndFeel.h"

#include <utility>

namespace phazite::ui
{
ViewTitle::ViewTitle (const juce::String& viewName)
    : name (viewName)
{
    setTitle (name);
    setInterceptsMouseClicks (false, true); // its actions take theirs
}

void ViewTitle::setText (const juce::String& newName)
{
    if (newName == name)
        return;

    name = newName;
    setTitle (name);
    repaint();
}

void ViewTitle::addAction (juce::Button& action)
{
    actions.emplace_back (&action);
    addAndMakeVisible (action);
    resized();
}

juce::Rectangle<int> ViewTitle::getNameArea() const
{
    auto area = getLocalBounds().withTrimmedLeft (nameInset);

    for (const auto& action : actions)
        if (action != nullptr && action->isVisible())
            area.setRight (juce::jmin (area.getRight(), action->getX() - Space::xs));

    return area;
}

void ViewTitle::setNameInset (int inset)
{
    if (std::exchange (nameInset, inset) != inset)
    {
        resized();
        repaint();
    }
}

void ViewTitle::setNameDrawn (bool isDrawn)
{
    if (std::exchange (nameDrawn, isDrawn) != isDrawn)
        repaint();
}

void ViewTitle::paint (juce::Graphics& g)
{
    // The view's name at the title size, semibold, in Title Case, so far from the part's edge, clear of the actions: a title of
    // the view it heads, a step above the text in it (2026-12-12; small and bold, it read as a code tool's section label).
    if (! nameDrawn)
        return;

    g.setColour (getPalette (*this).text);
    g.setFont (juce::FontOptions (TextSize::title, juce::Font::bold)); // Inter's SemiBold (LookAndFeel)
    g.drawText (name, getNameArea(), juce::Justification::centredLeft, true);
}

void ViewTitle::resized()
{
    // From the right edge, inset as VS Code's title actions are, each so far from the next. The title runs along the top of a
    // side panel's card to its right edge, so the last action sits in the card's top right corner: their washes and focus rings
    // concentric with the card's corner, every action's the row's.
    auto area = getLocalBounds().withTrimmedRight (SideBar::titlePadding);
    const juce::Point<float> gaps { (float) SideBar::titlePadding, (float) ((getHeight() - SideBar::actionSize) / 2) };

    for (auto action = actions.rbegin(); action != actions.rend(); ++action)
    {
        if (*action == nullptr)
            continue;

        (*action)->setBounds (area.removeFromRight (SideBar::actionSize).withSizeKeepingCentre (SideBar::actionSize, SideBar::actionSize));
        area.removeFromRight (SideBar::actionGap);
        setCardCornerGaps (**action, gaps);
    }
}
} // namespace phazite::ui
