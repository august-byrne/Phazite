// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SmartTool.h"

#include <PhaziteText/ui-timeline.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::timeline;

namespace
{
    constexpr float minSplitHeight = 36.0f; // clips shorter than this don't select time from their upper half
} // namespace

juce::String getToolName (Tool tool)
{
    switch (tool)
    {
        case Tool::draw:
            return words::commands::tool::draw::tool;
        case Tool::paint:
            return words::commands::tool::paint::tool;
        case Tool::slice:
            return words::commands::tool::slice::tool;
        case Tool::slip:
            return words::commands::tool::slip::tool;
        case Tool::mute:
            return words::commands::tool::mute::tool;
        case Tool::erase:
            return words::commands::tool::deleteCommand::tool;
        case Tool::select:
            return words::commands::tool::select::tool;
        case Tool::zoom:
            return words::commands::tool::zoom::tool;
        case Tool::smart:
        default:
            return words::commands::tool::smart::tool;
    }
}

juce::String getToolCommandName (Tool tool)
{
    switch (tool)
    {
        case Tool::draw:
            return words::commands::tool::draw::name;
        case Tool::paint:
            return words::commands::tool::paint::name;
        case Tool::slice:
            return words::commands::tool::slice::name;
        case Tool::slip:
            return words::commands::tool::slip::name;
        case Tool::mute:
            return words::commands::tool::mute::name;
        case Tool::erase:
            return words::commands::tool::deleteCommand::name;
        case Tool::select:
            return words::commands::tool::select::name;
        case Tool::zoom:
            return words::commands::tool::zoom::name;
        case Tool::smart:
        default:
            return words::commands::tool::smart::name;
    }
}

juce::String getToolCommandID (Tool tool)
{
    switch (tool)
    {
        case Tool::draw:
            return "tool.draw";
        case Tool::paint:
            return "tool.paint";
        case Tool::slice:
            return "tool.slice";
        case Tool::slip:
            return "tool.slip";
        case Tool::mute:
            return "tool.mute";
        case Tool::erase:
            return "tool.delete";
        case Tool::select:
            return "tool.select";
        case Tool::zoom:
            return "tool.zoom";
        case Tool::smart:
        default:
            return "tool.smart";
    }
}

juce::String describeTool (Tool tool)
{
    switch (tool)
    {
        case Tool::draw:
            return words::commands::tool::draw::description;
        case Tool::paint:
            return words::commands::tool::paint::description;
        case Tool::slice:
            return words::commands::tool::slice::description;
        case Tool::slip:
            return words::commands::tool::slip::description;
        case Tool::mute:
            return words::commands::tool::mute::description;
        case Tool::erase:
            return words::commands::tool::deleteCommand::description;
        case Tool::select:
            return words::commands::tool::select::description;
        case Tool::zoom:
            return words::commands::tool::zoom::description;
        case Tool::smart:
        default:
            return words::commands::tool::smart::description;
    }
}

ClipZone getClipZone (juce::Rectangle<float> bounds, juce::Point<float> point, bool hasFades)
{
    const auto x = point.x - bounds.getX(), y = point.y - bounds.getY();
    const auto width = bounds.getWidth(), height = bounds.getHeight();

    // Narrow clips keep most of their width for moving.
    const auto edge = std::min (8.0f, width / 4.0f);
    const auto corner = std::min (12.0f, width / 3.0f);

    if (hasFades && y < std::min (10.0f, height / 3.0f))
    {
        if (x < corner)
            return ClipZone::fadeIn;

        if (x > width - corner)
            return ClipZone::fadeOut;
    }

    if (x < edge)
        return ClipZone::trimStart;

    if (x > width - edge)
        return ClipZone::trimEnd;

    // A short clip (on a short track) is too short to split in two: all of it moves.
    return y < height / 2.0f && height >= minSplitHeight ? ClipZone::selectRange : ClipZone::move;
}

juce::String describeClipZone (ClipZone zone)
{
    switch (zone)
    {
        case ClipZone::trimStart:
            return "Drag to trim the start of the clip. Hold Alt to place it freely.";
        case ClipZone::trimEnd:
            return "Drag to trim the end of the clip. Hold Alt to place it freely.";
        case ClipZone::fadeIn:
            return "Drag to fade the clip in.";
        case ClipZone::fadeOut:
            return "Drag to fade the clip out.";
        case ClipZone::selectRange:
            return "Click to select the clip; drag to select a time range. Ctrl+click adds to the selection.";
        case ClipZone::move:
        default:
            return "Drag to move the clip; with Ctrl held, to copy it, and with Ctrl and Shift, to make an alias. "
                   "Hold Alt to place it freely.";
    }
}
} // namespace phazite::ui
