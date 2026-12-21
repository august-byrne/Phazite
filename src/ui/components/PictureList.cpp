// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PictureList.h"

#include <PhaziteText/ui-components.h>

#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

PictureList::PictureList (OptionPicture optionPictures)
    : pictures (std::move (optionPictures))
{
}

juce::String PictureList::getTooltip()
{
    const auto about = juce::ComboBox::getTooltip();

    if (getSelectedItemIndex() < 0 || ! showsPictureAlone (*this))
        return about;

    const auto option = getText();
    return about.isEmpty() ? option : juce::String (words::pictureList::optionAndAbout (option, about));
}

int PictureList::getWidthFor (const std::vector<juce::String>& names, bool withPictures)
{
    return getListWidthFor (names, juce::Font (juce::FontOptions (TextSize::body)), withPictures);
}
} // namespace phazite::ui
