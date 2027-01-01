// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ActivityBar.h"
#include "model/versions/VersionsModel.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

juce::String getLeftViewCommandID (LeftView view)
{
    return "view." + getLeftViewKey (view); // not user text: the command's ID
}

juce::String getLeftViewName (LeftView view)
{
    switch (view)
    {
        case LeftView::project:
            return words::commands::view::project::name;
        case LeftView::versions:
            return words::commands::view::versions::name;
        case LeftView::assistant:
            return words::commands::view::assistant::name;
        case LeftView::mixCheck:
            return words::commands::view::mixCheck::name;
        case LeftView::browser:
        default:
            return words::commands::view::browser::name;
    }
}

namespace
{
    // As VS Code counts the changes on its Source Control icon, and marks an update on its Manage icon: a pill at the icon's
    // lower right, in the accent color.
    void drawBadge (juce::Graphics& g, const juce::Component& item, juce::Rectangle<float> iconArea, const juce::String& count)
    {
        const auto& p = getPalette (item);
        g.setFont (juce::FontOptions (TextSize::badge, juce::Font::bold));
        const auto width = juce::jmax (Shell::activityBadgeHeight,
                                       juce::TextLayout::getStringWidth (g.getCurrentFont(), count) + Shell::activityBadgeHeight / 2.0f);
        const auto pill = juce::Rectangle<float> (width, Shell::activityBadgeHeight)
                              .withCentre (iconArea.getBottomRight().translated (-1.0f, -2.0f))
                              .constrainedWithin (item.getLocalBounds().toFloat());
        g.setColour (p.accent);
        g.fillRoundedRectangle (pill, Shell::activityBadgeHeight / 2.0f);
        g.setColour (p.textOnAccent);
        g.drawText (count, pill, juce::Justification::centred, false);
    }
} // namespace

//==============================================================================
// An icon for one of the left panel's views: an icon tab (paintTab()), its icon bright with a line on its right edge, the
// panel's side, while its view shows; the hover wash in a rounded box under the pointer. A switch to screen readers, on while
// its view shows ("Versions, switch, on").
class ActivityBar::Item : public juce::ToggleButton
{
public:
    Item (CommandBridge& bridge, LeftView shownView, Icon icon)
        : juce::ToggleButton (getLeftViewName (shownView)),
          commands (bridge),
          view (shownView),
          shownIcon (icon),
          tabIcon (icon)
    {
        setButtonRole (*this, ButtonRole::tab); // it shows its view in the left panel
        setTitle (getLeftViewName (view));
        setComponentID (getLeftViewCommandID (view)); // what lessons point at (Lessons::Step::target)
        setClickingTogglesState (false);              // the command decides what shows
        setToggleable (true);
        setMouseClickGrabsKeyboardFocus (false);
        onClick = [this] { commands.invoke (getLeftViewCommandID (view)); };
    }

    void setMarked (bool marked)
    {
        if (marked != getToggleState())
            setToggleState (marked, juce::dontSendNotification);
    }

    // The count on its badge (0: none), which screen readers say after its name ("Versions, 3 changes").
    void setBadge (int count)
    {
        if (std::exchange (badge, count) == count)
            return;

        setDescription (count > 0 ? juce::String (words::activityBar::changes (count)) : juce::String());
        repaint();
    }

    int getBadge() const noexcept { return badge; }
    Icon getIcon() const noexcept { return shownIcon; }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const auto iconSize = (float) Shell::activityIconSize;
        const TabLook look { .pillHeight = Shell::activityBoxSize,
                             .pillInset = (bounds.getWidth() - Shell::activityBoxSize) / 2.0f,
                             .icon = &tabIcon,
                             .iconSize = iconSize,
                             .iconAlone = true,
                             .side = TabSide::right };
        paintTab (g, *this, bounds, getToggleState(), isHighlighted || isDown, isDown, look);
        const auto iconArea = bounds.withSizeKeepingCentre (iconSize, iconSize);

        if (badge > 0)
            drawBadge (g, *this, iconArea,
                       badge > Shell::activityBadgeMost ? juce::String (Shell::activityBadgeMost) + "+" : juce::String (badge));
    }

    void refreshTooltip()
    {
        const auto about = view == LeftView::assistant  ? juce::String (words::activityBar::texts::assistantAskAModel)
                           : view == LeftView::versions ? juce::String (words::activityBar::texts::versionsSaveAVersion)
                           : view == LeftView::project  ? juce::String (words::activityBar::texts::projectWhatTheSong)
                           : view == LeftView::mixCheck ? juce::String (words::activityBar::texts::mixCheckLikelyProblems)
                                                        : juce::String (words::activityBar::texts::browserSoundsInstruments);
        setTooltip (withShortcut (commands, about, getLeftViewCommandID (view)));
    }

private:
    CommandBridge& commands;
    const LeftView view;
    const Icon shownIcon;
    TintedIcon tabIcon;
    int badge = 0;
};

//==============================================================================
// The icon at the bar's foot, which opens its menu.
class ActivityBar::FootItem : public juce::Button
{
public:
    FootItem (const juce::String& name, Icon iconShown)
        : juce::Button (name),
          icon (iconShown)
    {
        setButtonIntent (*this, ButtonIntent::open);
        setTitle (name);
        setMouseClickGrabsKeyboardFocus (false);
    }

    // A badge of one, which screen readers say after its name ("Settings, an update is waiting"), or none.
    void setBadge (bool shown, const juce::String& description)
    {
        setDescription (shown ? description : juce::String());

        if (std::exchange (badge, shown) != shown)
            repaint();
    }

    bool hasBadge() const noexcept { return badge; }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        // The face of the views' icons above it (an icon tab behind: paintTab()), as VS Code's Modern UI draws its Manage icon
        // as it draws the views': the hover wash in a rounded box under the pointer, the selection's while held, its icon
        // brighter; ringed while it has the keyboard focus. It opens a menu and shows nothing, so it is never in front.
        const auto bounds = getLocalBounds().toFloat();
        const auto iconSize = (float) Shell::activityIconSize;
        const TabLook look { .pillHeight = Shell::activityBoxSize,
                             .pillInset = (bounds.getWidth() - Shell::activityBoxSize) / 2.0f,
                             .icon = &icon,
                             .iconSize = iconSize,
                             .iconAlone = true,
                             .side = TabSide::right };
        paintTab (g, *this, bounds, false, isHighlighted || isDown, isDown, look);

        if (badge)
            drawBadge (g, *this, bounds.withSizeKeepingCentre (iconSize, iconSize), "1");
    }

private:
    TintedIcon icon;
    bool badge = false;
};

//==============================================================================
ActivityBar::ActivityBar (CommandBridge& bridge, ProjectContext& projectContext)
    : commands (bridge),
      context (projectContext),
      browserItem (std::make_unique<Item> (bridge, LeftView::browser, Icon::library)),
      projectItem (std::make_unique<Item> (bridge, LeftView::project, Icon::project)),
      versionsItem (std::make_unique<Item> (bridge, LeftView::versions, Icon::history)),
      assistantItem (std::make_unique<Item> (bridge, LeftView::assistant, Icon::assistant)),
      mixCheckItem (std::make_unique<Item> (bridge, LeftView::mixCheck, Icon::mixCheck)),
      settingsItem (std::make_unique<FootItem> (juce::String(), Icon::settings)) // named after its command (refreshTooltips())
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::activityBar::titles::activityBar);

    settingsItem->onClick = [this]
    { makeSettingsMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (settingsItem.get())); };

    for (auto* item : std::initializer_list<juce::Component*> { browserItem.get(), projectItem.get(), versionsItem.get(),
                                                                assistantItem.get(), mixCheckItem.get(), settingsItem.get() })
        addAndMakeVisible (item);

    refreshTooltips();
    context.addListener (this);
    updateBadge();
}

ActivityBar::~ActivityBar()
{
    context.removeListener (this);
}

ActivityBar::Item& ActivityBar::getItem (LeftView view) const
{
    switch (view)
    {
        case LeftView::project:
            return *projectItem;
        case LeftView::versions:
            return *versionsItem;
        case LeftView::assistant:
            return *assistantItem;
        case LeftView::mixCheck:
            return *mixCheckItem;
        case LeftView::browser:
        default:
            return *browserItem;
    }
}

void ActivityBar::showLeftPanel (bool shows, LeftView view)
{
    for (const auto each : leftViews)
        getItem (each).setMarked (shows && view == each);
}

void ActivityBar::refreshTooltips()
{
    for (const auto each : leftViews)
        getItem (each).refreshTooltip();

    if (const auto* command = commands.getRegistry().find ("options.settings"))
    {
        settingsItem->setName (command->name);
        settingsItem->setTitle (command->name);
    }

    settingsItem->setTooltip (withShortcut (commands, words::activityBar::texts::settingsAudioMidiKeys, "options.settings"));
}

bool ActivityBar::isMarked (LeftView view) const
{
    return getItem (view).getToggleState();
}

int ActivityBar::getVersionsBadge() const
{
    return versionsItem->getBadge();
}

Icon ActivityBar::getIcon (LeftView view) const
{
    return getItem (view).getIcon();
}

juce::Button& ActivityBar::getButton (LeftView view)
{
    return getItem (view);
}

juce::Button& ActivityBar::getSettingsButton()
{
    return *settingsItem;
}

void ActivityBar::showUpdateBadge (bool shown)
{
    settingsItem->setBadge (shown, words::activityBar::texts::anUpdateIsWaiting);
}

bool ActivityBar::showsUpdateBadge() const
{
    return settingsItem->hasBadge();
}

juce::PopupMenu ActivityBar::makeSettingsMenu()
{
    // As VS Code's Manage menu: the command search, then the settings' windows, then the looks and the keys; and whether
    // Phazite plays its sound as it opens.
    juce::PopupMenu menu;
    addCommandItems (menu, commands, { "view.commandPalette" });
    menu.addSeparator();
    addCommandItems (menu, commands,
                     { "options.settings", "options.audioSettings", "options.midiSettings", "options.assistantSettings",
                       "options.keyboardShortcuts", "options.scanPlugins", "browser.getMore" });
    menu.addSeparator();

    juce::PopupMenu looks, themes, keymaps;

    for (const auto* command : commands.getRegistry().getAll())
    {
        if (command->id.startsWith ("options.look."))
            addCommandItem (looks, commands, command->id);
        else if (command->id.startsWith ("options.theme."))
            addCommandItem (themes, commands, command->id);
        else if (command->id.startsWith ("options.keymap."))
            addCommandItem (keymaps, commands, command->id);
    }

    // While the mode is high contrast, which always draws the Classic way, the submenu still opens: its looks greyed, the look
    // chosen still ticked, which comes back with another mode, rather than gone without a word.
    // (Where no look is registered, it is left out.)
    if (looks.getNumItems() > 0)
        menu.addSubMenu (words::activityBar::menu::look, looks, true);

    menu.addSubMenu (words::activityBar::menu::theme, themes, themes.containsAnyActiveItems());
    menu.addSubMenu (words::activityBar::menu::keymap, keymaps, keymaps.containsAnyActiveItems());
    addCommandItems (menu, commands, { "options.startupSound" });

    // And last, as in VS Code's: Check for Updates..., or the update found (the main window's command, ui/shell/UpdatePanel.h).
    menu.addSeparator();
    addCommandItems (menu, commands, { "help.checkForUpdates" });
    return menu;
}

void ActivityBar::updateBadge()
{
    versionsItem->setBadge (countChanges (context)); // each line once
}

void ActivityBar::paint (juce::Graphics& g)
{
    // As the left panel beside it, in the same card, the line between them its own, as VS Code joins its activity bar to its
    // side bar.
    const auto& p = getPalette (*this);
    // Its ground, a plate (ui/theme/Materials.h).
    drawPlate (g, getLook (*this), p, { .kind = PlateKind::ground, .area = getLocalBounds().toFloat(), .fill = p.surface });
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromRight (1));
}

void ActivityBar::resized()
{
    // The views' icons from the top, the settings' at the foot, so far apart as VS Code's.
    auto area = getLocalBounds().withTrimmedRight (1).reduced (0, Shell::activityItemGap / 2);

    for (const auto each : leftViews)
    {
        getItem (each).setBounds (area.removeFromTop (Shell::activityItemHeight));
        area.removeFromTop (Shell::activityItemGap);
    }

    settingsItem->setBounds (area.removeFromBottom (Shell::activityItemHeight));

    // The bar is the left edge of its panel's card (with the left panel beside it), and its first icon's box sits in the card's
    // top left corner, the settings' in its bottom left one, as far in: their washes and focus rings concentric with the card's
    // corners, every icon's the column's.
    const auto& first = *browserItem;
    const juce::Point<float> gaps { (float) first.getX() + ((float) first.getWidth() - Shell::activityBoxSize) / 2.0f,
                                    (float) first.getY() + ((float) first.getHeight() - Shell::activityBoxSize) / 2.0f };

    for (const auto each : leftViews)
        setCardCornerGaps (getItem (each), gaps);

    setCardCornerGaps (*settingsItem, gaps);
}
} // namespace phazite::ui
