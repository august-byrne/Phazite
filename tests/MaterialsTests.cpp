// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "model/base/TrackColours.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "services/BrowserModel.h"
#include "ui/browser/FilterBar.h"
#include "ui/components/ArmButton.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/input/CommandBridge.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeights.h"
#include "ui/shell/PanelLayout.h"
#include "ui/shell/StatusBar.h"
#include "ui/shell/StatusItem.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::ui;

constexpr float acrossLength = 24.0f; // a track's mark across, as long as a short one

// The themes the looks are built in, Classic's, Porcelain's and Slate's, and the high contrast theme, which Classic draws.
constexpr ThemeName stateThemes[] { ThemeName::dark,      ThemeName::light,      ThemeName::porcelainDark, ThemeName::porcelainLight,
                                    ThemeName::slateDark, ThemeName::slateLight, ThemeName::highContrast };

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
            return "Slate dark";
        case ThemeName::slateLight:
            return "Slate light";
    }

    return "other";
}

// A track's mark's outline (Materials.h: drawTrackMark()): its area, its corners the look's (Porcelain's half its width, round;
// Classic's and Slate's their own, no rounder), its ends rounded where they are its own and square where it runs on.
juce::Path getTrackMarkOutline (Look look, const TrackMarkSpec& mark)
{
    const auto& area = mark.area;
    const auto down = area.getHeight() >= area.getWidth();
    const auto across = std::min (area.getWidth(), area.getHeight());
    const auto corner = std::min (across / 2.0f, look == Look::porcelain ? across / 2.0f : getShapeCorner (look, TrackStrip::corner));
    const auto roundStart = ! mark.runsOnBefore, roundEnd = ! mark.runsOnAfter;
    juce::Path outline;
    outline.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), corner, corner, roundStart,
                                 down ? roundStart : roundEnd, down ? roundEnd : roundStart, roundEnd);
    return outline;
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

// A button painted by one of the window's painters, as the window's own button paints itself with it: a track's arm
// and its switch for mute and solo (ui::paintArmLamp(), ui::paintMuteSoloLight()), an empty slot (ui::drawSlot()).
class PaintedButton final : public juce::Button
{
public:
    using Painter = std::function<void (juce::Graphics&, const juce::Button&, bool over, bool down)>;

    explicit PaintedButton (Painter painterToUse)
        : juce::Button ({}),
          painter (std::move (painterToUse))
    {
    }

    void paintButton (juce::Graphics& g, bool over, bool down) override { painter (g, *this, over, down); }

private:
    Painter painter;
};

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

TEST_CASE ("What is on or chosen differs from what is off by 3:1 at least, painted, in every look and high contrast, without its glow")
{
    // Each control painted off and on, on the surface it sits on in the window, and compared pixel by pixel (WCAG 2.2, 1.4.11:
    // what shows a state reads 3:1 against its neighbour, here the same place in the other state). Enough of them: half the
    // pixels round what is painted, as many as an edge a pixel wide round half of it (a rim round a glaze, an edge round a
    // wash), so that the state reads by a line that follows the control's shape, not by a tint or a few pixels of its legend.
    // Every look reads: high contrast fills what is on in its yellow with black ink (its edge alone, white off and yellow on,
    // read 1.4:1). Slate's glows (the bloom behind a lit face, a lit lamp's glow) are left out: what is on reads without them
    // (WCAG 2.2, 1.4.11), by its lit face and its rim.
    const GlowsLeftOut noGlows;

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

    // Every look reads 3:1 in at least half the outline: a set chip's edge inside the focus outline is twice as wide while it
    // is focused (ButtonTint::focusWide), as Classic light's, a pill whose inset edge a pixel wide is the one line that changes
    // where the focus colour is the edge's, read 3:1 on too few pixels round its soft ends. Slate's glows left out, as there.
    const GlowsLeftOut noGlows;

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
            CHECK (readable >= enough);
        }
    }
}

TEST_CASE ("A track's lamps and an empty slot with the keyboard focus differ from themselves without it by 3:1 and keep their sign")
{
    // Arm and mute and solo take the keyboard's focus (WCAG 2.2, 2.4.7), and so does what adds something, an empty slot (the
    // mixer's New Track): each painted by the window's own painter (ui::paintArmLamp(), ui::paintMuteSoloLight(),
    // ui::drawSlot()) with the focus and without, in a window, compared as the on/off test compares (half the pixels round it
    // differ by 3:1), and its sign the same in both: the arm's light, a switch's power symbol on its key (a soloed one's at the
    // strip's size), the slot's middle. Slate's glows left out, as there. Each is
    // painted on the plate; the window's lamps sit on a track header's tint and a strip's raised surface too, which the
    // gallery's Focused column shows (hand check TH22).
    struct Focusable
    {
        std::string name {};
        int width = 0, height = 0;
        PaintedButton::Painter painter {};
        float sign = 0.0f; // a lamp's: the width of its sign's circle, round its middle; none: the slot's middle third
    };

    constexpr auto lamp = SwitchTint::trackHitSize;
    const auto light = (float) getSwitchKey ({ lamp, lamp }).getWidth(); // the arm's, as large as a switch's key
    // A switch's sign: its power symbol's frame on its key.
    const auto symbol = light - 2.0f * SwitchTint::symbolInset;
    TintedIcon power { Icon::power }; // the switch's symbol, which a switch keeps
    const std::vector<Focusable> focusables {
        { "arm", lamp, lamp, [] (juce::Graphics& g, const juce::Button& button, bool over, bool down)
          { paintArmLamp (g, button, false, over, down, std::nullopt); }, light },
        { "arm, armed", lamp, lamp, [] (juce::Graphics& g, const juce::Button& button, bool over, bool down)
          { paintArmLamp (g, button, true, over, down, std::nullopt); }, light },
        { "mute and solo", lamp, lamp, [&power] (juce::Graphics& g, const juce::Button& button, bool over, bool down)
          { paintMuteSoloLight (g, button, power, phazite::MuteSolo {}, over, down); }, symbol },
        { "mute and solo, muted", lamp, lamp, [&power] (juce::Graphics& g, const juce::Button& button, bool over, bool down)
          { paintMuteSoloLight (g, button, power, phazite::MuteSolo { .muted = true }, over, down); }, symbol },
        { "mute and solo, soloed", lamp, lamp, [&power] (juce::Graphics& g, const juce::Button& button, bool over, bool down)
          { paintMuteSoloLight (g, button, power, phazite::MuteSolo { .soloed = true }, over, down); }, symbol },
        { "an empty slot", Space::xl * 6, TrackHeight::standard,
          [] (juce::Graphics& g, const juce::Button& button, bool over, bool down)
          {
              const auto& p = getPalette (button);
              drawSlot (g, getLook (button), p,
                        { .state = { .over = over, .down = down, .focused = isDrawnFocused (button) },
                          .shape = MaterialShape::rounded (button.getLocalBounds().reduced (Space::s).toFloat(), cornerRadius),
                          .bounds = button.getLocalBounds().toFloat(),
                          .edge = p.textMuted });
          } },
    };

    const auto paint = [] (LookAndFeel& lookAndFeel, const Focusable& focusable, bool focused)
    {
        PaintedButton button { focusable.painter };
        button.setLookAndFeel (&lookAndFeel);
        phazite::test::TestWindow window { button, focusable.width, focusable.height };

        if (focused)
            button.grabKeyboardFocus();

        CHECK (button.hasKeyboardFocus (false) == focused);
        auto image = paintOn (getSurface (lookAndFeel, Surface::plate), focusable.width, focusable.height,
                              [&button] (juce::Graphics& g) { button.paintEntireComponent (g, false); });
        button.setLookAndFeel (nullptr);
        return image;
    };

    // The pixels of its sign that differ: a lamp's, each whose middle lies within its sign's circle or half a pixel
    // outside it, where the circle's soft edge is (its box's corners are the holder's, whose rounded corner the focus
    // outline follows); the slot's, those in its middle third.
    const auto countSignChanged = [] (const juce::Image& unfocused, const juce::Image& focused, float sign)
    {
        const auto middle = unfocused.getBounds().toFloat().getCentre();
        const auto third = unfocused.getBounds().withSizeKeepingCentre (unfocused.getWidth() / 3, unfocused.getHeight() / 3);
        auto changed = 0;

        for (int y = 0; y < unfocused.getHeight(); ++y)
            for (int x = 0; x < unfocused.getWidth(); ++x)
            {
                const auto inSign = sign > 0.0f ? middle.getDistanceFrom ({ (float) x + 0.5f, (float) y + 0.5f }) <= sign / 2.0f + 0.5f
                                                : third.contains (x, y);

                if (inSign && unfocused.getPixelAt (x, y) != focused.getPixelAt (x, y))
                    ++changed;
            }

        return changed;
    };

    // Every look reads 3:1 in at least half the outline: a slot's focus outline is twice as wide, as a pixel's line where its
    // dashes are at rest read under 3:1 from a dash's grey (ButtonTint::focusWide).
    const GlowsLeftOut noGlows;

    for (const auto theme : stateThemes)
    {
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);

        for (const auto& focusable : focusables)
        {
            CAPTURE (getThemeName (theme));
            CAPTURE (focusable.name);
            const auto unfocused = paint (lookAndFeel, focusable, false);
            const auto focused = paint (lookAndFeel, focusable, true);
            const auto readable = countReadablePixels (unfocused, focused);
            const auto enough = getHalfOutline (unfocused, focused, getSurface (lookAndFeel, Surface::plate));
            MESSAGE (getThemeName (theme) << ", " << focusable.name << " with the focus: " << readable << " pixels differ by 3:1 ("
                                          << enough << " needed)");
            CHECK (readable >= enough);
            CHECK (countSignChanged (unfocused, focused, focusable.sign) == 0);
        }
    }
}

TEST_CASE ("A status bar item that a click does something on takes the keys from Tab and shows their focus, 3:1 from itself "
           "without it; one without an action doesn't take them")
{
    // A status bar item with an action (ui::StatusItem::setAction()) is a key on the window's frame: with the
    // keyboard's focus it draws the focus outline as the other keys do (WCAG 2.2, 2.4.7), compared as the lamps
    // above, off and on (Low Latency's switch, lit); one that only says something takes no focus, so that Tab passes
    // it by. Slate's glows left out, as there.
    const auto make = [] (bool on)
    {
        auto item = std::make_unique<StatusItem> ("Low latency"); // not user text: a test's item
        item->setIcon (Icon::lowLatency);
        setButtonIntent (*item, ButtonIntent::toggle);
        item->show ("Low latency", StatusItem::Emphasis::quiet); // not user text: a test's item
        item->setAction ([] {});
        item->setToggleState (on, juce::dontSendNotification);
        return item;
    };

    {
        StatusItem saying ("CPU"); // not user text: a test's item
        CHECK_FALSE (saying.getWantsKeyboardFocus());
        saying.setAction ([] {});
        CHECK (saying.getWantsKeyboardFocus());
        saying.setAction (nullptr);
        CHECK_FALSE (saying.getWantsKeyboardFocus());
    }

    const auto paint = [&make] (LookAndFeel& lookAndFeel, bool on, bool focused)
    {
        auto item = make (on);
        item->setLookAndFeel (&lookAndFeel);
        const auto width = item->getPreferredWidth(), height = Shell::statusBarHeight;
        phazite::test::TestWindow window { *item, width, height };

        if (focused)
            item->grabKeyboardFocus();

        CHECK (item->hasKeyboardFocus (false) == focused);
        auto image = paintOn (getSurface (lookAndFeel, Surface::frame), width, height,
                              [&item] (juce::Graphics& g) { item->paintEntireComponent (g, false); });
        item->setLookAndFeel (nullptr);
        return image;
    };

    // Every look reads 3:1 in at least half the outline, off and on: on, the lit pill lies inside the outline's gap
    // (2026-12-13).
    const GlowsLeftOut noGlows;

    for (const auto theme : stateThemes)
    {
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);

        for (const auto on : { false, true })
        {
            CAPTURE (getThemeName (theme));
            CAPTURE (on);
            const auto unfocused = paint (lookAndFeel, on, false);
            const auto focused = paint (lookAndFeel, on, true);
            const auto readable = countReadablePixels (unfocused, focused);
            const auto enough = getHalfOutline (unfocused, focused, getSurface (lookAndFeel, Surface::frame));
            MESSAGE (getThemeName (theme) << ", the status bar's item " << juce::String (on ? "on" : "off")
                                          << ", with the focus: " << readable << " pixels differ by 3:1 (" << enough << " needed)");
            CHECK (readable >= enough);
        }
    }
}

TEST_CASE ("An empty slot with the keyboard focus keeps its dashes inside the focus outline's gap, in every look")
{
    // As a focused chosen option, chip or etched tool draws inside the focus outline's gap (ButtonTint::focusGap): the
    // slot's dashes where an unfocused slot that much smaller draws them, and the focus line's second pixel smaller
    // (ButtonTint::focusWide), the outline on its edge covering none of them, and the outline there.
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, 120.0f, 32.0f);
    const auto outline = bounds.reduced (4.0f);

    for (const auto theme : stateThemes)
    {
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto surface = getSurface (lookAndFeel, Surface::plate);
        const auto paint = [&] (bool focused, juce::Rectangle<float> area)
        {
            return paintOn (surface, (int) bounds.getWidth(), (int) bounds.getHeight(),
                            [&] (juce::Graphics& g)
                            {
                                drawSlot (g, getLook (theme), p,
                                          { .state = { .focused = focused },
                                            .shape = MaterialShape::rounded (area, cornerRadius),
                                            .bounds = bounds,
                                            .edge = p.textMuted });
                            });
        };

        CAPTURE (getThemeName (theme));
        const auto focused = paint (true, outline);
        const auto dashes = paint (false, outline.reduced (ButtonTint::focusGap + ButtonTint::focusWide - 1.0f));
        // A dash's pixel is kept where it is as it was, and covered where it is nearer the focus colour than it was:
        // the pixels the outline's edge shares with a dash's round a corner are neither.
        const auto distance = [] (juce::Colour a, juce::Colour b)
        {
            return std::abs (a.getFloatRed() - b.getFloatRed()) + std::abs (a.getFloatGreen() - b.getFloatGreen())
                   + std::abs (a.getFloatBlue() - b.getFloatBlue());
        };
        auto dashPixels = 0, kept = 0, covered = 0;

        for (int y = 0; y < dashes.getHeight(); ++y)
            for (int x = 0; x < dashes.getWidth(); ++x)
                if (const auto was = dashes.getPixelAt (x, y); was != surface)
                {
                    ++dashPixels;
                    const auto now = focused.getPixelAt (x, y);

                    if (now == was)
                        ++kept;
                    else if (distance (now, p.focus) < distance (now, was))
                        ++covered;
                }

        CAPTURE (dashPixels);
        CAPTURE (kept);
        CAPTURE (covered);
        CHECK (dashPixels > 0);
        CHECK (covered == 0);
        CHECK (kept * 10 >= dashPixels * 9);
        CHECK (countReadablePixels (dashes, focused) > 0);
    }
}

TEST_CASE ("In Slate's light mode a tool on in the theme's colour is rimmed in the switch's ink, one on in a colour of its own in it")
{
    // A tool of a row is one of a radio group, so not drawn as a switch: it is a key filled in its on colour, the theme's (the
    // accent, which Slate lights in the switch's colours), and in the light its rim is the switch's ink (switchedOnInk), as a
    // switch's is, the amber itself reading 2.6:1 on its tinted face; a key on in a colour it sets itself (an EQ band's) is
    // rimmed in that colour. The place says which (KeySpec::litIn, ui::isOnInOwnColour()); a match of colours once got the
    // tool's rim wrong. The rim, a pixel inside the edge, is read above the icon in the middle column: the pixel there that
    // differs most from the plate.
    LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (ThemeName::slateLight);
    const auto& p = lookAndFeel.getPalette();
    const auto plate = getSurface (lookAndFeel, Surface::plate);

    const auto paintRim = [&lookAndFeel, plate] (std::optional<juce::Colour> own)
    {
        IconButton button ("Pointer", Icon::search); // not user text: a test's button
        button.setQuiet (true);
        setButtonIntent (button, ButtonIntent::pick);
        button.setRadioGroupId (1);

        if (own.has_value())
            button.setColour (juce::TextButton::buttonOnColourId, *own);

        button.setToggleState (true, juce::dontSendNotification);
        const auto image = paintComponent (lookAndFeel, Surface::plate, button, 24, 24);
        auto rim = plate;

        for (int y = 0; y < 3; ++y)
            if (getContrastRatio (image.getPixelAt (12, y), plate) > getContrastRatio (rim, plate))
                rim = image.getPixelAt (12, y);

        return rim;
    };

    const auto distance = [] (juce::Colour a, juce::Colour b)
    { return std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue()); };

    const auto inThemes = paintRim (std::nullopt);
    CAPTURE (inThemes.toDisplayString (false));
    CHECK (distance (inThemes, p.switchedOnInk) < distance (inThemes, p.switchedOnEdge));

    const auto inOwn = paintRim (p.playing);
    CAPTURE (inOwn.toDisplayString (false));
    CHECK (distance (inOwn, p.playing) < distance (inOwn, p.switchedOnInk));
}

TEST_CASE ("Porcelain's and Slate's materials paint inside the bounds they are given, in every state, their glows too")
{
    // Each material drawn into a picture larger than its bounds: nothing outside them, whatever it draws past its outline (a
    // tile's foot, a knob's shade, a lamp's glow), as JUCE clips a component's painting to its bounds and a cut-off shade or
    // glow would show its edge.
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

    for (const auto theme : { ThemeName::porcelainDark, ThemeName::porcelainLight, ThemeName::slateDark, ThemeName::slateLight })
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto look = getLook (theme);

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
                           .litIn = LitIn::switchColours,
                           .wash = p.hover });
            })));

        // A lamp's light in the middle, against a corner and an edge of its bounds (a pixel inside them), and nearly as tall as
        // they are: its glow fades out inside them wherever it lies.
        for (const auto lit : { false, true })
            for (const auto& light : { bounds.withSizeKeepingCentre (10.0f, 10.0f),
                                       juce::Rectangle<float> (10.0f, 10.0f)
                                           .withPosition (bounds.getTopLeft() + juce::Point (SwitchTint::edge, SwitchTint::edge)),
                                       bounds.withSizeKeepingCentre (8.0f, 8.0f).withX (bounds.getRight() - 8.0f - SwitchTint::edge),
                                       bounds.withSizeKeepingCentre (26.0f, 26.0f) })
                CHECK (nothingOutside (draw (
                    [&] (juce::Graphics& g)
                    {
                        drawLamp (g, look, p,
                                  { .holder = { .over = true, .focused = true },
                                    .holderShape = MaterialShape::rounded (bounds, cornerRadius),
                                    .light = light,
                                    .bounds = bounds,
                                    .colour = p.playing,
                                    .lit = lit });
                    })));

        // In Slate's dark mode a lit lamp glows round its light and a lit key blooms behind its face, and neither while a
        // GlowsLeftOut lives: what the on/off test leaves out is there to leave.
        if (theme == ThemeName::slateDark)
        {
            const auto light = bounds.withSizeKeepingCentre (10.0f, 10.0f);
            const auto paintLamp = [&]
            {
                return draw ([&] (juce::Graphics& g)
                             { drawLamp (g, look, p, { .light = light, .bounds = bounds, .colour = p.playing, .lit = true }); });
            };
            const auto paintKey = [&]
            {
                return draw (
                    [&] (juce::Graphics& g)
                    {
                        drawKey (g, look, p,
                                 { .intent = ButtonIntent::toggle,
                                   .state = { .on = true },
                                   .shape = MaterialShape::rounded (bounds, cornerRadius),
                                   .bounds = bounds,
                                   .lit = true });
                    });
            };
            const auto beside = [&] (const juce::Image& image)
            { return image.getPixelAt ((int) light.getRight() + 3, (int) light.getCentreY()); };
            const auto middle = [&] (const juce::Image& image)
            { return image.getPixelAt ((int) bounds.getCentreX(), (int) bounds.getCentreY()); };
            // The light is drawn over the glow, so that it stays crisp: a pixel inside it is the same with the glow and without.
            const auto ring = [&] (const juce::Image& image)
            { return image.getPixelAt ((int) light.getCentreX() + 2, (int) light.getCentreY() + 2); };
            const auto lamp = paintLamp();
            const auto glowing = beside (lamp), blooming = middle (paintKey());
            const GlowsLeftOut noGlows;
            const auto withoutGlow = paintLamp();
            CHECK (glowing.getAlpha() > 0);
            CHECK (beside (withoutGlow).getAlpha() == 0);
            CHECK (ring (lamp) == ring (withoutGlow));
            CHECK (blooming != middle (paintKey()));
        }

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

TEST_CASE ("Slate's glows stay inside their bounds at 100 % and 125 %, on whole pixels and between them, and a bloom fades out "
           "before its face's rim")
{
    // A lit lamp's glow and a lit key's bloom are masks in the screen's pixels (ui/theme/MaterialsSlate.cpp), placed where their
    // light is: at 125 %, and with bounds that start between pixels (as a component's do at 125 %), nothing of them falls
    // outside the pixels their bounds touch. A bloom is an ellipse a pixel inside its face, so that where the rim ends it has
    // nearly faded out: at most a tenth of its middle there, on each side, where a bloom cut off at the rim would end in a
    // step.
    LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (ThemeName::slateDark);
    const auto& p = lookAndFeel.getPalette();

    for (const auto scale : { 1.0f, 1.25f })
        for (const auto& bounds :
             { juce::Rectangle<float> (20.0f, 16.0f, 60.0f, 28.0f), juce::Rectangle<float> (20.4f, 16.7f, 60.0f, 28.0f) })
        {
            CAPTURE (scale);
            CAPTURE (bounds.toString());
            // Painted at the scale on a clear picture, or on a ground.
            const auto draw = [scale] (const std::function<void (juce::Graphics&)>& paint, juce::Colour ground = {})
            {
                juce::Image image (juce::Image::ARGB, (int) std::ceil (100.0f * scale), (int) std::ceil (60.0f * scale), true,
                                   juce::SoftwareImageType());
                juce::Graphics g (image);
                g.fillAll (ground);
                g.addTransform (juce::AffineTransform::scale (scale));
                paint (g);
                return image;
            };

            // The pixels outside those an area touches at the scale where a picture differs from another (or from nothing).
            const auto countOutside = [scale] (const juce::Image& image, const juce::Image& other, juce::Rectangle<float> area)
            {
                const auto inside = (area * scale).getSmallestIntegerContainer();
                auto outside = 0;

                for (int y = 0; y < image.getHeight(); ++y)
                    for (int x = 0; x < image.getWidth(); ++x)
                        if (! inside.contains (x, y) && image.getPixelAt (x, y) != other.getPixelAt (x, y))
                            ++outside;

                return outside;
            };

            const juce::Image nothing (juce::Image::ARGB, (int) std::ceil (100.0f * scale), (int) std::ceil (60.0f * scale), true,
                                       juce::SoftwareImageType());

            // A lamp's light in the middle, against a corner and an edge of its bounds, and nearly as tall as they are.
            for (const auto& light : { bounds.withSizeKeepingCentre (10.0f, 10.0f),
                                       juce::Rectangle<float> (10.0f, 10.0f)
                                           .withPosition (bounds.getTopLeft() + juce::Point (SwitchTint::edge, SwitchTint::edge)),
                                       bounds.withSizeKeepingCentre (8.0f, 8.0f).withX (bounds.getRight() - 8.0f - SwitchTint::edge),
                                       bounds.withSizeKeepingCentre (26.0f, 26.0f) })
            {
                CAPTURE (light.toString());
                const auto lamp =
                    draw ([&] (juce::Graphics& g)
                          { drawLamp (g, Look::slate, p, { .light = light, .bounds = bounds, .colour = p.playing, .lit = true }); });
                CHECK (countOutside (lamp, nothing, bounds) == 0);
            }

            // A lit key's face in each shape: its bloom (what a GlowsLeftOut takes away) inside the pixels the face touches,
            // and nearly gone just inside its rim, at the middle of each side. On the surface, so that what the bloom adds is
            // read in the colours it makes: on a clear picture JUCE reads a pixel back unpremultiplied, which a little alpha
            // over the face's faint tint moves far.
            for (const auto& shape :
                 { MaterialShape::rounded (bounds, cornerRadius), MaterialShape::joined (bounds, cornerRadius, true, false),
                   MaterialShape::round (bounds.withSizeKeepingCentre (24.0f, 24.0f)) })
            {
                CAPTURE (static_cast<int> (shape.kind));
                const auto paintKey = [&]
                {
                    return draw (
                        [&] (juce::Graphics& g)
                        {
                            drawKey (
                                g, Look::slate, p,
                                { .intent = ButtonIntent::toggle, .state = { .on = true }, .shape = shape, .bounds = bounds, .lit = true });
                        },
                        p.surface);
                };
                const auto lit = paintKey();
                const auto withoutBloom = [&]
                {
                    const GlowsLeftOut noGlows;
                    return paintKey();
                }();
                const auto face = shape.area;
                CHECK (countOutside (lit, withoutBloom, face) == 0);

                const auto bloomAt = [&] (int x, int y)
                {
                    const auto a = lit.getPixelAt (x, y), b = withoutBloom.getPixelAt (x, y);
                    return std::max ({ std::abs (a.getRed() - b.getRed()), std::abs (a.getGreen() - b.getGreen()),
                                       std::abs (a.getBlue() - b.getBlue()) });
                };
                const auto middleX = (int) (face.getCentreX() * scale), middleY = (int) (face.getCentreY() * scale);
                const auto middle = bloomAt (middleX, middleY);
                const auto left = (int) std::ceil ((face.getX() + 1.0f) * scale);
                const auto right = (int) std::floor ((face.getRight() - 1.0f) * scale) - 1;
                const auto top = (int) std::ceil ((face.getY() + 1.0f) * scale);
                const auto bottom = (int) std::floor ((face.getBottom() - 1.0f) * scale) - 1;
                const auto atRim =
                    std::max ({ bloomAt (left, middleY), bloomAt (right, middleY), bloomAt (middleX, top), bloomAt (middleX, bottom) });
                MESSAGE ("bloom at " << scale << " in shape " << static_cast<int> (shape.kind) << ": " << middle
                                     << " levels in its middle, " << atRim << " just inside its rim");
                REQUIRE (middle > 0);
                CHECK (atRim * 10 <= middle);
            }
        }
}

TEST_CASE ("Slate's empty slots are no stronger at rest than Classic's slot outline, against the raised surface they stand on, "
           "dark and light, and stronger under the pointer")
{
    // An add slot repeats in every strip and every chain: at rest its fern dashes read against the raised surface they stand on
    // (a strip's, a chain's) with no more contrast than Classic's add key's outline against its own, so that a place to add is
    // as quiet as Classic's, which the owner has accepted; under the pointer, the dashes go whole fern. Measured on painted
    // pixels: the strongest pixel's contrast with the surface (Classic's outline is its control border, a pixel wide).
    const auto bounds = juce::Rectangle<float> (4.0f, 4.0f, 80.0f, 24.0f);
    const auto strongest = [&bounds] (ThemeName theme, bool over)
    {
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto image = paintOn (p.surfaceRaised, 88, 32,
                                    [&] (juce::Graphics& g)
                                    {
                                        drawKey (g, getLook (theme), p,
                                                 { .intent = ButtonIntent::add,
                                                   .state = { .over = over },
                                                   .shape = MaterialShape::rounded (bounds, cornerRadius),
                                                   .bounds = bounds });
                                    });
        auto most = 1.0;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                most = std::max (most, getContrastRatio (image.getPixelAt (x, y), p.surfaceRaised));

        return most;
    };

    for (const auto& [classic, slate] :
         { std::pair (ThemeName::dark, ThemeName::slateDark), std::pair (ThemeName::light, ThemeName::slateLight) })
    {
        CAPTURE (getThemeName (slate));
        const auto classicRest = strongest (classic, false), slateRest = strongest (slate, false), slateOver = strongest (slate, true);
        MESSAGE (getThemeName (classic) << "'s slot at rest " << classicRest << ", under the pointer " << strongest (classic, true) << "; "
                                        << getThemeName (slate) << "'s at rest " << slateRest << ", under the pointer " << slateOver);
        CHECK (slateRest <= classicRest);
        CHECK (slateOver > slateRest);
    }
}

TEST_CASE ("A Porcelain or Slate knob's body stays inside its groove, never in the arcs' lane, at the sizes knobs are drawn at")
{
    // The body alone, drawn where a knob draws it (ui::getKnobLanes()), at the sizes knobs are drawn at, compact and not: no
    // pixel of it (its shade included) reaches the arcs' inner edge; a pixel's centre short of it by half a pixel may take a
    // little of its antialiased rim.
    for (const auto theme : { ThemeName::porcelainDark, ThemeName::porcelainLight, ThemeName::slateDark, ThemeName::slateLight })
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
                            g, getLook (theme), lookAndFeel.getPalette(),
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

TEST_CASE ("An empty slot's dashes and a tile's foot land on the same pixels of their window at 125 %, wherever their component "
           "starts in them, in Porcelain and Slate")
{
    // The pictures a look keeps of what no shape draws (a slot's dashes, a key's foot: drawPart()) are placed by their place in
    // the window (the specs' origin), as a knob's body is: the same slot and key painted in a component half a device pixel
    // along its window, saying so, and as far along inside a component on whole pixels give the same pixels, where placed
    // by the component's origin alone they landed between the window's pixels, blended over their neighbours. JUCE workaround
    // W75 (docs/juce-workarounds.md).
    constexpr float scale = 1.25f, along = 0.4f;

    for (const auto theme : { ThemeName::porcelainLight, ThemeName::porcelainDark, ThemeName::slateDark, ThemeName::slateLight })
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto look = getLook (theme);

        const auto paint = [&] (float componentAt, float shapeAt)
        {
            juce::Image image (juce::Image::ARGB, 160, 60, true, juce::SoftwareImageType());
            juce::Graphics g (image);
            g.addTransform (juce::AffineTransform::scale (scale));
            g.addTransform (juce::AffineTransform::translation (componentAt, 0.0f)); // the component this far along its window
            const auto slot = juce::Rectangle<float> (4.0f, 4.0f, 60.0f, 24.0f).translated (shapeAt, 0.0f);
            const auto key = juce::Rectangle<float> (70.0f, 4.0f, 50.0f, 24.0f).translated (shapeAt, 0.0f);
            const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, 126.0f, 40.0f);
            drawSlot (g, look, p,
                      { .shape = MaterialShape::rounded (slot, cornerRadius),
                        .bounds = bounds,
                        .edge = p.textMuted,
                        .origin = { componentAt, 0.0f } });
            drawKey (g, look, p,
                     { .intent = ButtonIntent::act,
                       .shape = MaterialShape::rounded (key, cornerRadius),
                       .bounds = bounds,
                       .fill = juce::Colours::transparentBlack,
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
}

TEST_CASE ("A panel's rim covers its corners to the edges of the window's pixels its panel fills, at 125 % as at 100 %, wherever the "
           "card starts in them and whatever the window's scales across and down")
{
    // Where a card's edge falls inside a pixel of the window (at 125 %, a component a pixel along it), JUCE clips the panel
    // under it to the whole pixels round it, which it fills. The rim's corners are filled from those pixels' outer edges, read
    // from the clip JUCE makes for the card: otherwise a line of what the panel holds showed along each side of a rounded
    // corner, where its straight edges would be (the owner's reports, 2026-12-16). The window's scale down differs a little
    // from its scale across where its height in pixels isn't its height in units times the scale (ComponentPeer::handlePaint()
    // stretches it to its pixels), as the owner's window's did at 125 %, where the scale JUCE's Graphics tells, the mean of the
    // two, put the rim's edges a little short of the pixels' edges. A paint inside a corner, which shows none of the card's edges, draws
    // the corner's pixels as the whole window's paint did. JUCE workaround W75 (docs/juce-workarounds.md). In Porcelain's light
    // mode the shadow under the panel lies in its corners too, where the panel hides it: the rim draws it over them again, else
    // the corners at the panel's foot showed squares of flat table, edged by its sides.
    struct Ground final : juce::Component
    {
        juce::Rectangle<int> card; // in this component's coordinates

        // The frame, and the panel's plate under it (Porcelain's light shadow), as the shell paints them (AppShell::paint()).
        void paint (juce::Graphics& g) override
        {
            const auto& p = getPalette (*this);
            const auto look = getLook (*this);
            g.fillAll (getFrameColour (look, p));
            drawPlate (g, look, p, { .kind = PlateKind::panel, .area = card.toFloat(), .fill = p.surface, .radius = cardCornerRadius });
        }
    };

    struct Filled final : juce::Component
    {
        Filled() { setOpaque (true); }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::red); }
    };

    // The window's scales across and down: at 100 %; at 125 %; and at 125 % in a window 64 units high and 81 pixels, or as
    // wide, stretched to them.
    constexpr float stretched = 81.0f / 64.0f;
    const std::pair<float, float> scales[] = { { 1.0f, 1.0f }, { 1.25f, 1.25f }, { 1.25f, stretched }, { stretched, 1.25f } };

    for (const auto theme : stateThemes)
        for (const auto& [across, down] : scales)
        {
            CAPTURE (getThemeName (theme));
            CAPTURE (across);
            CAPTURE (down);
            LookAndFeel lookAndFeel;
            lookAndFeel.setTheme (theme);
            Ground window;
            juce::Component holder; // the panel and the cards' overlay over it, a pixel along the window
            Filled panel;
            PanelCards cards;
            window.setLookAndFeel (&lookAndFeel);
            window.setBounds (0, 0, 64, 64);
            window.addAndMakeVisible (holder);
            holder.setBounds (1, 1, 60, 60);
            holder.addAndMakeVisible (panel);
            holder.addAndMakeVisible (cards);
            const auto card = juce::Rectangle<int> (2, 2, 40, 40);
            panel.setBounds (card);
            cards.setBounds (holder.getLocalBounds());
            cards.setCards ({ card });
            window.card = card + holder.getPosition();

            // The window painted whole, or only where a part of it repaints (in the window's units), as its peer paints it.
            const auto paint = [&] (std::optional<juce::Rectangle<int>> only)
            {
                juce::Image image (juce::Image::ARGB, (int) std::ceil (64.0f * across), (int) std::ceil (64.0f * down), true,
                                   juce::SoftwareImageType());
                juce::Graphics g (image);
                g.addTransform (juce::AffineTransform::scale (across, down));

                if (only.has_value())
                    g.reduceClipRegion (*only);

                window.paintEntireComponent (g, true);
                return image;
            };

            // Within a level: JUCE's renderer rounds a smoothed line's pixel at the edge of a clip a level apart from the same
            // pixel inside one (Slate's edge, where a repaint's clip cuts it), where a corner drawn elsewhere differs by many.
            const auto same = [] (juce::Colour a, juce::Colour b)
            {
                return std::abs (a.getRed() - b.getRed()) <= 1 && std::abs (a.getGreen() - b.getGreen()) <= 1
                       && std::abs (a.getBlue() - b.getBlue()) <= 1 && a.getAlpha() == b.getAlpha();
            };

            // Each corner's outermost pixel of the window, which the panel fills under the rim and its corner covers whole: as
            // the ground alone shows it (the frame, and Porcelain's light shadow), nothing of the panel's.
            const auto image = paint ({});
            holder.setVisible (false);
            const auto ground = paint ({});
            holder.setVisible (true);
            const auto firstX = (int) std::floor (3.0f * across), lastX = (int) std::ceil (43.0f * across) - 1;
            const auto firstY = (int) std::floor (3.0f * down), lastY = (int) std::ceil (43.0f * down) - 1;

            for (const auto corner :
                 { juce::Point (firstX, firstY), juce::Point (lastX, firstY), juce::Point (firstX, lastY), juce::Point (lastX, lastY) })
            {
                CAPTURE (corner.x);
                CAPTURE (corner.y);
                CHECK (same (image.getPixelAt (corner.x, corner.y), ground.getPixelAt (corner.x, corner.y)));
            }

            // The light shadow is there at the panel's foot, what its corners must show.
            if (theme == ThemeName::porcelainLight)
                CHECK (! same (ground.getPixelAt (firstX, lastY), getFrameColour (Look::porcelain, lookAndFeel.getPalette())));

            // A repaint inside a corner, which shows none of the card's edges (a playhead's strip at the panel's end): each pixel
            // it paints as the whole window's paint did, its corner's curve where it was.
            for (const auto inside : { juce::Rectangle<int> (4, 4, 6, 6), juce::Rectangle<int> (36, 36, 6, 6) })
            {
                CAPTURE (inside.toString());
                const auto part = paint (inside);
                auto painted = 0, differ = 0;

                for (int y = 0; y < part.getHeight(); ++y)
                    for (int x = 0; x < part.getWidth(); ++x)
                        if (part.getPixelAt (x, y).getAlpha() != 0)
                        {
                            ++painted;
                            differ += same (part.getPixelAt (x, y), image.getPixelAt (x, y)) ? 0 : 1;
                        }

                CHECK (painted > 0);
                CHECK (differ == 0);
            }

            window.setLookAndFeel (nullptr);
        }
}

TEST_CASE ("A Porcelain light panel's shadow lies round all four sides at every scale, never inside the plate, and is made once a scale")
{
    // The shadow is drawn from nine pieces made once for the scale (ui/theme/MaterialsPorcelain.cpp): each side's middle
    // stretched, its corners as made, nothing inside the plate, which covers it.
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

TEST_CASE ("A Porcelain tile in the dark mode has no dark band under it and a crown lighter than its face, none while held; in "
           "the light mode its foot's shade")
{
    // A pixel of black at its foot read as a hard dark lip under every tile on the dark frame (the owner, 2026-12-16): in the
    // dark, tone alone parts a tile from its plate, and light catches the inside of its upper half (Porcelain::crownDark).
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, 64.0f, 30.0f);
    const auto shape = juce::Rectangle<float> (0.0f, 0.0f, 64.0f, 24.0f);

    for (const auto theme : { ThemeName::porcelainDark, ThemeName::porcelainLight })
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto frame = getFrameColour (Look::porcelain, p);
        const auto paint = [&] (bool down)
        {
            return paintOn (frame, (int) bounds.getWidth(), (int) bounds.getHeight(),
                            [&] (juce::Graphics& g)
                            {
                                drawKey (g, Look::porcelain, p,
                                         { .intent = ButtonIntent::act,
                                           .state = { .down = down },
                                           .shape = MaterialShape::rounded (shape, cornerRadius),
                                           .bounds = bounds });
                            });
        };

        const auto rest = paint (false), held = paint (true);
        const auto middle = (int) shape.getCentreX();
        const auto below = rest.getPixelAt (middle, (int) shape.getBottom());
        const auto face = rest.getPixelAt (middle, (int) shape.getCentreY()), top = rest.getPixelAt (middle, 0);

        if (theme == ThemeName::porcelainDark)
        {
            CHECK (below == frame); // no shade under it
            CHECK (top.getPerceivedBrightness() > face.getPerceivedBrightness());
            CHECK (held.getPixelAt (middle, 0) == held.getPixelAt (middle, (int) shape.getCentreY()));
        }
        else
        {
            CHECK (below.getPerceivedBrightness() < frame.getPerceivedBrightness());
            CHECK (held.getPixelAt (middle, (int) shape.getBottom()) == frame);
        }
    }
}

TEST_CASE ("A track's mark reads at least 3:1 on every surface it sits on, on its own pixels, in every theme and colour, at 100 % "
           "and 125 %")
{
    // WCAG 2.2, 1.4.11: the mark that tells which track a header, a strip or a panel is about (drawTrackMark()). Painted down
    // (a header's) and across (a strip's) on each ground it sits on: the surface (the playlist's header column, the inspector,
    // the panels' tab row) and a mixer strip's raised surface.
    // Of the pixels whose middles lie inside its outline, enough read 3:1 against the ground: half its outline's, as many as
    // an edge a pixel wide round half of it, so that its fill (a dark mode's) or its edge (the light modes', where a pale hue
    // alone reads under 2:1 on a near-white surface) carries it, not a soft pixel. And an end that runs on into the next row has
    // no edge across it: the mark's parts meet as one.
    for (const auto theme : everyTheme)
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto look = getLook (theme);
        const juce::Colour grounds[] = { p.surface, p.surfaceRaised };

        for (const auto& colour : phazite::getTrackColours())
        {
            CAPTURE (std::string (colour.word));
            const auto hue = getTrackHue (colour.key, theme);

            for (const auto ground : grounds)
            {
                CAPTURE (ground.toDisplayString (false));

                for (const auto scale : { 1.0f, 1.25f })
                {
                    CAPTURE (scale);

                    for (const auto area : { juce::Rectangle<float> (3.0f, 3.0f, (float) TrackStrip::width, 40.0f),
                                             juce::Rectangle<float> (8.0f, 3.0f, acrossLength, (float) TrackStrip::width) })
                    {
                        const TrackMarkSpec mark { .area = area, .colour = hue, .ground = ground };
                        const auto width = (int) std::ceil (area.getRight() + 3.0f), height = (int) std::ceil (area.getBottom() + 3.0f);
                        const auto image =
                            paintOn (ground, juce::roundToInt ((float) width * scale), juce::roundToInt ((float) height * scale),
                                     [&] (juce::Graphics& g)
                                     {
                                         g.addTransform (juce::AffineTransform::scale (scale));
                                         drawTrackMark (g, look, p, mark);
                                     });
                        const auto outline = getTrackMarkOutline (look, mark);
                        auto readable = 0;

                        for (int y = 0; y < image.getHeight(); ++y)
                            for (int x = 0; x < image.getWidth(); ++x)
                                if (outline.contains (((float) x + 0.5f) / scale, ((float) y + 0.5f) / scale)
                                    && getContrastRatio (image.getPixelAt (x, y), ground) >= 3.0)
                                    ++readable;

                        const auto needed = juce::roundToInt ((area.getWidth() + area.getHeight()) * scale);
                        CAPTURE (readable);
                        CAPTURE (needed);
                        CHECK (readable >= needed);
                    }
                }

                // Down, running on past its foot: its last row is its fill all across its middle, no edge there.
                const TrackMarkSpec runsOn { .area = { 3.0f, 3.0f, (float) TrackStrip::width, 20.0f },
                                             .colour = hue,
                                             .ground = ground,
                                             .runsOnAfter = true };
                const auto image = paintOn (ground, 12, 23, [&] (juce::Graphics& g) { drawTrackMark (g, look, p, runsOn); });
                CHECK (image.getPixelAt (5, 22) == hue);
            }
        }
    }
}

TEST_CASE ("A track's mark drawn as rounded rectangles cut at its area paints what its outline filled and its edge clipped to "
           "it painted wherever its fill covers a pixel whole, its ends its own or running on, down and across, at 100 % and 125 %")
{
    // drawTrackMark() draws no path: its fill and its edge as rounded rectangles, an end that runs on drawn past its area and
    // cut square at it. The same mark drawn from its outline (getTrackMarkOutline()): the outline filled, and its edge (the
    // outline a pixel inside it, run on past each end that runs on) stroked and clipped to the outline.
    const auto byOutline = [] (juce::Graphics& g, Look look, const Palette& p, const TrackMarkSpec& mark)
    {
        const auto outline = getTrackMarkOutline (look, mark);
        g.setColour (mark.colour);
        g.fillPath (outline);

        if (const auto edge = getTrackMarkEdge (p, mark.colour, mark.ground))
        {
            const auto down = mark.area.getHeight() >= mark.area.getWidth();
            const auto past = 2.0f * SwitchTint::edge;
            auto inside = mark;
            inside.area = mark.area.reduced (SwitchTint::edge / 2.0f);

            if (mark.runsOnBefore)
                inside.area = down ? inside.area.withTop (mark.area.getY() - past) : inside.area.withLeft (mark.area.getX() - past);

            if (mark.runsOnAfter)
                inside.area =
                    down ? inside.area.withBottom (mark.area.getBottom() + past) : inside.area.withRight (mark.area.getRight() + past);

            juce::Path stroke;
            juce::PathStrokeType (SwitchTint::edge).createStrokedPath (stroke, getTrackMarkOutline (look, inside));
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (outline);
            g.setColour (*edge);
            g.fillPath (stroke);
        }
    };

    for (const auto theme : everyTheme)
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto look = getLook (theme);
        const auto hue = getTrackHue (phazite::TrackColourKey::yellow, theme); // a pale one, edged in every light mode

        for (const auto scale : { 1.0f, 1.25f })
        {
            CAPTURE (scale);

            for (const auto& area : { juce::Rectangle<float> (3.0f, 3.0f, (float) TrackStrip::width, 30.0f),
                                      juce::Rectangle<float> (3.0f, 3.0f, acrossLength, (float) TrackStrip::width) })
            {
                for (const auto& [before, after] :
                     { std::pair { false, false }, std::pair { true, false }, std::pair { false, true }, std::pair { true, true } })
                {
                    CAPTURE (area.toString());
                    CAPTURE (before);
                    CAPTURE (after);
                    const TrackMarkSpec mark { .area = area,
                                               .colour = hue,
                                               .ground = p.surface,
                                               .runsOnBefore = before,
                                               .runsOnAfter = after };
                    // Each in the bounds of its row (a header's, a lane's), which an end that runs on reaches: cut there by the
                    // row's clip, as the window cuts it, whether or not the mark cuts it.
                    const auto size = juce::roundToInt (40.0f * scale);
                    const auto down = area.getHeight() >= area.getWidth();
                    const auto row = (down ? juce::Rectangle<float> (0.0f, area.getY(), 40.0f, area.getHeight())
                                           : juce::Rectangle<float> (area.getX(), 0.0f, area.getWidth(), 40.0f))
                                         .toNearestInt();
                    const auto paint = [&] (auto&& draw)
                    {
                        return paintOn (p.surface, size, size,
                                        [&] (juce::Graphics& g)
                                        {
                                            g.addTransform (juce::AffineTransform::scale (scale));
                                            g.reduceClipRegion (row);
                                            draw (g);
                                        });
                    };

                    const auto drawn = paint ([&] (juce::Graphics& g) { drawTrackMark (g, look, p, mark); });
                    const auto expected = paint ([&] (juce::Graphics& g) { byOutline (g, look, p, mark); });
                    const auto fillOnly = paint ([&] (juce::Graphics& g) { fillTrackMark (g, look, mark, hue); });

                    // The pixels a run-on end lies within at 125 %: the row's clip, which the window's component has too, takes
                    // the whole pixel there (and the next row's covers it again), where the outline's square end took a share.
                    const auto isSeam = [&] (int x, int y)
                    {
                        const auto at = [scale] (float edge) { return (int) std::floor (edge * scale); };
                        const auto along = down ? y : x;
                        const auto start = down ? area.getY() : area.getX(), end = down ? area.getBottom() : area.getRight();
                        return (before && along == at (start)) || (after && along == at (end));
                    };

                    auto checked = 0, differ = 0;

                    for (int y = 0; y < size; ++y)
                    {
                        for (int x = 0; x < size; ++x)
                        {
                            // Wherever the fill covers a pixel whole, the same pixel: the edge lies inside the fill, so that cut
                            // at the area it is cut at the outline. Where the fill covers a pixel in part (at a round end), the
                            // clip to the outline thinned the edge there by that share again, and the rectangle doesn't.
                            if (fillOnly.getPixelAt (x, y) != hue || isSeam (x, y))
                                continue;

                            ++checked;

                            if (drawn.getPixelAt (x, y) != expected.getPixelAt (x, y))
                                ++differ;
                        }
                    }

                    CHECK (differ == 0);
                    CHECK (checked > juce::roundToInt (area.getWidth() * area.getHeight() * scale * scale / 2.0f));
                }
            }
        }
    }
}

TEST_CASE ("A track's arm and its mute and solo switch's key are a pair, out and lit, and neither lit has an edge in another colour")
{
    // The owner (2026-12-16): the switch for mute and solo was smaller than the arm beside it, and lit on an edge of the
    // background colour, black in the dark; (2026-12-20) its key drawn as large as it takes clicks overshadowed the arm; and
    // (2026-12-22) "the record switches need to match that size as well". Each painted at a track's size (a header's, a
    // strip's) and at the largest on a track header's tint: the box of what the switch paints the same out and lit, its key
    // (getSwitchKey()), and the arm's light as large, on the same pixels; and no pixel of the lit arm, nor of the lit key's
    // edge, in the background's colour. Slate's glows left out: what reaches past the light is its glow.
    const GlowsLeftOut noGlows;

    for (const auto theme : stateThemes)
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto header = getLiftedSurface (p.surface, theme, Lift::selected); // a selected header's

        for (const auto size : { TrackHeight::collapsed - 1, SwitchTint::trackHitSize })
        {
            CAPTURE (size);
            const auto onHeader = [&] (const juce::Image& image)
            {
                juce::Image ground (juce::Image::ARGB, size, size, true, juce::SoftwareImageType());
                juce::Graphics g (ground);
                g.fillAll (header);
                g.drawImageAt (image, 0, 0);
                return ground;
            };

            const auto paintClear = [&] (const PaintedButton::Painter& painter)
            {
                PaintedButton button { painter };
                button.setLookAndFeel (&lookAndFeel);
                button.setSize (size, size);
                juce::Image image (juce::Image::ARGB, size, size, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (image);
                    button.paintEntireComponent (g, false);
                }
                button.setLookAndFeel (nullptr);
                return onHeader (image);
            };

            const auto box = [&] (const juce::Image& image)
            {
                juce::Rectangle<int> painted;

                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x)
                        if (image.getPixelAt (x, y) != header)
                            painted = painted.getUnion ({ x, y, 1, 1 });

                return painted;
            };

            const auto armOut = paintClear ([] (juce::Graphics& g, const juce::Button& b, bool o, bool d)
                                            { paintArmLamp (g, b, false, o, d, std::nullopt); });
            const auto armed = paintClear ([] (juce::Graphics& g, const juce::Button& b, bool o, bool d)
                                           { paintArmLamp (g, b, true, o, d, std::nullopt); });
            TintedIcon power { Icon::power }; // the switch's symbol, which a switch keeps
            const auto playing = paintClear ([&power] (juce::Graphics& g, const juce::Button& b, bool o, bool d)
                                             { paintMuteSoloLight (g, b, power, phazite::MuteSolo {}, o, d); });
            const auto muted = paintClear ([&power] (juce::Graphics& g, const juce::Button& b, bool o, bool d)
                                           { paintMuteSoloLight (g, b, power, phazite::MuteSolo { .muted = true }, o, d); });

            const auto key = getSwitchKey ({ size, size });
            CAPTURE (key.toString());
            CAPTURE (box (playing).toString());
            CAPTURE (box (muted).toString());
            CHECK (! box (armed).isEmpty());
            CHECK (box (armOut) == box (armed));
            // The key, and a pixel under it where the look's key casts a shadow (Porcelain's light tile, Slate's stone).
            const auto isKey = [&key] (juce::Rectangle<int> painted)
            { return painted == key || painted == key.withHeight (key.getHeight() + 1); };
            CHECK (isKey (box (playing)));
            CHECK (isKey (box (muted)));
            CHECK (box (armed) == key);

            const auto nearlyAsLight = getContrastRatio (header, p.background) < 1.15;
            const auto isNearBackground = [&p] (juce::Colour pixel)
            {
                return std::abs (pixel.getRed() - p.background.getRed()) + std::abs (pixel.getGreen() - p.background.getGreen())
                           + std::abs (pixel.getBlue() - p.background.getBlue())
                       < 24;
            };

            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x)
                {
                    const auto pixel = armed.getPixelAt (x, y);
                    CHECK_FALSE ((isNearBackground (pixel) && ! nearlyAsLight)); // on a header as light, a softened edge is too
                }

            // The lit key's edge: its outermost pixels, but for its rounded corners'.
            for (int i = key.getX() + (int) cornerRadius; i < key.getRight() - (int) cornerRadius; ++i)
                for (const auto& at : { juce::Point (i, key.getY()), juce::Point (i, key.getBottom() - 1), juce::Point (key.getX(), i),
                                        juce::Point (key.getRight() - 1, i) })
                {
                    const auto pixel = playing.getPixelAt (at.x, at.y);
                    CHECK_FALSE ((isNearBackground (pixel) && ! nearlyAsLight)); // on a header as light, a softened edge is too
                }
        }
    }
}

TEST_CASE ("A fader's groove is Porcelain's inset shade in Porcelain, its value part in its colour; Classic's and Slate's in the "
           "control border")
{
    const auto groove = juce::Rectangle<float> (8.0f, 0.0f, 4.0f, 60.0f);
    const auto value = groove.withTop (30.0f);

    for (const auto theme : stateThemes)
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto image = paintOn (p.surface, 20, 60, [&] (juce::Graphics& g)
                                    { drawGroove (g, getLook (theme), p, { .groove = groove, .value = value, .colour = p.accent }); });
        const auto isAbout = [] (juce::Colour a, juce::Colour b)
        { return std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue()) <= 6; };
        const auto empty = image.getPixelAt (10, 15), filled = image.getPixelAt (10, 45);
        CHECK (isAbout (filled, p.surface.overlaidWith (p.accent)));
        CHECK (isAbout (empty, getLook (theme) == Look::porcelain
                                   ? p.surface.overlaidWith (juce::Colours::black.withAlpha (isLightTheme (theme) ? Porcelain::grooveLight
                                                                                                                  : Porcelain::grooveDark))
                                   : p.surface.overlaidWith (p.controlBorder)));
    }
}

TEST_CASE ("A plate within a panel's card nests its corners in the card's: the card's corner less its gap, never less than a "
           "control's")
{
    // The owner, 2026-12-17, of the mixer's strips: "should tracks in the mixer have rounded corners more like the main panels?"
    // Porcelain's from its plate's, Slate's from its card's cut square, no less than a control's cut as its shapes are; Classic's
    // cards have none, and its plates keep a control's.
    CHECK (getNestedCorner (Look::classic, 2.0f) == doctest::Approx (cornerRadius));
    CHECK (getNestedCorner (Look::classic, 0.0f) == doctest::Approx (cornerRadius));
    CHECK (getNestedCorner (Look::porcelain, 2.0f) == doctest::Approx (Porcelain::plateRadius - 2.0f));
    CHECK (getNestedCorner (Look::porcelain, 0.0f) == doctest::Approx (Porcelain::plateRadius));
    CHECK (getNestedCorner (Look::porcelain, Porcelain::plateRadius) == doctest::Approx (cornerRadius));
    CHECK (getNestedCorner (Look::slate, 0.0f) == doctest::Approx (Slate::plateCorner));
    CHECK (getNestedCorner (Look::slate, 2.0f)
           == doctest::Approx (std::max (Slate::plateCorner - 2.0f, getShapeCorner (Look::slate, cornerRadius))));
    CHECK (getNestedCorner (Look::slate, Slate::plateCorner) == doctest::Approx (getShapeCorner (Look::slate, cornerRadius)));
}

TEST_CASE ("A switch's key draws the same pixels moved by whole pixels, across 512 pixels down and along, in every look, dark "
           "and light, off, on, soloed and focused, at 100%, 150% and 200%; and its symbol's pictures are made once a kind")
{
    // The playlist's rows scrolled by whole pixels drew a key's corner otherwise as it crossed 512 pixels down the window
    // (2026-12-20, tests/ScrollingFrameTests.cpp): JUCE's rounded rectangle, moved where it is drawn before it is flattened,
    // rounds by where it is. Each key, its symbol, its edges, its ring and its focus outline painted by the software renderer
    // with its component at whole-pixel places from 400 to 1100 pixels down and from 400 to 680 along (each scale's 512 and
    // more between), each the first moved there, to the pixel: at 100 % and 200 % a pixel apart, at 150 % two (three of the
    // screen's), the least move that lands on its whole pixels there. JUCE workaround 77 (docs/juce-workarounds.md)
    struct PaintedKey : juce::Component
    {
        PowerSymbolState state;
        TintedIcon symbol { Icon::power };

        void paint (juce::Graphics& g) override { paintPowerSymbol (g, *this, symbol, state); }
    };

    struct State
    {
        const char* name;
        PowerSymbolState state;
        bool focused;
    };

    // not user text in the block below: the states' names, for the test's messages alone
    const State states[] { { "off", {}, false },
                           { "on", { .lit = true }, false },
                           { "soloed", { .lit = true, .light = SwitchLight::soloed, .ringed = true }, false },
                           { "focused", {}, true } };

    // The places, so many pixels apart (7 at whole scales; 14 at 150 %, even, so that each lands on whole pixels there).
    const auto getPlaces = [] (int apart)
    {
        std::vector<juce::Point<int>> places;

        for (int y = 400; y <= 1100; y += apart)
            places.push_back ({ 20, y });

        for (int x = 400; x <= 680; x += apart)
            places.push_back ({ x, 40 });

        return places;
    };

    juce::Image image (juce::Image::ARGB, 2 * 720, 2 * 1140, true, juce::SoftwareImageType());
    const auto sameAs = [] (const juce::Image& a, const juce::Image& b)
    {
        const juce::Image::BitmapData first (a, juce::Image::BitmapData::readOnly), second (b, juce::Image::BitmapData::readOnly);

        for (int y = 0; y < a.getHeight(); ++y)
            if (std::memcmp (first.getLinePointer (y), second.getLinePointer (y), (size_t) (a.getWidth() * first.pixelStride)) != 0)
                return false;

        return true;
    };

    for (const auto theme : stateThemes)
    {
        CAPTURE (getThemeName (theme));
        LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto background = lookAndFeel.getPalette().surface;
        juce::Component parent;
        parent.setLookAndFeel (&lookAndFeel);
        parent.setSize (720, 1140);
        PaintedKey key;
        key.setSize (SwitchTint::trackHitSize, SwitchTint::trackHitSize);
        parent.addAndMakeVisible (key);

        const auto paintAt = [&] (juce::Point<int> place, float scale)
        {
            key.setTopLeftPosition (place);
            const auto area = (key.getBounds().expanded (4).toFloat() * scale).getSmallestIntegerContainer();

            {
                juce::Graphics g (image);
                g.reduceClipRegion (area);
                g.fillAll (background);
                g.addTransform (juce::AffineTransform::scale (scale));
                parent.paintEntireComponent (g, false);
            }

            return image.getClippedImage (area).createCopy();
        };

        for (const auto& state : states)
        {
            CAPTURE (std::string (state.name));
            key.state = state.state;

            if (state.focused)
                setShownFocused (key);

            for (const auto scale : { 1.0f, 1.5f, 2.0f })
            {
                CAPTURE (scale);
                juce::Image first;
                auto moved = 0;

                for (const auto place : getPlaces (juce::exactlyEqual (scale, 1.5f) ? 14 : 7))
                {
                    const auto painted = paintAt (place, scale);

                    if (! first.isValid())
                    {
                        first = painted;
                    }
                    else if (! sameAs (first, painted) && moved++ == 0)
                    {
                        juce::Point<int> pixel { -1, -1 };

                        for (int y = 0; y < first.getHeight() && pixel.x < 0; ++y)
                            for (int x = 0; x < first.getWidth(); ++x)
                                if (first.getPixelAt (x, y) != painted.getPixelAt (x, y))
                                {
                                    pixel = { x, y };
                                    break;
                                }

                        MESSAGE ("first drawn otherwise at " << place.toString() << ", its pixel " << pixel.toString() << " of "
                                                             << painted.getWidth() << " x " << painted.getHeight());
                    }
                }

                CHECK (moved == 0);
            }

            // Scrolled a pixel at a time at 150 %, its symbol starts at one of two places within a pixel of the screen: once
            // a picture is kept for each, scrolling on makes none (a review, 2026-12-20: one kept by each switch was made
            // again at nearly every frame).
            for (int y = 600; y < 612; ++y)
                paintAt ({ 20, y }, 1.5f);

            const auto made = getIconPicturesMade();

            for (int y = 612; y < 640; ++y)
                paintAt ({ 20, y }, 1.5f);

            CHECK (getIconPicturesMade() == made);
        }

        parent.removeAllChildren();
        parent.setLookAndFeel (nullptr);
    }
}
