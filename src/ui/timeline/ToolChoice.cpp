// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ToolChoice.h"

#include <utility>

namespace phazite::ui
{
std::optional<Tool> ToolChoice::choose (Tool newTool)
{
    // While the mouse is down, what it is doing goes on with the tool it began with, and the tool chosen takes over as it goes
    // up: changed in the middle of a drag, the tool ended the drag where it was, keeping copies a Ctrl+drag had just made on
    // their originals (known bug 21 until 2026-11-14).
    if (mouseDown)
    {
        afterDrag = newTool != tool ? std::optional (newTool) : std::nullopt;
        return std::nullopt;
    }

    if (newTool == tool)
        return std::nullopt;

    tool = newTool;
    return tool;
}

void ToolChoice::keyPressed() noexcept
{
    beforeKey = tool;
    usedWhileKeyDown = false;
    afterDrag.reset();
}

std::optional<Tool> ToolChoice::keyReleased()
{
    const auto back = std::exchange (beforeKey, std::nullopt);

    // A tap keeps the tool; a hold while the mouse was used springs back.
    if (! back.has_value() || ! usedWhileKeyDown)
        return std::nullopt;

    if (mouseDown)
    {
        afterDrag = back;
        return std::nullopt;
    }

    return back;
}

void ToolChoice::mouseWentDown() noexcept
{
    mouseDown = true;
    usedWhileKeyDown = beforeKey.has_value();
}

std::optional<Tool> ToolChoice::mouseWentUp()
{
    mouseDown = false;
    return std::exchange (afterDrag, std::nullopt);
}
} // namespace phazite::ui
