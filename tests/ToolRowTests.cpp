// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of a view's controls in its area's tab row (src/ui/components/ToolRow.h): laid out from the left, and where it is too
// narrow, the least needed of them go into its More menu, so that nothing drops off its edge.
#include "UiTestHelpers.h"
#include "ui/components/ToolRow.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/timeline/TimelineEditor.h"

#include <initializer_list>
#include <vector>

namespace
{
// A row of four buttons, 24 pixels each with 2 between them: the first needed most, the third least.
struct Row
{
    Row()
    {
        for (int i = 0; i < 4; ++i)
        {
            auto& button = buttons.emplace_back (std::make_unique<juce::TextButton> (juce::String (i)));
            row.add ({ .control = button.get(),
                       .getWidth = [] { return phazite::ui::ToolRowTint::button; },
                       .addToMenu = [i] (juce::PopupMenu& menu) { menu.addItem ("Button " + juce::String (i), [] {}); },
                       .priority = i == 0   ? 100
                                   : i == 2 ? 10
                                            : 50,
                       .gapBefore = phazite::ui::ToolRowTint::gap });
        }
    }

    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    phazite::ui::ToolRow row;
};
} // namespace

TEST_CASE ("A tool row lays its controls out from the left, and where it is too narrow the least needed go into its More menu")
{
    namespace ToolRowTint = phazite::ui::ToolRowTint;
    Row screen;
    auto& row = screen.row;
    const auto all = 4 * ToolRowTint::button + 3 * ToolRowTint::gap;
    CHECK (row.getIdealWidth() == all);

    // Room for all: each in the row, left to right, in the middle of its height, and no More button.
    row.setBounds (0, 0, all, 32);
    for (int i = 0; i < 4; ++i)
    {
        const auto& button = *screen.buttons[(size_t) i];
        CHECK (row.isInRow (button));
        CHECK (button.getX() == i * (ToolRowTint::button + ToolRowTint::gap));
        CHECK (button.getY() == (32 - ToolRowTint::button) / 2);
    }
    CHECK_FALSE (row.getMoreButton().isVisible());

    // A pixel too narrow: the least needed (the third) goes; the More button takes the room it left, so the rightmost of the
    // equals after it (the fourth) goes too, and the More button follows the second.
    row.setSize (all - 1, 32);
    CHECK (row.isInRow (*screen.buttons[0]));
    CHECK (row.isInRow (*screen.buttons[1]));
    CHECK_FALSE (row.isInRow (*screen.buttons[2]));
    CHECK_FALSE (row.isInRow (*screen.buttons[3]));
    CHECK (row.getMoreButton().isVisible());
    CHECK (row.getMoreButton().getX() == 2 * (ToolRowTint::button + ToolRowTint::gap));
    CHECK (row.getMoreButton().getRight() <= row.getWidth());

    // Once they all fit again, all are back in their places, and the More button goes.
    row.setSize (all, 32);
    for (int i = 0; i < 4; ++i)
    {
        CHECK (row.isInRow (*screen.buttons[(size_t) i]));
        CHECK (screen.buttons[(size_t) i]->getX() == i * (ToolRowTint::button + ToolRowTint::gap));
    }
    CHECK_FALSE (row.getMoreButton().isVisible());

    // Narrower: of the equals, the rightmost goes first; the one needed most stays to the end.
    row.setSize (2 * ToolRowTint::button + ToolRowTint::gap, 32);
    CHECK (row.isInRow (*screen.buttons[0]));
    CHECK_FALSE (row.isInRow (*screen.buttons[1]));
    CHECK_FALSE (row.isInRow (*screen.buttons[3]));
    CHECK (row.getMoreButton().getRight() <= row.getWidth());

    // Nothing ever lies past the row's edge.
    for (const auto width : { 0, 10, 30, 60, all })
    {
        row.setSize (width, 32);
        for (const auto* child : row.getChildren())
            if (child->isVisible())
                CHECK (child->getRight() <= width);
    }

    // An owner's own items in the More menu (the piano roll's notes): the button always shows, even with room for the rest.
    row.setMoreItems ([] (juce::PopupMenu& menu) { menu.addItem ("Owner's", [] {}); }, "More");
    CHECK (row.getIdealWidth() == all + ToolRowTint::gap + ToolRowTint::button);
    row.setSize (row.getIdealWidth(), 32);
    CHECK (row.getMoreButton().isVisible());
    for (const auto& button : screen.buttons)
        CHECK (row.isInRow (*button));
}

TEST_CASE ("A tool row leaves out what isn't wanted, as a tool an editor can't use")
{
    Row screen;
    auto wanted = true;
    juce::TextButton extra ("Extra");
    screen.row.add ({ .control = &extra,
                      .getWidth = [] { return phazite::ui::ToolRowTint::button; },
                      .gapBefore = phazite::ui::ToolRowTint::gap,
                      .isWanted = [&wanted] { return wanted; } });
    screen.row.setBounds (0, 0, 400, 32);
    CHECK (screen.row.isInRow (extra));

    wanted = false;
    screen.row.update();
    CHECK_FALSE (extra.isVisible());
    CHECK_FALSE (screen.row.isInRow (extra));
    CHECK_FALSE (screen.row.getMoreButton().isVisible()); // not left out for room: nothing for the More menu
}

TEST_CASE ("A tool row narrows what can narrow before anything leaves it, gives the room left back, and lets the modes and views go last")
{
    // A device's header in the Devices view's tab row (DeviceEditorBase::moveHeaderToRow()): its modes (60, their list 30,
    // narrowing last), its views' tabs (80, their list 40), a value's strip (70, its least 40) and a switch (40) that can go
    // into the More menu, the switch needed least. The modes and the views go into the menu only once nothing else can give.
    namespace ToolRowTint = phazite::ui::ToolRowTint;
    constexpr auto gap = ToolRowTint::gap, more = ToolRowTint::gap + ToolRowTint::button;
    juce::TextButton modes ("Modes"), views ("Views"), strip ("Strip"), toggle ("Switch");
    phazite::ui::ToolRow row;
    const auto inMenu = [] (juce::Button& made) { return [&made] (juce::PopupMenu& menu) { menu.addItem (made.getButtonText(), [] {}); }; };

    row.add ({ .control = &modes,
               .getWidth = [] { return 60; },
               .addToMenu = inMenu (modes),
               .priority = 3,
               .getLeastWidth = [] { return 30; },
               .narrows = phazite::ui::ToolRow::narrowsLast,
               .narrowsWhole = true,
               .leavesLast = true });
    row.add ({ .control = &views,
               .getWidth = [] { return 80; },
               .addToMenu = inMenu (views),
               .priority = 2,
               .gapBefore = gap,
               .getLeastWidth = [] { return 40; },
               .narrowsWhole = true,
               .leavesLast = true });
    row.add ({ .control = &strip,
               .getWidth = [] { return 70; },
               .addToMenu = inMenu (strip),
               .priority = 1,
               .gapBefore = gap,
               .getLeastWidth = [] { return 40; },
               .narrows = phazite::ui::ToolRow::narrowsNext });
    row.add ({ .control = &toggle, .getWidth = [] { return 40; }, .addToMenu = inMenu (toggle), .priority = 0, .gapBefore = gap });
    const auto all = 60 + 80 + 70 + 40 + 3 * gap;
    REQUIRE (row.getIdealWidth() == all);

    // All whole.
    row.setBounds (0, 0, all, 32);
    CHECK (modes.getWidth() == 60);
    CHECK (views.getWidth() == 80);
    CHECK (strip.getWidth() == 70);
    CHECK (row.isInRow (toggle));

    // A pixel short: the views become their list, which takes no more than its own width back.
    row.setSize (all - 1, 32);
    CHECK (views.getWidth() == 40);
    CHECK (strip.getWidth() == 70);
    CHECK (row.isInRow (toggle));
    CHECK_FALSE (row.getMoreButton().isVisible());

    // Shorter: the strip narrows next, and takes back what the row has left, up to its own width.
    row.setSize (all - 41, 32);
    CHECK (views.getWidth() == 40);
    CHECK (strip.getWidth() == 69);
    CHECK (row.isInRow (toggle));

    // Shorter than all narrowed: the switch goes into the More menu, and the strip takes back the room it left.
    const auto narrowed = 60 + 40 + 40 + 40 + 3 * gap;
    row.setSize (narrowed - 1, 32);
    CHECK_FALSE (row.isInRow (toggle));
    CHECK (row.isInMoreMenu (toggle));
    CHECK (row.getMoreButton().isVisible());
    CHECK (strip.getWidth() == narrowed - 1 - (60 + 40 + 2 * gap + more));
    CHECK (row.getMoreMenu().getNumItems() == 1);

    // Then the strip; what it leaves gives the views their tabs back whole.
    row.setSize (60 + 40 + 40 + 2 * gap + more - 1, 32);
    CHECK_FALSE (row.isInRow (strip));
    CHECK (views.getWidth() == 80);
    CHECK (row.getMoreMenu().getNumItems() == 2);

    // Only then the modes become their list; a part of their tabs' width, or the views', is no use, and goes to neither.
    const auto leftOnly = 60 + gap + 40 + more;
    row.setSize (leftOnly - 1, 32);
    CHECK (modes.getWidth() == 30);
    CHECK (views.getWidth() == 40);
    CHECK (row.isInRow (views));

    // Where even the lists can't be whole: the views go into the menu, and the modes take their tabs back.
    row.setSize (30 + gap + 40 + more - 1, 32);
    CHECK_FALSE (row.isInRow (views));
    CHECK (row.isInMoreMenu (views));
    CHECK (modes.getWidth() == 60);
    CHECK (row.getMoreMenu().getNumItems() == 3);

    // And then the modes: the More button alone offers everything.
    row.setSize (30 + more - 1, 32);
    CHECK_FALSE (row.isInRow (modes));
    CHECK (row.getMoreButton().isVisible());
    CHECK (row.getMoreMenu().getNumItems() == 4);

    // Whatever the width, each control is whole in the row, at least as wide as its least, or in the More menu; nothing lies
    // past the row's edge.
    for (auto width = 0; width <= all + 10; ++width)
    {
        INFO (width);
        row.setSize (width, 32);

        for (auto* control : std::initializer_list<juce::Component*> { &modes, &views, &strip, &toggle })
        {
            const auto least = control == &modes ? 30 : 40; // the lists, the strip at its least, the switch
            CHECK (row.isInRow (*control) != row.isInMoreMenu (*control));

            if (row.isInRow (*control))
            {
                CHECK_FALSE (row.isCutShort (*control));
                CHECK (control->getWidth() >= least);
                CHECK (control->getX() >= 0);
                CHECK (control->getRight() <= width);
            }
        }

        for (const auto* child : row.getChildren())
            if (child->isVisible())
                CHECK (child->getRight() <= width);
    }
}

TEST_CASE ("A tool row gives what it has spare to the one that fills, and says when its ideal width changes")
{
    namespace ToolRowTint = phazite::ui::ToolRowTint;
    juce::Label name;
    juce::TextButton toggle ("Switch");
    auto toggleWidth = ToolRowTint::button;
    auto toggleWanted = true;
    phazite::ui::ToolRow row;
    row.add ({ .control = &name, .getWidth = [] { return 48; }, .fills = true });
    row.add ({ .control = &toggle,
               .getWidth = [&toggleWidth] { return toggleWidth; },
               .addToMenu = [] (juce::PopupMenu& menu) { menu.addItem ("Switch", [] {}); },
               .gapBefore = ToolRowTint::gap,
               .isWanted = [&toggleWanted] { return toggleWanted; } });

    auto told = 0;
    row.onIdealWidthChanged = [&told] { ++told; };
    row.setBounds (0, 0, 200, 32);
    CHECK (told == 0); // laid out the first time: nothing changed
    CHECK (row.getIdealWidth() == 48 + ToolRowTint::gap + ToolRowTint::button);
    CHECK (name.getWidth() == 200 - ToolRowTint::gap - ToolRowTint::button);
    CHECK (toggle.getRight() == 200);

    // A control wider (a mode's other switch): told once; laid out again as it is, not told again.
    toggleWidth = 40;
    row.update();
    CHECK (told == 1);
    CHECK (name.getWidth() == 200 - ToolRowTint::gap - 40);
    row.update();
    CHECK (told == 1);

    // A control no longer wanted: told again, and the name takes all.
    toggleWanted = false;
    row.update();
    CHECK (told == 2);
    CHECK (name.getWidth() == 200);
}

TEST_CASE ("A row's menu button is as wide as what it says: the grid's size, \"auto\" while the grid adapts, and its arrow")
{
    // Its texts laid out as it paints them (RowMenuButton::paintButton()): each must keep all of its letters, as a text drawn in
    // less room than it measures loses its last ones (the README's picture showed "2 bars aut", 2026-11-13).
    namespace ui = phazite::ui;
    const auto bodyFont = juce::Font (juce::FontOptions (ui::TextSize::body));
    const auto smallFont = juce::Font (juce::FontOptions (ui::TextSize::small));
    const auto lettersShown = [] (const juce::Font& font, const juce::String& text, float width)
    {
        juce::GlyphArrangement glyphs;
        glyphs.addCurtailedLineOfText (font, text, 0.0f, 0.0f, width, false);
        return glyphs.getNumGlyphs();
    };

    for (const auto& size : { "1/16 beat", "1/4 beat", "Beat", "Bar", "2 bars", "1/8 beat triplet" })
    {
        CAPTURE (size);

        for (const auto adaptive : { false, true })
        {
            ui::RowMenuButton button { "Grid" };
            button.setText (size, adaptive ? "auto" : "");
            const auto room = (float) button.getIdealWidth() - 2.0f * (float) ui::Space::s - ui::RowMenuButtonTint::arrowSize
                              - (float) ui::RowMenuButtonTint::arrowGap;
            const auto sizeWidth = juce::GlyphArrangement::getStringWidth (bodyFont, size) + 1.0f;
            CHECK (lettersShown (bodyFont, size, sizeWidth) == lettersShown (bodyFont, size, 1.0e6f));

            if (adaptive)
                CHECK (lettersShown (smallFont, "auto", room - sizeWidth - (float) ui::Space::xs)
                       == lettersShown (smallFont, "auto", 1.0e6f));
            else
                CHECK (room >= sizeWidth);
        }
    }
}
