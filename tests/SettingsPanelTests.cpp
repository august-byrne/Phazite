// SPDX-License-Identifier: AGPL-3.0-or-later
// The Settings as VS Code's Settings editor (src/ui/shell/SettingsPanel.h): one page, its table of contents, its sash and its
// search, with its count, Clear and Filter's @modified; a setting's row, its modified line, the row focused last and Reset
// Setting; the preferences bound to what the menus switch; the keys and screen readers; and the tokens' sizes in both themes.
// The Audio rows are in AudioSettingsTests.cpp; the card they show in over the window in SettingsModalTests.cpp.
#include "AppScreen.h"
#include "ChatServer.h"
#include "PaintCheck.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/Song.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/NewProject.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "services/AiControl.h"
#include "services/ChatSetup.h"
#include "services/Settings.h"
#include "ui/shell/AssistantSettings.h"
#include "ui/shell/SettingsPanel.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <initializer_list>
#include <utility>
#include <vector>

namespace
{
using phazite::Settings;
using phazite::ui::SettingRow;
using phazite::ui::SettingsPanel;
namespace SettingsTint = phazite::ui::SettingsTint;

// The settings as large as their card holds them in a window of 1280 by 800 (SettingsModalTests.cpp).
struct SettingsScreen
{
    SettingsScreen()
    {
        window.setVisible (true);
        phazite::test::dispatchPendingMessages();
    }

    static constexpr int width = 1022, height = 570;
    phazite::test::AppScreen screen;
    float scale = 1.0f; // what the Interface Size row sets, as MainWindow::setInterfaceScale() would
    SettingsPanel panel { screen.services.engineContext,
                          screen.commands,
                          screen.keyboard,
                          screen.session.getContext(),
                          screen.services.settings,
                          { [] (const juce::String&) {},
                            [this] (float newScale)
                            {
                                scale = newScale;
                                screen.services.settings.set (Settings::interfaceScale, newScale);
                            } } };
    phazite::test::TestWindow window { panel, width, height };

    SettingRow& row (const juce::String& title)
    {
        auto* found = panel.findRow (title);
        INFO ("no row " << title);
        REQUIRE (found != nullptr);
        return *found;
    }

    juce::StringArray getShownTitles() const
    {
        juce::StringArray titles;

        for (auto* shown : panel.getShownRows())
            titles.add (shown->title);

        return titles;
    }
};

// The settings at their AI Assistant group, no model chosen yet; what is chosen, and any key, is kept in memory.
struct AssistantRows
{
    AssistantRows()
    {
        window.setVisible (true);
        phazite::test::dispatchPendingMessages();
        panel.showGroup (SettingsPanel::assistant);
        phazite::test::dispatchPendingMessages();
    }

    static SettingsPanel::Actions makeActions (phazite::ChatSetup& setup)
    {
        SettingsPanel::Actions actions;
        actions.chooseKeymap = [] (const juce::String&) {};
        actions.chatSetup = &setup;
        return actions;
    }

    bool shows (const juce::String& title) const
    {
        auto* row = panel.findRow (title);
        return row != nullptr && row->group == SettingsPanel::assistant && panel.getShownRows().contains (row);
    }

    template <typename ControlType>
    ControlType& getControl (const juce::String& title) const
    {
        auto* row = panel.findRow (title);
        REQUIRE (row != nullptr);
        auto* control = dynamic_cast<ControlType*> (row->getControl());
        REQUIRE (control != nullptr);
        return *control;
    }

    void waitForModels()
    {
        auto& setup = screen.services.chatSetup;
        REQUIRE (phazite::test::dispatchMessagesUntil ([&setup] { return setup.getModelsState() != phazite::ChatSetup::Models::asking; }));
        phazite::test::dispatchPendingMessages();
    }

    phazite::test::AppScreen screen;
    SettingsPanel panel { screen.services.engineContext, screen.commands,          screen.keyboard,
                          screen.session.getContext(),   screen.services.settings, makeActions (screen.services.chatSetup) };
    phazite::test::TestWindow window { panel, SettingsScreen::width, SettingsScreen::height };
};

bool isRowInView (SettingsPanel& panel, const SettingRow& row)
{
    const auto top = panel.getList().getViewPositionY();
    return row.getY() >= top && row.getBottom() <= top + panel.getList().getViewHeight();
}
} // namespace

TEST_CASE ("The settings are one page: the contents list the groups, a click scrolls the list to one and marks it, and so does "
           "scrolling")
{
    SettingsScreen s;
    const auto groups = s.panel.getListedGroups();

    for (const auto& group : { SettingsPanel::audio, SettingsPanel::midi, SettingsPanel::recording, SettingsPanel::appearance,
                               SettingsPanel::editing, SettingsPanel::files, SettingsPanel::versions })
    {
        INFO (phazite::ui::getGroupName (group));
        CHECK (std::find (groups.begin(), groups.end(), group) != groups.end());
    }

    CHECK (groups[0] == SettingsPanel::audio);
    CHECK (s.panel.getMarkedGroup() == SettingsPanel::audio);
    CHECK (s.panel.getCount (SettingsPanel::files) == 0); // counts show only while searching

    // A click on an entry: the list scrolled to the group's title (or as far as it goes), the entry marked.
    phazite::test::Mouse mouse (s.panel);
    const auto& list = s.panel.getList();
    const auto maxScroll = juce::jmax (0, list.getViewedComponent()->getHeight() - list.getViewHeight());

    for (const auto& group : { SettingsPanel::editing, SettingsPanel::midi, SettingsPanel::versions })
    {
        INFO (group);
        const auto entry = s.panel.getContentsEntry (group);
        REQUIRE (! entry.isEmpty());
        mouse.click (entry.getCentre());
        mouse.pause();
        CHECK (list.getViewPositionY() == juce::jmin (maxScroll, s.panel.getGroupTop (group)));
        CHECK (s.panel.getMarkedGroup() == group);
    }

    // Scrolling marks the group in view.
    s.panel.getList().setViewPosition (0, 0);
    CHECK (s.panel.getMarkedGroup() == SettingsPanel::audio);
    s.panel.getList().setViewPosition (0, s.panel.getGroupTop (SettingsPanel::recording) + 1);
    CHECK (s.panel.getMarkedGroup() == SettingsPanel::recording);

    // Shortcuts, its own page in the list's place, and back with a search.
    mouse.click (s.panel.getContentsEntry (SettingsPanel::shortcuts).getCentre());
    CHECK (s.panel.showsShortcuts());
    CHECK (s.panel.getShortcuts().isShowing());
    CHECK_FALSE (s.panel.getList().isVisible());
    CHECK (s.panel.getMarkedGroup() == SettingsPanel::shortcuts);
    s.panel.search ("overdub");
    CHECK_FALSE (s.panel.showsShortcuts());
    CHECK (s.panel.getList().isShowing());

    // The commands that open the settings at a group.
    s.panel.search ({});
    s.panel.showGroup (SettingsPanel::files);
    CHECK (s.panel.getMarkedGroup() == SettingsPanel::files);
    s.panel.showGroup (SettingsPanel::shortcuts);
    CHECK (s.panel.showsShortcuts());
}

TEST_CASE ("A search filters the settings by their names, descriptions and groups, the contents count what is left, and no match "
           "says so")
{
    SettingsScreen s;
    const auto all = s.getShownTitles();

    CHECK (s.panel.getCountText().isEmpty());
    CHECK_FALSE (s.panel.getClearButton().isEnabled());

    // Both settings that words beginning so name: the project's Auto Save, and the history's automatic saves.
    s.panel.search ("auto save");
    CHECK (s.getShownTitles() == juce::StringArray { "Auto Save", "Show Automatic Saves" });
    CHECK (s.panel.getListedGroups() == std::vector { SettingsPanel::files, SettingsPanel::versions });
    CHECK (s.panel.getCount (SettingsPanel::files) == 1);
    CHECK (s.panel.getCount (SettingsPanel::versions) == 1);
    CHECK_FALSE (s.panel.showsNoResults());
    CHECK (s.panel.getCountText() == "2 Settings Found");

    // By description, and by group.
    s.panel.search ("sixteenth");
    CHECK (s.getShownTitles() == juce::StringArray ("Quantize Recordings"));
    s.panel.search ("recording");
    CHECK (s.getShownTitles().contains ("Overdub"));
    CHECK (s.getShownTitles().contains ("Count-In"));
    CHECK (s.getShownTitles().contains ("Pre-Roll"));
    CHECK (s.panel.getCount (SettingsPanel::recording) == 5);
    CHECK (s.panel.getCountText() == juce::String (s.getShownTitles().size()) + " Settings Found");

    s.panel.search ("zebra harmonica");
    CHECK (s.getShownTitles().isEmpty());
    CHECK (s.panel.getListedGroups().empty());
    CHECK (s.panel.showsNoResults());
    CHECK (s.panel.getCountText() == "No Settings Found");
    CHECK (s.panel.getClearButton().isEnabled());

    // Its field types the same.
    s.panel.getSearchField().setText ("", true);
    phazite::test::dispatchPendingMessages(); // a field tells of its change in a message
    CHECK (s.getShownTitles() == all);
    CHECK_FALSE (s.panel.showsNoResults());
    CHECK (s.panel.getCount (SettingsPanel::files) == 0);
    CHECK (s.panel.getCountText().isEmpty());

    // Clear empties it, the keys in the field.
    s.panel.search ("overdub");
    phazite::test::Mouse mouse (s.panel);
    mouse.click (s.panel.getClearButton().getBounds().getCentre());
    CHECK (s.panel.getSearchField().isEmpty());
    CHECK (s.getShownTitles() == all);
    CHECK (s.panel.getSearchField().hasKeyboardFocus (false));
    CHECK_FALSE (s.panel.getClearButton().isEnabled());
}

TEST_CASE ("Filter's Modified puts @modified in the search, which lists exactly the settings that differ from their defaults, and "
           "the count says how many")
{
    SettingsScreen s;
    auto& settings = s.screen.services.settings;
    const auto modifiedTitles = [&s]
    {
        juce::StringArray titles;

        for (const auto& title : s.getShownTitles())
            if (s.row (title).isModifiedNow())
                titles.add (title);

        return titles;
    };

    // Those that differ as it starts (on this machine: a MIDI input switched off, say), then two more.
    const auto before = modifiedTitles();
    REQUIRE (phazite::test::runMenuItem (s.panel.getFilterMenu(), { "Modified" }));
    CHECK (s.panel.getSearchField().getText() == SettingsPanel::modifiedFilter);
    CHECK (s.panel.getSearchField().hasKeyboardFocus (false));
    CHECK (s.getShownTitles() == before);
    CHECK_FALSE (before.contains ("Undo Steps"));
    CHECK_FALSE (before.contains ("Scroll Continuously"));

    settings.set (Settings::undoSteps, 500.0);
    REQUIRE (s.screen.registry.invoke ("view.scrollContinuously"));
    phazite::test::dispatchPendingMessages();
    s.panel.search ({});
    const auto after = modifiedTitles();
    CHECK (after.size() == before.size() + 2);
    s.panel.search (SettingsPanel::modifiedFilter);
    CHECK (s.getShownTitles() == after);
    CHECK (s.getShownTitles().contains ("Scroll Continuously"));
    CHECK (s.getShownTitles().contains ("Undo Steps"));
    CHECK (s.panel.getCountText() == juce::String (after.size()) + " Settings Found");
    CHECK (s.panel.getCount (SettingsPanel::editing) == 2);

    s.panel.search ("undo");
    REQUIRE (phazite::test::runMenuItem (s.panel.getFilterMenu(), { "Modified" }));
    CHECK (s.panel.getSearchField().getText() == "undo @modified");
    CHECK (s.getShownTitles() == juce::StringArray ("Undo Steps"));
    CHECK (s.panel.getCountText() == "1 Setting Found");

    // Modified twice puts it there once; a setting put back leaves the list.
    REQUIRE (phazite::test::runMenuItem (s.panel.getFilterMenu(), { "Modified" }));
    CHECK (s.panel.getSearchField().getText() == "undo @modified");
    CHECK (phazite::test::runMenuItem (s.row ("Undo Steps").getMenu(), { "Reset Setting" }));
    phazite::test::dispatchPendingMessages();
    CHECK (s.getShownTitles().isEmpty());

    // Without the filter, every setting again.
    s.panel.search ({});
    CHECK (s.getShownTitles().contains ("Undo Steps"));
    REQUIRE (s.screen.registry.invoke ("view.scrollContinuously"));
}

TEST_CASE ("The sash between the table of contents and the list sizes it, at least 100 px and the list at least 500, goes back to "
           "200 px on a double-click, and its width comes back in new settings")
{
    auto s = std::make_unique<SettingsScreen>();
    auto& settings = s->screen.services.settings;
    auto& sash = s->panel.getSash();
    REQUIRE (s->panel.getContentsWidth() == SettingsTint::tocWidth);
    CHECK (sash.isVisible());
    CHECK (sash.getBounds().contains (SettingsTint::tocWidth, s->panel.getList().getY() + 10));

    // Dragged: the list follows, the width kept as the drag ends.
    phazite::test::Mouse mouse (s->panel);
    const auto start = sash.getBounds().getCentre();
    mouse.press (start);
    mouse.dragTo (start + juce::Point<int> (60, 0));
    CHECK (s->panel.getContentsWidth() == SettingsTint::tocWidth + 60);
    CHECK (s->panel.getList().getX() == SettingsTint::tocWidth + 60);
    CHECK (s->panel.getContents().getRight() == SettingsTint::tocWidth + 60);
    mouse.release();
    CHECK (settings.get (Settings::settingsContentsWidth) == doctest::Approx (SettingsTint::tocWidth + 60));

    // No narrower than its least, nor the list.
    mouse.pause();
    mouse.press (sash.getBounds().getCentre());
    mouse.dragTo ({ 0, start.y });
    CHECK (s->panel.getContentsWidth() == SettingsTint::tocMinimumWidth);
    mouse.dragTo ({ SettingsScreen::width, start.y });
    CHECK (s->panel.getContentsWidth() == SettingsScreen::width - SettingsTint::listMinimumWidth);
    mouse.release();
    mouse.pause();

    // A double-click: 200 again.
    mouse.doubleClick (sash.getBounds().getCentre());
    CHECK (s->panel.getContentsWidth() == SettingsTint::tocWidth);
    CHECK (settings.get (Settings::settingsContentsWidth) == doctest::Approx (SettingsTint::tocWidth));

    // Kept: the settings opened again take it.
    mouse.pause();
    mouse.press (sash.getBounds().getCentre());
    mouse.dragTo (sash.getBounds().getCentre() + juce::Point<int> (100, 0));
    mouse.release();
    REQUIRE (s->panel.getContentsWidth() == SettingsTint::tocWidth + 100);
    SettingsPanel again { s->screen.services.engineContext, s->screen.commands, s->screen.keyboard,
                          s->screen.session.getContext(),   settings,           {} };
    phazite::test::TestWindow window { again, SettingsScreen::width, SettingsScreen::height };
    CHECK (again.getContentsWidth() == SettingsTint::tocWidth + 100);
    CHECK (again.getList().getX() == SettingsTint::tocWidth + 100);
}

TEST_CASE ("A number's field takes its range from its setting, and its row says it")
{
    SettingsScreen s;

    for (const auto& [title, setting] :
         { std::pair { "Undo Steps", &Settings::undoSteps }, std::pair { "Recording Correction", &Settings::recordingCorrection } })
    {
        CAPTURE (title);
        auto* field = dynamic_cast<juce::Slider*> (s.row (title).getControl());
        REQUIRE (field != nullptr);
        CHECK (field->getMinimum() == doctest::Approx (setting->range.least));
        CHECK (field->getMaximum() == doctest::Approx (setting->range.greatest));
        CHECK (field->getDoubleClickReturnValue() == doctest::Approx (setting->defaultValue));
    }

    CHECK (Settings::undoSteps.range.least == doctest::Approx (10.0));
    CHECK (Settings::undoSteps.range.greatest == doctest::Approx (100000.0));
    CHECK (s.row ("Undo Steps").getDescriptionText().contains ("from 10 to 100,000,"));
}

TEST_CASE ("The row focused last keeps its wash until another row is focused, outlined only while the keys are in it; Shift+F9 opens "
           "its menu as Shift+F10 does")
{
    SettingsScreen s;
    auto& undo = s.row ("Undo Steps");
    auto& scroll = s.row ("Scroll Continuously");
    REQUIRE (undo.getControl() != nullptr);
    REQUIRE (scroll.getControl() != nullptr);
    const auto washed = [] (SettingRow& row)
    {
        // The middle of its contents, where no text is: the hover wash at 60 % or 30 %, or nothing.
        const auto image = row.createComponentSnapshot (row.getLocalBounds());
        return image.getPixelAt (row.getWidth() - SettingsTint::rowInset - 4, row.getHeight() - 4).getAlpha();
    };

    undo.getControl()->grabKeyboardFocus();
    CHECK (undo.isFocusedRow());
    CHECK (undo.isHighlighted());
    CHECK (undo.getGearButton().isVisible());
    const auto focusWash = washed (undo);
    CHECK (focusWash > 0);

    // The keys to the search: still the focused row, washed as much, its gear shown.
    s.panel.getSearchField().grabKeyboardFocus();
    CHECK (undo.isFocusedRow());
    CHECK (washed (undo) == focusWash);
    CHECK (undo.getGearButton().isVisible());

    // Another row focused: that one.
    scroll.getControl()->grabKeyboardFocus();
    CHECK_FALSE (undo.isFocusedRow());
    CHECK (scroll.isFocusedRow());
    CHECK (washed (undo) == 0);
    CHECK_FALSE (undo.getGearButton().isVisible());

    // Shift+F9 and Shift+F10, from the row's control, show its menu, which has Reset Setting (the menu is really shown, and may
    // be gone again at once where the program isn't the foreground one: the row counts what it showed).
    const phazite::test::ScopedDisplay display;
    CHECK (phazite::test::findMenuItem (scroll.getMenu(), { "Reset Setting" }) != nullptr);

    for (const auto key : { juce::KeyPress::F9Key, juce::KeyPress::F10Key })
    {
        const auto shown = scroll.getMenusShown();
        scroll.getControl()->grabKeyboardFocus();
        s.window.pressKey (juce::KeyPress (key, juce::ModifierKeys::shiftModifier, 0));
        CHECK (scroll.getMenusShown() == shown + 1);
        CHECK (phazite::test::isMenuShown());
        juce::PopupMenu::dismissAllActiveMenus();
        phazite::test::dispatchPendingMessages();
    }

    // Another key shows nothing.
    const auto shown = scroll.getMenusShown();
    s.window.pressKey (juce::KeyPress (juce::KeyPress::F9Key));
    CHECK (scroll.getMenusShown() == shown);
}

TEST_CASE ("A setting changed from its default shows the modified line, and Reset Setting puts the default back")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    SettingsScreen s;
    auto& settings = s.screen.services.settings;

    // The line is VS Code's amber at 40 % (settings.modifiedItemIndicator), over whatever wash the row has.
    CHECK (lookAndFeel.getPalette().modified == juce::Colour (0x66bb8009));
    const auto showsLine = [] (SettingRow& row)
    {
        const auto image = row.createComponentSnapshot (row.getLocalBounds());
        const auto pixel = image.getPixelAt (SettingsTint::rowInset + SettingsTint::modifiedLeft, SettingsTint::modifiedTop + 1);
        return pixel.getAlpha() >= 0x66 && pixel.getRed() > pixel.getBlue() + 60;
    };

    // A number: Undo Steps, which songs made from now on take (app/AppServices.h).
    auto& undo = s.row ("Undo Steps");
    CHECK_FALSE (undo.isModified());
    CHECK_FALSE (showsLine (undo));
    CHECK_FALSE (phazite::test::findMenuItem (undo.getMenu(), { "Reset Setting" })->isEnabled);

    auto* field = dynamic_cast<juce::Slider*> (undo.getControl());
    REQUIRE (field != nullptr);
    field->setValue (500.0, juce::sendNotificationSync);
    CHECK (settings.get (Settings::undoSteps) == doctest::Approx (500.0));
    CHECK (phazite::Song::getUndoSteps() == 500);
    CHECK (undo.isModified());
    CHECK (showsLine (undo));

    CHECK (phazite::test::runMenuItem (undo.getMenu(), { "Reset Setting" }));
    CHECK (settings.get (Settings::undoSteps) == doctest::Approx (Settings::undoSteps.defaultValue));
    CHECK (phazite::Song::getUndoSteps() == juce::roundToInt (Settings::undoSteps.defaultValue));
    CHECK (field->getValue() == doctest::Approx (Settings::undoSteps.defaultValue));
    CHECK_FALSE (undo.isModified());
    CHECK_FALSE (showsLine (undo));

    // A switch, by a click on its sentence: the command the View menu ticks.
    auto& scroll = s.row ("Scroll Continuously");
    s.panel.showGroup (SettingsPanel::editing);
    REQUIRE (scroll.isSwitch());
    auto* button = dynamic_cast<juce::Button*> (scroll.getControl());
    REQUIRE (button != nullptr);
    CHECK_FALSE (button->getToggleState());
    phazite::test::Mouse mouse (scroll);
    mouse.click ({ button->getRight() + SettingsTint::tickGap + 10, button->getBounds().getCentreY() });
    CHECK (button->getToggleState());
    CHECK (settings.get (Settings::scrollContinuously));
    CHECK (s.screen.registry.find ("view.scrollContinuously")->isTicked());
    CHECK (scroll.isModified());
    CHECK (showsLine (scroll));

    CHECK (phazite::test::runMenuItem (scroll.getMenu(), { "Reset Setting" }));
    CHECK_FALSE (settings.get (Settings::scrollContinuously));
    CHECK_FALSE (button->getToggleState());
    CHECK_FALSE (showsLine (scroll));

    // A choice: the interface's size, through what the window's owner does.
    auto& size = s.row ("Interface Size");
    auto* box = dynamic_cast<juce::ComboBox*> (size.getControl());
    REQUIRE (box != nullptr);
    CHECK (box->getText() == "100%");
    box->setText ("125%", juce::sendNotificationSync);
    CHECK (s.scale == doctest::Approx (1.25f));
    CHECK (size.isModified());
    CHECK (phazite::test::runMenuItem (size.getMenu(), { "Reset Setting" }));
    CHECK (s.scale == doctest::Approx (1.0f));
    CHECK (box->getText() == "100%");
}

TEST_CASE ("A preference switched in a menu shows in its row at once, as the menus show the row's")
{
    SettingsScreen s;
    s.screen.session.onAutoSaveChanged = [&s] (bool on)
    { s.screen.services.settings.set (Settings::autoSave, on); }; // as MainWindow keeps it
    auto* overdub = dynamic_cast<juce::Button*> (s.row ("Overdub").getControl());
    auto* autoSave = dynamic_cast<juce::Button*> (s.row ("Auto Save").getControl());
    auto* bounce = dynamic_cast<juce::Button*> (s.row ("Bounce Each Version").getControl());
    auto* automatic = dynamic_cast<juce::Button*> (s.row ("Show Automatic Saves").getControl());
    REQUIRE (overdub != nullptr);
    REQUIRE (autoSave != nullptr);
    REQUIRE (bounce != nullptr);
    REQUIRE (automatic != nullptr);

    for (const auto& [command, button] : { std::pair { "transport.overdub", overdub }, std::pair { "project.autoSave", autoSave },
                                           std::pair { "version.bounceEach", bounce }, std::pair { "version.showAutomatic", automatic } })
    {
        INFO (juce::String (command).toStdString());
        const auto ticked = [&s, command = juce::String (command)] { return s.screen.registry.find (command)->isTicked(); };
        CHECK (button->getToggleState() == ticked());

        REQUIRE (s.screen.registry.invoke (command));
        phazite::test::dispatchPendingMessages();
        CHECK (button->getToggleState() == ticked());

        button->setToggleState (! button->getToggleState(), juce::sendNotificationSync);
        phazite::test::dispatchPendingMessages();
        CHECK (button->getToggleState() == ticked());
    }

    // The main window's own (the look and the mode, Hover Help, the startup sound, the update check) aren't registered here: no rows for them.
    CHECK (s.panel.findRow ("Look") == nullptr);
    CHECK (s.panel.findRow ("Mode") == nullptr);
    CHECK (s.panel.findRow ("Startup Sound") == nullptr);
}

TEST_CASE ("A MIDI input's switch, clicked, switches the input off and on again, its row modified while it is off; with none, the "
           "settings say none was found")
{
    SettingsScreen s;
    auto& engine = s.screen.services.engineContext;
    auto& audio = phazite::getAudioIO (engine);
    auto& none = s.row ("MIDI Inputs");

    // Two stand-ins in place of the machine's MIDI devices, listed and never opened; the machine's again as the test ends,
    // however it ends, every input on (the tests share the engine).
    const juce::MidiDeviceInfo keys ("Test Keys", "test-keys"), pads ("Test Pads", "test-pads");
    audio.setMidiDevicesForTests (juce::Array<juce::MidiDeviceInfo> { keys, pads });
    const juce::ErasedScopeGuard machinesAgain (
        [&audio, &keys, &pads]
        {
            audio.setMidiInputOn (keys.identifier, true);
            audio.setMidiInputOn (pads.identifier, true);
            audio.setMidiDevicesForTests (std::nullopt);
        });

    const auto isOn = [&engine] (const juce::String& id)
    {
        for (const auto& input : engine.getMidiInputs())
            if (input.id == id)
                return input.isOn;

        return false;
    };

    // A row for each, its switch on, nothing modified; the row that says none was found hidden.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return s.panel.findRow ("Test Pads") != nullptr; }));
    CHECK_FALSE (none.isAvailable());
    auto& row = s.row ("Test Keys");
    auto* button = dynamic_cast<juce::Button*> (row.getControl());
    REQUIRE (button != nullptr);
    CHECK (isOn (keys.identifier));
    CHECK (button->getToggleState());
    CHECK_FALSE (row.isModifiedNow());

    // Its row in view, its switch clicked: off, the other still on, the row modified; clicked again, on.
    s.panel.getList().setViewPosition (0, row.getY());
    phazite::test::Mouse mouse (*button);
    mouse.click (button->getLocalBounds().getCentre());
    CHECK_FALSE (isOn (keys.identifier));
    CHECK (isOn (pads.identifier));
    CHECK_FALSE (button->getToggleState());
    CHECK (row.isModifiedNow());
    CHECK_FALSE (s.row ("Test Pads").isModifiedNow());

    mouse.click (button->getLocalBounds().getCentre());
    CHECK (isOn (keys.identifier));
    CHECK (button->getToggleState());
    CHECK_FALSE (row.isModifiedNow());

    // No devices at all: their rows go, and the row that says none was found shows.
    audio.setMidiDevicesForTests (juce::Array<juce::MidiDeviceInfo>());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return s.panel.findRow ("Test Keys") == nullptr; }));
    CHECK (s.panel.findRow ("Test Pads") == nullptr);
    CHECK (none.isAvailable());

    // A device named as the row that says none was found: the panel tells that row by itself, not by its words, so the
    // device's row shows and that one hides.
    audio.setMidiDevicesForTests (juce::Array<juce::MidiDeviceInfo> { juce::MidiDeviceInfo ("MIDI Inputs", "test-named") });
    const auto findNamed = [&s, &none]() -> SettingRow*
    {
        for (auto* each : s.panel.getShownRows())
            if (each != &none && each->title == "MIDI Inputs")
                return each;

        return nullptr;
    };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&none] { return ! none.isAvailable(); }));
    phazite::test::dispatchPendingMessages();
    REQUIRE (findNamed() != nullptr);
    CHECK (findNamed()->isAvailable());
}

TEST_CASE ("Settings written in one turn of the message loop are read once, at the next; what a row's own click changes shows "
           "at once")
{
    SettingsScreen s;
    auto& settings = s.screen.services.settings;

    // One setting written: nothing read in its frame, everything once at the next turn.
    const auto first = s.panel.countReads();
    settings.set (Settings::undoSteps, 500.0);
    CHECK (s.panel.countReads() == first);
    phazite::test::dispatchPendingMessages();
    const auto once = s.panel.countReads() - first;
    REQUIRE (once > 0);

    // Seven, as choosing an audio device writes: read once too.
    const auto seven = s.panel.countReads();
    settings.set (Settings::undoSteps, 600.0);
    settings.set (Settings::settingsContentsWidth, 250.0);

    for (const auto* setting :
         { &Settings::hoverHelp, &Settings::guide, &Settings::versionBounce, &Settings::versionShowAutomatic, &Settings::startupSound })
        settings.set (*setting, ! settings.get (*setting));

    phazite::test::dispatchPendingMessages();
    CHECK (s.panel.countReads() - seven == once);

    // A switch's Reset Setting: its tick box shows it in the frame of the click, the rest read at the next turn.
    auto& scroll = s.row ("Scroll Continuously");
    auto* button = dynamic_cast<juce::Button*> (scroll.getControl());
    REQUIRE (button != nullptr);
    REQUIRE (s.screen.registry.invoke ("view.scrollContinuously"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (button->getToggleState());
    const auto beforeReset = s.panel.countReads();
    REQUIRE (phazite::test::runMenuItem (scroll.getMenu(), { "Reset Setting" }));
    CHECK_FALSE (button->getToggleState());
    CHECK (s.panel.countReads() == beforeReset);
    phazite::test::dispatchPendingMessages();
    CHECK (s.panel.countReads() == beforeReset + once);
}

TEST_CASE ("A switch's row is greyed while its command can't run, and follows it as a project opens: Count-In without a song")
{
    SettingsScreen s;
    REQUIRE_FALSE (s.screen.session.getContext().hasProject());
    auto& countIn = s.row ("Count-In");
    auto* button = dynamic_cast<juce::Button*> (countIn.getControl());
    REQUIRE (button != nullptr);

    // No song: the command can't run, nor can the row's tick box or its Reset Setting; its words are fainter.
    CHECK_FALSE (countIn.isEnabled());
    CHECK_FALSE (button->isEnabled());
    CHECK_FALSE (phazite::test::findMenuItem (countIn.getMenu(), { "Reset Setting" })->isEnabled);
    CHECK (s.row ("Scroll Continuously").isEnabled()); // a switch that needs no song

    // A song opened: the row can be used, and switches the command.
    REQUIRE (s.screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    phazite::test::dispatchPendingMessages();
    CHECK (countIn.isEnabled());
    CHECK (button->isEnabled());
    const auto wasOn = button->getToggleState();
    s.panel.showGroup (SettingsPanel::recording);
    phazite::test::Mouse mouse (*button);
    mouse.click (button->getLocalBounds().getCentre());
    CHECK (button->getToggleState() != wasOn);
    CHECK (s.screen.registry.find ("transport.countIn")->isTicked() != wasOn);
}

TEST_CASE ("The pre-roll's row switches its command, and Reset Setting switches it off, without a song too")
{
    SettingsScreen s;
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    const juce::ScopeGuard off { [&audio] { audio.setPreRollOn (false); } }; // the app's setting
    auto& row = s.row ("Pre-Roll");
    auto* button = dynamic_cast<juce::Button*> (row.getControl());
    REQUIRE (button != nullptr);
    CHECK (row.isEnabled());
    CHECK_FALSE (button->getToggleState());

    s.panel.showGroup (SettingsPanel::recording);
    phazite::test::Mouse mouse (*button);
    mouse.click (button->getLocalBounds().getCentre());
    CHECK (button->getToggleState());
    CHECK (audio.isPreRollOn());
    CHECK (s.screen.registry.find ("transport.preRoll")->isTicked());

    REQUIRE (phazite::test::runMenuItem (row.getMenu(), { "Reset Setting" }));
    CHECK_FALSE (button->getToggleState());
    CHECK_FALSE (audio.isPreRollOn());
}

TEST_CASE ("Tab goes through the search, its buttons as one stop, the contents and the rows' controls, each with its setting's name "
           "and description, and the list scrolls a focused row into view")
{
    SettingsScreen s;
    s.panel.getSearchField().grabKeyboardFocus();
    REQUIRE (s.panel.getSearchField().hasKeyboardFocus (true));
    auto& clear = s.panel.getClearButton();
    auto& filter = s.panel.getFilterButton();
    CHECK (clear.getTitle() == "Clear Settings Search Input"); // VS Code's words
    CHECK (filter.getTitle() == "Filter Settings");

    // Nothing searched: Clear is off, and Tab goes to Filter, Left and Right stay there, Space opens its menu (dismissed here).
    const auto focused = [] { return juce::Component::getCurrentlyFocusedComponent(); };
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    CHECK (focused() == &filter);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::leftKey));
    CHECK (focused() == &filter);

    // Something searched: Tab from the search lands on Clear, Right goes to Filter and Left back, and Shift+Tab from either goes
    // back to the search.
    s.panel.search ("audio");
    s.panel.getSearchField().grabKeyboardFocus();
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    CHECK (focused() == &clear);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::rightKey));
    CHECK (focused() == &filter);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::rightKey)); // round, as VS Code's action bar goes
    CHECK (focused() == &clear);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::leftKey));
    CHECK (focused() == &filter);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0));
    CHECK (focused() == &s.panel.getSearchField());
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    CHECK (focused() == &clear); // the stop is Clear again once the keys have left them

    // Space on Clear presses it: the search cleared, the keys in the field; Enter presses too.
    s.window.pressKey (juce::KeyPress (juce::KeyPress::spaceKey));
    phazite::test::dispatchPendingMessages();
    CHECK (s.panel.getSearchField().isEmpty());
    CHECK (focused() == &s.panel.getSearchField());
    s.panel.search ("audio");
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    REQUIRE (focused() == &clear);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (s.panel.getSearchField().isEmpty());

    // From the buttons, Tab goes on to the contents.
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    REQUIRE (focused() == &filter);
    s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    REQUIRE (focused() != nullptr);
    CHECK (focused()->getParentComponent() == &s.panel.getContents());
    CHECK (focused()->getTitle() == "Audio");

    // Down and Up go through the contents too.
    s.window.pressKey (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (focused()->getTitle() == "MIDI");
    s.window.pressKey (juce::KeyPress (juce::KeyPress::upKey));
    CHECK (focused()->getTitle() == "Audio");

    // On past the contents' entries, to the first row's control.
    for (int i = 0; i < 20 && focused() != nullptr && focused()->findParentComponentOfClass<SettingRow>() == nullptr; ++i)
        s.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));

    REQUIRE (focused() != nullptr);
    auto* row = focused()->findParentComponentOfClass<SettingRow>();
    REQUIRE (row != nullptr);
    CHECK (row == s.panel.getShownRows().getFirst());
    CHECK (row->isHighlighted());

    // Every control has its setting's name and description.
    for (auto* shown : s.panel.getShownRows())
    {
        if (auto* control = shown->getControl())
        {
            INFO (shown->title);
            CHECK (control->getTitle() == shown->title);
            CHECK (control->getDescription() == shown->getDescriptionText());
        }
    }

    // A row far down, focused: the list scrolls to it.
    auto& last = *s.panel.getShownRows().getLast();
    REQUIRE (last.getControl() != nullptr);
    CHECK_FALSE (isRowInView (s.panel, last));
    last.getControl()->grabKeyboardFocus();
    CHECK (isRowInView (s.panel, last));
    CHECK (last.isHighlighted());
}

TEST_CASE ("The settings keep to the tokens' sizes and fonts, in the dark theme and the light one")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    SettingsScreen s;

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light })
    {
        lookAndFeel.setTheme (theme);
        phazite::ui::refreshTheme (s.window);
        CAPTURE (theme == phazite::ui::ThemeName::dark ? "dark" : "light");

        CHECK (s.panel.getSearchField().getHeight() == SettingsTint::searchHeight);

        // The table of contents 200 px wide with its entries 24 px in, the list beside it; a group's title 42 px tall.
        CHECK (s.panel.getContentsWidth() == SettingsTint::tocWidth);
        CHECK (s.panel.getContents().getX() == SettingsTint::sideInset);
        CHECK (s.panel.getContents().getRight() == SettingsTint::tocWidth);
        CHECK (s.panel.getList().getX() == SettingsTint::tocWidth);
        CHECK (s.panel.getShownRows().getFirst()->getY() == 42);

        // The search's count, Clear and Filter at its right end, inside it.
        const auto field = s.panel.getSearchField().getBounds();
        CHECK (s.panel.getFilterButton().getBounds() == juce::Rectangle<int> (field.getRight() - 24, field.getY() + 2, 22, 22));
        CHECK (s.panel.getClearButton().getBounds() == juce::Rectangle<int> (field.getRight() - 46, field.getY() + 2, 22, 22));

        for (auto* entry : s.panel.getContents().getChildren())
            if (entry->isVisible())
                CHECK (entry->getHeight() == SettingsTint::tocRowHeight);

        for (auto* row : s.panel.getShownRows())
        {
            INFO (row->title);
            CHECK (row->getHeight() == row->getHeightForWidth (row->getWidth()));

            auto* control = row->getControl();

            if (control == nullptr)
                continue;

            CHECK (control->getX() == SettingsTint::rowInset + SettingsTint::padSide);

            if (row->isSwitch())
                CHECK (control->getHeight() == juce::roundToInt (phazite::ui::ButtonTint::tickBoxSize));
            else if (dynamic_cast<juce::ComboBox*> (control) != nullptr || dynamic_cast<juce::Slider*> (control) != nullptr
                     || dynamic_cast<juce::TextButton*> (control) != nullptr)
                CHECK (control->getHeight() == SettingsTint::controlHeight);

            if (auto* box = dynamic_cast<juce::ComboBox*> (control))
            {
                CHECK (box->getWidth() == SettingsTint::choiceWidth);
                CHECK (lookAndFeel.getComboBoxFont (*box).getHeight() == doctest::Approx (phazite::ui::TextSize::body));
            }
        }

        // Every label's text at one of the ramp's sizes (JUCE's own is 15 px), or the search's count's (VS Code's badges').
        for (auto* label : phazite::test::findAll<juce::Label> (s.panel))
        {
            if (! label->isShowing())
                continue;

            INFO (label->getText());
            const auto height = label->getFont().getHeight();
            CHECK ((juce::approximatelyEqual (height, phazite::ui::TextSize::body)
                    || juce::approximatelyEqual (height, phazite::ui::TextSize::small)
                    || juce::approximatelyEqual (height, SettingsTint::countTextSize)));
        }

        phazite::test::checkPaints (s.panel, "the settings");
        s.panel.showGroup (SettingsPanel::shortcuts);
        CHECK (s.panel.getShortcuts().getKeymapBox().getHeight() == SettingsTint::controlHeight);
        CHECK (s.panel.getShortcuts().getEditor().getSearchField().getHeight() == SettingsTint::controlHeight);
        phazite::test::checkPaints (s.panel, "the shortcuts");
        s.panel.showGroup (SettingsPanel::audio);
    }
}

TEST_CASE ("The Models group has a row for each model, with how it stands, a button that opens its window and Remove")
{
    phazite::test::AppScreen screen;
    auto& models = screen.services.models;
    REQUIRE (models.size() > 0);
    auto& model = models[0];
    juce::String opened;
    SettingsPanel::Actions actions;
    actions.chooseKeymap = [] (const juce::String&) {};
    actions.models = &models;
    actions.showModel = [&opened] (const juce::String& id) { opened = id; };
    SettingsPanel panel { screen.services.engineContext, screen.commands,          screen.keyboard,
                          screen.session.getContext(),   screen.services.settings, actions };
    phazite::test::TestWindow window { panel, SettingsScreen::width, SettingsScreen::height };
    window.setVisible (true);
    phazite::test::dispatchPendingMessages();

    const auto groups = panel.getListedGroups();
    CHECK (std::find (groups.begin(), groups.end(), SettingsPanel::models) != groups.end());
    CHECK (phazite::ui::getGroupName (SettingsPanel::models) == "Models");

    auto* row = panel.findRow (model.getInfo().name);
    REQUIRE (row != nullptr);
    CHECK (row->group == SettingsPanel::models);
    CHECK (row->getDescriptionText().startsWith (model.getInfo().about));
    CHECK (row->getDescriptionText().endsWith ("Not downloaded."));

    auto* buttons = row->getControl();
    REQUIRE (buttons != nullptr);
    REQUIRE (buttons->getNumChildComponents() == 2);
    auto* show = dynamic_cast<juce::Button*> (buttons->getChildComponent (0));
    auto* remove = dynamic_cast<juce::Button*> (buttons->getChildComponent (1));
    REQUIRE (show != nullptr);
    REQUIRE (remove != nullptr);
    CHECK_FALSE (remove->isEnabled());
    CHECK (show->getButtonText() == "Download...");

    show->triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&opened] { return opened.isNotEmpty(); }));
    CHECK (opened == model.getInfo().id);

    // A file of the model's size where it goes is taken for the model (what runs it checks the rest): the next look says so,
    // and Remove takes it away.
    const auto file = model.getFile();
    REQUIRE (file.file.getParentDirectory().createDirectory().wasOk());
    {
        juce::FileOutputStream stream (file.file);
        REQUIRE (stream.openedOk());
        REQUIRE (stream.writeRepeatedByte (0, (size_t) file.size));
    }
    model.sendChangeMessage();
    REQUIRE (phazite::test::dispatchMessagesUntil ([remove] { return remove->isEnabled(); }));
    CHECK (show->getButtonText() == "Show...");
    remove->triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil ([remove] { return ! remove->isEnabled(); }));
    CHECK_FALSE (file.file.getParentDirectory().exists());
}

TEST_CASE ("AI Control's group comes last: its switch runs its command, its tools and port set their settings, and its "
           "connection says how it stands, with Copy Setup and New Token")
{
    phazite::test::AppScreen screen;
    auto& settings = screen.services.settings;
    REQUIRE (screen.registry.add ({ .id = "options.aiControl",
                                    .name = "AI Control",
                                    .description = "Lets an AI you choose read and change your songs.",
                                    .perform = [&settings] { settings.set (Settings::aiControl, ! settings.get (Settings::aiControl)); },
                                    .isTicked = [&settings] { return settings.get (Settings::aiControl); } }));

    phazite::test::TemporaryFolder temporary;
    phazite::AiControl control (settings, screen.registry, temporary.folder);
    SettingsPanel::Actions actions;
    actions.chooseKeymap = [] (const juce::String&) {};
    actions.aiControl = &control;
    SettingsPanel panel { screen.services.engineContext, screen.commands, screen.keyboard, screen.session.getContext(), settings, actions };
    phazite::test::TestWindow window { panel, SettingsScreen::width, SettingsScreen::height };
    window.setVisible (true);
    phazite::test::dispatchPendingMessages();

    const auto groups = panel.getListedGroups();
    REQUIRE (! groups.empty());
    CHECK (groups.back() == SettingsPanel::aiControl);
    CHECK (phazite::ui::getGroupName (SettingsPanel::aiControl) == "AI Control");

    const auto findRow = [&panel] (const juce::String& title) -> SettingRow&
    {
        auto* found = panel.findRow (title);
        INFO ("no row " << title);
        REQUIRE (found != nullptr);
        CHECK (found->group == SettingsPanel::aiControl);
        return *found;
    };

    auto& onRow = findRow ("AI Control");
    auto& toolsRow = findRow ("Tools");
    auto& portRow = findRow ("Port");
    auto& connectionRow = findRow ("Connection");
    CHECK (onRow.isSwitch());
    CHECK (onRow.getDescriptionText() == "Lets an AI you choose read and change your songs.");

    // Off, and no token yet to copy.
    CHECK (connectionRow.getDescriptionText().startsWith ("Off. Copy Setup copies"));
    auto* buttons = connectionRow.getControl();
    REQUIRE (buttons != nullptr);
    REQUIRE (buttons->getNumChildComponents() == 2);
    auto* copySetup = dynamic_cast<juce::Button*> (buttons->getChildComponent (0));
    auto* newToken = dynamic_cast<juce::Button*> (buttons->getChildComponent (1));
    REQUIRE (copySetup != nullptr);
    REQUIRE (newToken != nullptr);
    CHECK (copySetup->getButtonText() == "Copy Setup");
    CHECK (newToken->getButtonText() == "New Token");
    CHECK_FALSE (copySetup->isEnabled());

    // The tools: Small, the default, or Full.
    auto* tools = dynamic_cast<juce::ComboBox*> (toolsRow.getControl());
    REQUIRE (tools != nullptr);
    CHECK (tools->getText() == "Small");
    CHECK_FALSE (toolsRow.isModifiedNow());
    tools->setSelectedItemIndex (1, juce::sendNotificationSync);
    CHECK (settings.get (Settings::aiControlTools) == "full");
    CHECK (toolsRow.isModifiedNow());
    toolsRow.reset();
    CHECK (settings.get (Settings::aiControlTools) == "small");

    // The port, typed or stepped to a free one, within its range.
    auto* port = dynamic_cast<juce::Slider*> (portRow.getControl());
    REQUIRE (port != nullptr);
    CHECK (juce::exactlyEqual (port->getMinimum(), 1024.0));
    CHECK (juce::exactlyEqual (port->getMaximum(), 65535.0));
    CHECK (portRow.getDescriptionText().contains ("1024"));
    CHECK (portRow.getDescriptionText().contains ("65535"));

    juce::StreamingSocket probe;
    REQUIRE (probe.createListener (0, "127.0.0.1"));
    const auto freePort = probe.getBoundPort();
    probe.close();
    port->setValue (freePort, juce::sendNotificationSync); // a value set whole, as typed
    CHECK (juce::roundToInt (settings.get (Settings::aiControlPort)) == freePort);
    CHECK (portRow.isModifiedNow());

    // Stepped with the keys, it is taken on Return or as the keys leave it, never at each step, each of which would move
    // the server.
    const juce::KeyPress up (juce::KeyPress::upKey);
    CHECK (port->keyPressed (up));
    CHECK (port->keyPressed (up));
    CHECK (juce::roundToInt (port->getValue()) == freePort + 2);
    CHECK (juce::roundToInt (settings.get (Settings::aiControlPort)) == freePort);
    CHECK (port->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (juce::roundToInt (settings.get (Settings::aiControlPort)) == freePort + 2);
    CHECK (port->keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (juce::roundToInt (settings.get (Settings::aiControlPort)) == freePort + 2);
    port->focusLost (juce::Component::focusChangedDirectly);
    CHECK (juce::roundToInt (settings.get (Settings::aiControlPort)) == freePort + 1);
    port->setValue (freePort, juce::sendNotificationSync);
    CHECK (juce::roundToInt (settings.get (Settings::aiControlPort)) == freePort);

    // Switched on: it listens, the row says where, and its setup can be copied.
    auto* on = dynamic_cast<juce::Button*> (onRow.getControl());
    REQUIRE (on != nullptr);
    on->setToggleState (true, juce::sendNotificationSync);
    CHECK (settings.get (Settings::aiControl));
    REQUIRE (control.getState() == phazite::AiControl::State::listening);
    const auto address = control.getAddress();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&connectionRow, &address] { return connectionRow.getDescriptionText().startsWith ("Listening at " + address + "."); }));
    CHECK (copySetup->isEnabled());
    CHECK_FALSE (connectionRow.isWarning());

    // A new port makes a new token (a program that held the old port while Phazite was off caught nothing that opens it).
    const auto before = control.getToken();
    REQUIRE (probe.createListener (0, "127.0.0.1"));
    const auto otherPort = probe.getBoundPort();
    probe.close();
    port->setValue (otherPort, juce::sendNotificationSync);
    REQUIRE (control.getState() == phazite::AiControl::State::listening);
    CHECK (control.getToken() != before);
    CHECK (control.getToken().length() == 64);

    // New Token makes another.
    const auto token = control.getToken();
    REQUIRE (token.isNotEmpty());
    newToken->triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&control, &token] { return control.getToken() != token; }));

    // A port in use: the row says why, in the warning colour.
    juce::StreamingSocket taken;
    REQUIRE (taken.createListener (0, "127.0.0.1"));
    port->setValue (taken.getBoundPort(), juce::sendNotificationSync);
    REQUIRE (control.getState() == phazite::AiControl::State::failed);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&connectionRow] { return connectionRow.isWarning(); }));
    CHECK (connectionRow.getDescriptionText().startsWith ("Not listening. " + control.getWhyNot()));
    CHECK (control.getWhyNot().contains ("copy the setup again"));

    on->setToggleState (false, juce::sendNotificationSync);
    CHECK (control.getState() == phazite::AiControl::State::off);
}

TEST_CASE ("The AI Assistant's group shows what the provider chosen needs: an address, a key it never shows, its models; and says "
           "what leaves this computer")
{
    using phazite::ChatProvider;
    phazite::test::ChatServer server {
        [] (const phazite::test::ChatServer::Request& request)
        {
            if (request.path.contains ("/api/tags"))
                return phazite::test::makeOllamaModels ({ "qwen3:8b", "llama4:8b" }, { "big:cloud" });

            if (request.getHeader ("x-api-key") != "good-key")
                return phazite::test::ChatServer::Answer { .status = 401, .pieces = { "{}" } };

            return phazite::test::ChatServer::Answer {
                .pieces = { "{\"data\":[{\"id\":\"claude-opus-5-5\",\"display_name\":\"Claude Opus 5.5\"}]}" }
            };
        }
    };
    AssistantRows rows;
    auto& panel = rows.panel;
    auto& setup = rows.screen.services.chatSetup;
    setup.setAddressForTests (ChatProvider::ollama, server.getAddress());
    CHECK (panel.getListedGroups().back() == SettingsPanel::assistant);
    CHECK (phazite::ui::getGroupName (SettingsPanel::assistant) == "AI Assistant");
    const auto shows = [&rows] (const juce::String& title) { return rows.shows (title); };

    // None: the provider's row alone.
    REQUIRE (shows ("Provider"));
    auto& providerRow = *panel.findRow ("Provider");
    auto* provider = dynamic_cast<juce::ComboBox*> (providerRow.getControl());
    REQUIRE (provider != nullptr);
    CHECK (provider->getText() == "None");
    CHECK_FALSE (providerRow.isModifiedNow());

    for (const auto* other : { "Server Address", "API Key", "Model", "What Leaves This Computer" })
        CHECK_FALSE (shows (other));

    // On this computer: no key, its models, and nothing leaves.
    const auto choose = [&] (ChatProvider chosen)
    {
        provider->setSelectedId ((int) chosen + 1, juce::sendNotificationSync);
        rows.waitForModels();
        CHECK (setup.getProvider() == chosen);
    };
    choose (ChatProvider::ollama);
    CHECK (providerRow.isModifiedNow());
    CHECK_FALSE (shows ("API Key"));
    CHECK_FALSE (shows ("Server Address"));
    REQUIRE (shows ("Model"));
    auto& modelRow = *panel.findRow ("Model");
    const auto boxes = phazite::test::findAll<juce::ComboBox> (*modelRow.getControl());
    REQUIRE (boxes.size() == 1);
    auto& models = *boxes[0];
    REQUIRE (models.getNumItems() == 3);
    CHECK (models.getText() == "qwen3:8b");
    CHECK (models.getItemText (2) == "big:cloud (not on this computer)");
    REQUIRE (shows ("What Leaves This Computer"));
    auto& leavesRow = *panel.findRow ("What Leaves This Computer");
    CHECK (leavesRow.getDescriptionText().startsWith ("Nothing."));
    models.setSelectedItemIndex (2, juce::sendNotificationSync);
    phazite::test::dispatchPendingMessages();
    CHECK (setup.getModel() == "big:cloud");
    CHECK (leavesRow.getDescriptionText().contains ("never sound"));

    // With a key: pasted, masked, saved by its button and gone from the field.
    setup.setAddressForTests (ChatProvider::claude, server.getAddress());
    choose (ChatProvider::claude);
    REQUIRE (shows ("API Key"));
    CHECK_FALSE (shows ("Model"));
    auto& keyRow = *panel.findRow ("API Key");
    auto* key = dynamic_cast<phazite::ui::ApiKeyControl*> (keyRow.getControl());
    REQUIRE (key != nullptr);
    CHECK (key->getField().getPasswordCharacter() != 0);
    CHECK_FALSE (key->getSaveButton().isEnabled());
    CHECK_FALSE (key->getRemoveButton().isEnabled());
    CHECK (key->getPageButton().isVisible());
    CHECK (keyRow.getDescriptionText().contains ("Claude"));

    const auto save = [&] (const juce::String& text)
    {
        key->getField().setText (text);
        phazite::test::dispatchPendingMessages();
        REQUIRE (key->getSaveButton().isEnabled());
        key->getSaveButton().triggerClick();
        phazite::test::dispatchPendingMessages();
        rows.waitForModels();
    };
    save ("two words");
    CHECK (keyRow.getNote().isNotEmpty());
    CHECK (key->getField().getText() == "two words"); // to be put right
    CHECK_FALSE (setup.hasKey());
    save ("bad-key");
    CHECK (keyRow.getNote().isEmpty());
    CHECK (key->getField().getText().isEmpty());
    CHECK (setup.hasKey());
    REQUIRE (shows ("Model"));
    CHECK (modelRow.getNote().contains ("didn't accept"));
    save ("good-key");
    CHECK (modelRow.getNote().isEmpty());
    CHECK (models.getText() == "Claude Opus 5.5");
    phazite::test::checkPaints (panel, "the AI Assistant's settings");

    key->getRemoveButton().triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (setup.hasKey());
    CHECK_FALSE (shows ("Model"));

    // A provider at its own address, asked nothing without a key: what goes there is said before one is given.
    choose (ChatProvider::openAi);
    CHECK (leavesRow.getDescriptionText().contains ("go to OpenAI"));
    CHECK (leavesRow.getDescriptionText().contains ("never sound"));

    // Another server: its address, refused with why where it is none, and what it may need once it has one.
    choose (ChatProvider::other);
    REQUIRE (shows ("Server Address"));
    CHECK_FALSE (shows ("API Key"));
    CHECK_FALSE (shows ("Model"));
    auto& addressRow = *panel.findRow ("Server Address");
    auto* address = dynamic_cast<juce::TextEditor*> (addressRow.getControl());
    REQUIRE (address != nullptr);
    address->setText ("example.com");
    address->onReturnKey();
    phazite::test::dispatchPendingMessages();
    CHECK (addressRow.getNote().isNotEmpty());
    CHECK (address->getText() == "example.com");
    CHECK (setup.getAddress().isEmpty());

    providerRow.reset();
    phazite::test::dispatchPendingMessages();
    CHECK (setup.getProvider() == ChatProvider::none);
    CHECK (provider->getText() == "None");
    CHECK_FALSE (shows ("Server Address"));
}

TEST_CASE ("A key typed for one provider goes from its field as another is chosen, never to be saved for that one")
{
    using phazite::ChatProvider;
    AssistantRows rows;
    auto& setup = rows.screen.services.chatSetup;
    auto& provider = rows.getControl<juce::ComboBox> ("Provider");
    auto& key = rows.getControl<phazite::ui::ApiKeyControl> ("API Key");
    const auto type = [&key]
    {
        key.getField().setText ("a-key-for-claude");
        phazite::test::dispatchPendingMessages();
        CHECK (key.getSaveButton().isEnabled());
    };
    const auto isGone = [&key] { return key.getField().getText().isEmpty() && ! key.getSaveButton().isEnabled(); };

    // At once: Save clicked right after finds nothing to save.
    provider.setSelectedId ((int) ChatProvider::claude + 1, juce::sendNotificationSync);
    type();
    provider.setSelectedId ((int) ChatProvider::openAi + 1, juce::sendNotificationSync);
    CHECK (isGone());

    provider.setSelectedId ((int) ChatProvider::claude + 1, juce::sendNotificationSync);
    type();
    rows.panel.findRow ("Provider")->reset();
    CHECK (isGone());
    phazite::test::dispatchPendingMessages(); // the list shows None, so that Claude is a choice again
    CHECK (provider.getText() == "None");

    // Why the one before wasn't kept goes with it.
    provider.setSelectedId ((int) ChatProvider::claude + 1, juce::sendNotificationSync);
    key.getField().setText ("two words");
    phazite::test::dispatchPendingMessages();
    key.getSaveButton().triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (rows.panel.findRow ("API Key")->getNote().isNotEmpty());
    provider.setSelectedId ((int) ChatProvider::openAi + 1, juce::sendNotificationSync);
    CHECK (rows.panel.findRow ("API Key")->getNote().isEmpty());
    CHECK_FALSE (setup.hasKey());
}

TEST_CASE ("A key is saved for the server's address shown alone: it goes from its field as another address is taken, and none is saved "
           "while the one shown wasn't")
{
    using phazite::ChatProvider;
    using phazite::test::ChatServer;
    const auto listNone = [] (const ChatServer::Request&) { return ChatServer::Answer { .status = 404, .pieces = { "Not here" } }; };
    ChatServer first { listNone }, second { listNone };
    AssistantRows rows;
    auto& setup = rows.screen.services.chatSetup;
    setup.setProvider (ChatProvider::other);
    phazite::test::dispatchPendingMessages();
    auto& address = rows.getControl<juce::TextEditor> ("Server Address");
    auto& key = rows.getControl<phazite::ui::ApiKeyControl> ("API Key");
    const auto& addressRow = *rows.panel.findRow ("Server Address");
    const auto& keyRow = *rows.panel.findRow ("API Key");
    const auto give = [&address] (const juce::String& text)
    {
        address.setText (text);
        address.onReturnKey();
    };
    const auto type = [&key] (const juce::String& text)
    {
        key.getField().setText (text);
        phazite::test::dispatchPendingMessages();
        CHECK (key.getSaveButton().isEnabled());
    };
    const auto save = [&]
    {
        key.getSaveButton().triggerClick();
        phazite::test::dispatchPendingMessages();
        rows.waitForModels();
    };

    // Typed for the first, gone at once as the second is taken.
    give (first.getAddress());
    REQUIRE (setup.getAddress() == first.getAddress());
    type ("key-for-the-first");
    give (second.getAddress());
    REQUIRE (setup.getAddress() == second.getAddress());
    CHECK (key.getField().getText().isEmpty());
    CHECK_FALSE (key.getSaveButton().isEnabled());
    rows.waitForModels();

    // One that isn't taken leaves the second in use, which a key pasted for the one shown never goes to.
    give ("ai.example.com/v1");
    phazite::test::dispatchPendingMessages();
    CHECK (addressRow.getNote().isNotEmpty());
    CHECK (setup.getAddress() == second.getAddress());
    type ("key-for-another");
    save();
    CHECK_FALSE (setup.hasKey());
    CHECK (keyRow.getNote() == addressRow.getNote());
    CHECK (key.getField().getText() == "key-for-another");
    CHECK (address.getText() == "ai.example.com/v1");

    // The one in use shown again: why the other wasn't taken is said no more, and a key is saved.
    give (second.getAddress());
    CHECK (addressRow.getNote().isEmpty());
    CHECK (keyRow.getNote().isEmpty());
    type ("key-for-the-second");
    save();
    CHECK (setup.hasKey());
    CHECK (keyRow.getNote().isEmpty());

    // One typed and not taken yet, as where a screen reader presses Save with the keys still in the address, is taken first.
    type ("a-key-typed-before");
    address.setText (first.getAddress());
    save();
    CHECK (setup.getAddress() == first.getAddress());
    CHECK_FALSE (setup.hasKey());
    CHECK (key.getField().getText().isEmpty());

    for (const auto* server : { &first, &second })
        for (const auto& request : server->getRequests())
            if (const auto sent = request.getHeader ("Authorization"); sent.isNotEmpty())
                CHECK ((server == &second && sent == "Bearer key-for-the-second"));
}

TEST_CASE ("Another server's model is typed by its name where the server lists none, and what may leave this computer is said")
{
    using phazite::ChatProvider;
    phazite::test::ChatServer server { [] (const phazite::test::ChatServer::Request&)
                                       { return phazite::test::ChatServer::Answer { .status = 404, .pieces = { "Not here" } }; } };
    AssistantRows rows;
    auto& setup = rows.screen.services.chatSetup;
    setup.setProvider (ChatProvider::other);
    REQUIRE (setup.setAddress (server.getAddress()).isEmpty());
    rows.waitForModels();
    CHECK (rows.shows ("API Key")); // it may ask for one
    REQUIRE (rows.shows ("Model"));
    auto& modelRow = *rows.panel.findRow ("Model");
    CHECK (modelRow.getNote().contains ("127.0.0.1")); // it lists none
    CHECK (modelRow.getDescriptionText().contains ("Type its name"));

    auto& models = *phazite::test::findAll<juce::ComboBox> (*modelRow.getControl())[0];
    REQUIRE (models.isTextEditable());
    REQUIRE (models.isEnabled());
    auto& label = *phazite::test::findAll<juce::Label> (models)[0];
    label.showEditor();
    REQUIRE (label.getCurrentTextEditor() != nullptr);
    label.getCurrentTextEditor()->setText ("my-mod");

    // A list that comes meanwhile leaves it alone.
    setup.askForModels();
    rows.waitForModels();
    REQUIRE (label.getCurrentTextEditor() != nullptr);
    CHECK (label.getCurrentTextEditor()->getText() == "my-mod");
    label.getCurrentTextEditor()->setText ("my-model");
    rows.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (setup.getModel() == "my-model");
    CHECK (setup.isReady());
    CHECK (models.getText() == "my-model");
    CHECK (modelRow.getNote().isEmpty());
    CHECK (rows.panel.findRow ("What Leaves This Computer")->getDescriptionText().startsWith ("Nothing from Phazite"));
    phazite::test::checkPaints (rows.panel, "the AI Assistant's settings for another server");

    // A provider's list isn't one to type in.
    setup.setProvider (ChatProvider::claude);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (models.isTextEditable());
}

TEST_CASE ("The key's buttons are as wide as their names wherever there is room, however narrow the settings were before")
{
    phazite::test::ChatServer server { [] (const phazite::test::ChatServer::Request&)
                                       { return phazite::test::ChatServer::Answer { .status = 404 }; } };
    AssistantRows rows;
    auto& setup = rows.screen.services.chatSetup;
    setup.setProvider (phazite::ChatProvider::claude);
    phazite::test::dispatchPendingMessages();
    auto& key = rows.getControl<phazite::ui::ApiKeyControl> ("API Key");
    const auto checkWhole = [&key] (std::initializer_list<juce::Button*> buttons)
    {
        CHECK (key.getField().getWidth() > 0);
        auto left = key.getField().getRight();

        for (auto* button : buttons)
        {
            INFO (button->getButtonText());
            CHECK (button->getWidth() == dynamic_cast<juce::TextButton&> (*button).getBestWidthForHeight (button->getHeight()));
            CHECK (button->getX() > left);
            left = button->getRight();
        }

        CHECK (left <= key.getWidth());
    };
    checkWhole ({ &key.getSaveButton(), &key.getRemoveButton(), &key.getPageButton() });

    for (const auto width : { 60, 520, SettingsScreen::width })
    {
        INFO (width);
        rows.panel.setSize (width, SettingsScreen::height);
        phazite::test::dispatchPendingMessages();

        if (width > 60)
            checkWhole ({ &key.getSaveButton(), &key.getRemoveButton(), &key.getPageButton() });
    }

    // Without a page for its key, there is no button for it, nor room kept.
    rows.panel.setSize (520, SettingsScreen::height);
    const auto before = key.getField().getWidth();
    setup.setProvider (phazite::ChatProvider::other);
    REQUIRE (setup.setAddress (server.getAddress()).isEmpty());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (key.getPageButton().isVisible());
    CHECK (key.getField().getWidth() > before);
    checkWhole ({ &key.getSaveButton(), &key.getRemoveButton() });
}

TEST_CASE ("The settings ask a model's server for its models once their row is in view, and never as they open at something else")
{
    phazite::test::ChatServer server { [] (const phazite::test::ChatServer::Request&)
                                       { return phazite::test::makeOllamaModels ({ "qwen3:8b" }); } };
    phazite::test::AppScreen screen;
    auto& setup = screen.services.chatSetup;
    setup.setAddressForTests (phazite::ChatProvider::ollama, server.getAddress());
    setup.setProvider (phazite::ChatProvider::ollama);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&setup] { return setup.isReady(); }));
    const auto before = server.countRequests();

    SettingsPanel panel { screen.services.engineContext, screen.commands,          screen.keyboard,
                          screen.session.getContext(),   screen.services.settings, AssistantRows::makeActions (setup) };
    phazite::test::TestWindow window { panel, SettingsScreen::width, SettingsScreen::height };
    window.setVisible (true);
    phazite::test::dispatchPendingMessages();
    CHECK (setup.getModelsState() == phazite::ChatSetup::Models::listed);

    panel.showGroup (SettingsPanel::assistant);
    CHECK (setup.getModelsState() == phazite::ChatSetup::Models::asking);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&setup] { return setup.getModelsState() != phazite::ChatSetup::Models::asking; }));
    panel.showGroup (SettingsPanel::audio);
    panel.showGroup (SettingsPanel::assistant);
    phazite::test::dispatchPendingMessages();
    CHECK (server.countRequests() == before + 1);
}
