// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModulatorEditor.h"
#include "DeviceGraph.h"
#include "GraphDot.h"
#include "devices/dsp/Math.h"
#include "model/commands/SongGesture.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <array>
#include <optional>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    constexpr int titleHeight = 24, graphHeight = 64, nameHeight = 16;
    constexpr double scopeSeconds = 2.0;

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
// B123); a double-click on a line straightens it. Shift drags finely, as on knobs. Each drag is one undo step.
struct ModulatorEditor::Breakpoints : public juce::Component
{
    Breakpoints (ProjectContext& c, ModulatorID m)
        : context (c),
          modulator (m)
    {
        setTitle (words::modulatorEditor::titles::breakpoints);
        setDescription (words::modulatorEditor::descriptions::theEnvelopesPointsOver);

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

    // Repainted when what it draws moved.
    void refresh()
    {
        if (const auto now = getShape(); now != shown)
        {
            shown = now;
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

    // The point or handle nearest the pointer, if one is near enough to take (of two as near, the later: a line's handle over
    // the point before it). Each is a thing the picture drags itself, with no double-click or menu of the graph's grammar. The
    // start and the lines' handles move up and down only, which the pointer shows; the others both ways.
    std::vector<graph::Handle> makeHandles()
    {
        placed = getShape();
        std::vector<graph::Handle> handles;
        handles.reserve ((size_t) (2 * maxPoints + 1));

        for (int i = 0; i <= getCount(); ++i)
        {
            handles.push_back ({ .id = getID ({ Target::point, i }),
                                 .at = getPointPosition (i),
                                 .reach = GraphTint::grabDistance,
                                 .cursor = i == 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::DraggingHandCursor,
                                 .revertsOnDoubleClick = false });

            if (i > 0)
                handles.push_back ({ .id = getID ({ Target::bend, i }),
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
        const auto target = findTarget (e.position);

        if (! target.has_value() || e.mods.isPopupMenu())
            return;

        const auto i = (size_t) target->index;

        // Each from its value set by hand (graph::HandleDrag); a point's level first, whose gesture holds the step, which the
        // time's joins (the start has none).
        if (target->kind == Target::bend)
            drag.take ({ &curves[i] }, getID (*target));
        else
            drag.take ({ &levels[i], &times[i] }, getID (*target));
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto dragged = getDragged();

        if (! dragged.has_value() || ! drag.isTaken())
            return;

        const auto area = getArea();
        const auto fine = e.mods.isShiftDown() ? fineDragFactor : 1.0f;
        const auto up = (float) -e.getDistanceFromDragStartY() / std::max (1.0f, area.getHeight()) * fine;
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
                const auto along = (float) e.getDistanceFromDragStartX() / std::max (1.0f, area.getWidth()) * fine;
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
        const auto target = findTarget (e.position);

        if (target.has_value() && target->kind == Target::point)
            return;

        if (const auto i = target.has_value() ? target->index : findLine (e.position.x); i > 0)
        {
            curves[(size_t) i].setValue (0.0f);
            refresh();
        }
    }

    ProjectContext& context;
    const ModulatorID modulator;
    std::array<ParameterHandle, maxPoints + 1> levels, times, curves; // the start's time and curve stay empty: it has none
    ParameterHandle count;
    graph::HandleDrag drag { *this }; // after the handles it moves
    Shape shown {}, placed {};        // what it drew last, and what its handles were placed by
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
    setTitle (name);
    title.setText (name, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::title));
    addAndMakeVisible (title);

    // Its switch: off, it moves nothing, to hear the sound without it. A macro has none.
    if (info.has_value() && info->type != ModulatorType::macro)
    {
        power.setTooltip (words::modulatorEditor::turnsOnOrOff (name));
        power.setToggleState (info->isOn, juce::dontSendNotification);
        power.onClick = [this] { setModulatorOn (context, modulator, power.getToggleState()); };
        addAndMakeVisible (power);
    }

    // A macro is a knob; a modulator moves, which its output shows.
    if (info.has_value() && info->type != ModulatorType::macro)
    {
        scope = std::make_unique<Scope> (context, modulator);
        addAndMakeVisible (*scope);
    }

    if (info.has_value() && info->type == ModulatorType::steps)
    {
        steps = std::make_unique<Steps> (context, modulator);
        addAndMakeVisible (*steps);
    }

    if (info.has_value() && info->type == ModulatorType::breakpoints)
    {
        breakpoints = std::make_unique<Breakpoints> (context, modulator);
        addAndMakeVisible (*breakpoints);
    }

    for (const auto& parameter : getModulatorParameters (context, modulator))
    {
        auto* knob = knobs.add (new Knob (parameter.name, 0.0));
        auto* attachment = attachments.add (new ParameterAttachment (*knob));
        attachment->setParameter (getModulatorParameter (context, modulator, parameter.id));
        attachment->showDeviceText(); // the parameters' own texts: "Sine", "1/4"
        addAndMakeVisible (knob);

        auto* label = names.add (new juce::Label ({}, parameter.name));
        label->setJustificationType (juce::Justification::centred);
        label->setFont (juce::FontOptions (TextSize::small));
        label->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (label);
        parameterIDs.push_back (parameter.id);
    }

    const auto rows = (knobs.size() + columns - 1) / columns;
    const auto graphs = (scope != nullptr ? graphHeight + Space::s : 0) + (steps != nullptr ? graphHeight + Space::s : 0)
                        + (breakpoints != nullptr ? graphHeight + Space::s : 0);
    setSize (columns * (knobSize + Space::s) + 2 * Space::m, titleHeight + graphs + rows * (knobSize + nameHeight) + 2 * Space::m);

    refresh();
}

ModulatorEditor::~ModulatorEditor() = default;

Knob* ModulatorEditor::findKnob (const juce::String& parameterID) const
{
    for (size_t i = 0; i < parameterIDs.size(); ++i)
        if (parameterIDs[i] == parameterID)
            return knobs[(int) i];

    return nullptr;
}

void ModulatorEditor::resized()
{
    auto area = getLocalBounds().reduced (Space::m);
    // Its switch at the title's start, before its name, as a device's title bar has it in Ableton Live.
    auto top = area.removeFromTop (titleHeight);

    if (power.isVisible())
        power.setBounds (top.removeFromLeft (titleHeight));

    title.setBounds (top);

    for (auto* graph : std::initializer_list<juce::Component*> { scope.get(), steps.get(), breakpoints.get() })
    {
        if (graph != nullptr)
        {
            graph->setBounds (area.removeFromTop (graphHeight));
            area.removeFromTop (Space::s);
        }
    }

    for (int i = 0; i < knobs.size(); ++i)
    {
        const auto column = i % columns, row = i / columns;
        const auto cell = juce::Rectangle<int> (area.getX() + column * (knobSize + Space::s), area.getY() + row * (knobSize + nameHeight),
                                                knobSize, knobSize + nameHeight);
        knobs[i]->setBounds (cell.withHeight (knobSize).reduced (Space::xs));
        names[i]->setBounds (cell.withTrimmedTop (knobSize));
    }
}

void ModulatorEditor::tick()
{
    refresh(); // only while it shows: nothing to show behind another tab of the Devices view
}

void ModulatorEditor::refresh()
{
    if (scope != nullptr)
        scope->refresh();

    if (steps != nullptr)
        steps->refresh();

    if (breakpoints != nullptr)
        breakpoints->refresh();

    for (auto* attachment : attachments)
        attachment->update();

    if (power.isVisible())
        power.setToggleState (isModulatorOn (context, modulator), juce::dontSendNotification);
}
} // namespace phazite::ui
