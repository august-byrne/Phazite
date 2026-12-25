// SPDX-License-Identifier: AGPL-3.0-or-later
// A choice whose options are pictures without names (the Saturator's shapes, Motion's sweep's waves), on the display that
// draws what it changes rather than in the editor's header, where nothing would say what it changes (the owner, 2026-12-20;
// docs/design/decisions.md): inside the display's frame, at its top left, Space::xs from its edges, as the Multiband's
// slopes sit in its crossovers' graph. Its options as the header's chips were (ChoiceButtons with pictures, each with its
// tooltip, titled with the choice's name and the option's) where they fit whole across the room the display gives it, each
// at least its picture's room; else its list, each option's picture beside its name (PictureList), as wide as its names
// want, or the room. Either picks as one undo step and shows the parameter's menu at a right-click; the DisplayTicker shows
// changes made elsewhere (automation, undo). It takes the bounds of what shows of it alone, so that a press elsewhere on the
// display goes to the display; the display draws its own drawing clear of its row, and may say the option chosen beside it
// (paintReadoutBeside()).
#pragma once

#include "ParameterControls.h"
#include "model/devices/ParameterHandle.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PictureList.h"
#include "ui/theme/DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace phazite::ui
{
class GraphChoice : public juce::Component,
                    private DisplayTicker::Display
{
public:
    // Each option's tooltip, in the choice's order, where given (how it sounds), as its button's; else its name.
    GraphChoice (const ParameterSource&, devices::DeviceParameter, OptionPicture, const std::vector<juce::String>& tooltips = {});
    ~GraphChoice() override;

    ChoiceButtons& getButtons() noexcept { return *buttons; }
    juce::ComboBox& getList() noexcept { return list; }

    // Whether its buttons show now, rather than its list.
    bool showsButtons() const noexcept { return buttons->isVisible(); }

    // How tall its row is: a slope's in the Multiband's graph, and inside the frame of a sweep's LFO strip with Space::xs
    // above and below.
    static constexpr int rowHeight = 20;

    // The width of its buttons at their own (the header's chips'), the least they show every picture whole at, and its list's
    // that shows each option's name whole beside its picture.
    int getButtonsWidth() const;
    int getLeastButtonsWidth() const;
    int getListWidth() const noexcept { return listWidth; }

    // Places it in a display's frame (in its parent's coordinates): at the frame's top left, or at its left in its middle
    // (inside a strip as tall as its row and Space::xs above and below), Space::xs from the edges, its buttons at their own
    // width where the room takes it, else narrower down to their least, else its list. Returns its row across the frame's
    // inside, which the display draws its drawing clear of (below it, or after it in a strip).
    enum class Where
    {
        topLeft,
        left
    };

    juce::Rectangle<int> placeIn (juce::Rectangle<int> frame, Where = Where::topLeft);

    // The option chosen's name; and, in its parent's paint, a text (the option's name, or what a drag on the display moves)
    // after it in its row, where it fits whole there: whether it did.
    juce::String getChosenName() const;
    bool paintReadoutBeside (juce::Graphics&, const Palette&, const juce::String&) const;

private:
    std::unique_ptr<ChoiceButtons> buttons;
    PictureList list;
    ChoiceAttachment attachment { list };
    ParameterHandle parameter;
    std::vector<juce::String> names;
    int listWidth = 0;
    juce::Rectangle<int> row; // its row, as placed, in its parent's coordinates

    void tick() override { attachment.update(); }
};
} // namespace phazite::ui
