// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TitleBar.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

//==============================================================================
// The command search, shaped as a field: a click opens the palette, which hangs from it.
struct TitleBar::SearchBox : public juce::Button
{
    explicit SearchBox (CommandBridge& bridge)
        : juce::Button (words::titleBar::search::name),
          commands (bridge),
          icon (createIcon (Icon::search))
    {
        setButtonIntent (*this, ButtonIntent::open); // the command palette
        setTitle (words::titleBar::search::name);
        setMouseClickGrabsKeyboardFocus (false);
        onClick = [this] { commands.invoke ("view.commandPalette"); };
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        // As VS Code's command center: clear on the bar in a faint outline, washed and outlined in the control border under
        // the pointer. A field of the search kind (ui/theme/Materials.h).
        const auto& p = getPalette (*this);
        const auto hot = isHighlighted || isDown;
        drawField (g, getLook (*this), p,
                   { .kind = FieldKind::search,
                     .state = { .over = isHighlighted, .down = isDown },
                     .shape = MaterialShape::rounded (getLocalBounds().toFloat().reduced (0.5f), itemCornerRadius),
                     .bounds = getLocalBounds().toFloat(),
                     .fill = hot ? (isDown ? p.selected : p.hover) : juce::Colours::transparentBlack,
                     .edge = hot ? p.controlBorder : p.border });

        // The icon and "Search commands" in the middle, the palette's key at the right, where there is room.
        const auto colour = p.textMuted.withMultipliedAlpha (dimmed ? Shell::inactiveAlpha : 1.0f);
        const auto font = juce::Font (juce::FontOptions (TextSize::body));
        static const juce::String label (words::titleBar::search::name);
        const auto key = getKeyText (commands, "view.commandPalette");
        auto area = getLocalBounds().reduced (Space::s, 0);
        const auto keyWidth = key.isEmpty() ? 0 : juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, key)) + Space::s;
        const auto textWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, label));
        const auto showsText = area.getWidth() >= Shell::searchIconSize + Space::s + textWidth + 2 * keyWidth;
        const auto showsKey = showsText && keyWidth > 0;

        if (showsKey)
        {
            g.setColour (colour);
            g.setFont (font);
            g.drawText (key, area.removeFromRight (keyWidth), juce::Justification::centredRight, false);
            area.removeFromLeft (keyWidth); // the rest stays centred
        }

        const auto contentWidth = showsText ? Shell::searchIconSize + Space::s + textWidth : Shell::searchIconSize;
        auto content = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), contentWidth), area.getHeight());

        if (icon != nullptr)
        {
            if (iconColour != colour)
            {
                icon->replaceColour (iconColour, colour);
                iconColour = colour;
            }

            drawIconWithin (g, *icon, content.removeFromLeft (Shell::searchIconSize).toFloat());
        }

        if (showsText)
        {
            content.removeFromLeft (Space::s);
            g.setColour (colour);
            g.setFont (font);
            g.drawText (label, content, juce::Justification::centredLeft, true);
        }
    }

    CommandBridge& commands;
    std::unique_ptr<juce::Drawable> icon;
    juce::Colour iconColour { madeIconColour };
    bool dimmed = false;
};

//==============================================================================
// One of the window's own buttons: as wide as Windows 11's, Close red under the pointer as there.
struct TitleBar::WindowButton : public juce::Button
{
    WindowButton (const juce::String& title, Icon iconShown, bool isClose)
        : juce::Button (title),
          closes (isClose)
    {
        setButtonIntent (*this, ButtonIntent::act);
        setTitle (title);
        setMouseClickGrabsKeyboardFocus (false);
        setWantsKeyboardFocus (false); // Windows' own keys (Alt+F4, Win+Up) do what they do
        setIcon (iconShown);
    }

    void setIcon (Icon iconShown)
    {
        icon = createIcon (iconShown);
        iconColour = juce::Colour (madeIconColour);
        repaint();
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto& p = getPalette (*this);
        const auto lit = isHighlighted || isDown;

        if (lit)
            g.fillAll (closes ? juce::Colour (Shell::closeButtonColour) : isDown ? p.selected : p.hover);

        const auto colour =
            (lit && closes ? juce::Colour (Shell::closeButtonText) : p.text).withMultipliedAlpha (dimmed ? Shell::inactiveAlpha : 1.0f);

        if (icon != nullptr)
        {
            if (iconColour != colour)
            {
                icon->replaceColour (iconColour, colour);
                iconColour = colour;
            }

            // Each glyph as big as Windows draws its own, whatever its drawing's size beside the others.
            drawIconWithin (g, *icon, getLocalBounds().toFloat().withSizeKeepingCentre (Shell::windowGlyphSize, Shell::windowGlyphSize),
                            IconFit::drawing);
        }
    }

    bool closes;
    bool dimmed = false;
    std::unique_ptr<juce::Drawable> icon;
    juce::Colour iconColour { madeIconColour };
};

//==============================================================================
// A panel's switch, as VS Code's: a little window with the panel's part filled while it shows.
struct TitleBar::PanelSwitch : public juce::Button
{
    PanelSwitch (CommandBridge& bridge, Panel shownPanel)
        : juce::Button (describePanel (shownPanel)),
          commands (bridge),
          panel (shownPanel)
    {
        setButtonIntent (*this, ButtonIntent::toggle);
        setTitle (getTitleOf (shownPanel));
        setClickingTogglesState (false);
        setMouseClickGrabsKeyboardFocus (false);
        onClick = [this] { commands.invoke (getPanelCommandID ("toggle", panel)); };
    }

    static juce::String getTitleOf (Panel panel)
    {
        switch (panel)
        {
            case Panel::left:
                return words::titleBar::switches::left;
            case Panel::editor:
                return words::titleBar::switches::editor;
            case Panel::inspector:
                return words::titleBar::switches::inspector;
            case Panel::song:
            default:
                return words::titleBar::switches::song;
        }
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto& p = getPalette (*this);

        // A quiet key of the title bar (ui/theme/Materials.h), as the Layout button beside it is: its wash under the pointer and
        // while held, the focus outline with the keyboard. Its state shows in its picture alone, never lit: three lit keys in the
        // title bar would shout.
        drawKey (g, getLook (*this), p,
                 { .intent = getButtonIntent (*this),
                   .face = KeyFace::quiet,
                   .legend = KeyLegend::icon,
                   .state = { .enabled = isEnabled(), .over = isHighlighted, .down = isDown, .focused = isDrawnFocused (*this) },
                   .shape = MaterialShape::rounded (getLocalBounds().toFloat(), cornerRadius),
                   .bounds = getLocalBounds().toFloat() });

        const auto colour =
            (getToggleState() ? p.text : p.textMuted).withMultipliedAlpha (dimmed || ! isEnabled() ? Shell::inactiveAlpha : 1.0f);
        const auto frame = getLocalBounds().toFloat().withSizeKeepingCentre (Shell::panelSwitchWidth, Shell::panelSwitchHeight);
        auto part = frame;

        if (panel == Panel::left)
            part = part.removeFromLeft (frame.getWidth() * Shell::panelSwitchSideShare);
        else if (panel == Panel::inspector)
            part = part.removeFromRight (frame.getWidth() * Shell::panelSwitchSideShare);
        else
            part = part.removeFromBottom (frame.getHeight() * Shell::panelSwitchBottomShare);

        g.setColour (colour);
        g.drawRoundedRectangle (frame.reduced (0.5f), Shell::panelSwitchCorner, 1.0f);

        if (getToggleState())
            g.fillRoundedRectangle (part.reduced (1.5f), Shell::panelSwitchCorner / 2.0f);
        else if (panel == Panel::left)
            g.drawVerticalLine (juce::roundToInt (part.getRight()), frame.getY(), frame.getBottom());
        else if (panel == Panel::inspector)
            g.drawVerticalLine (juce::roundToInt (part.getX()), frame.getY(), frame.getBottom());
        else
            g.drawHorizontalLine (juce::roundToInt (part.getY()), frame.getX(), frame.getRight());
    }

    CommandBridge& commands;
    Panel panel;
    bool dimmed = false;
};

//==============================================================================
TitleBar::TitleBar (CommandBridge& bridge)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 4.0),
      commands (bridge),
      logo (createLogo()),
      menuButton (words::titleBar::controls::menus, Icon::menu),
      undoButton (::phazite::text::model::commands::commands::edit::undo::name, Icon::undo),
      redoButton (::phazite::text::model::commands::commands::edit::redo::name, Icon::redo),
      layoutButton (words::titleBar::controls::layout, Icon::layout),
      searchBox (std::make_unique<SearchBox> (bridge)),
      leftSwitch (std::make_unique<PanelSwitch> (bridge, Panel::left)),
      editorSwitch (std::make_unique<PanelSwitch> (bridge, Panel::editor)),
      inspectorSwitch (std::make_unique<PanelSwitch> (bridge, Panel::inspector))
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::titleBar::titles::titleBar);

#if JUCE_MAC
    logoShown = false; // VS Code shows no logo there, where the menus are at the top of the screen
#endif

    // Lessons point at controls by the commands they run (Lessons::Step::target).
    searchBox->setComponentID ("view.commandPalette");
    setButtonIntent (menuButton, ButtonIntent::open);
    menuButton.setComponentID ("view.menus");

    projectName.setFont (juce::FontOptions (TextSize::body));
    projectName.setMinimumHorizontalScale (1.0f);

    menuButton.onClick = [this] { showFoldedMenus(); };
    setButtonIntent (undoButton, ButtonIntent::act);
    undoButton.onClick = [this] { commands.invoke ("edit.undo"); };
    setButtonIntent (redoButton, ButtonIntent::act);
    redoButton.onClick = [this] { commands.invoke ("edit.redo"); };
    setButtonIntent (layoutButton, ButtonIntent::open);
    layoutButton.onClick = [this] { showLayoutMenu(); };

    for (auto* button : std::initializer_list<IconButton*> { &menuButton, &undoButton, &redoButton, &layoutButton })
    {
        button->setQuiet (true);
        button->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (button);
    }

    menuButton.setVisible (false);

    for (auto* c : std::initializer_list<juce::Component*> { &projectName, searchBox.get(), leftSwitch.get(), editorSwitch.get(),
                                                             inspectorSwitch.get() })
        addAndMakeVisible (c);

    lookAndFeelChanged();
    refreshTooltips();
}

void TitleBar::lookAndFeelChanged()
{
    projectName.setColour (juce::Label::textColourId, getPalette (*this).textMuted); // the theme changed
}

TitleBar::~TitleBar()
{
    if (menuBar != nullptr)
        menuBar->setModel (nullptr);
}

void TitleBar::setMenus (juce::MenuBarModel* model)
{
    menuModel = model;

    if (model == nullptr)
    {
        menuBar = nullptr;
    }
    else if (menuBar == nullptr)
    {
        menuBar = std::make_unique<juce::MenuBarComponent> (model);
        menuBar->getProperties().set (LookAndFeel::onBarProperty, true); // the bar's background behind it
        menuBar->setComponentID ("view.menus");
        addAndMakeVisible (*menuBar);
    }
    else
    {
        menuBar->setModel (model);
    }

    resized();
}

void TitleBar::showMenus()
{
    if (menuBar != nullptr && menuBar->isVisible())
        menuBar->showMenu (0);
    else if (menuModel != nullptr)
        showFoldedMenus();
}

void TitleBar::showFoldedMenus()
{
    if (menuModel == nullptr)
        return;

    // Each menu as a submenu, as the bar would show them.
    juce::PopupMenu menus;
    const auto names = menuModel->getMenuBarNames();

    for (int i = 0; i < names.size(); ++i)
        menus.addSubMenu (names[i], menuModel->getMenuForIndex (i, names[i]));

    menus.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (menuButton),
                         [model = menuModel] (int result)
                         {
                             // Commands run themselves; other items (Open Recent's) go to the window.
                             if (result > 0)
                                 model->menuItemSelected (result, 0);
                         });
}

void TitleBar::showLayoutMenu()
{
    juce::PopupMenu menu;
    addCommandItems (menu, commands, { "view.layoutBeat", "view.layoutMix", "view.layoutFull" });
    menu.addSeparator();
    addCommandItems (menu, commands, { "view.toggleLeftPanel", "view.toggleSong", "view.toggleEditor", "view.toggleInspector" });
    menu.addSeparator();
    addCommandItems (menu, commands, { "view.maximizePanel", "view.fullScreen" });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (layoutButton));
}

void TitleBar::setWindowActions (std::optional<WindowActions> actions)
{
    windowActions = std::move (actions);
    minimiseButton = nullptr;
    maximiseButton = nullptr;
    closeButton = nullptr;

    if (windowActions.has_value())
    {
        minimiseButton = std::make_unique<WindowButton> (words::titleBar::window::minimize, Icon::minimiseWindow, false);
        maximiseButton = std::make_unique<WindowButton> (words::titleBar::window::maximize, Icon::maximiseWindow, false);
        closeButton = std::make_unique<WindowButton> (buttons::close, Icon::close, true);

        // Windows sends clicks on them to the window (MainWindow); screen readers press them here.
        minimiseButton->onClick = [this] { windowActions->minimise(); };
        maximiseButton->onClick = [this] { windowActions->toggleMaximised(); };
        closeButton->onClick = [this] { windowActions->close(); };

        for (auto* button : { minimiseButton.get(), maximiseButton.get(), closeButton.get() })
            addAndMakeVisible (*button);
    }

    tick();
    resized();
}

void TitleBar::setLogoShown (bool shouldShow)
{
    if (logoShown == shouldShow)
        return;

    logoShown = shouldShow;
    resized();
    repaint();
}

void TitleBar::setProjectName (const juce::String& name, bool unsavedChanges)
{
    // A dot after it, as editors show unsaved changes.
    const auto text = unsavedChanges ? juce::String (words::titleBar::projectName::unsaved (name)) : name;

    if (projectName.getText() == text)
        return;

    projectName.setText (text, juce::dontSendNotification);
    projectName.setTooltip (unsavedChanges ? juce::String (words::titleBar::projectName::unsavedTip (name)) : name);
    resized();
}

void TitleBar::setWindowActive (bool isActive)
{
    if (active == isActive)
        return;

    active = isActive;
    searchBox->dimmed = ! active;

    for (auto* button : { minimiseButton.get(), maximiseButton.get(), closeButton.get() })
        if (button != nullptr)
            button->dimmed = ! active;

    for (auto* panelSwitch : { leftSwitch.get(), editorSwitch.get(), inspectorSwitch.get() })
        panelSwitch->dimmed = ! active;

    projectName.setAlpha (active ? 1.0f : Shell::inactiveAlpha);
    repaint();
}

void TitleBar::showPanels (const PanelLayout& layout)
{
    for (auto* panelSwitch : { leftSwitch.get(), editorSwitch.get(), inspectorSwitch.get() })
    {
        panelSwitch->setToggleState (layout.takesRoom (panelSwitch->panel), juce::dontSendNotification);
        panelSwitch->setEnabled (layout.canToggle (panelSwitch->panel));
    }
}

juce::Component& TitleBar::getSearchBox() noexcept
{
    return *searchBox;
}

void TitleBar::refreshTooltips()
{
    searchBox->setTooltip (withShortcut (commands, words::titleBar::search::tip, "view.commandPalette"));
    menuButton.setTooltip (withShortcut (commands, words::titleBar::texts::theMenusFileEdit, "view.menus"));
    layoutButton.setTooltip (words::titleBar::tooltips::layoutArrangeThePanels);

    for (auto* panelSwitch : { leftSwitch.get(), editorSwitch.get(), inspectorSwitch.get() })
        panelSwitch->setTooltip (withShortcut (commands, words::titleBar::switches::tip (describePanel (panelSwitch->panel)),
                                               getPanelCommandID ("toggle", panelSwitch->panel)));

    tick();
}

void TitleBar::tick()
{
    // Undo and Redo name the step they take, and are greyed while there is none.
    for (const auto& [button, id] : { std::pair<IconButton*, const char*> { &undoButton, "edit.undo" },
                                      std::pair<IconButton*, const char*> { &redoButton, "edit.redo" } })
    {
        const auto* command = commands.getRegistry().find (id);
        button->setEnabled (command != nullptr && CommandRegistry::isEnabled (*command));

        if (const auto tip = command != nullptr ? withShortcut (commands, getCurrentName (*command), id) : juce::String();
            button->getTooltip() != tip)
            button->setTooltip (tip);
    }

    if (maximiseButton != nullptr && windowActions.has_value() && windowActions->isMaximised != nullptr)
    {
        const auto maximised = windowActions->isMaximised();
        const juce::String title (maximised ? words::titleBar::window::restore : words::titleBar::window::maximize);

        if (maximiseButton->getTitle() != title)
        {
            maximiseButton->setTitle (title);
            maximiseButton->setIcon (maximised ? Icon::restoreWindow : Icon::maximiseWindow);
        }
    }
}

int TitleBar::getMenusWidth() const
{
    if (menuBar == nullptr || menuModel == nullptr)
        return 0;

    auto width = 0;
    const auto names = menuModel->getMenuBarNames();

    for (int i = 0; i < names.size(); ++i)
        width += getLookAndFeel().getMenuBarItemWidth (*menuBar, i, names[i]);

    return width;
}

juce::Component::WindowControlKind TitleBar::getControlAt (juce::Point<int> point) const
{
    using Kind = juce::Component::WindowControlKind;

    if (! getLocalBounds().contains (point))
        return Kind::client;

    if (minimiseButton != nullptr && minimiseButton->getBounds().contains (point))
        return Kind::minimise;

    if (maximiseButton != nullptr && maximiseButton->getBounds().contains (point))
        return Kind::maximise;

    if (closeButton != nullptr && closeButton->getBounds().contains (point))
        return Kind::close;

    // The bar's controls are the window's content; the rest, the project's name too, drags the window.
    for (const auto* control :
         std::initializer_list<const juce::Component*> { menuBar.get(), &menuButton, &undoButton, &redoButton, searchBox.get(),
                                                         leftSwitch.get(), editorSwitch.get(), inspectorSwitch.get(), &layoutButton })
        if (control != nullptr && control->isVisible() && control->getBounds().contains (point))
            return Kind::client;

    return Kind::caption;
}

void TitleBar::paint (juce::Graphics& g)
{
    // On the window's frame, as VS Code's title bar in its Modern UI.
    // Its ground, a plate (ui/theme/Materials.h).
    drawPlate (g, getLook (*this), getPalette (*this),
               { .kind = PlateKind::frame, .area = getLocalBounds().toFloat(), .fill = getPalette (*this).surface });

    // The logo, unless only a control's part of the bar repaints.
    if (isLogoShown() && g.clipRegionIntersects (logoArea))
        logo->drawWithin (g, logoArea.withSizeKeepingCentre (Shell::logoSize, Shell::logoSize).toFloat(), juce::RectanglePlacement::centred,
                          active ? 1.0f : Shell::inactiveAlpha);
}

void TitleBar::resized()
{
    auto area = getLocalBounds();
    const auto buttonSize = controlHeight;
    const auto centred = [] (juce::Rectangle<int> slot) { return slot.withSizeKeepingCentre (controlHeight, controlHeight); };

    // Right: the window's buttons, then the panels' switches and the Layout menu.
    if (closeButton != nullptr)
    {
        closeButton->setBounds (area.removeFromRight (Shell::windowButtonWidth));
        maximiseButton->setBounds (area.removeFromRight (Shell::windowButtonWidth));
        minimiseButton->setBounds (area.removeFromRight (Shell::windowButtonWidth));
    }

    area.removeFromRight (Space::s);
    layoutButton.setBounds (centred (area.removeFromRight (buttonSize)));
    area.removeFromRight (Space::xs);

    for (auto* panelSwitch : { inspectorSwitch.get(), editorSwitch.get(), leftSwitch.get() })
        panelSwitch->setBounds (centred (area.removeFromRight (buttonSize)));

    area.removeFromRight (Space::m);

    // Left: the logo, then the menus, folded into one button where there isn't room for them beside the search.
    logoArea = isLogoShown() ? area.removeFromLeft (Shell::logoSlotWidth) : juce::Rectangle<int>();

    if (logoArea.isEmpty())
        area.removeFromLeft (Space::xs);

    const auto middleWidth = 2 * buttonSize + Space::xs + Space::s + Shell::searchMinimumWidth;
    const auto menusWidth = getMenusWidth();
    const auto foldMenus = menuBar != nullptr && menusWidth + Space::m + middleWidth > area.getWidth();

    if (menuBar != nullptr)
    {
        menuBar->setVisible (! foldMenus);

        if (! foldMenus)
            menuBar->setBounds (area.removeFromLeft (menusWidth).withSizeKeepingCentre (menusWidth, buttonSize));
    }

    menuButton.setVisible (foldMenus);

    if (foldMenus)
        menuButton.setBounds (centred (area.removeFromLeft (buttonSize)));

    area.removeFromLeft (Space::s);

    // The project's name, where there is room for it beside the search.
    const auto nameWidth = juce::jmin (
        Shell::projectNameWidth, juce::roundToInt (juce::GlyphArrangement::getStringWidth (projectName.getFont(), projectName.getText()))
                                     + 2 * projectName.getBorderSize().getLeft() + 1);
    const auto showsName = projectName.getText().isNotEmpty() && area.getWidth() - nameWidth - Space::m >= middleWidth;
    projectName.setVisible (showsName);

    if (showsName)
    {
        projectName.setBounds (area.removeFromLeft (nameWidth));
        area.removeFromLeft (Space::m);
    }

    // The middle: the search, centred on the window if there is room, and Undo and Redo just left of it.
    const auto undoRedoWidth = 2 * buttonSize + Space::xs + Space::s;
    const auto first = area.getX() + undoRedoWidth; // where the search can begin, Undo and Redo before it
    const auto wanted = getWidth() * 2 / 5;
    const auto centredRoom = 2 * juce::jmin (getWidth() / 2 - first, area.getRight() - getWidth() / 2);
    int searchWidth = 0, searchX = 0;

    if (centredRoom >= Shell::searchMinimumWidth)
    {
        // Centred on the window, narrower if that is what keeps it there.
        searchWidth = juce::jlimit (Shell::searchMinimumWidth, juce::jmin (Shell::searchMaximumWidth, centredRoom), wanted);
        searchX = (getWidth() - searchWidth) / 2;
    }
    else
    {
        // As near the middle as the room allows.
        searchWidth = juce::jmin (juce::jmax (0, area.getRight() - first),
                                  juce::jlimit (Shell::searchMinimumWidth, Shell::searchMaximumWidth, wanted));
        searchX = juce::jlimit (first, juce::jmax (first, area.getRight() - searchWidth), (getWidth() - searchWidth) / 2);
    }

    searchBox->setBounds (searchX, (getHeight() - Shell::searchHeight) / 2, searchWidth, Shell::searchHeight);
    redoButton.setBounds (searchX - Space::s - buttonSize, (getHeight() - buttonSize) / 2, buttonSize, buttonSize);
    undoButton.setBounds (redoButton.getX() - Space::xs - buttonSize, redoButton.getY(), buttonSize, buttonSize);
}
} // namespace phazite::ui
