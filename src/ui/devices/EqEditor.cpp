// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EqEditor.h"
#include "DeviceTint.h"
#include "ParameterControls.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"
#include "devices/eq/Equalizer.h"
#include "model/base/Utf8.h"
#include "text/Text.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <iterator>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using Eq = devices::Equalizer;
    using Placement = Eq::Placement;

    constexpr double lowestFrequency = 20.0, highestFrequency = 20000.0;
    constexpr double gainRange = 24.0; // the graph shows the bands' whole range, -24 to +24 dB
    constexpr double defaultSampleRate = 48000.0;
    constexpr int bandsGroup = 1;              // the band tabs' radio group
    constexpr int graphWidth = 400;            // as wide at any height
    constexpr float shownGainStep = 0.01f;     // a dynamic band's gain as the curves show it: steps of this many decibels
    constexpr float dashes[] = { 4.0f, 3.0f }; // the side's and the right's curves, dashed

    const auto labelHeight = juce::roundToInt (TextSize::small) + Space::xs;
    const auto knobCell = compactKnobSize + Space::l;

    // Beside the graph: the band tabs in one row, the band's switch and shape, its slope and placement, then its knobs and
    // the output's, and under the output the Phase with the latency.
    int getControlsWidth()
    {
        return EqEditor::numKnobs * knobCell;
    }

    int getControlsHeight()
    {
        return controlHeight + Space::s + 2 * controlHeight + Space::xs + Space::s + compactKnobSize + 2 * labelHeight + Space::xs
               + controlHeight;
    }

    const devices::ParameterInfo& getInfo (devices::DeviceParameter parameter)
    {
        return Eq::info.parameters[(size_t) parameter.getIndex()];
    }

    devices::DeviceParameter indexOf (int band, Eq::Field field)
    {
        return Eq::getParameterIndex (band, field);
    }

    bool hasGain (int type)
    {
        return type == (int) Eq::BandType::lowShelf || type == (int) Eq::BandType::bell || type == (int) Eq::BandType::highShelf;
    }

    bool isCut (int type)
    {
        return type == (int) Eq::BandType::lowCut || type == (int) Eq::BandType::highCut;
    }

    juce::Colour getBandColour (int band)
    {
        return juce::Colour (partColours[(size_t) band % std::size (partColours)]);
    }

    double toDecibels (double magnitude)
    {
        return 20.0 * std::log10 (std::max (magnitude, 1.0e-6));
    }

    // A band's values, as a list of all of them holds them.
    struct BandValues
    {
        bool on;
        int type;
        Placement placement;
        float gain, dynamic;

        BandValues (const std::vector<float>& values, int band)
            : on (devices::isOn (values, indexOf (band, Eq::on))),
              type (devices::choice<int> (values, indexOf (band, Eq::type))),
              placement (devices::choice<Placement> (values, indexOf (band, Eq::placement), (int) Placement::right + 1)),
              gain (values[(size_t) indexOf (band, Eq::gain)]),
              dynamic (values[(size_t) indexOf (band, Eq::dynamic)])
        {
        }

        // A bell or a shelf whose gain moves with the sound.
        bool isDynamic() const { return on && hasGain (type) && std::abs (dynamic) > 0.0f; }
    };

    const char* getLetter (Placement placement)
    {
        switch (placement)
        {
            case Placement::stereo:
                return "";
            case Placement::mid:
                return "M";
            case Placement::side:
                return "S";
            case Placement::left:
                return "L";
            case Placement::right:
                return "R";
        }

        return "";
    }

    // The colour of a way's curve: one curve (Stereo) in the text colour; the middle's and the left's in the device's colour,
    // the side's and the right's in the analyzer's second trace's (the faint one's), dashed.
    bool isSecond (Placement way)
    {
        return way == Placement::side || way == Placement::right;
    }

    juce::Colour getWayColour (Placement way, const Palette& palette, juce::Colour tint)
    {
        return way == Placement::stereo ? palette.text : isSecond (way) ? palette.textMuted : tint;
    }

    // What of the sound a way's spectrum shows: the louder of the two sides for the whole of it.
    graph::SpectrumTrace::Channels getChannels (Placement way)
    {
        switch (way)
        {
            case Placement::mid:
                return graph::SpectrumTrace::Channels::middle;
            case Placement::side:
                return graph::SpectrumTrace::Channels::side;
            case Placement::left:
                return graph::SpectrumTrace::Channels::left;
            case Placement::right:
                return graph::SpectrumTrace::Channels::right;
            case Placement::stereo:
                break;
        }

        return graph::SpectrumTrace::Channels::louder;
    }

    // Each band's sections, designed once for a curve of many points.
    std::array<Eq::BandShape, Eq::numBands> getShapes (const std::vector<float>& shown, double sampleRate)
    {
        std::array<Eq::BandShape, Eq::numBands> shapes {};

        for (int band = 0; band < Eq::numBands; ++band)
            shapes[(size_t) band] = Eq::getBandShape (shown, band, sampleRate);

        return shapes;
    }

    // What is heard of each way through the EQ at a frequency, by its placement's number: the output and each band on the ways
    // it acts on, as complex gains in their order, then what came in mixed back in at the Mix, as its Phase plays it
    // (Eq::heard()).
    std::array<double, 5> getHeardByWay (const std::vector<float>& shown, const std::array<Eq::BandShape, Eq::numBands>& shapes,
                                         double frequency, double sampleRate)
    {
        std::array<std::complex<double>, 5> through {};
        through.fill (std::complex<double> ((double) devices::dsp::decibelsToGain (shown[(size_t) Eq::outputParameter]), 0.0));

        for (int band = 0; band < Eq::numBands; ++band)
        {
            if (shapes[(size_t) band].numSections == 0)
                continue;

            const auto placement = BandValues (shown, band).placement;
            const auto response = shapes[(size_t) band].getResponse (frequency, sampleRate);

            for (size_t way = 0; way < through.size(); ++way)
                if (Eq::actsOn (placement, (Placement) way))
                    through[way] *= response;
        }

        std::array<double, 5> heard {};

        for (size_t way = 0; way < through.size(); ++way)
            heard[way] = Eq::heard (through[way], shown);

        return heard;
    }

    text::Text getWayName (Placement placement)
    {
        switch (placement)
        {
            case Placement::stereo:
                return words::eqEditor::texts::stereo;
            case Placement::mid:
                return words::eqEditor::texts::mid;
            case Placement::side:
                return words::eqEditor::texts::side;
            case Placement::left:
                return words::eqEditor::texts::left;
            case Placement::right:
                return words::eqEditor::texts::right;
        }

        return {};
    }
} // namespace

//==============================================================================
class EqEditor::Graph : public juce::Component,
                        public juce::TooltipClient
{
public:
    explicit Graph (EqEditor& e)
        : editor (e)
    {
        setTitle (words::eqEditor::titles::eqCurve);
        setDescription (words::eqEditor::descriptions::dragABandsDot);

        for (int band = 0; band < Eq::numBands; ++band)
        {
            const auto handleOf = [this, band] (Eq::Field field, const juce::String& stepName)
            { return getParameterOf (editor.device, indexOf (band, field), stepName); };
            const auto number = band + 1;
            bandFrequencies[(size_t) band] = handleOf (Eq::frequency, words::eqEditor::bands::move (number));
            gains[(size_t) band] = handleOf (Eq::gain, {});
            qs[(size_t) band] = handleOf (Eq::q, {});
            dynamics[(size_t) band] = handleOf (Eq::dynamic, words::eqEditor::bands::changeDynamic (number));
            thresholds[(size_t) band] = handleOf (Eq::threshold, {});
        }

        drag.onCancelled = [this] { editor.refresh(); };
        drag.makeHandles = [this] { return makeHandles(); };
    }

    // The editor's values read: where they moved a band's dot or handle, its handles with it.
    void valuesRead()
    {
        if (editor.values != placed)
            drag.handlesChanged();
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    float xFor (double frequency) const
    {
        return (float) (std::log (frequency / lowestFrequency) / std::log (highestFrequency / lowestFrequency) * getWidth());
    }

    double frequencyFor (float x) const
    {
        return lowestFrequency * std::pow (highestFrequency / lowestFrequency, juce::jlimit (0.0, 1.0, (double) x / getWidth()));
    }

    float yForGain (double decibels) const { return (float) ((0.5 - decibels / (2.0 * gainRange)) * getHeight()); }
    double gainFor (float y) const { return (0.5 - (double) y / getHeight()) * 2.0 * gainRange; }

    // A shelf's or bell's dot is at its gain; a cut's or notch's on the line at 0 dB.
    juce::Point<float> getDot (int band) const
    {
        const auto& shown = editor.values;
        const auto type = devices::choice<int> (shown, indexOf (band, Eq::type));
        const auto gain = hasGain (type) ? (double) shown[(size_t) indexOf (band, Eq::gain)] : 0.0;
        return { xFor (shown[(size_t) indexOf (band, Eq::frequency)]), yForGain (juce::jlimit (-gainRange, gainRange, gain)) };
    }

    // A dynamic band's handle, where its gain goes at its whole Dynamic (kept in the graph); and the mark on its line where
    // its gain is now.
    std::optional<juce::Point<float>> getHandle (int band) const
    {
        const BandValues shown (editor.values, band);

        if (! shown.isDynamic())
            return std::nullopt;

        const auto dot = getDot (band);
        return juce::Point<float> (dot.x, yForGain (juce::jlimit (-gainRange, gainRange, (double) (shown.gain + shown.dynamic))));
    }

    float getMarkY (int band) const { return yForGain (juce::jlimit (-gainRange, gainRange, (double) editor.getShownGain (band))); }

    void paint (juce::Graphics& g) override
    {
        const auto& palette = getPalette (*this);
        g.setColour (palette.background);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), getShapeCorner (*this, cornerRadius));

        paintGrid (g, palette);

        // Behind its curve, what comes in, faint, then what the EQ plays, in its colour, each tilted alike: one trace while it
        // draws one curve, or a trace for each way whose curve it draws, the middle's and the side's, or the left's and the
        // right's, each in its curve's colour.
        const graph::FrequencyAxis frequencies { getLocalBounds().toFloat(), lowestFrequency, highestFrequency };
        const auto levels = graph::SpectrumTrace::getLevels (getLocalBounds().toFloat());
        editor.input.paint (g, frequencies, levels, palette.textMuted.withAlpha (GraphTint::spectrumFill),
                            palette.textMuted.withAlpha (GraphTint::spectrumLine * 0.5f));
        const auto tint = getDeviceTint (*this);

        for (const auto way : getWays())
        {
            const auto colour = editor.getSpectrumColour (way);
            editor.output.paint (g, frequencies, levels, colour.withAlpha (GraphTint::spectrumFill * 1.5f),
                                 colour.withAlpha (GraphTint::spectrumLine), getChannels (way));
        }

        // The selected band's own curve, filled to 0 dB, and the curve of every band together (or the curves of the ways through
        // it), worked out again only when they change (known bug 130): not at each of the analyzer's 30 repaints a second.
        updateCurves();
        g.setColour (getBandColour (editor.selectedBand).withAlpha (GraphTint::partCurve));
        g.fillPath (bandCurve);
        paintCurves (g, palette, tint);

        paintDynamics (g, palette);
        paintDots (g, palette);
        graph::paintReadout (g, palette, getLocalBounds().toFloat(), drag.getReadout(), juce::Justification::topLeft);
    }

    // How many times its curves were worked out, for the tests.
    int getCurvesWorkedOut() const noexcept { return curvesWorkedOut; }

    // A way's curve at a frequency, in decibels, as drawn (kept to the graph's range).
    float getCurveDecibels (Placement way, double frequency) const
    {
        const auto sampleRate = editor.getSampleRate();
        const auto heard = getHeardByWay (editor.playing, getShapes (editor.playing, sampleRate), frequency, sampleRate);
        return (float) juce::jlimit (-gainRange, gainRange, toDecibels (heard[(size_t) way]));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto* handle = drag.findAt (e.position);

        if (handle == nullptr)
            return;

        const auto id = handle->id;
        auto taking = handle->parameters;
        const auto band = getBand (id);
        editor.selectBand (band);

        // A right-click's menu is the drag's (its handles').
        if (e.mods.isPopupMenu())
            return;

        // A dynamic band's handle: its Dynamic; or its frequency and, for a shelf or a bell, its gain: each from where it is set
        // by hand, as one undo step.
        draggingDynamic = isDynamicHandle (id);
        dragBand = band;
        draggingGain = ! draggingDynamic && taking.size() > 1; // a dot with a gain moves it after its frequency (getDotParameters())
        drag.take (std::move (taking), id);
    }

    // The dot moves as far as the pointer (a fifth as far with Shift): a dot taken at its edge doesn't jump to the pointer. A
    // handle moves up and down.
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto moved = drag.getMoved (e);

        if (draggingDynamic)
        {
            const auto gain = (double) editor.values[(size_t) indexOf (dragBand, Eq::gain)];
            drag.moveAlong (
                0, moved.y, [this, gain] (float dynamic) { return yForGain (gain + dynamic); },
                [this, gain] (float y) { return (float) juce::jlimit (-gainRange, gainRange, gainFor (y) - gain); });
            editor.refresh();
            return;
        }

        drag.moveAlong (
            0, moved.x, [this] (float hertz) { return xFor (hertz); },
            [this] (float x) { return (float) juce::jlimit (lowestFrequency, highestFrequency, frequencyFor (x)); });

        if (draggingGain)
            drag.moveAlong (
                1, moved.y, [this] (float decibels) { return yForGain (decibels); },
                [this] (float y) { return (float) juce::jlimit (-gainRange, gainRange, gainFor (y)); });

        editor.refresh();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        drag.end();
        draggingDynamic = false;
    }

    // Over a dot, the wheel narrows or widens its band (in finer steps with Shift), as one undo step until it rests (known bug
    // 118); elsewhere it is the view's, to scroll it.
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const auto* handle = drag.isTaken() ? nullptr : drag.findAt (e.position);
        const auto band = handle != nullptr && ! isDynamicHandle (handle->id) ? getBand (handle->id) : -1;

        if (band < 0)
        {
            drag.passWheelOn (e, wheel);
            return;
        }

        if (! qWheel.takes (e, wheel))
            return;

        const auto& info = getInfo (indexOf (band, Eq::q));
        auto& q = qs[(size_t) band];
        const auto octaves = 2.0f * wheel.deltaY * graph::getFineFactor (e.mods);
        qWheel.turn (q, devices::constrain (info, q.getBaseValue() * std::pow (2.0f, octaves)));
        editor.refresh();
    }

    // The ways whose curves it draws (EqEditor::getCurvesShown()).
    std::vector<Placement> getWays() const
    {
        auto middle = false, sides = false;

        for (int band = 0; band < Eq::numBands; ++band)
        {
            const BandValues shown (editor.values, band);

            if (! shown.on)
                continue;

            middle = middle || shown.placement == Placement::mid || shown.placement == Placement::side;
            sides = sides || shown.placement == Placement::left || shown.placement == Placement::right;
        }

        std::vector<Placement> ways;

        if (middle)
            ways.insert (ways.end(), { Placement::mid, Placement::side });

        if (sides)
            ways.insert (ways.end(), { Placement::left, Placement::right });

        if (ways.empty())
            ways.push_back (Placement::stereo);

        return ways;
    }

private:
    // What a press under the pointer takes, by its handle's id: a band's dot, or a dynamic band's handle.
    static int getDotID (int band) { return 2 * band; }
    static int getDynamicID (int band) { return 2 * band + 1; }
    static int getBand (int handleID) { return handleID / 2; }
    static bool isDynamicHandle (int handleID) { return handleID % 2 == 1; }

    EqEditor& editor;
    std::array<ParameterHandle, Eq::numBands> bandFrequencies, gains, dynamics, thresholds; // each band's, which its handles move
    std::array<ParameterHandle, Eq::numBands> qs;                                           // and which the wheel turns
    graph::HandleDrag drag { *this };                                                       // after the handles it moves
    graph::WheelGesture qWheel { drag };                                                    // and turns
    bool draggingGain = false, draggingDynamic = false;
    int dragBand = -1;
    std::vector<float> placed; // the editor's values its handles were placed by
    juce::Path bandCurve;
    std::vector<std::pair<Placement, juce::Path>> curves; // each way's, as the bands play now
    std::vector<float> curvesFor;                         // what they were worked out for
    int curvesWorkedOut = 0;
    std::vector<graph::PlacedText> shownLabels; // its grid's numbers, as placeLabels() placed them at its size

    // What a drag of a band's dot moves: its frequency and, for a shelf or a bell, its gain.
    std::vector<ParameterHandle*> getDotParameters (int band)
    {
        if (hasGain (devices::choice<int> (editor.values, indexOf (band, Eq::type))))
            return { &bandFrequencies[(size_t) band], &gains[(size_t) band] };

        return { &bandFrequencies[(size_t) band] };
    }

    // A dot: its frequency and gain, the wheel its Q, a double-click putting back all three (the band stays on), and its
    // menu's shapes and placements after their sections. A dynamic band's handle: its Dynamic, its menu showing its Threshold
    // too. The nearest within the graphs' grab distance of its centre; of two as near, the later band, and
    // a dot over a handle (a small Dynamic's handle sits within its dot's reach). Over a dot, the pointer shows it can be
    // grabbed, and the dot lights up; over a dynamic band's handle, that it moves up and down, and the handle lights up.
    std::vector<graph::Handle> makeHandles()
    {
        placed = editor.values;
        std::vector<graph::Handle> handles;
        handles.reserve ((size_t) (2 * Eq::numBands));

        for (int band = 0; band < Eq::numBands; ++band)
            if (const auto at = getHandle (band))
                handles.push_back ({ .id = getDynamicID (band),
                                     .parameters = { &dynamics[(size_t) band] },
                                     .at = *at,
                                     .reach = GraphTint::grabDistance,
                                     .cursor = juce::MouseCursor::UpDownResizeCursor,
                                     .alsoShown = { &thresholds[(size_t) band] } });

        for (int band = 0; band < Eq::numBands; ++band)
            handles.push_back ({ .id = getDotID (band),
                                 .parameters = getDotParameters (band),
                                 .wheel = &qs[(size_t) band],
                                 .at = getDot (band),
                                 .reach = GraphTint::grabDistance,
                                 .cursor = juce::MouseCursor::DraggingHandCursor,
                                 .alsoReverted = { &gains[(size_t) band], &qs[(size_t) band] },
                                 .addItems = [this, band] (juce::PopupMenu& menu) { addBandItems (menu, band); } });

        return handles;
    }

    void updateCurves()
    {
        const auto sampleRate = editor.getSampleRate();
        const auto width = (float) getWidth();
        const auto& shown = editor.playing;
        auto now = shown;
        now.insert (now.end(), { (float) editor.selectedBand, (float) sampleRate, width, (float) getHeight() });

        if (now == curvesFor)
            return;

        curvesFor = std::move (now);
        ++curvesWorkedOut;
        const auto ways = getWays();
        const auto zero = yForGain (0.0);
        bandCurve.clear();
        bandCurve.startNewSubPath (0.0f, zero);
        curves.clear();

        for (const auto way : ways)
            curves.emplace_back (way, juce::Path());

        // Each band's sections designed once, then evaluated at each point: the selected band alone, and what is heard of each
        // way, the Mix among it.
        const auto shapes = getShapes (shown, sampleRate);
        const auto& selected = shapes[(size_t) editor.selectedBand];

        for (auto x = 0.0f; x <= width; x += 1.5f)
        {
            const auto frequency = frequencyFor (x);
            bandCurve.lineTo (x,
                              yForGain (juce::jlimit (-gainRange, gainRange, toDecibels (selected.getMagnitude (frequency, sampleRate)))));
            const auto heard = getHeardByWay (shown, shapes, frequency, sampleRate);

            for (auto& [way, curve] : curves)
            {
                const auto y = yForGain (juce::jlimit (-gainRange, gainRange, toDecibels (heard[(size_t) way])));

                if (x <= 0.0f)
                    curve.startNewSubPath (x, y);
                else
                    curve.lineTo (x, y);
            }
        }

        bandCurve.lineTo (width, zero);
        bandCurve.closeSubPath();
    }

    void paintCurves (juce::Graphics& g, const Palette& palette, juce::Colour tint)
    {
        const juce::PathStrokeType stroke (GraphTint::curveWidth);

        for (const auto& [way, curve] : curves)
        {
            g.setColour (getWayColour (way, palette, tint));

            if (way == Placement::stereo)
            {
                g.strokePath (curve, stroke);
                continue;
            }

            if (isSecond (way))
            {
                juce::Path dashed;
                stroke.createDashedStroke (dashed, curve, dashes, (int) std::size (dashes));
                g.fillPath (dashed);
            }
            else
            {
                g.strokePath (curve, stroke);
            }
        }

        // Which is which, along the top at the right, each name in its curve's colour.
        if (curves.size() < 2)
            return;

        g.setFont (juce::FontOptions (TextSize::small));
        auto key = getLocalBounds().reduced (Space::s, Space::xs).removeFromTop (labelHeight);

        for (auto it = curves.rbegin(); it != curves.rend(); ++it)
        {
            const juce::String name (getWayName (it->first));
            const auto nameWidth = (int) std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name)) + 1;
            g.setColour (isSecond (it->first) ? palette.textMuted : tint);
            g.drawText (name, key.removeFromRight (nameWidth), juce::Justification::centredRight);
            key.removeFromRight (Space::s);
        }
    }

    void paintGrid (juce::Graphics& g, const Palette& palette)
    {
        const auto width = (float) getWidth(), height = (float) getHeight();

        for (const auto frequency : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            g.setColour (palette.text.withAlpha (GraphTint::grid));
            g.drawVerticalLine (juce::roundToInt (xFor (frequency)), 0.0f, height);
        }

        for (const auto gain : { -18.0, -12.0, -6.0, 6.0, 12.0, 18.0 })
        {
            g.setColour (palette.text.withAlpha (GraphTint::grid));
            g.drawHorizontalLine (juce::roundToInt (yForGain (gain)), 0.0f, width);
        }

        g.setColour (palette.text.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (yForGain (0.0)), 0.0f, width);
        g.setColour (palette.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        graph::paintLabels (g, shownLabels);
    }

public:
    // Its grid's numbers, each in its box: the gains up the left, then the frequencies along the bottom, each right of its
    // line, where it is clear (Space::xs) of those placed before it (graph::placeLabel()). The decades go first, 100, 1k and
    // 10k, which a high shelf is set by: 10k, near the right edge, moves back inside rather than give way. Then 50, 500, 5k,
    // 200 and 2k, each only where it fits: at the default dock 500 would meet 1k, 5k the 10k moved inside, and 200 the 100
    // (the text and its gap wider than the room between their lines), so those three give way; on a narrower graph more
    // follow, the decades last.
    const std::vector<graph::PlacedText>& getLabels() const { return shownLabels; }

    // They are placed again only where they could move: at a new size, and with another look's fonts; not at each paint.
    void resized() override { placeLabels(); }
    void lookAndFeelChanged() override { placeLabels(); }

private:
    void placeLabels()
    {
        const juce::Font font { juce::FontOptions (TextSize::small) };
        const auto within = getLocalBounds().toFloat();
        const auto raise = 0.5f * ((float) labelHeight - font.getHeight()); // as centred in a label's height
        std::vector<graph::PlacedText> numbers;

        for (const auto gain : { -18.0, -12.0, -6.0, 6.0, 12.0, 18.0 })
            graph::placeLabel (numbers, font, (gain > 0.0 ? "+" : "") + juce::String ((int) gain),
                               { (float) Space::xs, yForGain (gain) - (float) labelHeight + raise }, within);

        for (const auto frequency : { 100.0, 1000.0, 10000.0, 50.0, 500.0, 5000.0, 200.0, 2000.0 })
            graph::placeLabel (numbers, font,
                               frequency >= 1000.0 ? juce::String ((int) (frequency / 1000.0)) + "k" : juce::String ((int) frequency),
                               { xFor (frequency) + (float) Space::xs, within.getBottom() - (float) labelHeight + raise }, within);

        shownLabels = std::move (numbers);
    }

    // Each dynamic band's line from its dot to where its gain goes at its whole Dynamic, in its colour, with a hollow handle at
    // its end (ringed in the text colour under the pointer) and a mark across it where its gain is now.
    void paintDynamics (juce::Graphics& g, const Palette& palette)
    {
        for (int band = 0; band < Eq::numBands; ++band)
        {
            const auto handle = getHandle (band);

            if (! handle.has_value())
                continue;

            const auto dot = getDot (band);
            const auto colour = getBandColour (band);
            const auto lit = drag.isLit (getDynamicID (band));
            g.setColour (colour.withAlpha (GraphTint::marker));
            g.drawLine ({ dot, *handle }, GraphTint::handleOutline);

            const auto ring = juce::Rectangle<float> (2.0f * GraphTint::handleRadius, 2.0f * GraphTint::handleRadius).withCentre (*handle);
            g.setColour (palette.background);
            g.fillEllipse (ring);
            g.setColour (lit ? palette.text : colour);
            g.drawEllipse (lit ? ring.expanded (GraphTint::litGap) : ring, lit ? GraphTint::litWidth : GraphTint::handleOutline);

            const auto markY = getMarkY (band);
            g.setColour (palette.text);
            g.drawLine (dot.x - GraphTint::handleRadius, markY, dot.x + GraphTint::handleRadius, markY, GraphTint::litWidth);
        }
    }

    // Each band's dot, filled while it is on, with its number (and its placement's letter), and the selected one outlined in
    // the accent colour.
    void paintDots (juce::Graphics& g, const Palette& palette)
    {
        g.setFont (juce::FontOptions (TextSize::small));

        for (int band = 0; band < Eq::numBands; ++band)
        {
            const auto on = devices::isOn (editor.values, indexOf (band, Eq::on));
            const auto colour = getBandColour (band);
            const auto dot = juce::Rectangle<float> (2.0f * GraphTint::dotRadius, 2.0f * GraphTint::dotRadius).withCentre (getDot (band));

            if (on)
            {
                g.setColour (colour);
                g.fillEllipse (dot);
            }

            const auto selected = band == editor.selectedBand, lit = drag.isLit (getDotID (band));
            g.setColour (selected ? palette.accent : (on || lit ? palette.text : palette.textMuted));
            g.drawEllipse (lit ? dot.expanded (1.0f) : dot, selected || lit ? 2.0f : 1.0f);
            g.setColour (on ? getInkFor (colour) : palette.textMuted);
            g.drawFittedText (editor.getDotText (band), dot.toNearestInt(), juce::Justification::centred, 1, 0.6f);
        }
    }

    // A dot's own items, after its parameters' sections: its shapes, a cut's slopes, its placements, Make Dynamic for a bell or
    // a shelf that isn't dynamic, and Turn On or Off; each one undo step.
    void addBandItems (juce::PopupMenu& menu, int band)
    {
        const auto type = devices::choice<int> (editor.values, indexOf (band, Eq::type));
        const auto slope = devices::choice<int> (editor.values, indexOf (band, Eq::slope));
        const auto placement = devices::choice<int> (editor.values, indexOf (band, Eq::placement));
        const auto on = devices::isOn (editor.values, indexOf (band, Eq::on));
        const auto& types = getInfo (indexOf (band, Eq::type)).choices;
        const auto& slopes = getInfo (indexOf (band, Eq::slope)).choices;
        const auto& placements = getInfo (indexOf (band, Eq::placement)).choices;

        // What is chosen comes later, when the graph may be gone.
        const auto act = [safe = juce::Component::SafePointer<Graph> (this), band] (std::function<void (EqEditor&)> action)
        {
            return [safe, action = std::move (action)]
            {
                if (safe == nullptr)
                    return;

                action (safe->editor);
                safe->editor.refresh();
            };
        };
        const auto set = [act, band] (Eq::Field field, float value)
        {
            return act (
                [field, value, band] (EqEditor& owner)
                {
                    auto parameter = getParameterOf (owner.device, indexOf (band, field));
                    parameter.setValue (value);
                });
        };

        menu.addSectionHeader (words::eqEditor::bands::name (band + 1));

        for (size_t i = 0; i < types.size(); ++i)
            menu.addItem (toString (types[i]), true, (int) i == type, set (Eq::type, (float) i));

        if (isCut (type))
        {
            menu.addSeparator();

            for (size_t i = 0; i < slopes.size(); ++i)
                menu.addItem (toString (slopes[i]), true, (int) i == slope, set (Eq::slope, (float) i));
        }

        menu.addSeparator();

        for (size_t i = 0; i < placements.size(); ++i)
            menu.addItem (toString (placements[i]), true, (int) i == placement, set (Eq::placement, (float) i));

        // A bell or a shelf that isn't dynamic: Make Dynamic, which gives it a handle to drag.
        if (hasGain (type) && ! BandValues (editor.values, band).isDynamic())
        {
            menu.addSeparator();
            menu.addItem (words::eqEditor::menu::makeDynamic, act ([band] (EqEditor& owner) { owner.makeDynamic (band); }));
        }

        menu.addSeparator();
        menu.addItem (on ? words::eqEditor::menu::turnOff : words::eqEditor::menu::turnOn, set (Eq::on, on ? 0.0f : 1.0f));
    }
};

//==============================================================================
// A band's tab: a page tab (paintTab()) that is the graph's numbered dot for the band, filled in its colour while the band is on
// and a hollow ring while it is off, its number in the dot's ink; its line, in the band's colour, under the dot while its
// controls show.
class EqEditor::BandTab : public juce::Button
{
public:
    explicit BandTab (int band)
        : juce::Button (juce::String (band + 1)),
          colour (getBandColour (band))
    {
        setButtonRole (*this, ButtonRole::tab); // it shows a band's controls
    }

    // Whether the band is on, as its dot shows.
    void setBandOn (bool on)
    {
        if (std::exchange (bandOn, on) != on)
            repaint();
    }

    bool isBandOn() const noexcept { return bandOn; }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
    {
        const TabLook look { .pillHeight = (float) getHeight(),
                             .textSize = TextSize::small,
                             .line = colour.getARGB(),
                             .badge = colour.getARGB(),
                             .hollow = ! bandOn };
        paintTab (g, *this, getLocalBounds().toFloat(), getToggleState(), isMouseOver, isMouseDown, look);
    }

private:
    const juce::Colour colour;
    bool bandOn = true;
};

juce::Button& EqEditor::getBandTab (int band) const
{
    return *bandTabs[band];
}

bool EqEditor::isBandTabOn (int band) const
{
    return bandTabs[band]->isBandOn();
}

//==============================================================================
EqEditor::EqEditor (const DeviceHandle& handle)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      device (handle),
      onButton (juce::String (words::eqEditor::bandOn)),
      frequencyKnob (words::eqEditor::texts::frequency, 1000.0),
      gainKnob (words::eqEditor::texts::gain, 0.0),
      qKnob (words::eqEditor::texts::q, 1.0),
      dynamicKnob (words::eqEditor::texts::dynamic, 0.0),
      thresholdKnob (words::eqEditor::texts::threshold, -24.0),
      outputKnob (words::eqEditor::texts::output, 0.0)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    parameters = getAllParameters (device, Eq::info);
    values = getDefaultValues (Eq::info);

    playing = values;
    graph = std::make_unique<Graph> (*this);
    addAndMakeVisible (*graph);

    for (int band = 0; band < Eq::numBands; ++band)
    {
        auto* button = bandTabs.add (new BandTab (band));
        button->setTitle (words::eqEditor::bands::name (band + 1));
        button->setTooltip (words::eqEditor::bands::showsControls (band + 1));
        button->setRadioGroupId (bandsGroup);
        button->setClickingTogglesState (true);
        button->onClick = [this, band] { selectBand (band); };
        addAndMakeVisible (button);
    }

    onButton.setTitle (words::eqEditor::titles::bandOn);
    typeBox.setTitle (words::eqEditor::titles::bandShape);
    slopeBox.setTitle (words::eqEditor::titles::slope);
    placementBox.setTitle (words::eqEditor::titles::placement);

    for (auto* control : std::initializer_list<juce::Component*> { &onButton, &typeBox, &slopeBox, &placementBox, &frequencyKnob, &gainKnob,
                                                                   &qKnob, &dynamicKnob, &thresholdKnob, &outputKnob })
        addAndMakeVisible (control);

    // Each knob's name, then what it is set to, where a click types a value.
    for (const auto name : { words::eqEditor::texts::frequency, words::eqEditor::texts::gain, words::eqEditor::texts::q,
                             words::eqEditor::texts::dynamic, words::eqEditor::texts::threshold, words::eqEditor::texts::output })
        addLabel (name);

    Knob* const shown[] = { &frequencyKnob, &gainKnob, &qKnob, &dynamicKnob, &thresholdKnob, &outputKnob };

    for (auto* knob : shown)
    {
        auto& value = addLabel ({});
        setThemeColour (value, juce::Label::textColourId, &Palette::textMuted);
        knob->setValueReadout (&value);
    }

    showAsParameter (outputKnob, getInfo (Eq::outputParameter));
    outputAttachment.setParameter (getParameterOf (device, Eq::outputParameter));
    outputKnob.setTooltip (describeParameter (getInfo (Eq::outputParameter), getParameterOf (device, Eq::outputParameter)));

    // The Phase, and the latency Linear plays at beside it.
    phaseButtons = std::make_unique<ChoiceButtons> (
        device, Eq::phaseParameter, ChoiceButtons::Direction::across,
        std::vector<juce::String> { words::eqEditor::texts::minimumPhaseNoLatency, words::eqEditor::texts::linearPhaseEveryFrequency });
    addAndMakeVisible (*phaseButtons);
    latencyLabel.setTitle (words::eqEditor::titles::latency);
    latencyLabel.setJustificationType (juce::Justification::centredRight);
    latencyLabel.setFont (juce::FontOptions (TextSize::small));
    setThemeColour (latencyLabel, juce::Label::textColourId, &Palette::textMuted);
    addAndMakeVisible (latencyLabel);
    applyDeviceTint (*this, device);

    selectBand (selectedBand);
    setSize (getWidthForHeight (0), 2 * Space::xs + std::max (GraphTint::height, getControlsHeight()));
    refresh();
}

int EqEditor::getMinimumHeight() const
{
    return 2 * Space::xs + std::max (GraphTint::minimumHeight, getControlsHeight());
}

int EqEditor::getWidthForHeight (int) const
{
    return 2 * Space::s + graphWidth + Space::m + getControlsWidth();
}

int EqEditor::getMinimumWidth() const
{
    return 2 * Space::s + GraphTint::minimumWidth + Space::m + getControlsWidth();
}

EqEditor::~EqEditor()
{
    if (auto* eq = device.getProcessor<Eq>())
        eq->getOutputTap().setListening (false);

    if (auto* scope = device.getScope())
        scope->setListening (false);
}

juce::Component& EqEditor::getGraph()
{
    return *graph;
}

std::vector<graph::PlacedText> EqEditor::getGraphLabels() const
{
    return graph->getLabels();
}

juce::Point<float> EqEditor::getDotPosition (int band) const
{
    return graph->getDot (band);
}

std::optional<juce::Point<float>> EqEditor::getDynamicHandlePosition (int band) const
{
    return graph->getHandle (band);
}

void EqEditor::makeDynamic (int band)
{
    constexpr float madeDynamic = -6.0f;
    auto dynamic = getParameterOf (device, indexOf (band, Eq::dynamic), words::eqEditor::bands::makeDynamic (band + 1));
    dynamic.setValue (madeDynamic);
    refresh();
}

juce::String EqEditor::getDotText (int band) const
{
    return juce::String (band + 1) + getLetter (BandValues (values, band).placement);
}

std::vector<devices::Equalizer::Placement> EqEditor::getCurvesShown() const
{
    return graph->getWays();
}

float EqEditor::getShownGain (int band) const
{
    return playing[(size_t) indexOf (band, Eq::gain)];
}

int EqEditor::getCurvesWorkedOut() const noexcept
{
    return graph->getCurvesWorkedOut();
}

float EqEditor::getCurveDecibels (devices::Equalizer::Placement way, double frequency) const
{
    return graph->getCurveDecibels (way, frequency);
}

juce::Colour EqEditor::getCurveColour (devices::Equalizer::Placement way) const
{
    return getWayColour (way, getPalette (*graph), getDeviceTint (*graph));
}

juce::Colour EqEditor::getSpectrumColour (devices::Equalizer::Placement way) const
{
    // One trace, for the whole of it, in the device's colour, as it always was; a way's in its curve's.
    return way == Placement::stereo ? getDeviceTint (*graph) : getCurveColour (way);
}

float EqEditor::getSpectrumLevel (devices::Equalizer::Placement way, double frequency) const
{
    return output.getLevelAt (frequency, getChannels (way));
}

double EqEditor::getSampleRate() const
{
    if (auto* eq = device.getProcessor<Eq>(); eq != nullptr && eq->getSampleRate() > 0.0)
        return eq->getSampleRate();

    return defaultSampleRate;
}

juce::Label& EqEditor::addLabel (const juce::String& text)
{
    auto* label = labels.add (new juce::Label ({}, text));
    label->setJustificationType (juce::Justification::centred);
    label->setFont (juce::FontOptions (TextSize::small));
    addAndMakeVisible (label);
    return *label;
}

void EqEditor::selectBand (int band)
{
    selectedBand = juce::jlimit (0, Eq::numBands - 1, band);
    bandTabs[selectedBand]->setToggleState (true, juce::dontSendNotification);

    const auto handleOf = [this] (Eq::Field field) { return getParameterOf (device, indexOf (selectedBand, field)); };

    // Each control says in the hint bar what the band's parameter is, as the grids' controls do.
    for (auto [control, field] : { std::pair<juce::SettableTooltipClient*, Eq::Field> { &onButton, Eq::on },
                                   { &typeBox, Eq::type },
                                   { &slopeBox, Eq::slope },
                                   { &placementBox, Eq::placement },
                                   { &frequencyKnob, Eq::frequency },
                                   { &gainKnob, Eq::gain },
                                   { &qKnob, Eq::q },
                                   { &dynamicKnob, Eq::dynamic },
                                   { &thresholdKnob, Eq::threshold } })
        control->setTooltip (describeParameter (getInfo (indexOf (selectedBand, field)), handleOf (field)));

    onAttachment.setParameter (handleOf (Eq::on));
    typeAttachment.setParameter (handleOf (Eq::type));
    slopeAttachment.setParameter (handleOf (Eq::slope));
    placementAttachment.setParameter (handleOf (Eq::placement));

    for (auto [knob, attachment, field] :
         { std::tuple<Knob*, ParameterAttachment*, Eq::Field> { &frequencyKnob, &frequencyAttachment, Eq::frequency },
           { &gainKnob, &gainAttachment, Eq::gain },
           { &qKnob, &qAttachment, Eq::q },
           { &dynamicKnob, &dynamicAttachment, Eq::dynamic },
           { &thresholdKnob, &thresholdAttachment, Eq::threshold } })
    {
        showAsParameter (*knob, getInfo (indexOf (selectedBand, field)));
        attachment->setParameter (handleOf (field));
    }

    refresh();
}

void EqEditor::shownAgain()
{
    if (auto* eq = device.getProcessor<Eq>())
        eq->getOutputTap().drain();

    if (auto* scope = device.getScope())
        scope->drain();

    input.clear();
    output.clear();
}

void EqEditor::refresh()
{
    ui::readValues (parameters, values);
    graph->valuesRead();

    // The curves show each dynamic band's gain as it plays now (in steps too small to see, so that a gain at rest draws
    // nothing new).
    playing = values;
    auto* eq = device.getProcessor<Eq>();

    for (int band = 0; band < Eq::numBands; ++band)
        if (eq != nullptr && BandValues (values, band).isDynamic())
            playing[(size_t) indexOf (band, Eq::gain)] += std::round (eq->getGainMoved (band) / shownGainStep) * shownGainStep;

    onAttachment.update();
    typeAttachment.update();
    placementAttachment.update();
    frequencyAttachment.update();
    qAttachment.update();
    outputAttachment.update();

    // A cut's slope matters, and a shelf's or bell's gain, Dynamic and Threshold (the Threshold faint while the Dynamic is 0); the
    // other's control is off, switched off once rather than on by its attachment and off again at each tick, which repainted it
    // each time.
    const BandValues selected (values, selectedBand);

    if (isCut (selected.type))
        slopeAttachment.update();
    else
        slopeBox.setEnabled (false);

    if (hasGain (selected.type))
    {
        gainAttachment.update();
        dynamicAttachment.update();
        thresholdAttachment.update();
        thresholdKnob.setAlpha (std::abs (selected.dynamic) > 0.0f ? 1.0f : GraphTint::partOff);
    }
    else
    {
        gainKnob.setEnabled (false);
        dynamicKnob.setEnabled (false);
        thresholdKnob.setEnabled (false);
        thresholdKnob.setAlpha (1.0f);
    }

    for (int band = 0; band < Eq::numBands; ++band)
        bandTabs[band]->setBandOn (devices::isOn (values, indexOf (band, Eq::on)));

    // What each knob is set to, under its name (none for a knob that doesn't apply).
    Knob* const knobs[] = { &frequencyKnob, &gainKnob, &qKnob, &dynamicKnob, &thresholdKnob, &outputKnob };

    for (int i = 0; i < numKnobs; ++i)
        labels[i + numKnobs]->setText (knobs[i]->isEnabled() ? knobs[i]->getTextFromValue (knobs[i]->getValue()) : juce::String(),
                                       juce::dontSendNotification);

    // The latency it reports, while it plays Linear.
    const auto latency =
        eq != nullptr && eq->isLinear() && eq->getSampleRate() > 0.0
            ? juce::String (units::milliseconds (juce::roundToInt (1000.0 * eq->getLatencySamples() / eq->getSampleRate())))
            : juce::String();
    latencyLabel.setText (latency, juce::dontSendNotification);

    auto spectraMoved = false;

    if (eq != nullptr)
    {
        // The middle's and the side's spectra too, while their curves show.
        const auto ways = graph->getWays();
        output.setSampleRate (getSampleRate());
        output.analyze (std::find (ways.begin(), ways.end(), Placement::mid) != ways.end());
        output.pull (eq->getOutputTap());
        spectraMoved = output.update();
    }

    // And, fainter behind it, what comes in.
    if (auto* scope = device.getScope())
    {
        scope->setListening (true);
        input.setSampleRate (getSampleRate());

        if (auto* tap = scope->getInput())
            input.pull (*tap);

        spectraMoved = input.update() || spectraMoved;
    }

    // The curves, their dots and the dynamic bands' marks over the spectra, repainted when any of them moves.
    auto numbers = playing;
    numbers.insert (numbers.end(), values.begin(), values.end());
    numbers.insert (numbers.end(), { (float) selectedBand, (float) getSampleRate() });

    if (drawnGraph.changed (std::move (numbers)) || spectraMoved)
        graph->repaint();
}

void EqEditor::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void EqEditor::resized()
{
    // The graph on the left, as tall as the editor; the band's controls beside it. Its edge is less at its top and bottom, as
    // the dock is short (DeviceEditorBase::marginY).
    auto area = getLocalBounds().reduced (Space::s, Space::xs);
    graph->setBounds (area.removeFromLeft (area.getWidth() - getControlsWidth() - Space::m));
    area.removeFromLeft (Space::m);

    // The band tabs, in one row, in the bands' order as the graph's dots are numbered: sharing the row, the last taking what is
    // left.
    auto tabRow = area.removeFromTop (controlHeight);
    const auto tabWidth = tabRow.getWidth() / Eq::numBands;

    for (int band = 0; band < Eq::numBands; ++band)
        bandTabs[band]->setBounds (band + 1 < Eq::numBands ? tabRow.removeFromLeft (tabWidth) : tabRow);

    area.removeFromTop (Space::s);

    // The band's switch and shape, then its slope and its placement side by side.
    auto shapes = area.removeFromTop (controlHeight);
    onButton.setBounds (shapes.removeFromLeft (knobCell));
    typeBox.setBounds (shapes);
    area.removeFromTop (Space::xs);
    auto choices = area.removeFromTop (controlHeight).withTrimmedLeft (knobCell);
    const auto choiceWidth = (choices.getWidth() - Space::xs) / 2;
    slopeBox.setBounds (choices.removeFromLeft (choiceWidth));
    choices.removeFromLeft (Space::xs);
    placementBox.setBounds (choices);
    area.removeFromTop (Space::s);

    // Its knobs, then the output's, each with its name and value.
    Knob* const knobs[] = { &frequencyKnob, &gainKnob, &qKnob, &dynamicKnob, &thresholdKnob, &outputKnob };
    auto knobRow = area.removeFromTop (compactKnobSize + 2 * labelHeight);

    for (int i = 0; i < numKnobs; ++i)
    {
        auto cell = knobRow.removeFromLeft (knobCell);
        knobs[i]->setBounds (cell.removeFromTop (compactKnobSize).withSizeKeepingCentre (compactKnobSize, compactKnobSize));
        labels[i]->setBounds (cell.removeFromTop (labelHeight));
        labels[i + numKnobs]->setBounds (cell.removeFromTop (labelHeight));
    }

    // The Phase under the output, ending at its cell's end, and the latency beside it, at its left.
    area.removeFromTop (Space::xs);
    auto phaseRow = area.removeFromTop (controlHeight);
    phaseButtons->setBounds (phaseRow.removeFromRight (std::min (phaseRow.getWidth(), phaseButtons->getPreferredWidth())));
    latencyLabel.setBounds (phaseRow.removeFromRight (std::min (phaseRow.getWidth(), knobCell)));
}
} // namespace phazite::ui
