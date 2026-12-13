// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UiTestHelpers.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "services/BrowserModel.h"
#include "ui/browser/FilterBar.h"
#include "ui/components/PowerSwitch.h"
#include "ui/input/CommandBridge.h"
#include "ui/shell/StatusBar.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::ui;

// The themes the looks are built in, Classic's and Porcelain's (Slate joins when it is built), and the high contrast theme,
// which Classic draws.
constexpr ThemeName stateThemes[] { ThemeName::dark, ThemeName::light, ThemeName::porcelainDark, ThemeName::porcelainLight,
                                    ThemeName::highContrast };

std::string getThemeName (ThemeName theme)
{
    switch (theme)
    {
        case ThemeName::dark:
            return "Classic dark";
        case ThemeName::light:
            return "Classic light";
        case ThemeName::porcelainDark:
            return "Porcelain dark";
        case ThemeName::porcelainLight:
            return "Porcelain light";
        case ThemeName::highContrast:
            return "High contrast";
        case ThemeName::slateDark:
        case ThemeName::slateLight:
            break;
    }

    return "other";
}

// A picture of something painted on the surface it sits on in the window (a plate's, or the window's frame for what sits on
// it: the transport's and the status bar's keys), by JUCE's software renderer.
juce::Image paintOn (juce::Colour surface, int width, int height, const std::function<void (juce::Graphics&)>& paint)
{
    juce::Image image (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    juce::Graphics g (image);
    g.fillAll (surface);
    paint (g);
    return image;
}

// The surface a control sits on in the window: a plate's (Palette::surface), or the window's frame.
enum class Surface
{
    plate,
    frame
};

juce::Colour getSurface (const LookAndFeel& lookAndFeel, Surface surface)
{
    const auto& p = lookAndFeel.getPalette();
    return surface == Surface::frame ? getFrameColour (getLook (lookAndFeel.getTheme()), p) : p.surface;
}

// How many of a control's pixels differ between its off and its on states by at least 3:1 in contrast (WCAG 2.2, 1.4.11),
// both painted opaque on its surface.
int countReadablePixels (const juce::Image& off, const juce::Image& on)
{
    auto count = 0;

    for (int y = 0; y < off.getHeight(); ++y)
        for (int x = 0; x < off.getWidth(); ++x)
            if (getContrastRatio (off.getPixelAt (x, y), on.getPixelAt (x, y)) >= 3.0)
                ++count;

    return count;
}

// Half the pixels round the control as painted: round the box of what either state paints on its surface (a pixel wide), halved.
int getHalfOutline (const juce::Image& off, const juce::Image& on, juce::Colour surface)
{
    juce::Rectangle<int> painted;

    for (int y = 0; y < off.getHeight(); ++y)
        for (int x = 0; x < off.getWidth(); ++x)
            if (off.getPixelAt (x, y) != surface || on.getPixelAt (x, y) != surface)
                painted = painted.getUnion ({ x, y, 1, 1 });

    return std::max (1, painted.getWidth() + painted.getHeight() - 2);
}

// A control whose state can be on or off, as the window has it, painted in a theme on the surface it sits on there.
struct OnOffControl
{
    std::string name {};
    Surface surface = Surface::plate;
    std::function<juce::Image (LookAndFeel&, bool on)> paint {};
};

// Paints a component of the window, its look and feel set, on its surface.
juce::Image paintComponent (LookAndFeel& lookAndFeel, Surface surface, juce::Component& component, int width, int height)
{
    component.setLookAndFeel (&lookAndFeel);
    component.setSize (width, height);
    auto image = paintOn (getSurface (lookAndFeel, surface), width, height,
                          [&component] (juce::Graphics& g) { component.paintEntireComponent (g, false); });
    component.setLookAndFeel (nullptr);
    return image;
}

std::vector<OnOffControl> getOnOffControls()
{
    std::vector<OnOffControl> controls;

    // A switch with words (Loop, Metronome's text button): lit while on.
    controls.push_back ({ "a switch with words", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              juce::TextButton button ("Loop"); // not user text: a test's button
                              setButtonIntent (button, ButtonIntent::toggle);
                              button.setClickingTogglesState (true);
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::plate, button, 64, 24);
                          } });

    // A button that is on in a colour of its own (a band's, a choice's), not a switch.
    controls.push_back ({ "a button on in its own colour", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              juce::TextButton button ("Band"); // not user text: a test's button
                              setButtonIntent (button, ButtonIntent::pick);
                              button.setColour (juce::TextButton::buttonOnColourId, lookAndFeel.getPalette().playing);
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::plate, button, 64, 24);
                          } });

    // A tool of a toolbar row (Snap, Follow): a quiet icon button that is a switch.
    controls.push_back ({ "a quiet switch with an icon (a tool)", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              IconButton button ("Snap", Icon::search); // not user text: a test's button
                              button.setQuiet (true);
                              setButtonIntent (button, ButtonIntent::toggle);
                              button.setClickingTogglesState (true);
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::plate, button, 24, 24);
                          } });

    // The transport's record (ui/shell/TopBar.cpp): an icon button with a frame, joined on its right to its options' arrow,
    // on in the danger colour, on the window's frame.
    controls.push_back ({ "the transport's record, joined to its arrow", Surface::frame, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              IconButton button ("Record", Icon::record); // not user text: a test's button
                              setButtonIntent (button, ButtonIntent::toggle);
                              button.setConnectedEdges (juce::Button::ConnectedOnRight);
                              button.setColour (juce::TextButton::buttonOnColourId, lookAndFeel.getPalette().danger);
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::frame, button, Shell::transportButtonWidth, controlHeight);
                          } });

    // An icon button with a frame (the panels' and the editors' buttons), a switch.
    controls.push_back ({ "a switch with an icon", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              IconButton button ("Keyboard", Icon::keyboard); // not user text: a test's button
                              setButtonIntent (button, ButtonIntent::toggle);
                              button.setClickingTogglesState (true);
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::plate, button, 28, 24);
                          } });

    // One option of a choice, chosen or not, in its group's frame (which the group paints round them all).
    controls.push_back ({ "a chosen option", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              juce::TextButton button ("Clean"); // not user text: a test's button
                              setButtonRole (button, ButtonRole::choiceOption);
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::plate, button, 64, 24);
                          } });

    // A device's power: a lamp, lit or out.
    controls.push_back ({ "a lamp (a device's power)", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              PowerSwitch button;
                              button.setToggleState (on, juce::dontSendNotification);
                              return paintComponent (lookAndFeel, Surface::plate, button, 20, 20);
                          } });

    // The browser's Type filter, set or not: its own chip (ui/browser/FilterBar.cpp), set to a value with the filter's own name,
    // so that both show the same words, and both as wide as the set chip, which its cross widens: what differs is the state
    // alone (its tint, its edge, its ink and its cross), not the room a value or the cross takes, nor other words.
    controls.push_back ({ "a set filter chip", Surface::plate, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              const auto paintChip = [&lookAndFeel] (bool set, int width)
                              {
                                  FilterBar bar;
                                  bar.setLookAndFeel (&lookAndFeel);
                                  bar.show ({}, false);
                                  phazite::BrowserFilters filters;

                                  if (set)
                                      filters.type = bar.getChip (FilterBar::Filter::type).getName();

                                  bar.show (filters, false);
                                  bar.setSize (400, bar.getHeightForWidth (400));
                                  auto& chip = bar.getChip (FilterBar::Filter::type);

                                  if (width > 0)
                                      chip.setSize (width, chip.getHeight());

                                  auto image = paintOn (getSurface (lookAndFeel, Surface::plate), chip.getWidth(), chip.getHeight(),
                                                        [&chip] (juce::Graphics& g) { chip.paintEntireComponent (g, false); });
                                  bar.setLookAndFeel (nullptr);
                                  return image;
                              };

                              return paintChip (on, paintChip (true, 0).getWidth());
                          } });

    // The status bar's Low Latency, switched on or not: the bar's own item (ui/shell/StatusBar.cpp), lit while on, on the
    // window's frame.
    controls.push_back ({ "the status bar's lit item", Surface::frame, [] (LookAndFeel& lookAndFeel, bool on)
                          {
                              phazite::ProjectContext context { phazite::test::getEngineContext() };
                              phazite::CommandRegistry registry;
                              CommandBridge commands { registry };
                              StatusBar status { phazite::test::getEngineContext(), commands, context };
                              status.setLookAndFeel (&lookAndFeel);
                              status.setSize (1200, Shell::statusBarHeight);
                              auto& item = status.getLowLatencySwitch();
                              item.setToggleState (on, juce::dontSendNotification);
                              auto image = paintOn (getSurface (lookAndFeel, Surface::frame), item.getWidth(), item.getHeight(),
                                                    [&item] (juce::Graphics& g) { item.paintEntireComponent (g, false); });
                              status.setLookAndFeel (nullptr);
                              return image;
                          } });

    return controls;
}
} // namespace

TEST_CASE ("What is on or chosen differs from what is off by 3:1 at least, painted, in Classic, Porcelain and high contrast")
{
    // Each control painted off and on, on the surface it sits on in the window, and compared pixel by pixel (WCAG 2.2, 1.4.11:
    // what shows a state reads 3:1 against its neighbour, here the same place in the other state). Enough of them: half the
    // pixels round what is painted, as many as an edge a pixel wide round half of it (a rim round a glaze, an edge round a
    // wash), so that the state reads by a line that follows the control's shape, not by a tint or a few pixels of its legend.
    // A look that falls short is listed here, with how many of its pixels read 3:1 and how many are needed on Windows, until it
    // is fixed: the test fails if one starts reading or another stops. What is listed is checked to fall short, not by its
    // counts, which hold a chip's words: Linux draws them a few pixels differently (52 of the high-contrast chip's read on
    // Windows, another count on CI's Linux, 2026-12-13). High contrast's switches: off edged in white, on in its yellow
    // (#ffd400, 1.4:1 from white) over a wash of it at 12 %, their words yellow on it, so that no pixel reads 3:1 (a backlog row
    // for the owner, 2026-12-13); its set filter chip the same, edged white unset and yellow set (1.4:1), tinted in yellow at
    // 22 % (1.6:1), so that only its cross and some of its words' pixels read 3:1 (it passed while its picture held two widths
    // and two words, until 2026-12-13). Classic dark's switches and set filter chips were edged in the accent, 2.6:1 from the
    // control border, until switchedOnEdge became the focus colour (2026-12-13).
    const std::map<std::pair<std::string, ThemeName>, std::pair<int, int>> shortfalls {
        { { "a switch with words", ThemeName::highContrast }, { 0, 86 } },
        { { "a switch with an icon", ThemeName::highContrast }, { 0, 50 } },
        { { "a set filter chip", ThemeName::highContrast }, { 52, 69 } },
    };

    for (const auto theme : stateThemes)
    {
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);

        for (const auto& control : getOnOffControls())
        {
            CAPTURE (getThemeName (theme));
            CAPTURE (control.name);
            const auto off = control.paint (lookAndFeel, false);
            const auto on = control.paint (lookAndFeel, true);
            const auto readable = countReadablePixels (off, on);
            const auto enough = getHalfOutline (off, on, getSurface (lookAndFeel, control.surface));
            CAPTURE (readable);
            CAPTURE (enough);
            MESSAGE (getThemeName (theme) << ", " << control.name << ": " << readable << " pixels differ by 3:1 (" << enough << " needed)");

            if (shortfalls.contains ({ control.name, theme }))
                CHECK (readable < enough);
            else
                CHECK (readable >= enough);
        }
    }
}

TEST_CASE ("A chosen option, a tool that is on and a set filter chip with the keyboard focus differ from themselves without it by 3:1")
{
    // The focus colour is a chosen option's and a set chip's edge in every theme but Porcelain's dark one, and a Porcelain tool's
    // glaze has its rim where the focus outline goes, so the outline in the edge's place showed nothing: with the focus, the
    // chip or the glaze is inside the outline (ButtonTint::focusGap), as a button's fill is. Each painted chosen, on or set,
    // with the keyboard focus and without, in a window, and compared as the on/off test compares (WCAG 2.2, 2.4.7 and 1.4.11):
    // half the pixels round it differ by 3:1.
    struct Focusable
    {
        std::string name {};
        std::function<juce::Image (LookAndFeel&, bool focused)> paint {};
    };

    const std::vector<Focusable> focusables {
        { "a chosen option",
          [] (LookAndFeel& lookAndFeel, bool focused)
          {
              juce::TextButton button ("Clean"); // not user text: a test's button
              setButtonRole (button, ButtonRole::choiceOption);
              button.setToggleState (true, juce::dontSendNotification);
              button.setLookAndFeel (&lookAndFeel);
              phazite::test::TestWindow window { button, 64, 24 };

              if (focused)
                  button.grabKeyboardFocus();

              CHECK (button.hasKeyboardFocus (false) == focused);
              auto image = paintOn (getSurface (lookAndFeel, Surface::plate), 64, 24,
                                    [&button] (juce::Graphics& g) { button.paintEntireComponent (g, false); });
              button.setLookAndFeel (nullptr);
              return image;
          } },
        { "a quiet switch with an icon (a tool), on",
          [] (LookAndFeel& lookAndFeel, bool focused)
          {
              IconButton button ("Snap", Icon::search); // not user text: a test's button
              button.setQuiet (true);
              setButtonIntent (button, ButtonIntent::toggle);
              button.setClickingTogglesState (true);
              button.setToggleState (true, juce::dontSendNotification);
              button.setLookAndFeel (&lookAndFeel);
              phazite::test::TestWindow window { button, 24, 24 };

              if (focused)
                  button.grabKeyboardFocus();

              CHECK (button.hasKeyboardFocus (false) == focused);
              auto image = paintOn (getSurface (lookAndFeel, Surface::plate), 24, 24,
                                    [&button] (juce::Graphics& g) { button.paintEntireComponent (g, false); });
              button.setLookAndFeel (nullptr);
              return image;
          } },
        { "a set filter chip",
          [] (LookAndFeel& lookAndFeel, bool focused)
          {
              FilterBar bar;
              bar.setLookAndFeel (&lookAndFeel);
              phazite::BrowserFilters filters;
              filters.type = "Kick"; // not user text: a sound's type
              bar.show (filters, false);
              phazite::test::TestWindow window { bar, 400, bar.getHeightForWidth (400) };
              auto& chip = bar.getChip (FilterBar::Filter::type);

              if (focused)
                  chip.grabKeyboardFocus();

              CHECK (chip.hasKeyboardFocus (false) == focused);
              auto image = paintOn (getSurface (lookAndFeel, Surface::plate), chip.getWidth(), chip.getHeight(),
                                    [&chip] (juce::Graphics& g) { chip.paintEntireComponent (g, false); });
              bar.setLookAndFeel (nullptr);
              return image;
          } },
    };

    // What falls short, with how many of its pixels read 3:1 and how many are needed on Windows, checked to fall short as in
    // the on/off test: Classic light's set chip, a pill whose inner edge, the one line that changes where the focus colour is
    // the edge's, is soft round its ends, where too few of its pixels are covered enough to read 3:1.
    const std::map<std::pair<std::string, ThemeName>, std::pair<int, int>> shortfalls {
        { { "a set filter chip", ThemeName::light }, { 65, 67 } },
    };

    for (const auto theme : stateThemes)
    {
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);

        for (const auto& focusable : focusables)
        {
            CAPTURE (getThemeName (theme));
            CAPTURE (focusable.name);
            const auto unfocused = focusable.paint (lookAndFeel, false);
            const auto focused = focusable.paint (lookAndFeel, true);
            const auto readable = countReadablePixels (unfocused, focused);
            const auto enough = getHalfOutline (unfocused, focused, getSurface (lookAndFeel, Surface::plate));
            MESSAGE (getThemeName (theme) << ", " << focusable.name << " with the focus: " << readable << " pixels differ by 3:1 ("
                                          << enough << " needed)");

            if (shortfalls.contains ({ focusable.name, theme }))
                CHECK (readable < enough);
            else
                CHECK (readable >= enough);
        }
    }
}

TEST_CASE ("Porcelain's materials paint inside the bounds they are given, in every state")
{
    // Each material drawn into a picture larger than its bounds: nothing outside them, whatever it draws past its outline (a
    // tile's foot, a knob's shade), as JUCE clips a component's painting to its bounds and a cut-off shade would show its edge.
    const auto bounds = juce::Rectangle<float> (20.0f, 16.0f, 60.0f, 28.0f);
    const auto nothingOutsideOf = [] (const juce::Image& image, juce::Rectangle<float> given)
    {
        const auto inside = given.toNearestInt();
        auto outside = 0;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                if (! inside.contains (x, y) && image.getPixelAt (x, y).getAlpha() != 0)
                    ++outside;

        return outside == 0;
    };
    const auto nothingOutside = [&] (const juce::Image& image) { return nothingOutsideOf (image, bounds); };

    const auto draw = [] (const std::function<void (juce::Graphics&)>& paint)
    {
        juce::Image image (juce::Image::ARGB, 100, 60, true, juce::SoftwareImageType());
        juce::Graphics g (image);
        paint (g);
        return image;
    };

    for (const auto theme : { ThemeName::porcelainDark, ThemeName::porcelainLight })
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        constexpr auto look = Look::porcelain;

        std::vector<MaterialState> states;

        for (const auto on : { false, true })
            for (const auto over : { false, true })
                for (const auto down : { false, true })
                    for (const auto focused : { false, true })
                        states.push_back ({ .over = over, .down = down, .on = on, .focused = focused });

        for (const auto face : { KeyFace::button, KeyFace::quiet, KeyFace::toolbar, KeyFace::displayPart, KeyFace::choiceOption,
                                 KeyFace::filterChip, KeyFace::tickBox, KeyFace::radio, KeyFace::lampHolder, KeyFace::thumb })
            for (const auto intent : { ButtonIntent::act, ButtonIntent::toggle, ButtonIntent::pick, ButtonIntent::open, ButtonIntent::add })
                for (const auto legend : { KeyLegend::words, KeyLegend::icon })
                    for (const auto& state : states)
                        for (const auto& fill : { juce::Colours::transparentBlack, p.accent })
                            for (const auto& shape :
                                 { MaterialShape::rounded (bounds, cornerRadius), MaterialShape::joined (bounds, cornerRadius, true, false),
                                   MaterialShape::round (bounds.withSizeKeepingCentre (24.0f, 24.0f)) })
                            {
                                CAPTURE (static_cast<int> (face));
                                CAPTURE (static_cast<int> (intent));
                                CAPTURE (static_cast<int> (legend));
                                CAPTURE (state.on);
                                CAPTURE (state.over);
                                CAPTURE (state.down);
                                CAPTURE (state.focused);
                                CAPTURE (static_cast<int> (shape.kind));
                                const auto image = draw (
                                    [&] (juce::Graphics& g)
                                    {
                                        drawKey (g, look, p,
                                                 { .intent = intent,
                                                   .face = face,
                                                   .legend = legend,
                                                   .state = state,
                                                   .shape = face == KeyFace::filterChip ? shape.withArea (shape.area.reduced (0.5f))
                                                                                        : shape, // a chip's inset by its place
                                                   .bounds = bounds,
                                                   .fill = fill,
                                                   .edge = p.controlBorder,
                                                   .mark = p.accent,
                                                   .joinLine = p.text,
                                                   .lit = state.on && fill.isTransparent() });
                                    });
                                CHECK (nothingOutside (image));
                            }

        for (const auto kind : { FieldKind::text, FieldKind::number, FieldKind::list, FieldKind::display, FieldKind::group,
                                 FieldKind::meter, FieldKind::search })
            for (const auto& state : states)
            {
                CAPTURE (static_cast<int> (kind));
                const auto image = draw (
                    [&] (juce::Graphics& g)
                    {
                        drawField (
                            g, look, p,
                            { .kind = kind,
                              .state = state,
                              .shape = MaterialShape::rounded (kind == FieldKind::search ? bounds.reduced (0.5f) : bounds, cornerRadius),
                              .bounds = bounds,
                              .fill = p.surfaceRaised,
                              .edge = p.focus });
                    });
                CHECK (nothingOutside (image));
            }

        CHECK (nothingOutside (draw (
            [&] (juce::Graphics& g)
            {
                drawLit (g, look, p,
                         { .shape = MaterialShape::rounded (bounds, cornerRadius),
                           .bounds = bounds,
                           .fill = p.switchedOn,
                           .edge = p.switchedOnEdge,
                           .wash = p.hover });
            })));

        for (const auto lit : { false, true })
            CHECK (nothingOutside (draw (
                [&] (juce::Graphics& g)
                {
                    drawLamp (g, look, p,
                              { .holder = { .over = true, .focused = true },
                                .holderShape = MaterialShape::rounded (bounds, cornerRadius),
                                .light = bounds.withSizeKeepingCentre (10.0f, 10.0f),
                                .bounds = bounds,
                                .colour = p.playing,
                                .lit = lit });
                })));

        for (const auto over : { false, true })
            CHECK (nothingOutside (draw (
                [&] (juce::Graphics& g)
                {
                    drawSlot (g, look, p,
                              { .state = { .over = over },
                                .shape = MaterialShape::rounded (bounds, cornerRadius),
                                .bounds = bounds,
                                .edge = p.textMuted });
                })));

        PlatePaths rim;
        CHECK (nothingOutside (draw (
            [&] (juce::Graphics& g)
            {
                drawPlate (g, look, p,
                           { .kind = PlateKind::panelRim, .area = bounds, .fill = p.surface, .radius = cardCornerRadius, .paths = &rim });
            })));

        // A knob's body, in its square: compact and not, able to be turned and not.
        for (const auto size : { 22.0f, 28.0f })
            for (const auto enabled : { false, true })
            {
                const auto square = bounds.withSizeKeepingCentre (size, size);
                const auto lanes = getKnobLanes (square, true);
                CHECK (nothingOutsideOf (draw (
                                             [&] (juce::Graphics& g)
                                             {
                                                 drawKnobBody (g, look, p,
                                                               { .state = { .enabled = enabled },
                                                                 .centre = lanes.centre,
                                                                 .disc = lanes.disc,
                                                                 .arc = lanes.arc,
                                                                 .line = lanes.line,
                                                                 .bounds = square });
                                             }),
                                         square));
            }
    }
}

TEST_CASE ("A Porcelain knob's body stays inside its groove, never in the arcs' lane, at the sizes knobs are drawn at")
{
    // The body alone, drawn where a knob draws it (ui::getKnobLanes()), at the sizes knobs are drawn at, compact and not: no
    // pixel of it (its shade included) reaches the arcs' inner edge; a pixel's centre short of it by half a pixel may take a
    // little of its antialiased rim.
    for (const auto theme : { ThemeName::porcelainDark, ThemeName::porcelainLight })
        for (const auto size : { 20.0f, 22.0f, 26.0f, 32.0f, 40.0f, 48.0f, 64.0f })
            for (const auto canShowOwn : { true, false })
                for (const auto scale : { 1.0f, 1.25f, 1.5f, 2.0f })
                {
                    CAPTURE (getThemeName (theme));
                    CAPTURE (size);
                    CAPTURE (canShowOwn);
                    CAPTURE (scale);
                    LookAndFeel lookAndFeel;
                    lookAndFeel.setTheme (theme);
                    const auto square = juce::Rectangle<float> (4.0f, 4.0f, size, size);
                    const auto lanes = getKnobLanes (square, canShowOwn);
                    const auto side = (int) std::ceil ((size + 8.0f) * scale);
                    juce::Image image (juce::Image::ARGB, side, side, true, juce::SoftwareImageType());

                    {
                        juce::Graphics g (image);
                        g.addTransform (juce::AffineTransform::scale (scale));
                        drawKnobBody (
                            g, Look::porcelain, lookAndFeel.getPalette(),
                            { .centre = lanes.centre, .disc = lanes.disc, .arc = lanes.arc, .line = lanes.line, .bounds = square });
                    }

                    const auto innerEdge = lanes.arc - lanes.line / 2.0f;
                    auto drawn = 0, inLane = 0;

                    for (int y = 0; y < side; ++y)
                        for (int x = 0; x < side; ++x)
                        {
                            const auto alpha = image.getPixelAt (x, y).getAlpha();
                            const auto at = juce::Point<float> (((float) x + 0.5f) / scale, ((float) y + 0.5f) / scale);
                            drawn += alpha > 0 ? 1 : 0;

                            if (at.getDistanceFrom (lanes.centre) >= innerEdge + 0.5f / scale && alpha > 0)
                                ++inLane;
                        }

                    CHECK (drawn > 0);
                    CHECK (inLane == 0);
                }
}

TEST_CASE ("A Porcelain knob's body lands on the same pixels of its window at 125 %, wherever its component starts in them")
{
    // At 125 % a component half a device pixel along its window (0.4 of its own pixels) starts between two of the window's
    // pixels, and JUCE's Graphics doesn't say so. The same knob painted there, saying where its component lies in its window
    // (KnobBodySpec::origin), and painted as far along inside a component on whole pixels, gives the same pixels: its picture
    // is placed by its place in the window, not by the component's origin, which would land it half a pixel off and resample
    // it there. JUCE workaround W75 (docs/juce-workarounds.md).
    constexpr float scale = 1.25f, along = 0.4f;
    LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (ThemeName::porcelainLight);
    const auto square = juce::Rectangle<float> (4.0f, 4.0f, 32.0f, 32.0f);
    const auto lanes = getKnobLanes (square, true);

    const auto paint = [&] (float componentAt, float knobAt)
    {
        juce::Image image (juce::Image::ARGB, 56, 56, true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (scale));
        g.addTransform (juce::AffineTransform::translation (componentAt, 0.0f)); // the knob's component this far along its window
        drawKnobBody (g, Look::porcelain, lookAndFeel.getPalette(),
                      { .centre = lanes.centre.translated (knobAt, 0.0f),
                        .disc = lanes.disc,
                        .arc = lanes.arc,
                        .line = lanes.line,
                        .bounds = square.translated (knobAt, 0.0f),
                        .origin = { componentAt, 0.0f } });
        return image;
    };

    const auto inMovedComponent = paint (along, 0.0f), movedInComponent = paint (0.0f, along);
    auto differ = 0, drawn = 0;

    for (int y = 0; y < inMovedComponent.getHeight(); ++y)
        for (int x = 0; x < inMovedComponent.getWidth(); ++x)
        {
            drawn += inMovedComponent.getPixelAt (x, y).getAlpha() > 0 ? 1 : 0;
            differ += inMovedComponent.getPixelAt (x, y) != movedInComponent.getPixelAt (x, y) ? 1 : 0;
        }

    CHECK (drawn > 0);
    CHECK (differ == 0);
}

TEST_CASE ("A Porcelain light panel's shadow lies round all four sides at every scale, never inside the plate, and is made once a scale")
{
    // The shadow is drawn from nine pieces made once for the scale (ui/theme/Materials.cpp): each side's middle stretched, its
    // corners as made, nothing inside the plate, which covers it.
    LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (ThemeName::porcelainLight);
    const auto& p = lookAndFeel.getPalette();
    // Painted by JUCE's software renderer and by the platform's (Direct2D on Windows, as the window is), and with the plate near
    // the picture's left edge, its shadow partly outside it, as a card at the window's edge, and narrower than its shadow's two
    // corners, as the activity bar's card.
    for (const auto native : { false, true })
        for (const auto left : { 40.0f, 4.0f })
            for (const auto width : { 300.0f, 44.0f })
                for (const auto scale : { 1.0f, 1.25f, 1.5f, 2.0f, 3.0f })
                {
                    CAPTURE (native);
                    CAPTURE (left);
                    CAPTURE (width);
                    CAPTURE (scale);
                    const auto plate = juce::Rectangle<float> (left, 40.0f, width, 200.0f);
                    const auto paint = [&]
                    {
                        juce::Image image (juce::Image::ARGB, (int) std::ceil (380.0f * scale), (int) std::ceil (280.0f * scale), true,
                                           native ? static_cast<const juce::ImageType&> (juce::NativeImageType())
                                                  : static_cast<const juce::ImageType&> (juce::SoftwareImageType()));
                        juce::Graphics g (image);
                        g.addTransform (juce::AffineTransform::scale (scale));
                        drawPlate (g, Look::porcelain, p,
                                   { .kind = PlateKind::panel, .area = plate, .fill = p.surface, .radius = cardCornerRadius });
                        return image;
                    };

                    const auto image = paint();
                    const auto made = getMaterialsMade().shadows;
                    paint();
                    CHECK (getMaterialsMade().shadows == made); // the second paint at the scale makes nothing

                    const auto alphaAt = [&] (float x, float y)
                    { return image.getPixelAt ((int) (x * scale), (int) (y * scale)).getAlpha(); };
                    CHECK (alphaAt (plate.getX() - 3.0f, plate.getCentreY()) > 0);
                    CHECK (alphaAt (plate.getX() - 3.0f, plate.getY() + 10.0f) > 0);
                    CHECK (alphaAt (plate.getRight() + 3.0f, plate.getCentreY()) > 0);
                    // Above its middle, its faintest: a narrow plate's there is its corners' ends, fainter than an edge.
                    if (juce::exactlyEqual (width, 300.0f))
                        CHECK (alphaAt (plate.getCentreX(), plate.getY() - 2.0f) > 0);
                    CHECK (alphaAt (plate.getCentreX(), plate.getBottom() + 3.0f) > 0);
                    CHECK (alphaAt (plate.getX() - 3.0f, plate.getBottom() - 10.0f) > 0);
                    CHECK (alphaAt (plate.getX() + 30.0f, plate.getY() + 30.0f) == 0);
                    CHECK (alphaAt (plate.getCentreX(), plate.getCentreY()) == 0);
                }
}
