// SPDX-License-Identifier: AGPL-3.0-or-later
// Which tool a time line editor uses (TimelineEditor.h), and the rules of choosing one. Tool keys spring back, as in Bitwig
// and Live: tapping a tool's key switches to the tool, but holding the key while using the mouse keeps the tool only until
// the key is let go (or, if a drag is still going on then, until it ends). Buttons and the palette switch for good. A tool
// chosen while the mouse is down in the editor takes over once it goes up: what the mouse is doing goes on with the tool it
// began with.
#pragma once

#include "SmartTool.h"

#include <optional>

namespace phazite::ui
{
class ToolChoice
{
public:
    Tool get() const noexcept { return tool; }

    // A tool chosen (a button, the palette, a key's command; the editor has made it one it uses): the tool it switched to, or
    // nothing where the tool in use stays. While the mouse is down, it waits until the mouse goes up; chosen again, the tool
    // in use stays, so that a held key's repeats end nothing the mouse is doing.
    std::optional<Tool> choose (Tool);

    // A tool's key went down, before its tool is chosen; and it was let go: the tool to choose now, springing back, where it
    // was held while the mouse was used and the mouse is up.
    void keyPressed() noexcept;
    std::optional<Tool> keyReleased();

    // The mouse went down anywhere in the editor, and up again: the tool to choose now, one chosen or sprung back to while
    // it was down.
    void mouseWentDown() noexcept;
    std::optional<Tool> mouseWentUp();
    bool isMouseDown() const noexcept { return mouseDown; }

private:
    Tool tool = Tool::smart;
    std::optional<Tool> beforeKey; // while a tool's key is down: the tool to spring back to
    bool usedWhileKeyDown = false; // and whether the mouse was pressed meanwhile
    std::optional<Tool> afterDrag; // the tool to go to as the mouse goes up
    bool mouseDown = false;
};
} // namespace phazite::ui
