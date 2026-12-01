// SPDX-License-Identifier: AGPL-3.0-or-later
// What a window offers the components in it, which a control deep in the tree asks for without every constructor on the way
// handing it down: found from any component through its parents, as its look and feel is (ui/theme/LookAndFeel.h:
// getPalette()). The main window owns its own (app/MainWindow.h), and a panel in a window of its own offers the main
// window's (ui/shell/ShellLayout.h). A component in no window that offers any (most tests) has the defaults.
#pragma once

#include "model/project/ProjectContext.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace phazite::ui
{
struct WindowServices
{
    // What holds the window while a plug-in reads a value typed into one of its controls (ParameterText.h:
    // readTypedValue()): the open project's hold for work (ProjectContext::holdForWork(), the window's one hold,
    // src/app/InputHold.h), as a scoped token, let go of as the value is read or given up. None holds nothing.
    std::function<std::unique_ptr<ProjectContext::WorkHold> (const juce::String& title, ProjectContext::Cancel)> holdForTypedValue {};
};

// A component that offers a window's services to the components in it: a window, or what fills it.
class WindowServicesOwner
{
public:
    virtual ~WindowServicesOwner() = default;
    virtual const WindowServices& getWindowServices() const = 0;
};

// The services of the window a component is in: those the component itself or the nearest of its parents offers; the
// defaults where none does. Message thread.
const WindowServices& findWindowServices (const juce::Component&);
} // namespace phazite::ui
