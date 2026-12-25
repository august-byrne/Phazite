// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimeEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphDot.h"
#include "devices/core/Values.h"
#include "devices/dsp/NoteValues.h"
#include "devices/time/Time.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Time;

    constexpr float topSpeed = 1.25f;       // the fastest the pictures show: a tape's start, rising past the sound's speed
    constexpr float stopShare = 0.6f;       // of Tape Stop's picture: as far as the longest stop reaches, the start after it
    constexpr float semitonesShown = 12.0f; // Stutter's picture, from 12 down at the bottom to 12 up at the top
    constexpr int curvePoints = 64;         // along a curve drawn

    const std::vector<juce::String> modeTips {
        words::timeEditor::texts::halfSpeedTheSound,
        words::timeEditor::texts::stutterTheSliceThat,
        words::timeEditor::texts::tapeStopTheSound,
    };

    // A value as its control shows it, with its unit ("20%", "400 ms", "1/8").
    juce::String getValueText (const ParameterHandle& handle)
    {
        return graph::describeValue (handle, handle.getValue());
    }

    // The Speed's choices as the ratios they are, and the nearest choice to a ratio.
    float getRatio (float choiceValue)
    {
        return (float) Time::getSpeedRatio (devices::choice<Time::Speed> (choiceValue, 4));
    }

    float getNearestSpeedChoice (float ratio)
    {
        auto best = 0, index = 0;
        auto nearest = 10.0f;

        for (const auto choice : { Time::Speed::quarter, Time::Speed::half, Time::Speed::twoThirds, Time::Speed::threeQuarters })
        {
            if (const auto distance = std::abs ((float) Time::getSpeedRatio (choice) - ratio); distance < nearest)
            {
                nearest = distance;
                best = index;
            }

            ++index;
        }

        return (float) best;
    }

    // The Curve whose stop is at a speed half way through it (Time::getStopSpeed()), and that speed.
    float getHalfwaySpeed (float curve)
    {
        return (float) Time::getStopSpeed (0.5, (double) curve);
    }

    float getCurveForHalfwaySpeed (float speed)
    {
        const auto clamped = std::clamp ((double) speed, 0.0625, 0.9375);
        const auto power = clamped < 0.5 ? std::log (clamped) / std::log (0.5) : std::log (1.0 - clamped) / std::log (0.5);
        const auto curve = (power - 1.0) / 3.0;
        return (float) std::clamp (clamped < 0.5 ? -curve : curve, -1.0, 1.0);
    }
} // namespace

//==============================================================================
class TimeEditor::Picture : public juce::Component,
                            public juce::TooltipClient,
                            private DisplayTicker::Display
{
public:
    explicit Picture (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          loop (getParameterOf (device, Time::loop)),
          speed (getParameterOf (device, Time::speed)),
          smooth (getParameterOf (device, Time::smooth)),
          slice (getParameterOf (device, Time::slice)),
          every (getParameterOf (device, Time::every)),
          gate (getParameterOf (device, Time::gate)),
          pitch (getParameterOf (device, Time::pitch)),
          stopSync (getParameterOf (device, Time::stopSync)),
          stopNote (getParameterOf (device, Time::stopNote)),
          stop (getParameterOf (device, Time::stop)),
          start (getParameterOf (device, Time::start)),
          curve (getParameterOf (device, Time::curve))
    {
        setTitle (words::timeEditor::titles::time);
        setOpaque (true);
        showMode (0);
    }

    void showMode (int newMode)
    {
        mode = (Time::Mode) newMode;
        const auto moved = [this]
        {
            if (drawnAgain())
                repaint();
        };

        switch (mode)
        {
            case Time::Mode::halfSpeed:
                setDescription (words::timeEditor::descriptions::aLoopFromIts);
                dot.setDrag ({ &smooth, [this] (float value) { return xForShare (value); }, [this] (float x) { return shareAt (x); } },
                             { &speed, [this] (float value) { return yForSpeed (getRatio (value)); },
                               [this] (float y) { return getNearestSpeedChoice (speedAt (y)); } },
                             moved);
                break;

            case Time::Mode::stutter:
                setDescription (words::timeEditor::descriptions::oneRepeatAcrossThe);
                dot.setDrag (
                    { &gate, [this] (float value) { return xForShare (value); }, [this] (float x) { return shareAt (x); } },
                    { &pitch, [this] (float value) { return yForSemitones (value); }, [this] (float y) { return semitonesAt (y); } },
                    moved);
                break;

            case Time::Mode::tapeStop:
                setStopDrag();
                break;
        }

        drawnAgain();
        repaint();
    }

    juce::Point<float> getDotPosition() const
    {
        switch (mode)
        {
            case Time::Mode::halfSpeed:
                return { xForShare (smooth.getValue()), yForSpeed (getRatio (speed.getValue())) };
            case Time::Mode::stutter:
                return { xForShare (gate.getValue()), yForSemitones (pitch.getValue()) };
            case Time::Mode::tapeStop:
                return { getStopLeft() + 0.5f * (getStopEnd() - getStopLeft()), yForSpeed (getHalfwaySpeed (curve.getValue())) };
        }

        return {};
    }

    float getShownProgress() const { return shownProgress; }

    // What its corners say of the mode's values, each by its name and as its control shows it: the left's, then the right's.
    std::pair<juce::String, juce::String> getReadouts() const
    {
        namespace said = words::timeEditor::readouts;

        switch (mode)
        {
            case Time::Mode::halfSpeed:
                return { said::loopAndSpeed (getValueText (loop), getValueText (speed)), said::smooth (getValueText (smooth)) };
            case Time::Mode::stutter:
                return { said::sliceAndEvery (getValueText (slice), getValueText (every)),
                         said::gateAndPitch (getValueText (gate), getValueText (pitch)) };
            case Time::Mode::tapeStop:
                return { said::stopAndCurve (getValueText (devices::isOn (stopSync.getValue()) ? stopNote : stop), getValueText (curve)),
                         said::start (getValueText (start)) };
        }

        return {};
    }

    juce::String getTooltip() override { return dot.getDrag().getTooltip(); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        g.fillAll (p.background);
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());
        const auto area = getArea();

        // The speed of the sound as it comes, a faint line across (Tape Stop's and Half Speed's top).
        g.setColour (p.text.withAlpha (GraphTint::grid));

        for (int quarter = 1; quarter < 4; ++quarter)
            g.drawVerticalLine (juce::roundToInt (area.getX() + area.getWidth() * (float) quarter / 4.0f), area.getY(), area.getBottom());

        switch (mode)
        {
            case Time::Mode::halfSpeed:
                paintHalfSpeed (g, p, tint, area);
                break;
            case Time::Mode::stutter:
                paintStutter (g, p, tint, area);
                break;
            case Time::Mode::tapeStop:
                paintTapeStop (g, p, tint, area);
                break;
        }

        // Where it is now, while it plays its effect.
        if (shownProgress >= 0.0f)
        {
            g.setColour (p.text.withAlpha (GraphTint::marker));
            const auto x = getProgressX();
            g.drawVerticalLine (juce::roundToInt (x), area.getY(), area.getBottom());
        }

        dot.paint (g, p, tint);
    }

private:
    DeviceHandle device;
    ParameterHandle loop, speed, smooth, slice, every, gate, pitch, stopSync, stopNote, stop, start, curve;
    GraphDot dot { *this, [this] { return getDotPosition(); } };
    Time::Mode mode = Time::Mode::halfSpeed;
    float shownProgress = -1.0f;
    bool synced = false;
    DrawnNumbers drawn;

    juce::Rectangle<float> getArea() const { return getLocalBounds().toFloat().reduced ((float) Space::s); }

    float xForShare (float share) const
    {
        const auto area = getArea();
        return area.getX() + std::clamp (share, 0.0f, 1.0f) * area.getWidth();
    }

    float shareAt (float x) const
    {
        const auto area = getArea();
        return std::clamp ((x - area.getX()) / std::max (1.0f, area.getWidth()), 0.0f, 1.0f);
    }

    // Speeds from 0 at the bottom to the fastest shown at the top.
    float yForSpeed (float value) const
    {
        const auto area = getArea();
        return area.getBottom() - std::clamp (value / topSpeed, 0.0f, 1.0f) * area.getHeight();
    }

    float speedAt (float y) const
    {
        const auto area = getArea();
        return std::clamp ((area.getBottom() - y) / std::max (1.0f, area.getHeight()), 0.0f, 1.0f) * topSpeed;
    }

    float yForSemitones (float semitones) const
    {
        const auto area = getArea();
        return area.getCentreY() - std::clamp (semitones / semitonesShown, -1.0f, 1.0f) * 0.5f * area.getHeight();
    }

    float semitonesAt (float y) const
    {
        const auto area = getArea();
        return std::clamp ((area.getCentreY() - y) / std::max (1.0f, 0.5f * area.getHeight()), -1.0f, 1.0f) * semitonesShown;
    }

    // Tape Stop: the stop drawn from the left to as far as its length reaches (on a log scale of times, or the note values in
    // order while it is in time), the start after the longest stop.
    float getStopLeft() const { return getArea().getX(); }

    float getStopShare() const
    {
        if (devices::isOn (stopSync.getValue()))
            return (stopNote.getValue() + 1.0f) / (float) Time::numNoteValues;

        return (float) (std::log (std::max (10.0f, stop.getValue()) / 10.0f) / std::log (400.0));
    }

    float getStopEnd() const
    {
        const auto area = getArea();
        return area.getX() + stopShare * area.getWidth() * std::clamp (getStopShare(), 0.05f, 1.0f);
    }

    float stopValueAt (float halfwayX) const
    {
        const auto area = getArea();
        const auto share = std::clamp (2.0f * (halfwayX - area.getX()) / std::max (1.0f, stopShare * area.getWidth()), 0.0f, 1.0f);

        if (devices::isOn (stopSync.getValue()))
            return std::round (share * (float) Time::numNoteValues - 1.0f);

        return 10.0f * (float) std::pow (400.0, (double) share);
    }

    void setStopDrag()
    {
        synced = devices::isOn (stopSync.getValue());
        setDescription (words::timeEditor::descriptions::theTapesSpeedFalling);
        dot.setDrag ({ synced ? &stopNote : &stop, [this] (float) { return getStopLeft() + 0.5f * (getStopEnd() - getStopLeft()); },
                       [this] (float x) { return stopValueAt (x); } },
                     { &curve, [this] (float value) { return yForSpeed (getHalfwaySpeed (value)); },
                       [this] (float y) { return getCurveForHalfwaySpeed (speedAt (y)); } },
                     [this]
                     {
                         if (drawnAgain())
                             repaint();
                     });
    }

    float getProgressX() const
    {
        const auto area = getArea();

        if (mode != Time::Mode::tapeStop)
            return area.getX() + shownProgress * area.getWidth();

        return getStopLeft() + shownProgress * (getStopEnd() - getStopLeft());
    }

    void paintHalfSpeed (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Rectangle<float> area) const
    {
        // The sound as it comes, a diagonal; and the loop read at its speed, a line under it from the loop's start.
        const auto ratio = getRatio (speed.getValue());
        g.setColour (p.text.withAlpha (GraphTint::zeroLine));
        g.drawLine (area.getX(), area.getBottom(), area.getRight(), yForSpeed (1.0f), GraphTint::guideWidth);

        const auto fadeEnd = xForShare (smooth.getValue());
        g.setColour (tint.withAlpha (GraphTint::spectrumFill));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (area.getX(), area.getY(), fadeEnd, area.getBottom()));

        g.setColour (tint);
        g.drawLine (area.getX(), area.getBottom(), area.getRight(), yForSpeed (ratio), GraphTint::curveWidth);

        const auto [first, second] = getReadouts();
        graph::paintReadouts (g, p, area, first, second);
    }

    void paintStutter (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Rectangle<float> area) const
    {
        // One repeat: the share the Gate sounds, its fades at its ends.
        const auto gateEnd = xForShare (gate.getValue());
        const auto fade = std::min (0.5f, smooth.getValue()) * 0.5f * (gateEnd - area.getX());
        juce::Path envelope;
        envelope.startNewSubPath (area.getX(), area.getBottom());
        envelope.lineTo (area.getX() + fade, area.getY());
        envelope.lineTo (gateEnd - fade, area.getY());
        envelope.lineTo (gateEnd, area.getBottom());
        envelope.closeSubPath();
        g.setColour (tint.withAlpha (GraphTint::spectrumFill));
        g.fillPath (envelope);

        // The repeats of a stretch, as steps up or down to the Pitch at its last (or the 16th, without Every).
        const auto everyChoice = devices::choice<Time::Every> (every.getValue(), 5);
        const auto everyBeats = Time::getEveryLength (everyChoice).inBeats (4.0);
        const auto sliceBeats = devices::dsp::getNoteLength (slice.getValue()).inBeats (4.0);
        const auto repeats = everyBeats > 0.0 ? std::max (1, (int) std::lround (everyBeats / sliceBeats)) : Time::repeatsWithoutEvery + 1;
        const auto shown = std::min (repeats, 32);
        const auto stepWidth = area.getWidth() / (float) shown;

        g.setColour (p.text.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (yForSemitones (0.0f)), area.getX(), area.getRight());
        g.setColour (tint);

        for (int repeat = 0; repeat < shown; ++repeat)
        {
            const auto semitones =
                12.0 * std::log2 (Time::getRepeatSpeed (repeat, everyBeats > 0.0 ? repeats : 0, (double) pitch.getValue()));
            const auto y = yForSemitones ((float) semitones);
            g.fillRect (juce::Rectangle<float> (area.getX() + (float) repeat * stepWidth + 1.0f, y - 0.5f * GraphTint::barThickness,
                                                std::max (1.0f, stepWidth * gate.getValue() - 2.0f), GraphTint::barThickness));
        }

        const auto [first, second] = getReadouts();
        graph::paintReadouts (g, p, area, first, second);
    }

    void paintTapeStop (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Rectangle<float> area) const
    {
        g.setColour (p.text.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (yForSpeed (1.0f)), area.getX(), area.getRight());

        // The stop, along its curve; nothing; and the start, from the release.
        const auto left = getStopLeft(), end = getStopEnd();
        const auto startLeft = area.getX() + stopShare * area.getWidth() + (float) Space::s;
        const auto curveValue = (double) curve.getValue();
        juce::Path stopCurve, startCurve;

        for (int i = 0; i <= curvePoints; ++i)
        {
            const auto u = (double) i / curvePoints;
            const juce::Point<float> stopPoint { left + (float) u * (end - left), yForSpeed ((float) Time::getStopSpeed (u, curveValue)) };
            const juce::Point<float> startPoint { startLeft + (float) u * (area.getRight() - startLeft),
                                                  yForSpeed ((float) Time::getStartSpeed (u, 0.0)) };

            if (i == 0)
            {
                stopCurve.startNewSubPath (stopPoint);
                startCurve.startNewSubPath (startPoint);
            }
            else
            {
                stopCurve.lineTo (stopPoint);
                startCurve.lineTo (startPoint);
            }
        }

        g.setColour (tint);
        g.strokePath (stopCurve, juce::PathStrokeType (GraphTint::curveWidth));
        g.drawLine (end, area.getBottom(), startLeft, area.getBottom(), GraphTint::curveWidth);
        g.setColour (tint.withAlpha (GraphTint::marker));
        g.strokePath (startCurve, juce::PathStrokeType (GraphTint::curveWidth));

        const auto [first, second] = getReadouts();
        graph::paintReadouts (g, p, area, first, second);
    }

    // What it draws now, against what it drew: true where it moved.
    bool drawnAgain()
    {
        auto* time = findProcessor<Time> (device);
        const auto engaged = time != nullptr && time->getEngagedShare().get() > 0.0f;
        shownProgress = engaged ? std::clamp (time->getProgress().get(), 0.0f, 1.0f) : -1.0f;

        // In pixels: a turn of the progress that moves its line by less than one repaints nothing.
        const auto progressColumn = shownProgress < 0.0f ? -1.0f : std::round (getProgressX());

        return drawn.changed ({ (float) mode, progressColumn, loop.getValue(), speed.getValue(), smooth.getValue(), slice.getValue(),
                                every.getValue(), gate.getValue(), pitch.getValue(), stopSync.getValue(), stopNote.getValue(),
                                stop.getValue(), start.getValue(), curve.getValue(), (float) getWidth(), (float) getHeight() });
    }

    void tick() override
    {
        // Sync switched elsewhere: the dot's drag moves the note value, or the time.
        if (mode == Time::Mode::tapeStop && devices::isOn (stopSync.getValue()) != synced)
            setStopDrag();

        if (drawnAgain())
            repaint();
    }

    void resized() override { drawnAgain(); }
};

//==============================================================================
TimeEditor::TimeEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    picture = &keep (std::make_unique<Picture> (device));

    // Engage, in the header in every mode, as wide as a large knob's cell, to hit while the song plays.
    addHeaderSwitch (Time::engage, {}, ParameterControls::getCellWidth (ParameterControls::Size::large));

    // The picture, untitled, as the tabs over it name the mode, taking what width there is; beside it the mode's own controls,
    // untitled, as their names say what they are. Where each shows alone (a third of the dock), the Graph and the Controls
    // name it, in every mode. On the tape's stop, Sync, beside the Stop, swaps its time for its note value in one cell (as
    // the Delay's Time and Note).
    const DeviceLayout::Part picturePart { .title = {},
                                           .name = words::timeEditor::parts::graph,
                                           .content = picture,
                                           .width = 300,
                                           .height = 200,
                                           .minimumHeight = 120,
                                           .grows = true,
                                           .minimumWidth = GraphTint::minimumWidth,
                                           .titleSwitch = nullptr,
                                           .heightsAt = nullptr,
                                           .takesWidth = true };

    const auto synced = [] (const std::vector<float>& values) { return devices::isOn (values[(size_t) Time::stopSync]); };
    const auto halfSpeed =
        makeControlsPart ({}, { Time::loop, Time::speed, Time::smooth }, 3).withName (words::timeEditor::parts::controls);
    const auto stutter = makeControlsPart ({}, { Time::slice, Time::every, Time::gate, Time::pitch, Time::smooth }, 3)
                             .withName (words::timeEditor::parts::controls);
    const auto tapeStop = makeControlsPart ({},
                                            { ParameterEntry (Time::stop).swapsWith (ParameterEntry (Time::stopNote), synced),
                                              Time::stopSync, Time::start, Time::curve },
                                            2)
                              .withName (words::timeEditor::parts::controls);

    setModes (Time::mode, { { { picturePart }, { halfSpeed } }, { { picturePart }, { stutter } }, { { picturePart }, { tapeStop } } },
              modeTips);
}

TimeEditor::~TimeEditor() = default;

juce::Component& TimeEditor::getPicture() const noexcept
{
    return *picture;
}

juce::Point<float> TimeEditor::getDotPosition() const
{
    return picture->getDotPosition();
}

juce::Button& TimeEditor::getEngageButton() const noexcept
{
    auto* button = dynamic_cast<juce::Button*> (findControl (Time::engage));
    jassert (button != nullptr); // the header's switch
    return *button;
}

float TimeEditor::getShownProgress() const
{
    return picture->getShownProgress();
}

std::pair<juce::String, juce::String> TimeEditor::getReadouts() const
{
    return picture->getReadouts();
}

void TimeEditor::modeShown (int mode)
{
    if (picture != nullptr)
        picture->showMode (mode);
}
} // namespace phazite::ui
