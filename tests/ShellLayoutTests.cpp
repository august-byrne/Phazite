// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window's layout (ui/shell/ShellLayout.h): its rules that need no window (PanelLayout.h, Panels.h: ViewPlaces), and a
// layout the settings kept opening as it was and kept again as the same text.
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "app/AppServices.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "player/engine/internal/EngineContext.h"
#include "services/Settings.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/ComputerKeyboard.h"
#include "ui/input/InputGate.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/input/KeyboardLayout.h"
#include "ui/shell/AppShell.h"
#include "ui/shell/PanelLayout.h"
#include "ui/shell/Panels.h"

#include <optional>
#include <vector>

using phazite::ui::LeftView;
using phazite::ui::Panel;
using phazite::ui::PanelLayout;
using phazite::ui::View;
using phazite::ui::ViewPlaces;

TEST_CASE ("The layouts show every panel but the one each leaves out, none maximized, the mix's lower panel shorter")
{
    PanelLayout layout;
    layout.hide (Panel::editor);
    layout.maximize (Panel::song);
    layout.editorShare = 0.7;

    layout.arrange (PanelLayout::Arrangement::beat);
    CHECK_FALSE (layout.getMaximized().has_value());
    CHECK (layout.isShown (Panel::left));
    CHECK (layout.isShown (Panel::song));
    CHECK (layout.isShown (Panel::editor));
    CHECK_FALSE (layout.isShown (Panel::inspector));
    CHECK (layout.editorShare == doctest::Approx (phazite::ui::Shell::editorShare));

    layout.arrange (PanelLayout::Arrangement::mix);
    CHECK_FALSE (layout.isShown (Panel::left));
    CHECK (layout.isShown (Panel::inspector));
    CHECK (layout.isShown (Panel::editor));
    CHECK (layout.editorShare == doctest::Approx (phazite::ui::Shell::mixEditorShare));

    layout.arrange (PanelLayout::Arrangement::full);
    for (const auto panel : { Panel::left, Panel::song, Panel::editor, Panel::inspector })
        CHECK (layout.takesRoom (panel));

    CHECK (layout.editorShare == doctest::Approx (phazite::ui::Shell::editorShare));

    // A panel in a window of its own stays there.
    layout.setDetached (Panel::inspector, true);
    layout.arrange (PanelLayout::Arrangement::mix);
    CHECK (layout.isDetached (Panel::inspector));
    CHECK_FALSE (layout.takesRoom (Panel::inspector));
}

TEST_CASE ("A divider's double-click puts its panel back at the size it starts at, the others as they were")
{
    PanelLayout layout;
    layout.leftWidth = 400;
    layout.inspectorWidth = 300;
    layout.editorShare = 0.7;

    layout.resetSize (Panel::left);
    CHECK (layout.leftWidth == phazite::ui::Shell::leftPanelWidth);
    CHECK (layout.inspectorWidth == 300);

    layout.resetSize (Panel::inspector);
    CHECK (layout.inspectorWidth == phazite::ui::Shell::inspectorWidth);
    CHECK (layout.editorShare == doctest::Approx (0.7));

    layout.resetSize (Panel::editor);
    CHECK (layout.editorShare == doctest::Approx (phazite::ui::Shell::editorShare));
    CHECK (layout.leftWidth == phazite::ui::Shell::leftPanelWidth);
}

TEST_CASE ("An activity bar icon shows its view in the left panel, or hides the panel showing it; in the panel's own window it shows it")
{
    PanelLayout layout;
    REQUIRE (layout.leftView == LeftView::browser);

    // The view that shows: the panel hides, still on it.
    layout.pickLeftView (LeftView::browser, false);
    CHECK_FALSE (layout.isShown (Panel::left));
    CHECK (layout.leftView == LeftView::browser);

    // Another, with the panel hidden: it shows, on that one.
    layout.pickLeftView (LeftView::versions, false);
    CHECK (layout.isShown (Panel::left));
    CHECK (layout.leftView == LeftView::versions);

    // Another, while it shows: the panel stays, on that one.
    layout.pickLeftView (LeftView::project, false);
    CHECK (layout.isShown (Panel::left));
    CHECK (layout.leftView == LeftView::project);

    // Behind a maximized panel, the one that shows: the panels come back, the left one on it.
    layout.maximize (Panel::song);
    layout.pickLeftView (LeftView::project, false);
    CHECK_FALSE (layout.getMaximized().has_value());
    CHECK (layout.takesRoom (Panel::left));

    // In a window of its own: it shows the view, whichever showed, never hidden.
    layout.setDetached (Panel::left, true);
    layout.pickLeftView (LeftView::project, true);
    CHECK (layout.leftView == LeftView::project);
    CHECK (layout.isShown (Panel::left));
    layout.pickLeftView (LeftView::browser, true);
    CHECK (layout.leftView == LeftView::browser);
}

TEST_CASE ("A row left without views gets its own back, as they start, from wherever they went; a row with views keeps them")
{
    ViewPlaces places;
    places.move (View::playlist, { Panel::editor, 0 });
    places.move (View::mixer, { Panel::editor, 0 });
    REQUIRE (places.isEmpty (Panel::song));

    CHECK_FALSE (places.bringViewsBack (Panel::editor)); // it has views: nothing moves
    CHECK (places.getViews ({ Panel::editor, 0 }).size() == 4);

    CHECK (places.bringViewsBack (Panel::song));
    CHECK (places.getViews ({ Panel::song, 0 }) == std::vector { View::playlist, View::mixer });
    CHECK (places.getViews ({ Panel::editor, 0 }) == std::vector { View::clipEditor, View::devices });
    CHECK (places == ViewPlaces());
}

namespace
{
// The window's content with the layout the settings kept as it opens, as the app makes it (AppScreen.h), with no project open.
struct SavedLayoutScreen
{
    SavedLayoutScreen (const juce::String& panelsText, const juce::String& placesText)
    {
        services.settings.set (phazite::Settings::panelLayout, panelsText);
        services.settings.set (phazite::Settings::viewPlaces, placesText);
        shell.emplace (services.engineContext, commands, shortcutKeys, keyboard, gate, context, services.settings, services.soundPacks,
                       services.pluginInstalls, services.library, *services.previewer, services.chatSetup);
        window.emplace (*shell, 1280, 800);
        phazite::test::dispatchPendingMessages();
    }

    ~SavedLayoutScreen()
    {
        window.reset();
        shell.reset();
        phazite::test::runTimersUntil ([this] { return ! services.library.isIndexing(); });
    }

    phazite::test::TemporaryFolder temp;
    phazite::AppServices services { phazite::test::getEngineContext(),
                                    { .settingsInMemory = true,
                                      .packsFolder = temp.folder.getChildFile ("Packs"),
                                      .presetsFolder = temp.folder.getChildFile ("Presets"),
                                      .generatedSoundsFolder = temp.folder.getChildFile ("Generated Sounds"),
                                      .modelsFolder = temp.folder.getChildFile ("Models"),
                                      .pluginInstalls = { .folder = temp.folder.getChildFile ("Plug-ins"),
                                                          .discard = phazite::PluginInstalls::deleteInstead },
                                      .sharingServer = {} } };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::InputGate gate;
    phazite::ui::KeyDispatcher shortcutKeys { commands, phazite::ui::getUsLayout(), &gate };
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::ComputerKeyboard keyboard { [] (const juce::MidiMessage&) {}, phazite::ui::getUsLayout(), &gate };
    std::optional<phazite::ui::AppShell> shell;
    std::optional<phazite::test::TestWindow> window;
};
} // namespace

TEST_CASE ("A layout the settings kept opens as it was, and is kept again as the same text")
{
    const juce::String panelsText ("shown=leftPanel,song,editor left=300 leftView=versions inspector=280 editor=0.300 upperSplit=0.600 "
                                   "lowerSplit=0.500");
    const juce::String placesText ("playlist|mixer;clipEditor,devices");
    SavedLayoutScreen screen (panelsText, placesText);
    auto& shell = *screen.shell;

    const auto& layout = shell.getPanelLayout();
    CHECK (layout.toText() == panelsText);
    CHECK (layout.leftView == LeftView::versions);
    CHECK (layout.leftWidth == 300);
    CHECK_FALSE (layout.isShown (Panel::inspector));
    CHECK (shell.getPanel (Panel::left).isVisible());
    CHECK (shell.getPanel (Panel::left).getWidth() == 300);
    CHECK_FALSE (shell.getPanel (Panel::inspector).isVisible());

    // The views where they were: the playlist and the mixer side by side, the upper row's left one taking 0.6 of its width.
    auto& upper = shell.getPanel (Panel::song);
    REQUIRE (upper.isVisible());
    const auto areas = phazite::test::findAll<phazite::ui::ViewArea> (upper);
    REQUIRE (areas.size() == 2);
    CHECK (areas[0]->holds (phazite::ui::View::playlist));
    CHECK (areas[1]->holds (phazite::ui::View::mixer));
    CHECK (areas[0]->getWidth() > areas[1]->getWidth());

    // Kept again as it was read, word for word.
    CHECK (screen.services.settings.get (phazite::Settings::panelLayout) == panelsText);
    CHECK (screen.services.settings.get (phazite::Settings::viewPlaces) == placesText);
}
