// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DelayEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphDot.h"
#include "ParameterControls.h"
#include "devices/core/Values.h"
#include "devices/delay/Delay.h"
#include "model/base/Utf8.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/DisplayTicker.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <array>
#include <cmath>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Delay;

    constexpr int numEchoes = 8;                                    // the steps shown after the sound coming in, the left's time each
    constexpr int mostEchoes = 64;                                  // drawn at most, for a side whose time is far shorter
    constexpr float litFall = 0.85f;                                // of a hit's light, kept per refresh
    constexpr int historyTicks = 4 * DisplayTicker::ticksPerSecond; // what came in, for the echoes' light
    constexpr int firstEcho = -1, firstEchoRight = -3;              // what a press takes, besides the band's ends (by their parameters)

    const juce::String about (words::delayEditor::texts::theSoundComingIn);

    // What the hint bar says of what a press takes.
    juce::String describe (int target)
    {
        if (target == firstEcho)
            return words::delayEditor::texts::dragFirstEcho;

        if (target == firstEchoRight)
            return words::delayEditor::texts::dragRightEcho;

        if (target == Delay::lowCut)
            return words::delayEditor::texts::dragLowCut;

        if (target == Delay::highCut)
            return words::delayEditor::texts::dragHighCut;

        return about;
    }

    const devices::ParameterInfo& getInfo (devices::DeviceParameter parameter)
    {
        return Delay::info.parameters[(size_t) parameter.getIndex()];
    }

    // The band's row under the echoes: a cut's knob at each end, with its name and value under it, the band between them as
    // tall as a knob, and the band's text under the band, where no end can cover it.
    const int bandRowHeight = ParameterControls::getCellHeight (ParameterControls::Size::compact);

    // An echo as the picture draws it: how long after the sound coming in, which side, which of the side's it is (1 for its
    // first), and which pass of the loop (1 for the first echo of all).
    struct Echo
    {
        double seconds = 0.0;
        int side = 0, number = 1, pass = 1;
    };
} // namespace

//==============================================================================
class DelayEditor::Echoes : public juce::Component,
                            public juce::TooltipClient,
                            private DisplayTicker::Display
{
public:
    Echoes (const DeviceHandle& d, ParameterControls& lowCut, ParameterControls& highCut)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          lowCutControls (lowCut),
          highCutControls (highCut),
          history (historyTicks, 0.0f)
    {
        setTitle (words::delayEditor::titles::echoes);
        setDescription (about);

        parameters = getAllParameters (device, Delay::info);
        addAndMakeVisible (lowCutControls);
        addAndMakeVisible (highCutControls);

        drag.onCancelled = [this] { repaint(); };
        drag.describeElsewhere (about);
        drag.makeHandles = [this] { return makeHandles(); };
        drag.handlesMoved = [this] { return getPlacing() != placed; };
    }

    ~Echoes() override
    {
        if (auto* scope = findScope (device))
            scope->setListening (false);
    }

    juce::Rectangle<float> getEchoArea() const
    {
        return getLocalBounds().toFloat().withTrimmedBottom ((float) (bandRowHeight + Space::xs));
    }

    // The band, between the cuts' knobs, which say its ends, and as tall as one.
    juce::Rectangle<int> getBandArea() const
    {
        return getBandRow()
            .withTrimmedLeft (lowCutControls.getPreferredWidth() + Space::xs)
            .withTrimmedRight (highCutControls.getPreferredWidth() + Space::xs)
            .removeFromTop (compactKnobSize);
    }

    void resized() override
    {
        auto row = getBandRow();
        lowCutControls.setBounds (row.removeFromLeft (lowCutControls.getPreferredWidth()).withHeight (lowCutControls.getPreferredHeight()));
        highCutControls.setBounds (
            row.removeFromRight (highCutControls.getPreferredWidth()).withHeight (highCutControls.getPreferredHeight()));
    }

    // A side's time shown, in seconds, at the tempo the delay last played at, in the song's bar there.
    double getSeconds (int side = 0) const { return Delay::getDelaySeconds (getValues(), getTempo(), getBarLength(), side); }

    // A side's echo n's place (0 is the sound coming in), its bar's foot on the middle line, or on the bottom while the sides
    // are drawn as one.
    juce::Point<float> getEchoPosition (int n, int side) const { return { getX (n == 0 ? 0.0 : getEchoSeconds (n, side)), getFootY() }; }

    // How tall a side's echo n is drawn, as a share of the sound coming in's: the feedback's for each pass before it, all as
    // tall frozen, and as much lower as the duck takes them down now.
    float getEchoLevel (int n, int side) const { return n == 0 ? 1.0f : getLevel (getPass (n, side)); }

    // How lit the sound coming in is now, and an echo of a time ago at its level 1.
    float getInputLight() const noexcept { return lit; }
    float getLightAgo (double seconds) const { return getLight (seconds, 1.0f); }

    // What no control says: while synced, the time a note value is at the tempo, in milliseconds (each side's while
    // unlinked); empty otherwise, as the Time knobs say theirs.
    juce::String getReadout() const
    {
        if (! isSynced())
            return {};

        const auto timeOf = [this] (int side)
        { return juce::String (units::milliseconds (juce::roundToInt (getSeconds (side) * 1000.0))); };

        return isLinked() ? timeOf (0) : juce::String (words::delayEditor::readouts::sides (timeOf (0), timeOf (1)));
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        paintEchoes (g, p, tint);
        paintBand (g, p, tint);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        const auto* handle = drag.findAt (e.position);

        if (handle == nullptr)
            return;

        draggingBand = handle->id != firstEcho && handle->id != firstEchoRight;
        draggedSide = handle->id == firstEchoRight ? 1 : 0;

        // A band's end, or a side's first echo (its time and its feedback, as one undo step named after the first), from
        // where they are set by hand: the press changes nothing (graph::HandleDrag).
        drag.take (*handle);

        if (! draggingBand)
        {
            const auto values = getBaseValues();
            startUnit = Delay::getDelaySeconds (values, getTempo(), getBarLength(), 0);
            startSeconds = Delay::getDelaySeconds (values, getTempo(), getBarLength(), draggedSide);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        if (draggingBand)
            drag.moveAlong (
                0, drag.getMoved (e).x, [this] (float hertz) { return getBandAxis().xFor (hertz); },
                [this] (float x) { return (float) getBandAxis().frequencyAt (x); });
        else
            moveFirstEchoBy (drag.getMoved (e));

        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }
    juce::String getTooltip() override { return drag.getTooltip(); }

private:
    DeviceHandle device;
    std::vector<ParameterHandle> parameters; // every parameter, in the delay's order
    graph::HandleDrag drag { *this };        // after the handles it moves
    ParameterControls& lowCutControls;       // the editor's, at the band's ends
    ParameterControls& highCutControls;
    graph::LevelHistory history; // what came in, a peak a tick, as a gain
    float lit = 0.0f;            // the light of what is coming in now
    DrawnNumbers drawn;
    bool draggingBand = false;
    int draggedSide = 0;
    double startSeconds = 0.0; // the dragged side's time, set by hand, as the press took it
    double startUnit = 0.0;    // and the left's, which a step along is

    // What places the handles: the settings the echoes are drawn at, the band's ends, the song's tempo and bar.
    static constexpr std::array placing { Delay::sync,      Delay::note,      Delay::time,     Delay::link,
                                          Delay::noteRight, Delay::timeRight, Delay::feedback, Delay::pingPong,
                                          Delay::freeze,    Delay::lowCut,    Delay::highCut };
    std::array<float, placing.size() + 2> placed {};

    juce::Rectangle<int> getBandRow() const { return getLocalBounds().removeFromBottom (bandRowHeight); }

    std::array<float, placing.size() + 2> getPlacing() const
    {
        std::array<float, placing.size() + 2> now {};

        for (size_t i = 0; i < placing.size(); ++i)
            now[i] = parameters[(size_t) placing[i]].isValid() ? parameters[(size_t) placing[i]].getValue() : 0.0f;

        now[placing.size()] = (float) getTempo();
        now[placing.size() + 1] = (float) getBarLength();
        return now;
    }

    // In the band, its nearer end, by its parameter, anywhere in it, as the band is one control of two ends; of two as near, the
    // low cut, which can always still move from where they meet (each end moves within its own range, past the other: down
    // from 2 kHz, its top, either way below it), so that two ends together never lock. Under the middle line while the sides
    // differ, the right's first echo; elsewhere, the left's: its time and the feedback. Over the echoes, the grabbing hand, and
    // the first echo a press there moves lit; over the band, the pointer that moves sideways, and its nearer end lit. A value
    // typed opens on what it sets: an end's on its line at the pointer's height, an echo's on the first echo.
    std::vector<graph::Handle> makeHandles()
    {
        placed = getPlacing();
        const auto echoOf = [this] (int side)
        {
            const auto id = side == 0 ? firstEcho : firstEchoRight;
            return graph::Handle { .id = id,
                                   .parameters = { &parameters[(size_t) timeParameter (side)], &parameters[Delay::feedback] },
                                   .shape = graph::Handle::Shape::area,
                                   .at = getEchoPosition (1, side),
                                   .rank = side,
                                   .cursor = juce::MouseCursor::DraggingHandCursor,
                                   .about = [id] { return describe (id); } };
        };

        std::vector<graph::Handle> handles;
        handles.reserve (4);
        handles.push_back (echoOf (0));

        if (! isLinked())
        {
            handles.push_back (echoOf (1));
            handles.back().up = { graph::justAfter (getEchoArea().getCentreY()), std::numeric_limits<float>::max() };
        }

        const auto axis = getBandAxis();

        for (const auto cut : { Delay::highCut, Delay::lowCut })
            handles.push_back ({ .id = cut,
                                 .parameters = { &parameters[(size_t) cut] },
                                 .shape = graph::Handle::Shape::verticalLine,
                                 .at = { axis.xFor (parameters[(size_t) cut].getValue()), 0.0f },
                                 .within = getBandArea().toFloat(),
                                 .rank = 2,
                                 .cursor = juce::MouseCursor::LeftRightResizeCursor,
                                 .about = [cut] { return describe (cut); } });

        return handles;
    }

    // Every parameter's value as it plays, and as it is set by hand.
    std::vector<float> getValues() const { return readValues (false); }
    std::vector<float> getBaseValues() const { return readValues (true); }

    std::vector<float> readValues (bool setByHand) const
    {
        std::vector<float> values;

        for (size_t i = 0; i < parameters.size(); ++i)
            values.push_back (! parameters[i].isValid() ? Delay::info.parameters[i].defaultValue
                              : setByHand               ? parameters[i].getBaseValue()
                                                        : parameters[i].getValue());

        return values;
    }

    double getTempo() const
    {
        auto* delay = findProcessor<Delay> (device);
        return delay != nullptr ? std::max (1.0f, delay->getShownTempo().get()) : 120.0;
    }

    double getBarLength() const
    {
        auto* delay = findProcessor<Delay> (device);
        return delay != nullptr ? std::max (0.25f, delay->getShownBarLength().get()) : 4.0;
    }

    // How far its duck takes the echoes down now, as a gain.
    float getDuckGain() const
    {
        auto* delay = findProcessor<Delay> (device);
        return delay != nullptr ? juce::Decibels::decibelsToGain (-delay->getShownDuck().get()) : 1.0f;
    }

    bool isSynced() const { return devices::isOn (parameters[Delay::sync].getValue()); }
    bool isLinked() const { return devices::isOn (parameters[Delay::link].getValue()); }
    bool bounces() const { return devices::isOn (parameters[Delay::pingPong].getValue()); }
    bool isFrozen() const { return devices::isOn (parameters[Delay::freeze].getValue()); }
    bool isSplit() const { return bounces() || ! isLinked(); } // the left's above the middle line, the right's below

    devices::DeviceParameter timeParameter (int side) const
    {
        if (side == 0)
            return isSynced() ? Delay::note : Delay::time;

        return isSynced() ? Delay::noteRight : Delay::timeRight;
    }

    // Where a time after the sound coming in is drawn: a step along for each of the left's time.
    juce::Rectangle<float> getInner() const { return getEchoArea().reduced ((float) Space::s, 0.0f); }
    float getStep() const { return getInner().getWidth() / (float) (numEchoes + 1); }
    float getOrigin() const { return getInner().getX() + getStep() * 0.5f; }

    float getX (double seconds) const
    {
        const auto unit = getSeconds (0);
        return getOrigin() + (float) (unit > 0.0 ? seconds / unit : 0.0) * getStep();
    }

    float getFootY() const
    {
        const auto area = getEchoArea().reduced ((float) Space::s, 0.0f);
        return isSplit() ? area.getCentreY() : area.getBottom() - (float) TextSize::small - 2.0f;
    }

    // A side's echo n: how long after the sound coming in, and which pass of the loop it is. In ping-pong the sound goes in on
    // the left and the echoes cross from side to side, so the left's n is pass 2n - 1, after n of its times and n - 1 of the
    // right's, and the right's n is pass 2n, after n of each.
    double getEchoSeconds (int n, int side) const
    {
        if (bounces())
            return side == 0 ? n * getSeconds (0) + (n - 1) * getSeconds (1) : n * (getSeconds (0) + getSeconds (1));

        return n * getSeconds (side);
    }

    int getPass (int n, int side) const { return bounces() ? (side == 0 ? 2 * n - 1 : 2 * n) : n; }

    float getLevel (int pass) const
    {
        const auto level = isFrozen() ? 1.0f : std::pow (parameters[Delay::feedback].getValue(), (float) (pass - 1));
        return level * getDuckGain();
    }

    // The echoes drawn, as far as the picture reaches: one side's while they are one, each side's while they differ.
    std::vector<Echo> getDrawnEchoes() const
    {
        std::vector<Echo> drawnEchoes;
        const auto right = getInner().getRight();

        for (int side = 0; side < (isSplit() ? 2 : 1); ++side)
        {
            for (int n = 1; n <= mostEchoes; ++n)
            {
                const auto seconds = getEchoSeconds (n, side);

                if (getX (seconds) > right)
                    break;

                drawnEchoes.push_back ({ seconds, side, n, getPass (n, side) });
            }
        }

        return drawnEchoes;
    }

    // The first echo moved as far as the pointer from where it was set by hand as the press took it: the left's time in
    // proportion to how far along from the sound coming in it is taken (its first echo is drawn a step along, whatever its
    // time), the right's to where the pointer puts its first echo on that scale; the feedback by how far up. Each move works
    // from the press's values, not from what the last one wrote, and an axis the pointer hasn't moved along keeps its value
    // exactly (known bug 116).
    void moveFirstEchoBy (juce::Point<float> offset)
    {
        const auto area = getEchoArea();
        // The feedback up to 100 % at most, where the echoes would start to swell: past it is the knob's, or a value typed,
        // not a drag's by accident (one that starts over it can only bring it down).
        const auto highest = std::max (1.0f, drag.getStart (1));
        drag.set (1, juce::exactlyEqual (offset.y, 0.0f)
                         ? drag.getStart (1)
                         : juce::jlimit (0.0f, highest, drag.getStart (1) - offset.y / std::max (1.0f, area.getHeight())));

        if (juce::exactlyEqual (offset.x, 0.0f))
        {
            drag.set (0, drag.getStart (0));
            return;
        }

        const auto step = (double) std::max (1.0f, getStep());
        auto seconds = 0.001;

        if (draggedSide == 0)
        {
            seconds = std::max (0.001, startSeconds * (step + offset.x) / step);
        }
        else
        {
            // Its first echo, as far along as its time (after the left's, in ping-pong) on the left's scale.
            const auto before = bounces() ? startUnit : 0.0;
            const auto along = (before + startSeconds) / std::max (0.001, startUnit) * step + offset.x;
            seconds = std::max (0.001, along / step * startUnit - before);
        }

        if (isSynced())
        {
            // The note value nearest, at the tempo.
            const auto parameter = timeParameter (draggedSide);
            const auto& choices = getInfo (parameter).choices;
            auto best = 0;
            auto bestDistance = 1.0e9;

            for (size_t i = 0; i < choices.size(); ++i)
            {
                auto values = getBaseValues();
                values[(size_t) parameter] = (float) i;

                if (const auto distance =
                        std::abs (std::log (Delay::getDelaySeconds (values, getTempo(), getBarLength(), draggedSide) / seconds));
                    distance < bestDistance)
                {
                    bestDistance = distance;
                    best = (int) i;
                }
            }

            drag.set (0, (float) best);
        }
        else
        {
            drag.set (0, (float) (seconds * 1000.0));
        }
    }

    void tick() override
    {
        if (auto* scope = findScope (device))
        {
            scope->setListening (true);
            const auto peak = juce::Decibels::decibelsToGain (scope->getInputPeak().take(), devices::DeviceScope::silentDecibels);
            history.push (peak, juce::Time::getMillisecondCounterHiRes());
            lit = std::max (std::min (1.0f, peak * 2.0f), lit * litFall);
            lit = lit < 1.0e-3f ? 0.0f : lit; // out, rather than ever fainter
        }

        // The echoes, lit by what came in, at what the picture draws of the delay's settings (not the character, the
        // modulation, the duck's amount or the transition, which it doesn't draw), the song's tempo and what its duck takes
        // down now.
        const auto now = getPlacing();
        std::vector<float> numbers (now.begin(), now.end());
        numbers.insert (numbers.end(), { getDuckGain(), lit });
        history.appendTo (numbers);

        if (drawn.changed (std::move (numbers)))
            repaint();
    }

    // How bright an echo is now: what came in its time ago (the peak taken over the time that covers that moment), taken
    // down as it is drawn.
    float getLight (double seconds, float level) const
    {
        const auto newest = history.getTime (history.size() - 1);
        const auto index = newest > 0.0 ? history.findAt (newest - seconds * 1000.0) : -1;

        if (index < 0)
            return 0.0f;

        return std::min (1.0f, history.get (index) * 2.0f) * level;
    }

    // Its editor shown again: what came in while nobody looked doesn't light the echoes.
    void shownAgain() override
    {
        if (auto* scope = findScope (device))
            scope->drain();

        history.clear (0.0f);
        lit = 0.0f;
    }

    void paintEchoes (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getEchoArea();
        graph::paintBackground (g, p, getLook (*this), area);
        const auto inner = area.reduced ((float) Space::s, (float) Space::xs);
        const auto split = isSplit();
        const auto halfHeight = split ? inner.getHeight() * 0.5f - TextSize::small : inner.getHeight() - 2.0f * TextSize::small;
        const auto barWidth = std::max (3.0f, inner.getWidth() / (float) (numEchoes + 1) * 0.35f);
        const auto foot = getFootY();

        if (split)
        {
            g.setColour (p.text.withAlpha (GraphTint::grid * 2.0f));
            g.drawHorizontalLine (juce::roundToInt (inner.getCentreY()), inner.getX(), inner.getRight());
        }

        const auto corner = getShapeCorner (*this, GraphTint::markCorner);
        const auto fillBar = [&g, corner] (juce::Rectangle<float> bar, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillRoundedRectangle (bar, corner);
        };

        // The sound coming in at full height.
        const auto inBar = juce::Rectangle<float> (getOrigin() - barWidth * 0.5f, foot - halfHeight, barWidth, halfHeight);
        fillBar (inBar, p.textMuted.withAlpha (GraphTint::partOff));

        if (lit > 0.02f)
            fillBar (inBar, p.textMuted.withAlpha (std::min (1.0f, lit)));

        // Then each echo, the feedback down from the one before: the left's up from the line, the right's down from it.
        for (const auto& echo : getDrawnEchoes())
        {
            const auto level = getLevel (echo.pass);
            const auto x = getX (echo.seconds);
            const auto height = std::max (2.0f, std::min (1.0f, level) * halfHeight);
            const auto up = ! split || echo.side == 0;
            const auto bar = juce::Rectangle<float> (x - barWidth * 0.5f, up ? foot - height : foot, barWidth, height);
            fillBar (bar, tint.withAlpha (GraphTint::partCurve + 0.25f * std::min (1.0f, level)));

            // Lit as what played passes through.
            if (const auto light = getLight (echo.seconds, level); light > 0.02f)
                fillBar (bar, tint.withAlpha (std::min (1.0f, light)));

            // Ringed while a press would put it under the pointer.
            if (echo.number == 1 && drag.isLit (echo.side == 0 ? firstEcho : firstEchoRight))
                paintLitRing (g, p, bar, corner);
        }

        // The synced times in milliseconds, and which side is which while they are drawn apart.
        graph::paintReadouts (g, p, area, getReadout(),
                              split ? juce::String (words::delayEditor::texts::leftAboveRightBelow) : juce::String());
    }

    void paintBand (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getBandArea().toFloat();
        const auto axis = getBandAxis();
        graph::paintBackground (g, p, getLook (*this), area);
        graph::paintFrequencyGrid (g, p, axis);

        const auto lowX = axis.xFor (parameters[Delay::lowCut].getValue()), highX = axis.xFor (parameters[Delay::highCut].getValue());
        const auto kept = area.withX (lowX).withRight (std::max (lowX + 1.0f, highX)).reduced (0.0f, 6.0f);
        g.setColour (tint.withAlpha (GraphTint::partCurve));
        g.fillRoundedRectangle (kept, getShapeCorner (*this, GraphTint::rangeCorner));

        // Its ends, the one a press takes ringed.
        for (const auto cut : { (int) Delay::lowCut, (int) Delay::highCut })
        {
            const auto x = cut == Delay::lowCut ? lowX : highX;
            const auto end = juce::Rectangle<float> (4.0f, area.getHeight() - 8.0f).withCentre ({ x, area.getCentreY() });
            g.setColour (tint);
            g.fillRoundedRectangle (end, getShapeCorner (*this, GraphTint::markCorner));

            if (drag.isLit (cut))
                paintLitRing (g, p, end, getShapeCorner (*this, GraphTint::markCorner));
        }
    }

    graph::FrequencyAxis getBandAxis() const { return { getBandArea().toFloat() }; }
};

//==============================================================================
DelayEditor::DelayEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    using Size = ParameterControls::Size;
    const auto synced = [] (const std::vector<float>& values) { return devices::isOn (values[(size_t) Delay::sync]); };
    const auto unlinked = [] (const std::vector<float>& values) { return ! devices::isOn (values[(size_t) Delay::link]); };

    // What sets the whole sound: its Character, Ping-Pong, and Freeze, as wide as a large knob's cell, to hit while the song
    // plays.
    addHeaderChoice (Delay::character, { words::delayEditor::tooltips::tape, words::delayEditor::tooltips::clean });
    addHeaderSwitch (Delay::pingPong);
    addHeaderSwitch (Delay::freeze, {}, ParameterControls::getCellWidth (Size::large));

    // The echoes, the band they keep under them, a cut's knob at each of its ends.
    auto& lowCut = makeControls ({ Delay::lowCut }, 1);
    auto& highCut = makeControls ({ Delay::highCut }, 1);
    auto& shown = keep (std::make_unique<Echoes> (device, lowCut, highCut));
    echoes = &shown;

    // Beside them, the two that set the echoes, large: the Time, or its note value in its place while Sync is on, and the
    // Feedback. Then Sync and Link, and the right side's time, still while Link is on, so that nothing moves as Link flips;
    // and the modulation and the Duck, untitled, as they need no name over them. Where each shows alone (a third of the
    // dock), the Repeats and the Options name them, under tabs on a page the Controls names.
    const auto times =
        makeControlsPart ({}, { ParameterEntry (Delay::time).swapsWith (ParameterEntry (Delay::note), synced), Delay::feedback }, 2,
                          Size::large)
            .withName (words::delayEditor::parts::repeats);
    const auto rest = makeControlsPart ({},
                                        { Delay::sync, Delay::link,
                                          ParameterEntry (Delay::timeRight)
                                              .doingSomethingWhile (unlinked)
                                              .swapsWith (ParameterEntry (Delay::noteRight).doingSomethingWhile (unlinked), synced),
                                          Delay::modRate, Delay::modDepth, Delay::duck },
                                        3)
                          .withName (words::delayEditor::parts::options);

    // The echoes as tall as the controls beside them (a part's gap between those), untitled, as their readout names them.
    const DeviceLayout::Part echoesPart { .title = {},
                                          .content = &shown,
                                          .width = 300,
                                          .height = times.height + Space::s + rest.height,
                                          .minimumHeight = bandRowHeight + Space::xs + 80,
                                          .grows = true,
                                          .minimumWidth = GraphTint::minimumWidth,
                                          .titleSwitch = nullptr,
                                          .heightsAt = nullptr,
                                          .takesWidth = true };

    // More: how a change of time sounds, which the first minute doesn't need.
    const auto transition = makeControlsPart ({}, { Delay::transition }, 1);
    const std::vector<DeviceLayout::Column> main { { echoesPart }, { times, rest } };
    const std::vector<DeviceLayout::Column> more { { transition } };
    setParts (main, more);
    nameColumnOf (*times.content, words::delayEditor::parts::controls);
}

DelayEditor::~DelayEditor() = default;

juce::Component& DelayEditor::getEchoes() const noexcept
{
    return *echoes;
}

juce::Point<float> DelayEditor::getEchoPosition (int n, int side) const
{
    return echoes->getEchoPosition (n, side);
}

float DelayEditor::getEchoLevel (int n, int side) const
{
    return echoes->getEchoLevel (n, side);
}

float DelayEditor::getInputLight() const
{
    return echoes->getInputLight();
}

float DelayEditor::getLightAgo (double seconds) const
{
    return echoes->getLightAgo (seconds);
}

juce::Rectangle<int> DelayEditor::getBandArea() const
{
    return echoes->getBandArea();
}

juce::String DelayEditor::getReadout() const
{
    return echoes->getReadout();
}
} // namespace phazite::ui
