// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModulatorEditor.h"
#include "DeviceGraph.h"
#include "DeviceLayout.h"
#include "GraphDot.h"
#include "ParameterControls.h"
#include "WavePicture.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"
#include "model/commands/SongGesture.h"
#include "player/modulation/PlayedModulators.h"
#include "ui/components/ValueText.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <array>
#include <optional>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int titleHeight = 24, graphHeight = 64, envelopeHeight = 96, leastGraphHeight = 40;
    constexpr int leastWidth = 4 * compactKnobSize + 3 * Space::m; // its pictures', at least four knobs' cells wide
    constexpr double scopeSeconds = 2.0;
    constexpr int keyRunMilliseconds = 500;               // a run of arrow presses on the envelope ends after this long without one
    constexpr float keyStep = 0.05f, fineKeyStep = 0.01f; // of a point's level or time, or a line's bend, a press

    // The order each kind's parameters show in, by their IDs, and in how many columns: how it moves (its wave, its type),
    // then how fast, then how far. A breakpoint envelope's points are its picture's, not here; a macro shows its one knob.
    struct Grid
    {
        juce::StringArray ids;
        int columns = 4;
    };

    // not user text in the block below: the modulators' parameters' IDs, as projects save them
    Grid getGrid (ModulatorType type)
    {
        switch (type)
        {
            case ModulatorType::lfo:
                return { { "wave", "syncType", "rate", "rateType", "depth", "bipolar", "phase", "offset" }, 4 };
            case ModulatorType::envelopeFollower:
                return { { "gainDb", "attack", "hold", "release", "lowPassEnabled", "lowPassFrequency", "highPassEnabled",
                           "highPassFrequency", "depth", "offset" },
                         4 };
            case ModulatorType::steps:
                return { { "syncType", "numSteps", "rate", "rateType", "depth" }, 5 };
            case ModulatorType::random:
                return { { "shape", "smooth", "syncType", "rate", "rateType", "depth", "stepDepth", "bipolar" }, 3 };
            case ModulatorType::breakpoints:
                return { { "syncType", "rate", "rateType", "numActivePoints", "depth", "bipolar" }, 3 };
            case ModulatorType::noteFollower:
                return { { "type", "mode", "relativeRoot", "relativeSpread" }, 4 };
            case ModulatorType::macro:
                break;
        }

        return { {}, 1 };
    }

    // When a parameter does something, as a test of the modulator's values, by the places of the parameters it reads (-1
    // where it has none): a follower's filter's frequency while its filter is on, a note follower's root and range while it
    // follows relatively, a random source's Smooth while its Shape glides at all (at 0 it holds each value, unsmoothed).
    // None for one that always does.
    // not user text in the block below: the modulators' parameters' IDs, as projects save them
    ParameterEntry::Test getRelevance (ModulatorType type, const juce::String& id, const juce::StringArray& ids)
    {
        const auto whileOn = [&ids] (const char* switchID) -> ParameterEntry::Test
        {
            const auto place = ids.indexOf (switchID);
            return [place] (const std::vector<float>& values)
            { return juce::isPositiveAndBelow (place, (int) values.size()) && devices::isOn (values[(size_t) place]); };
        };

        if (type == ModulatorType::envelopeFollower && id == "lowPassFrequency")
            return whileOn ("lowPassEnabled");

        if (type == ModulatorType::envelopeFollower && id == "highPassFrequency")
            return whileOn ("highPassEnabled");

        if (type == ModulatorType::noteFollower && (id == "relativeRoot" || id == "relativeSpread"))
            return whileOn ("mode"); // Relative, its second choice

        if (type == ModulatorType::random && id == "smooth")
        {
            const auto place = ids.indexOf ("shape");
            return [place] (const std::vector<float>& values)
            { return juce::isPositiveAndBelow (place, (int) values.size()) && values[(size_t) place] > 0.0f; };
        }

        return nullptr;
    }

    // Where a value from -1 to 1 (or 0 to 1) is in an area, from its bottom to its top.
    float valueToY (juce::Rectangle<float> area, float value, bool bipolar)
    {
        const auto proportion = bipolar ? (value + 1.0f) / 2.0f : value;
        return area.getBottom() - juce::jlimit (0.0f, 1.0f, proportion) * area.getHeight();
    }
} // namespace

//==============================================================================
// The modulator's output over the last seconds, newest at the right.
struct ModulatorEditor::Scope : public juce::Component
{
    Scope (ProjectContext& c, ModulatorID m)
        : context (c),
          modulator (m)
    {
        setTitle (words::modulatorEditor::titles::output);
        setInterceptsMouseClicks (false, false);
    }

    // Repainted when what it shows moved: a modulator at rest moves nothing (docs/archive/performance-audit.md, section 8).
    void refresh()
    {
        auto now = getModulatorOutput (context, modulator, scopeSeconds);
        const auto nowBipolar = isBipolar (context, modulator);

        if (now != values || nowBipolar != bipolar)
        {
            values = std::move (now);
            bipolar = nowBipolar;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (area, getShapeCorner (*this, cornerRadius));

        // The middle, where a bipolar modulator moves nothing.
        g.setColour (p.border.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (valueToY (area, 0.0f, bipolar)), area.getX(), area.getRight());

        if (values.size() < 2)
            return;

        juce::Path line;

        for (size_t i = 0; i < values.size(); ++i)
        {
            const juce::Point<float> at (area.getX() + area.getWidth() * (float) i / (float) (values.size() - 1),
                                         valueToY (area, values[i], bipolar));

            if (i == 0)
                line.startNewSubPath (at);
            else
                line.lineTo (at);
        }

        g.setColour (p.modulation);
        g.strokePath (line, juce::PathStrokeType (GraphTint::curveWidth));
    }

    ProjectContext& context;
    const ModulatorID modulator;
    std::vector<float> values;
    bool bipolar = false;
};

//==============================================================================
// A step sequencer's steps, as bars from the middle (each from -1 to 1): a click sets the step under it, and a drag each
// step it passes, as one undo step, each as high as the pointer: the crosshair over them, the step under it lit.
struct ModulatorEditor::Steps : public juce::Component
{
    Steps (ProjectContext& c, ModulatorID m)
        : context (c),
          modulator (m)
    {
        setTitle (words::modulatorEditor::titles::steps);
        setDescription (words::modulatorEditor::descriptions::clickAStepTo);
        setMouseCursor (juce::MouseCursor::CrosshairCursor);

        // Escape: the steps as they were, nothing to redo.
        drag.onCancelled = [this]
        {
            if (gesture != nullptr)
                gesture->rollBack();

            gesture = nullptr;
            refresh();
        };
    }

    void refresh()
    {
        if (auto now = getSteps (context, modulator); now != values)
        {
            values = std::move (now);
            repaint();
        }
    }

    juce::Rectangle<float> getStepArea (int index) const
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto width = area.getWidth() / (float) juce::jmax (1, (int) values.size());
        return { area.getX() + width * (float) index, area.getY(), width, area.getHeight() };
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (area, getShapeCorner (*this, cornerRadius));

        const auto middle = valueToY (area, 0.0f, true);

        for (int i = 0; i < (int) values.size(); ++i)
        {
            const auto step = getStepArea (i).reduced (1.0f, 0.0f);
            const auto y = valueToY (area, values[(size_t) i], true);
            const auto bar = juce::Rectangle<float>::leftTopRightBottom (step.getX(), std::min (y, middle), step.getRight(),
                                                                         std::max (y, middle) + 1.0f);
            g.setColour (p.modulation);
            g.fillRect (bar);

            if (i == hovered)
                paintLitRing (g, p, bar, 0.0f);
        }

        g.setColour (p.border.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (middle), area.getX(), area.getRight());
    }

    // The step under a place across, or -1.
    int findStep (float x) const
    {
        for (int i = 0; i < (int) values.size(); ++i)
            if (getStepArea (i).getHorizontalRange().contains (x))
                return i;

        return -1;
    }

    void setAt (juce::Point<float> position)
    {
        const auto i = findStep (position.x);
        setHovered (i);

        if (i < 0)
            return;

        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto value = 1.0f - 2.0f * juce::jlimit (0.0f, 1.0f, (position.y - area.getY()) / std::max (1.0f, area.getHeight()));
        setStep (context, modulator, i, value);
        refresh();
    }

    void setHovered (int step)
    {
        if (step != hovered)
        {
            hovered = step;
            repaint();
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { setHovered (findStep (e.position.x)); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        gesture = std::make_unique<SongGesture> (context, words::modulatorEditor::texts::changeSteps);
        drag.take (std::vector<ParameterHandle*>()); // for Escape, which takes the gesture back
        setAt (e.position);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag.isTaken())
            setAt (e.position);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        drag.end();
        gesture = nullptr;
    }

    ProjectContext& context;
    const ModulatorID modulator;
    std::vector<float> values;
    std::unique_ptr<SongGesture> gesture; // a drag's one undo step
    graph::HandleDrag drag { *this };
    int hovered = -1; // the step under the pointer, lit
};

//==============================================================================
// A breakpoint envelope's points over its cycle: from its start level through each point to the last, the rest of the
// cycle holding there, each line bent by its curve as the envelope plays it. A point drags (the start up and down, the
// others along too, between their neighbours); the hollow handle in a line's middle drags up or down to bend it, as
// most envelope editors bend theirs (none found bends with the wheel, which scrolls the view around it: docs/design.md,
// B123); a double-click on a line straightens it. Shift drags finely, as on knobs, and may be pressed or let go in the
// middle without a jump. Each drag is one undo step, and what it moves shows in the picture's corner; a right-click on a
// point or a handle shows its parameters' menus, whose Type a Value... types one there. From the keyboard, Left and Right
// choose a point, ringed; with Shift, or Ctrl finely, the arrows move it, and with Alt Up and Down bend the line that ends
// at it, each run of presses one undo step. These are its points' only controls.
struct ModulatorEditor::Breakpoints : public juce::Component,
                                      public juce::TooltipClient,
                                      private juce::Timer
{
    Breakpoints (ProjectContext& c, ModulatorID m)
        : context (c),
          modulator (m)
    {
        setTitle (words::modulatorEditor::titles::breakpoints);
        setDescription (words::modulatorEditor::descriptions::theEnvelopesPointsOver);
        setWantsKeyboardFocus (true);

        // not user text: the stages' parameters' IDs ("stageOneValue"), by their numbers in words
        static constexpr const char* stages[] = { "Zero", "One", "Two", "Three", "Four" };

        for (int i = 0; i <= maxPoints; ++i)
        {
            const auto stage = juce::String ("stage") + stages[i];
            // not user text: as above
            levels[(size_t) i] = getModulatorParameter (context, modulator, stage + "Value");

            if (i > 0)
            {
                // not user text: as above
                times[(size_t) i] = getModulatorParameter (context, modulator, stage + "Time");
                // not user text: as above
                curves[(size_t) i] = getModulatorParameter (context, modulator, stage + "Curve");
            }
        }

        drag.onCancelled = [this]
        {
            refresh();
            repaint();
        };

        count = getModulatorParameter (context, modulator, "numActivePoints");
        drag.makeHandles = [this] { return makeHandles(); };
        drag.handlesMoved = [this] { return getShape() != placed; };
    }

    ~Breakpoints() override { endKeyRun(); }

    static constexpr int maxPoints = 4;

    // What a press takes: a point, or the handle that bends the line ending at a point.
    struct Target
    {
        enum Kind
        {
            point,
            bend
        } kind = point;

        int index = 0;
    };

    // A target as a handle, by its id, and back.
    static int getID (Target target) { return 2 * target.index + (target.kind == Target::bend ? 1 : 0); }
    static Target getTarget (int handleID) { return { handleID % 2 == 1 ? Target::bend : Target::point, handleID / 2 }; }

    int getCount() const { return juce::jlimit (1, maxPoints, juce::roundToInt (count.getBaseValue())); }
    float getTime (int i) const { return i == 0 ? 0.0f : juce::jlimit (0.0f, 1.0f, times[(size_t) i].getBaseValue()); }
    float getLevel (int i) const { return juce::jlimit (0.0f, 1.0f, levels[(size_t) i].getBaseValue()); }
    float getCurve (int i) const { return curves[(size_t) i].getBaseValue(); }

    juce::Rectangle<float> getArea() const { return getLocalBounds().toFloat().reduced (GraphTint::handleRadius * 1.5f + 1.0f); }

    juce::Point<float> toScreen (juce::Point<float> timeAndLevel) const
    {
        const auto area = getArea();
        return { area.getX() + timeAndLevel.x * area.getWidth(), area.getBottom() - timeAndLevel.y * area.getHeight() };
    }

    juce::Point<float> getPointPosition (int i) const { return toScreen ({ getTime (i), getLevel (i) }); }

    // Where the line that ends at point i (from 1) is, a part of the way along it, as the breakpoint modulator bends it: its
    // curve, from -0.5 to 0.5, is half the ease of devices/dsp/Math.h (getEasedProgress()).
    juce::Point<float> getAlong (int i, float along) const
    {
        const auto ease = std::clamp ((double) getCurve (i) * 2.0, -1.0, 1.0);
        const auto progress = (float) devices::dsp::getEasedProgress (along, ease);
        return { getTime (i - 1) + (getTime (i) - getTime (i - 1)) * along,
                 getLevel (i - 1) + (getLevel (i) - getLevel (i - 1)) * progress };
    }

    // The middle of the line that ends at point i (from 1), where its handle is.
    juce::Point<float> getBendPosition (int i) const { return toScreen (getAlong (i, 0.5f)); }

    // How the curve of the line ending at point i changes to bend it up: lower for a rising line, higher for a falling one.
    float getUpward (int i) const { return getLevel (i) >= getLevel (i - 1) ? -1.0f : 1.0f; }

    // What it draws: its count of points, and each point's level, time and curve, as set by hand.
    using Shape = std::array<float, 1 + 3 * (maxPoints + 1)>;

    Shape getShape() const
    {
        Shape now {};
        now[0] = count.getBaseValue();

        for (int i = 0; i <= maxPoints; ++i)
        {
            now[(size_t) (1 + 3 * i)] = getLevel (i);
            now[(size_t) (2 + 3 * i)] = getTime (i);
            now[(size_t) (3 + 3 * i)] = i > 0 ? getCurve (i) : 0.0f;
        }

        return now;
    }

    // Repainted when what it draws moved, the point chosen kept among those there are.
    void refresh()
    {
        if (const auto now = getShape(); now != shown)
        {
            shown = now;
            chosen = std::min (chosen, getCount());
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), getShapeCorner (*this, cornerRadius));

        juce::Path line;
        line.startNewSubPath (getPointPosition (0));

        // Each line in short pieces, as it bends.
        constexpr int pieces = 24;

        for (int i = 1; i <= getCount(); ++i)
            for (int k = 1; k <= pieces; ++k)
                line.lineTo (toScreen (getAlong (i, (float) k / (float) pieces)));

        line.lineTo (toScreen ({ 1.0f, getLevel (getCount()) })); // the rest of the cycle, holding
        g.setColour (p.modulation);
        g.strokePath (line, juce::PathStrokeType (GraphTint::curveWidth));

        for (int i = 0; i <= getCount(); ++i)
        {
            paintHandle (g, p, { Target::point, i }, getPointPosition (i));

            if (i > 0)
                paintHandle (g, p, { Target::bend, i }, getBendPosition (i));
        }

        // The point chosen from the keyboard, while the keys are the picture's.
        if (hasKeyboardFocus (false) && juce::isPositiveAndNotGreaterThan (chosen, getCount()))
            paintLitRing (g, p, getPointPosition (chosen), GraphTint::handleRadius * 1.5f);

        // What the point or handle under the pointer or dragged moves: no control shows it.
        graph::paintReadout (g, p, getLocalBounds().toFloat(), drag.getReadout(), juce::Justification::topLeft);
    }

    // A point filled, a line's handle hollow; larger under the pointer and while dragged.
    void paintHandle (juce::Graphics& g, const Palette& p, Target target, juce::Point<float> at) const
    {
        const auto radius = drag.isLit (getID (target)) ? GraphTint::handleRadius * 1.5f : GraphTint::handleRadius;
        const auto dot = juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (at);
        g.setColour (p.surfaceRaised);
        g.fillEllipse (dot.expanded (1.0f));
        g.setColour (p.modulation);

        if (target.kind == Target::point)
            g.fillEllipse (dot);
        else
            g.drawEllipse (dot.reduced (GraphTint::handleOutline / 2.0f), GraphTint::handleOutline);
    }

    // What a point moves (the start its level alone), and what a line's handle does: its bend.
    std::vector<ParameterHandle*> getMoved (Target target)
    {
        const auto i = (size_t) target.index;

        if (target.kind == Target::bend)
            return { &curves[i] };

        return i == 0 ? std::vector<ParameterHandle*> { &levels[i] } : std::vector<ParameterHandle*> { &levels[i], &times[i] };
    }

    // The point or handle nearest the pointer, if one is near enough to take (of two as near, the later: a line's handle over
    // the point before it). The start and the lines' handles move up and down only, which the pointer shows; the others both
    // ways. A double-click on a point does nothing, and on a line's handle straightens the line (mouseDoubleClick()).
    std::vector<graph::Handle> makeHandles()
    {
        placed = getShape();
        std::vector<graph::Handle> handles;
        handles.reserve ((size_t) (2 * maxPoints + 1));

        for (int i = 0; i <= getCount(); ++i)
        {
            handles.push_back ({ .id = getID ({ Target::point, i }),
                                 .parameters = getMoved ({ Target::point, i }),
                                 .at = getPointPosition (i),
                                 .reach = GraphTint::grabDistance,
                                 .cursor = i == 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::DraggingHandCursor,
                                 .revertsOnDoubleClick = false });

            if (i > 0)
                handles.push_back ({ .id = getID ({ Target::bend, i }),
                                     .parameters = getMoved ({ Target::bend, i }),
                                     .at = getBendPosition (i),
                                     .reach = GraphTint::grabDistance,
                                     .cursor = juce::MouseCursor::UpDownResizeCursor,
                                     .revertsOnDoubleClick = false });
        }

        return handles;
    }

    std::optional<Target> findTarget (juce::Point<float> position) const
    {
        const auto* handle = drag.findAt (position);
        return handle != nullptr ? std::optional<Target> (getTarget (handle->id)) : std::nullopt;
    }

    std::optional<Target> getDragged() const
    {
        const auto id = drag.getDragged();
        return id.has_value() ? std::optional<Target> (getTarget (*id)) : std::nullopt;
    }

    // The line under a place across the picture, by the point it ends at; 0 past the last point, where the level holds.
    int findLine (float x) const
    {
        for (int i = 1; i <= getCount(); ++i)
            if (x <= getPointPosition (i).x)
                return i;

        return 0;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        // A run of arrow presses is a step of its own, which nothing the mouse does joins: any press ends it.
        endKeyRun();

        if (e.mods.isPopupMenu())
            return;

        // Each from its value set by hand (graph::HandleDrag); a point's level first, whose gesture holds the step, which the
        // time's joins.
        if (const auto* handle = drag.findAt (e.position))
            drag.take (*handle);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto dragged = getDragged();

        if (! dragged.has_value() || ! drag.isTaken())
            return;

        const auto area = getArea();
        const auto moved = drag.getMoved (e);
        const auto up = -moved.y / std::max (1.0f, area.getHeight());
        const auto i = dragged->index;

        if (dragged->kind == Target::bend)
        {
            drag.set (0, drag.getStart (0) + getUpward (i) * up);
        }
        else
        {
            drag.set (0, juce::jlimit (0.0f, 1.0f, drag.getStart (0) + up));

            if (i > 0)
            {
                const auto along = moved.x / std::max (1.0f, area.getWidth());
                const auto earliest = getTime (i - 1), latest = i < getCount() ? getTime (i + 1) : 1.0f;
                drag.set (1, juce::jlimit (earliest, std::max (earliest, latest), drag.getStart (1) + along));
            }
        }

        refresh();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

    // Straight again: the line under the pointer, or whose handle it is on. A double-click on a point itself does
    // nothing.
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        endKeyRun();
        const auto target = findTarget (e.position);

        if (target.has_value() && target->kind == Target::point)
            return;

        if (const auto i = target.has_value() ? target->index : findLine (e.position.x); i > 0)
        {
            curves[(size_t) i].setValue (0.0f);
            refresh();
        }
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    bool keyPressed (const juce::KeyPress& key) override
    {
        const auto code = key.getKeyCode();
        const auto across = code == juce::KeyPress::leftKey ? -1.0f : code == juce::KeyPress::rightKey ? 1.0f : 0.0f;
        const auto up = code == juce::KeyPress::downKey ? -1.0f : code == juce::KeyPress::upKey ? 1.0f : 0.0f;

        // Not the picture's: a run of arrow presses ends first, so that what the key does is a step of its own.
        if (juce::exactlyEqual (across, 0.0f) && juce::exactlyEqual (up, 0.0f))
        {
            endKeyRun();
            return false;
        }

        const auto mods = key.getModifiers();
        const auto step = mods.isCommandDown() ? fineKeyStep : keyStep;
        chosen = juce::jlimit (0, getCount(), std::max (0, chosen));

        // Alt with Up or Down bends the line that ends at the point chosen (the start has none).
        if (mods.isAltDown())
        {
            if (chosen == 0 || juce::exactlyEqual (up, 0.0f))
            {
                endKeyRun(); // what the key does elsewhere is a step of its own
                return false;
            }

            moveBy ({ Target::bend, chosen }, getUpward (chosen) * up * step, 0.0f);
            return true;
        }

        // Left and Right alone choose a point; Up and Down alone do nothing here.
        if (! mods.isShiftDown() && ! mods.isCommandDown())
        {
            endKeyRun();

            if (juce::exactlyEqual (across, 0.0f))
                return false;

            chosen = juce::jlimit (0, getCount(), chosen + (int) across);
            repaint();
            announce();
            return true;
        }

        moveBy ({ Target::point, chosen }, up * step, across * step);
        return true;
    }

    void focusGained (FocusChangeType) override
    {
        chosen = juce::jlimit (0, getCount(), std::max (0, chosen));
        repaint();
        announce();
    }

    void focusLost (FocusChangeType) override
    {
        endKeyRun();
        repaint();
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        // Screen readers read the chosen point's values as its value, which the arrow keys change.
        class Value final : public juce::AccessibilityTextValueInterface
        {
        public:
            explicit Value (Breakpoints& b)
                : breakpoints (b)
            {
            }

            bool isReadOnly() const override { return true; }

            juce::String getCurrentValueAsString() const override
            {
                const auto i = breakpoints.chosen;

                if (! juce::isPositiveAndNotGreaterThan (i, breakpoints.getCount()))
                    return {};

                auto described = breakpoints.getMoved ({ Target::point, i });

                if (i > 0)
                    described.push_back (&breakpoints.curves[(size_t) i]);

                return graph::describe (described);
            }

            void setValueAsString (const juce::String&) override {}

        private:
            Breakpoints& breakpoints;
        };

        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::slider, juce::AccessibilityActions(),
                                                             juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
    }

    ProjectContext& context;
    const ModulatorID modulator;
    std::array<ParameterHandle, maxPoints + 1> levels, times, curves; // the start's time and curve stay empty: it has none
    ParameterHandle count;
    graph::HandleDrag drag { *this };      // after the handles it moves
    Shape shown {}, placed {};             // what it drew last, and what its handles were placed by
    int chosen = -1;                       // the point chosen from the keyboard (0 the start), -1 for none
    std::optional<int> keyed;              // the handle a run of arrow presses moves, by its id, while the run lasts
    ParameterHandle* keyedFirst = nullptr; // what that run moved first, whose gesture holds its step

private:
    // A press of the arrows: a point's level and time, or a line's bend, by so much, each kept within its range and a point
    // between its neighbours. A run of presses on one is one undo step, as a turn of the wheel is (graph::WheelGesture),
    // named after what it moves first.
    void moveBy (Target target, float upBy, float acrossBy)
    {
        const auto id = getID (target);
        const auto i = (size_t) target.index;

        if (keyed != id)
        {
            endKeyRun();
            keyedFirst = target.kind == Target::bend ? &curves[i] : &levels[i];
            keyedFirst->beginGesture();
            keyed = id;
        }

        // The run's first handle holds its step; another's change joins it, beginning and ending a gesture of its own within.
        const auto setWithin = [] (ParameterHandle& handle, float value, juce::Range<float> range)
        {
            const auto joins = ! handle.isInGesture();

            if (joins)
                handle.beginGesture();

            handle.setValue (range.clipValue (value));

            if (joins)
                handle.endGesture();
        };

        if (target.kind == Target::bend)
        {
            const auto bends = curves[i].getRange();
            setWithin (curves[i], getCurve (target.index) + upBy, { bends.start, bends.end });
        }
        else
        {
            if (! juce::exactlyEqual (upBy, 0.0f))
                setWithin (levels[i], getLevel (target.index) + upBy, { 0.0f, 1.0f });

            if (! juce::exactlyEqual (acrossBy, 0.0f) && i > 0)
            {
                const auto earliest = getTime (target.index - 1);
                const auto latest = target.index < getCount() ? getTime (target.index + 1) : 1.0f;
                setWithin (times[i], getTime (target.index) + acrossBy, { earliest, std::max (earliest, latest) });
            }
        }

        startTimer (keyRunMilliseconds);
        refresh();
        announce();
    }

    void endKeyRun()
    {
        stopTimer();

        if (keyedFirst != nullptr && keyedFirst->isInGesture())
            keyedFirst->endGesture();

        keyedFirst = nullptr;
        keyed.reset();
    }

    void timerCallback() override { endKeyRun(); }

    void announce()
    {
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }
};

//==============================================================================
ModulatorEditor::ModulatorEditor (ProjectContext& projectContext, ModulatorID id)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      context (projectContext),
      modulator (id)
{
    // Clear, over the frosted glass of the pop-up it shows in, as the window's other pop-ups are.
    const auto info = phazite::getModulator (context, modulator);
    const auto name = info.has_value() ? info->name : juce::String (words::modulatorEditor::texts::modulator);
    const auto type = info.has_value() ? info->type : ModulatorType::macro;
    setTitle (name);

    // Its name over it; a macro's under its one knob instead, as a device's knob has its name, said once.
    if (type != ModulatorType::macro)
    {
        title.setText (name, juce::dontSendNotification);
        title.setFont (juce::FontOptions (TextSize::title));
        addAndMakeVisible (title);
    }

    // Its switch: off, it moves nothing, to hear the sound without it. A macro has none.
    if (info.has_value() && type != ModulatorType::macro)
    {
        power.setTooltip (words::modulatorEditor::turnsOnOrOff (name));
        power.setToggleState (info->isOn, juce::dontSendNotification);
        power.onClick = [this] { setModulatorOn (context, modulator, power.getToggleState()); };
        addAndMakeVisible (power);
    }

    // A macro is a knob; a modulator moves, which its output shows.
    if (info.has_value() && type != ModulatorType::macro)
        scope = std::make_unique<Scope> (context, modulator);

    if (type == ModulatorType::steps)
        steps = std::make_unique<Steps> (context, modulator);

    if (type == ModulatorType::breakpoints)
        breakpoints = std::make_unique<Breakpoints> (context, modulator);

    // Its parameters as a device's are, by their places in the modulator's order, in its kind's order (a macro's one knob).
    std::vector<devices::ParameterInfo> infos;
    juce::StringArray names;

    for (const auto& parameter : getModulatorParameters (context, modulator))
    {
        infos.push_back (getModulatorParameter (context, modulator, parameter.id).getInfo().value_or (devices::ParameterInfo {}));
        parameterIDs.add (parameter.id);
        names.add (parameter.name);
    }

    auto grid = getGrid (type);

    if (grid.ids.isEmpty())
        grid.ids = parameterIDs;

    std::vector<ParameterEntry> entries;

    for (const auto& shown : grid.ids)
    {
        if (const auto place = parameterIDs.indexOf (shown); place >= 0)
        {
            // A follower's filter's frequency beside its switch, which names it: "Frequency" under the knob, its whole name
            // its title.
            // not user text: the follower's frequencies' IDs end so
            const auto isFrequency = type == ModulatorType::envelopeFollower && shown.endsWith ("Frequency");
            ParameterEntry entry (devices::DeviceParameter::atIndex (place), isFrequency
                                                                                 ? juce::String (words::modulatorEditor::texts::frequency)
                                                                             : type == ModulatorType::macro ? name
                                                                                                            : juce::String());

            if (auto test = getRelevance (type, shown, parameterIDs))
                entry.doingSomethingWhile (std::move (test));

            // An LFO's eleven waves, too many for buttons: a list that shows each wave's picture beside its name.
            if (type == ModulatorType::lfo && shown == "wave") // not user text: the LFO's wave's ID
                entry.showAsPictureList (getWavePictures (WaveSet::modulator));

            entries.push_back (std::move (entry));
        }
    }

    const ParameterSource source (std::move (infos),
                                  [this] (int place) { return getModulatorParameter (context, modulator, parameterIDs[place]); });
    controls = std::make_unique<ParameterControls> (source, entries, std::clamp ((int) entries.size(), 1, grid.columns));

    // A macro's value has no description of its own: its knob is titled with the macro's name, as it is named under it.
    for (const auto& entry : entries)
        if (auto* control = controls->findControl (entry.parameter); control != nullptr && control->getTitle().isEmpty())
            control->setTitle (names[entry.parameter.getIndex()]);

    showRateAsItPlays();

    // Its pictures first, taking the width, at least four knobs' cells wide; then its controls.
    const auto width = std::max (leastWidth, controls->getPreferredWidth());
    DeviceLayout::Column column;

    for (const auto& [picture, height] :
         { std::pair<juce::Component*, int> { scope.get(), graphHeight }, std::pair<juce::Component*, int> { steps.get(), graphHeight },
           std::pair<juce::Component*, int> { breakpoints.get(), envelopeHeight } })
        if (picture != nullptr)
            column.push_back ({ .content = picture, .width = width, .height = height, .minimumHeight = leastGraphHeight, .grows = true });

    if (! entries.empty())
        column.push_back ({ .content = controls.get(),
                            .width = controls->getPreferredWidth(),
                            .height = controls->getPreferredHeight(),
                            .minimumHeight = controls->getPreferredHeight() });

    layout = std::make_unique<DeviceLayout> (*this, std::vector<DeviceLayout::Column> { std::move (column) });
    const auto shownWidth = title.isVisible() ? std::max (leastWidth, layout->getWidth()) : layout->getWidth();
    setSize (shownWidth + 2 * Space::m, getTitleRowHeight() + layout->getHeightForWidth (shownWidth) + 2 * Space::m);

    refresh();
}

ModulatorEditor::~ModulatorEditor() = default;

juce::Component* ModulatorEditor::findControl (const juce::String& parameterID) const
{
    const auto place = parameterIDs.indexOf (parameterID);
    return place >= 0 && controls != nullptr ? controls->findControl (devices::DeviceParameter::atIndex (place)) : nullptr;
}

void ModulatorEditor::paint (juce::Graphics& g)
{
    if (layout != nullptr)
        layout->paint (g);
}

int ModulatorEditor::getTitleRowHeight() const
{
    return title.isVisible() ? titleHeight + Space::s : 0;
}

// A Rate is a frequency while Rate Type is Hertz, and otherwise how many cycles (a step sequencer's steps) go in Rate Type's
// length, which the modulator plays it as (devices/modulation/Modulators.cpp: movePhase()), whatever Sync says: its knob
// writes it so ("x2.00") and reads what is typed so ("x2", "2", "2 Hz"), its value under it following Rate Type at the next
// tick.
void ModulatorEditor::showRateAsItPlays()
{
    // not user text in the block below: the modulators' parameters' IDs, as projects save them
    auto* knob = dynamic_cast<juce::Slider*> (findControl ("rate"));

    if (knob == nullptr || ! parameterIDs.contains ("rateType"))
        return;

    rateType = getModulatorParameter (context, modulator, "rateType");
    const auto hertz = getModulatorParameter (context, modulator, "rate").getInfo().value_or (devices::ParameterInfo {});

    knob->textFromValueFunction = [this, hertz] (double value)
    { return isRateInHertz() ? formatParameterValue (hertz, (float) value) : juce::String (units::multiple (juce::String (value, 2))); };

    const auto sign = juce::String (units::multiple (juce::String())).trim(); // the multiple's sign alone
    knob->valueFromTextFunction = [hertz, sign, knob] (const juce::String& text)
    {
        // not user text: the letter typed for the sign
        const auto number = text.replace (sign, {}).trimStart().trimCharactersAtStart ("xX");
        return (double) parseParameterValue (hertz, number).value_or ((float) knob->getValue());
    };
}

bool ModulatorEditor::isRateInHertz() const
{
    return juce::roundToInt (rateType.getBaseValue()) == 0; // Hertz, the first of Rate Type's choices
}

void ModulatorEditor::resized()
{
    auto area = getLocalBounds().reduced (Space::m);

    // Its name, then its switch at the title's right end, where every element's switch is: a name reads first and its state
    // after it.
    if (title.isVisible())
    {
        auto top = area.removeFromTop (titleHeight);

        if (power.isVisible())
            power.setBounds (top.removeFromRight (titleHeight));

        title.setBounds (top);
        area.removeFromTop (Space::s);
    }

    if (layout != nullptr)
        layout->layOut (area);
}

void ModulatorEditor::tick()
{
    refresh(); // only while it shows: nothing to show behind another tab of the Devices view
}

// The controls show their values themselves, at the displays' ticks.
void ModulatorEditor::refresh()
{
    if (scope != nullptr)
        scope->refresh();

    if (steps != nullptr)
        steps->refresh();

    if (breakpoints != nullptr)
        breakpoints->refresh();

    if (power.isVisible())
        power.setToggleState (isModulatorOn (context, modulator), juce::dontSendNotification);
}
} // namespace phazite::ui
