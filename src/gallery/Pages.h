// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace phazite::gallery
{
// One of the gallery's pages, in a viewport that scrolls it: as wide as the viewport, or as it must be to show what it holds
// at its own size (the viewport then scrolls it sideways too), and as tall as it asks to be.
class Page : public juce::Component
{
public:
    virtual int getHeightFor (int width) const = 0;
    virtual int getMinimumWidth() const { return 0; }
};

// The pages, in the order the list at the gallery's left shows them: each made when it is shown.
struct PageMaker
{
    juce::String name;
    std::unique_ptr<Page> (*make)();
};

const std::vector<PageMaker>& getPages();
} // namespace phazite::gallery
