// SPDX-License-Identifier: AGPL-3.0-or-later
// Displays that Phazite's synths share (docs/design.md, section 9): an envelope's shape, with how far the newest note has
// got; an LFO's wave, with where it is in its cycle; and a filter's response, which moves with the note as its envelope and
// LFO open and close it, with a dot on the curve at the cutoff to drag. Their editors give them their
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
// pointer is over it or drags it (every graph's grammar, graph::HandleDrag). While a point is dragged the picture keeps its
// scale, so that the point stays under the pointer.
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

// A filter's response: at its cutoff as set, and, fainter, where the newest note plays it now; Sample & Hold's up to its
// cutoff, and the band above it folded back (graph::paintFoldBand()). A dot on the curve at the cutoff, as high as the curve
// is there (graph::placeOnCurve()), so that it rises with the peak as the resonance grows, which a drag from anywhere moves
// (sideways the cutoff, up and down the resonance, both as one undo step, as far as the pointer goes: GraphDot, which keeps
// every graph's grammar). Its readout, at its top right, shows only while the pointer is over the picture or a drag holds the
// dot (at rest it would repeat the Cutoff knob under it): what the dot moves, by name, after the readout's word; its lines and
// numbers every 12 dB, or 24 where the picture is too short for 12 (graph::getLevelLineStep()), over the whole picture
// (graph::AxisLabels), those the readout would meet giving way while it shows.
class FilterView : public juce::Component,
                   public juce::TooltipClient,
                   public graph::AxisLabels,
                   private DisplayTicker::Display
{
public:
    // readValues: the synth's parameters' values, read once for each drawing; magnitude: the response for them, as a gain, with
    // the cutoff at a frequency, at a frequency; playing: the cutoff the newest note plays now (0 for none).
    using Response = std::function<double (const std::vector<float>& values, double cutoff, double frequency)>;
    FilterView (const juce::String& title, ParameterHandle cutoff, ParameterHandle resonance,
                std::function<std::vector<float>()> readValues, Response magnitude, std::function<float()> playing);

    // Where the response folds back what comes in, for the values with the cutoff at a frequency (Sample & Hold's: its
    // cutoff), 0 for none; unset, it folds nothing.
    using Fold = std::function<double (const std::vector<float>& values, double cutoff)>;
    void setFold (Fold);

    // Where it draws its dot, in its own coordinates: on the curve at the cutoff. And the curve's level at a frequency, in
    // decibels, as drawn (down to just under its bottom).
    juce::Point<float> getDotPosition() const;
    float getCurveDecibels (double frequency) const;

    // A word its readout says before the cutoff, for the values (the Synth's "Driven"), or none.
    void setReadoutWord (std::function<juce::String (const std::vector<float>& values)>);

    // What its readout says, shown or not; whether it shows now (the pointer over the picture, or a drag holding the dot);
    // and the box it is drawn in, at the picture's top right, in its own coordinates (empty while it doesn't show).
    juce::String getReadout() const;
    bool isReadoutShown() const;
    juce::Rectangle<float> getReadoutBox() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    juce::String getTooltip() override { return dot.getDrag().getTooltip(); }

private:
    ParameterHandle cutoff, resonance;
    std::function<std::vector<float>()> readValues;
    Response magnitude;
    std::function<float()> playing;
    Fold fold;
    std::function<juce::String (const std::vector<float>&)> readoutWord;
    float shownPlaying = 0.0f;
    std::vector<float> shownValues; // read at each tick, drawing and drag, for the dot to sit on the curve drawn
    DrawnNumbers drawn;
    GraphDot dot { *this, [this] { return getDotPosition(); } }; // which drags the cutoff and the resonance

    juce::Rectangle<float> getCurveArea() const;
    graph::FrequencyAxis getFrequencies() const;
    graph::LevelAxis getLevels() const;
    void placeLabels();
    juce::Rectangle<float> placeReadout (const juce::String&) const;
    float getDecibels (double cutoffHertz, double frequency) const;
    void tick() override;
};

//==============================================================================
// What the editors of the synths (the Synth's, the FM synth's and the Sampler's) build alike, so that each shows the same block
// with the same controls in the same order, the device's own after them: the Filter (its response over its type, slope,
// cutoff, resonance and key tracking), an Envelope (its picture over its times, sustain and curves), an LFO (its wave over its
// shape, its rate or note value in one cell, its sync and its depth) and the Voice (how its notes play: poly or mono, the glide
// and its mode, the bend), each from which of the device's parameters they are, by its enum.
class SynthEditorBase : public DeviceEditorBase
{
protected:
    explicit SynthEditorBase (const DeviceHandle&);

    // A filter's parameters: its switch, its type, cutoff, resonance, key tracking and slope; and the device's own controls
    // after them (the FM synth's envelope amount and velocity, the Synth's drive and character). A filter without a switch,
    // key tracking or a slope (a drum sampler pad's) leaves them out. The type's options are the filter modes
    // (devices::dsp::FilterMode) in their order, all nine or the first of them (a drum sampler pad's three), shown as
    // pictures of their responses.
    struct FilterParameters
    {
        std::optional<devices::DeviceParameter> on {};
        devices::DeviceParameter type, cutoff, resonance;
        std::optional<devices::DeviceParameter> keyTracking {}, slope {};
        std::vector<ParameterEntry> more {};
    };

    // Its response, "Filter response", drawn for the device's values (in its description's order) as they are now by the synth's
    // own magnitude at the rate it plays at, and fainter where the newest note plays it now (playing: its cutoff, 0 for none).
    using Magnitude = double (*) (std::span<const float> values, double cutoff, double frequency, double sampleRate);
    FilterView& makeFilterView (const FilterParameters&, const devices::DeviceInfo&, Magnitude, std::function<float()> playing);

    // Its controls: the type as a list, or as pictures of its responses where its types are the filter modes (buttons where
    // they fit, else a list with them: graph::makeFilterTypePicture()), the slope (faint for a type it doesn't shape), the
    // cutoff, the resonance and the key tracking, then the others.
    static std::vector<ParameterEntry> getFilterControls (const FilterParameters&);

    // While a filter's type, by its parameter, is one a slope shapes: low-pass, high-pass, band-pass or notch, 12 or 24 dB per
    // octave (dsp::FilterSettings::steep); not a comb, the vowel, the phaser or the sample and hold.
    static ParameterEntry::Test isClassicType (devices::DeviceParameter type);

    // The Filter part: its response over its controls, so many to a row, switched at its title.
    DeviceLayout::Part makeFilterPart (const FilterParameters&, FilterView&, int columns = 4);

    // An envelope's part: its picture, whose points drag and whose stages bend (EnvelopeView), over its attack, decay, sustain
    // and release, its curves, each named in full, and the controls given after them, four to a row; switched at its title
    // where it has a switch. level: the newest note's envelope now, from 0 to 1.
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

    // Its controls, in the block's order.
    static std::vector<ParameterEntry> getEnvelopeControls (const EnvelopePart&);
    MadeEnvelope makeEnvelopePart (const EnvelopePart&);

    // An LFO's part: its wave (LfoView) from its shape, with where it is now (phase: from 0 to 1, below 0 for nowhere), over its
    // shape, its rate, which shares its cell with its note value where it can keep time with the song (its sync, a switch,
    // picks which shows), its sync, its depth where it has one, then the controls given after them; a drag on the wave sets its
    // depth, where it has one, and the wheel its rate, or the note value while it keeps time; switched at its title where it
    // has a switch.
    struct LfoPart
    {
        juce::String title {}, pictureTitle {};
        devices::DeviceParameter shape, rate;
        std::function<float()> phase {};
        std::optional<devices::DeviceParameter> sync {}, division {}, depth {};
        std::vector<ParameterEntry> more {};
        int columns = 3;
        std::optional<devices::DeviceParameter> partSwitch {};
        int pictureHeight = 56, pictureMinimumHeight = 32;
    };

    static std::vector<ParameterEntry> getLfoControls (const LfoPart&);
    DeviceLayout::Part makeLfoPart (const LfoPart&);

    // The Voice part: poly or mono, the glide and how it glides (where it has a choice of that), the bend's range, then the
    // device's own controls (the Synth's velocity, phase and quality), so many to a row.
    struct VoiceParameters
    {
        devices::DeviceParameter mode, glide;
        std::optional<devices::DeviceParameter> glideMode {};
        devices::DeviceParameter bend;
        std::vector<ParameterEntry> more {};
        int columns = 3;
    };

    static std::vector<ParameterEntry> getVoiceControls (const VoiceParameters&);
    DeviceLayout::Part makeVoicePart (const VoiceParameters&);
};
} // namespace phazite::ui
