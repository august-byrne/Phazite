// SPDX-License-Identifier: AGPL-3.0-or-later
// Displays that Phazite's synths share (docs/design.md, section 9): an envelope's shape, with how far the newest note has
// got; an LFO's wave, with where it is in its cycle; and a filter's response, which moves with the note as its envelope and
// LFO open and close it, with a dot at the cutoff (as high as the resonance) to drag. Their editors give them their
// parameters' handles and what the synth plays (functions read once a refresh); each refreshes from the DisplayTicker. And
// the parts the synths' editors build of them alike (SynthEditorBase).
#pragma once

#include "DeviceEditorBase.h"
#include "DeviceGraph.h"
#include "GraphDot.h"
#include "devices/core/DeviceParameter.h"
#include "model/devices/ParameterHandle.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace phazite::ui
{
// An envelope's attack, decay, sustain and release, each stage along its curve (dsp::Adsr), and a line at the level of the
// newest note's. Its points drag (the owner, 2026-11-01: a picture's key points should move as its knobs do, as Ableton's
// envelopes' breakpoints do): the peak sideways for the attack, the corner where the decay ends sideways for the decay and up
// and down for the sustain, and the end sideways for the release; a double-click puts a point back where it started. With
// its curves given, each stage that goes up or down bends by the handle in its middle, dragged up or down, as Vital's,
// FabFilter Twin's and Ableton's envelopes bend (no envelope found bends with the wheel, which scrolls the view around it:
// docs/design.md, B123); a double-click on a stage puts its curve back. Each drag is one undo step; Shift drags in fine
// steps; a right-click on a point or a handle shows its parameters' menus, and their values show in the corner while the
// pointer is over it or drags it (every graph's grammar, graph::HandleDrag). While a point is dragged the picture keeps its scale, so that the point stays under the pointer.
class EnvelopeView : public juce::Component,
                     public juce::TooltipClient,
                     private DisplayTicker::Display
{
public:
    // Times in milliseconds, the sustain from 0 to 1; level: the newest note's envelope now, from 0 to 1.
    EnvelopeView (const juce::String& title, ParameterHandle attack, ParameterHandle decay, ParameterHandle sustain,
                  ParameterHandle release, std::function<float()> level);

    // How its stages bend (from -1 to 1: dsp::Adsr::setCurves()), which its handles then change.
    void setCurves (ParameterHandle attackCurve, ParameterHandle decayCurve, ParameterHandle releaseCurve);

    float getShownLevel() const noexcept { return shownLevel; }

    enum class Point
    {
        attack, // the peak
        decay,  // the corner where the decay ends, at the sustain level
        release // the end
    };

    juce::Point<float> getPointPosition (Point) const;

    // The handle in the middle of the stage that ends at a point, which bends it; none while the stage is level (a decay to
    // a full sustain, a release from none) or its curves aren't given.
    std::optional<juce::Point<float>> getBendPosition (Point) const;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    juce::String getTooltip() override { return drag.getTooltip(); }

private:
    // What a press takes: a point, or the handle that bends the stage ending at it; as a handle, by its id.
    struct Target
    {
        Point point = Point::attack;
        bool bend = false;
    };

    static int getID (Target target) { return (int) target.point * 2 + (target.bend ? 1 : 0); }

    ParameterHandle attack, decay, sustain, release;
    ParameterHandle attackCurve, decayCurve, releaseCurve; // empty until given
    graph::HandleDrag drag { *this };                      // after the handles it moves
    std::function<float()> level;
    float shownLevel = 0.0f;
    DrawnNumbers drawn;
    std::array<float, 7> placed {};          // its shape, as its handles were placed by it
    float dragTotal = 0.0f, dragHold = 0.0f; // the picture's time across, and its held sustain's, while a point is dragged

    // The stages across the picture: the attack, the decay, a held sustain and the release, each at least a little wide.
    struct Layout
    {
        juce::Rectangle<float> area;
        float attack = 0.0f, decay = 0.0f, hold = 0.0f, release = 0.0f, total = 1.0f;

        float x (float time) const { return area.getX() + time / total * area.getWidth(); }
        float y (float value) const { return area.getBottom() - value * area.getHeight(); }
    };

    Layout getLayout() const;
    std::vector<graph::Handle> makeHandles();
    std::array<float, 7> getShape() const; // what places its handles: the times, the sustain, the curves, as they play
    std::optional<Target> getDragged() const;
    std::optional<Point> findStage (float x) const; // the stage under a place across the picture, by the point it ends at
    ParameterHandle& getTimeOf (Point);
    ParameterHandle& getCurveOf (Point);
    float getCurve (Point) const;                      // a stage's, or an analog envelope's while its curves aren't given
    float getStageLevel (Point, float fraction) const; // the envelope a fraction of a stage's time in, from 0 to 1
    static float getUpward (Point);                    // how a stage's curve changes to bend it up
    void tick() override;
};

// An LFO's wave, one cycle, and a dot where it is now. With its controls given, a drag up or down sets its depth (the wave
// drawn as tall as it moves) and the wheel its rate, or with its sync on, the note value, each one undo step; a right-click shows
// their menus, and their values show in the corner while the pointer is over it (every graph's grammar, graph::HandleDrag).
class LfoView : public juce::Component,
                public juce::TooltipClient,
                private DisplayTicker::Display
{
public:
    // shapeAt: the wave at a phase from 0 to 1, from -1 to 1; phase: where it is now, from 0 to 1 (below 0 for nowhere).
    LfoView (const juce::String& title, std::function<float (float phase)> shapeAt, std::function<float()> phase);

    // What a drag and the wheel change: the depth from 0 to 1 (none: drawn whole, and a drag changes nothing), the rate in
    // hertz, and while sync, a switch, is on, the division, a choice of note values.
    void setControls (ParameterHandle depth, ParameterHandle rate, ParameterHandle sync = {}, ParameterHandle division = {});

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    juce::String getTooltip() override { return drag.getTooltip(); }

private:
    static constexpr int drawnWavePoints = 64; // where a tick reads the wave, to see whether it changed

    std::function<float (float)> shapeAt;
    std::function<float()> phase;
    ParameterHandle depth, rate, sync, division;
    graph::HandleDrag drag { *this };   // after the handles it moves
    graph::WheelGesture wheel { drag }; // and turns
    float shownPhase = -1.0f;
    DrawnNumbers drawn;
    ParameterHandle* declaredWheel = nullptr; // what its handle's wheel turns, as it was made

    float getDrawnDepth() const;          // how tall the wave is drawn, from 0 to 1
    ParameterHandle* getWheelParameter(); // the rate, or the note value while in time; none without controls
    void tick() override;
};

// An LFO's wave as the synths' LFO views draw it, by its shape's number (in dsp::LfoShape's order): dsp::Lfo's own
// values, and the random one as one level across the cycle, as it holds one value a cycle.
float getDrawnLfoValue (int shape, float phase);

// A filter's response: at its cutoff as set, and, fainter, where the newest note plays it now; a dot at the cutoff, as high
// as the resonance, which a drag from anywhere moves (both, as one undo step, as far as the pointer goes: GraphDot, which keeps
// every graph's grammar); the readout says the cutoff, and the resonance too while the pointer is over the picture.
class FilterView : public juce::Component,
                   public juce::TooltipClient,
                   private DisplayTicker::Display
{
public:
    // readValues: the synth's parameters' values, read once for each drawing; magnitude: the response for them, as a gain, with
    // the cutoff at a frequency, at a frequency; playing: the cutoff the newest note plays now (0 for none).
    using Response = std::function<double (const std::vector<float>& values, double cutoff, double frequency)>;
    FilterView (const juce::String& title, ParameterHandle cutoff, ParameterHandle resonance,
                std::function<std::vector<float>()> readValues, Response magnitude, std::function<float()> playing);

    juce::Point<float> getDotPosition() const;

    // A word its readout says before the cutoff, for the values (the Synth's "Driven"), or none.
    void setReadoutWord (std::function<juce::String (const std::vector<float>& values)>);

    // What its readout says now.
    juce::String getReadout() const;

    void paint (juce::Graphics&) override;
    juce::String getTooltip() override { return dot.getDrag().getTooltip(); }

private:
    ParameterHandle cutoff, resonance;
    std::function<std::vector<float>()> readValues;
    Response magnitude;
    std::function<float()> playing;
    std::function<juce::String (const std::vector<float>&)> readoutWord;
    float shownPlaying = 0.0f;
    DrawnNumbers drawn;
    GraphDot dot { *this, [this] { return getDotPosition(); } }; // which drags the cutoff and the resonance

    graph::FrequencyAxis getFrequencies() const;
    void tick() override;
};

//==============================================================================
// What the editors of the synths (the Synth's, the FM synth's and the Sampler's) build alike: the filter's response over its
// controls, an envelope's picture over its controls and an LFO's wave over its controls, each from which of the device's
// parameters they are, by its enum, and what differs from synth to synth.
class SynthEditorBase : public DeviceEditorBase
{
protected:
    explicit SynthEditorBase (const DeviceHandle&);

    // A filter's parameters: its switch, its type, cutoff, resonance, key tracking and slope; and the controls after the slope
    // (the FM synth's and the Sampler's envelope and velocity, the Synth's drive).
    struct FilterParameters
    {
        devices::DeviceParameter on, type, cutoff, resonance, keyTracking, slope;
        std::vector<ParameterEntry> more {};
    };

    // Its response, "Filter response", drawn for the device's values (in its description's order) as they are now by the synth's
    // own magnitude at the rate it plays at, and fainter where the newest note plays it now (playing: its cutoff, 0 for none).
    using Magnitude = double (*) (std::span<const float> values, double cutoff, double frequency, double sampleRate);
    FilterView& makeFilterView (const FilterParameters&, const devices::DeviceInfo&, Magnitude, std::function<float()> playing);

    // Its controls: the type, cutoff, resonance, key tracking and slope, then the others.
    static std::vector<ParameterEntry> getFilterControls (const FilterParameters&);

    // The Filter part: its response over its controls, four to a row, switched at its title.
    DeviceLayout::Part makeFilterPart (const FilterParameters&, FilterView&);

    // An envelope's part: its picture, whose points drag and whose stages bend (EnvelopeView), over its times, sustain and
    // bends and the controls given after them, four to a row; switched at its title where it has a switch. level: the newest
    // note's envelope now, from 0 to 1.
    struct EnvelopePart
    {
        juce::String title, pictureTitle;
        devices::DeviceParameter attack, decay, sustain, release, attackCurve, decayCurve, releaseCurve;
        std::function<float()> level;
        std::vector<ParameterEntry> more {};
        std::optional<devices::DeviceParameter> partSwitch {};
        int pictureHeight = 56, pictureMinimumHeight = 32;
    };

    struct MadeEnvelope
    {
        DeviceLayout::Part part;
        EnvelopeView& view;
    };

    MadeEnvelope makeEnvelopePart (const EnvelopePart&);

    // An LFO's part: its wave (LfoView) from its shape, with where it is now (phase: from 0 to 1, below 0 for nowhere), over
    // its controls; a drag on the wave sets its depth, where it has one, and the wheel its rate, or the note value while it
    // keeps time with the song, where it can; switched at its title where it has a switch.
    struct LfoPart
    {
        juce::String title, pictureTitle;
        devices::DeviceParameter shape, rate;
        std::vector<ParameterEntry> controls;
        int columns;
        std::function<float()> phase;
        std::optional<devices::DeviceParameter> depth {}, sync {}, division {}, partSwitch {};
        int pictureHeight = 56, pictureMinimumHeight = 32;
    };

    DeviceLayout::Part makeLfoPart (const LfoPart&);
};
} // namespace phazite::ui
