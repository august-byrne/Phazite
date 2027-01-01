// SPDX-License-Identifier: AGPL-3.0-or-later
// The column of icons along the window's left edge, as VS Code's activity bar (docs/design/versions.md: The activity
// bar): one for each of the left panel's views, the browser, the project (what the song holds: ui/project/ProjectView.h),
// the versions, the AI Assistant (AssistantView.h) and the check of the mix (ui/mixer/MixCheckView.h), and at its foot, as
// VS Code's Manage, the settings, whose menu holds the settings' commands, and whose badge says an update waits (an account's
// icon joins it with the first thing an account does: docs/design/window.md). It is always there: while the left panel is
// hidden, while another panel fills the window and in full screen. A click on the icon of the view the left panel shows hides
// the panel; on another, or while the panel is hidden, it shows that view there (the view.browser, view.project,
// view.versions, view.assistant and view.mixCheck commands, ShellLayout's). The view that shows is marked, and while the song
// has changes since its branch's last version, a badge on the Versions icon counts them.
#pragma once

#include "PanelLayout.h"
#include "model/project/ProjectContext.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace phazite::ui
{
class ActivityBar : public juce::Component,
                    private ProjectContext::Listener
{
public:
    ActivityBar (CommandBridge&, ProjectContext&);
    ~ActivityBar() override;

    // Which view the left panel shows, if it shows (in the main window or a window of its own).
    void showLeftPanel (bool shows, LeftView);
    void refreshTooltips(); // with the commands' keys, after the keymap changed; the settings' icon named after its command

    // For tests: whether an icon is marked as the view that shows, the count the Versions icon's badge shows (0 while it shows
    // none), the icon each view's button draws, and the icons, the views' and the settings' at the foot.
    bool isMarked (LeftView) const;
    int getVersionsBadge() const;
    Icon getIcon (LeftView) const;
    juce::Button& getButton (LeftView);
    juce::Button& getSettingsButton();

    // The settings' menu, as its icon opens it: Search Commands, the settings' windows, then the themes and the keymaps, and
    // last Check for Updates... (the main window's command, named for the update while one waits).
    juce::PopupMenu makeSettingsMenu();

    // A badge on the settings' icon while a newer Phazite waits to be installed, as VS Code marks its Manage icon (the main
    // window shows it: ui/shell/UpdatePanel.h, isUpdateWaiting()).
    void showUpdateBadge (bool);
    bool showsUpdateBadge() const;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Item;
    class FootItem;

    CommandBridge& commands;
    ProjectContext& context;
    std::unique_ptr<Item> browserItem, projectItem, versionsItem, assistantItem, mixCheckItem;
    std::unique_ptr<FootItem> settingsItem;

    Item& getItem (LeftView) const;
    void updateBadge();
    void projectChanged() override { updateBadge(); }
    void versionsChanged() override { updateBadge(); }
};

// The command that shows or hides one of the left panel's views ("view.browser", "view.project"...), and the view's name.
juce::String getLeftViewCommandID (LeftView);
juce::String getLeftViewName (LeftView);
} // namespace phazite::ui
