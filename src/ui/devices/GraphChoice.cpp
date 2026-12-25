// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GraphChoice.h"
#include "devices/core/Values.h"
#include "model/base/Utf8.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>

namespace phazite::ui
{
GraphChoice::GraphChoice (const ParameterSource& device, devices::DeviceParameter choice, OptionPicture pictures,
                          const std::vector<juce::String>& tooltips)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      buttons (std::make_unique<ChoiceButtons> (device, choice, ChoiceButtons::Direction::across, tooltips, std::vector<juce::String>(),
                                                pictures)),
      list (pictures),
      parameter (device.getHandle (choice))
{
    if (const auto* info = device.findInfo (choice))
    {
        setTitle (phazite::toString (info->name));
        list.setTitle (phazite::toString (info->name));
        list.setTooltip (describeParameter (*info, parameter));

        for (const auto& option : info->choices)
            names.push_back (phazite::toString (option));
    }

    // A picture names nothing itself: where no tooltip says how an option sounds, its button's says its name.
    if (tooltips.empty())
        for (int option = 0; option < buttons->getNumButtons() && option < (int) names.size(); ++option)
            buttons->getButton (option).setTooltip (names[(size_t) option]);

    listWidth = PictureList::getWidthFor (names, true);
    attachment.setParameter (device.getHandle (choice));
    addAndMakeVisible (*buttons);
    addChildComponent (list);
}

GraphChoice::~GraphChoice() = default;

int GraphChoice::getButtonsWidth() const
{
    return buttons->getCompactWidth();
}

int GraphChoice::getLeastButtonsWidth() const
{
    return buttons->getLeastWidth();
}

juce::Rectangle<int> GraphChoice::placeIn (juce::Rectangle<int> frame, Where where)
{
    const auto inside = frame.reduced (Space::xs);
    row = where == Where::topLeft ? inside.withHeight (std::min (rowHeight, inside.getHeight()))
                                  : inside.withSizeKeepingCentre (inside.getWidth(), std::min (rowHeight, inside.getHeight()));

    const auto room = row.getWidth();
    const auto shows = room >= getLeastButtonsWidth();
    const auto width = shows ? std::min (room, getButtonsWidth()) : std::min (room, listWidth);
    buttons->setVisible (shows);
    list.setVisible (! shows);
    setBounds (row.withWidth (std::max (0, width)));
    (shows ? static_cast<juce::Component&> (*buttons) : list).setBounds (getLocalBounds());
    return row;
}

juce::String GraphChoice::getChosenName() const
{
    const auto chosen = devices::choice<int> (parameter.getValue() - parameter.getRange().start);
    return juce::isPositiveAndBelow (chosen, (int) names.size()) ? names[(size_t) chosen] : juce::String();
}

bool GraphChoice::paintReadoutBeside (juce::Graphics& g, const Palette& p, const juce::String& text) const
{
    const juce::Font font { juce::FontOptions (TextSize::small) };
    const auto room = row.withLeft (getRight() + Space::s).toFloat();

    if (text.isEmpty() || ! isVisible() || juce::GlyphArrangement::getStringWidth (font, text) > room.getWidth())
        return false;

    g.setColour (p.textMuted);
    g.setFont (font);
    g.drawText (text, room, juce::Justification::centredLeft, false);
    return true;
}
} // namespace phazite::ui
