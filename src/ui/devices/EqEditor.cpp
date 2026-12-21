// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EqEditor.h"
#include "DeviceLayout.h"
#include "DeviceTint.h"
#include "ParameterControls.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"
#include "devices/eq/Equalizer.h"
#include "model/base/Utf8.h"
#include "text/Text.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/KeptText.h"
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

    const auto labelHeight = juce::roundToInt (TextSize::small) + Space::xs; // a line of the graph's numbers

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
        return keepInside ({ xFor (shown[(size_t) indexOf (band, Eq::frequency)]), yForGain (juce::jlimit (-gainRange, gainRange, gain)) });
    }

    // A dot or a handle kept whole inside the graph: one at the end of the range (a high cut near 20 kHz, a gain of 24 dB) at
    // its edge, not past it.
    juce::Point<float> keepInside (juce::Point<float> at) const
    {
        const auto inside = getLocalBounds().toFloat().reduced (GraphTint::dotRadius);

        if (inside.isEmpty())
            return at;

        return { juce::jlimit (inside.getX(), inside.getRight(), at.x), juce::jlimit (inside.getY(), inside.getBottom(), at.y) };
    }

    // A dynamic band's handle, where its gain goes at its whole Dynamic (kept in the graph); and the mark on its line where
    // its gain is now.
    std::optional<juce::Point<float>> getHandle (int band) const
    {
        const BandValues shown (editor.values, band);

        if (! shown.isDynamic())
            return std::nullopt;

        const auto dot = getDot (band);
        return keepInside ({ dot.x, yForGain (juce::jlimit (-gainRange, gainRange, (double) (shown.gain + shown.dynamic))) });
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
namespace
{
    // A band's picture on its tab is as wide as an icon's room and as tall as the small text beside it.
    constexpr float shapeWidth = (float) Space::xl;

    // A band type's picture for what picks the type: the band raised.
    juce::Path makeTypePicture (int type, juce::Rectangle<float> box)
    {
        return EqEditor::makeBandPicture (type, false, box);
    }
} // namespace

juce::Path EqEditor::makeBandPicture (int type, bool down, juce::Rectangle<float> box)
{
    constexpr int points = 48;
    constexpr double pictureRange = 18.0, raised = 15.0, sampleRate = 48000.0; // decibels; a rate the bands' shapes hold at
    static const auto levels = []
    {
        std::array<std::array<float, points + 1>, (size_t) Eq::BandType::highCut + 1> made {};
        const auto middle = std::sqrt (lowestFrequency * highestFrequency);

        for (size_t each = 0; each < made.size(); ++each)
        {
            auto values = getDefaultValues (Eq::info);
            values[(size_t) indexOf (0, Eq::on).getIndex()] = 1.0f;
            values[(size_t) indexOf (0, Eq::type).getIndex()] = (float) each;
            values[(size_t) indexOf (0, Eq::frequency).getIndex()] = (float) middle;
            values[(size_t) indexOf (0, Eq::gain).getIndex()] = (float) raised;
            const auto shape = Eq::getBandShape (values, 0, sampleRate);

            for (int i = 0; i <= points; ++i)
            {
                const auto frequency = lowestFrequency * std::pow (highestFrequency / lowestFrequency, (double) i / points);
                const auto decibels = juce::Decibels::gainToDecibels (shape.getMagnitude (frequency, sampleRate), -pictureRange);
                made[each][(size_t) i] = (float) (juce::jlimit (-pictureRange, pictureRange, decibels) / pictureRange);
            }
        }

        return made;
    }();

    const auto shown = juce::jlimit (0, (int) levels.size() - 1, type);
    const auto& line = levels[(size_t) shown];
    const auto hasGain =
        shown == (int) Eq::BandType::bell || shown == (int) Eq::BandType::lowShelf || shown == (int) Eq::BandType::highShelf;
    const auto turn = down && hasGain ? -1.0f : 1.0f;
    juce::Path picture;

    for (int i = 0; i <= points; ++i)
    {
        const juce::Point<float> at { box.getX() + box.getWidth() * (float) i / (float) points,
                                      box.getCentreY() - turn * line[(size_t) i] * box.getHeight() * 0.5f };

        if (i == 0)
            picture.startNewSubPath (at);
        else
            picture.lineTo (at);
    }

    return picture;
}

//==============================================================================
// A band's tab: a page tab (paintTab()), its number after its Type's picture (makeBandPicture()), both in the band's colour,
// faint while the band is off; its line, in the band's colour, under its number while its controls show.
class EqEditor::BandTab : public juce::Button
{
public:
    explicit BandTab (int band)
        : juce::Button (juce::String (band + 1)),
          colour (getBandColour (band))
    {
        setButtonRole (*this, ButtonRole::tab); // it shows a band's controls
    }

    // Whether the band is on, and its shape, as its curve shows them.
    void setShape (bool on, int type, bool down)
    {
        const auto changed = bandOn != on || shownType != type || shownDown != down;
        bandOn = on;
        shownType = type;
        shownDown = down;

        if (changed)
            repaint();
    }

    bool isBandOn() const noexcept { return bandOn; }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
    {
        // The number left of the middle by half the curve and its gap, the curve before it.
        const auto alpha = bandOn ? 1.0f : SwitchTint::partOff;
        const TabLook look { .pillHeight = (float) getHeight(),
                             .textSize = TextSize::small,
                             .leading = shapeWidth + (float) Space::xs,
                             .nameAlpha = alpha,
                             .line = colour.getARGB() };
        paintTab (g, *this, getLocalBounds().toFloat(), getToggleState(), isMouseOver, isMouseDown, look);

        const auto numberWidth = juce::GlyphArrangement::getStringWidth (look.getFont(), getButtonText());
        const auto numberLeft = 0.5f * ((float) getWidth() + look.leading - numberWidth);
        const auto box = juce::Rectangle<float> (numberLeft - (float) Space::xs - shapeWidth, 0.0f, shapeWidth, TextSize::small)
                             .withCentre ({ numberLeft - (float) Space::xs - 0.5f * shapeWidth, 0.5f * (float) getHeight() });
        g.setColour (colour.withMultipliedAlpha (alpha));
        g.strokePath (EqEditor::makeBandPicture (shownType, shownDown, box),
                      juce::PathStrokeType (iconLineWeight, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    const juce::Colour colour;
    bool bandOn = true, shownDown = false;
    int shownType = (int) Eq::BandType::bell;
};

juce::Button& EqEditor::getBandSwitch() const
{
    return *bandSwitch;
}

juce::Button& EqEditor::getBandTab (int band) const
{
    return *bandTabs[band];
}

bool EqEditor::isBandTabOn (int band) const
{
    return bandTabs[band]->isBandOn();
}

//==============================================================================
// The EQ's corner, at the right of its graph: its Output, its Phase under it, and under that the latency Linear plays at; or,
// in a row under a graph too narrow to share its width, the Phase and the latency beside the Output.
class EqEditor::Corner : public juce::Component
{
public:
    Corner (ParameterControls& outputControls, ParameterControls& phaseControls)
        : output (outputControls),
          phase (phaseControls)
    {
        latency.setTitle (words::eqEditor::titles::latency);
        latency.setJustificationType (juce::Justification::centred);
        latency.setFont (juce::FontOptions (TextSize::small));
        latency.setBorderSize ({ 0, 0, 0, 0 });
        setThemeColour (latency, juce::Label::textColourId, &Palette::textMuted);
        addAndMakeVisible (output);
        addAndMakeVisible (phase);
        addAndMakeVisible (latency);
    }

    int getPreferredWidth() const { return std::max (output.getPreferredWidth(), phase.getPreferredWidth()); }
    int getPreferredHeight() const { return output.getPreferredHeight() + phase.getPreferredHeight() + labelLineHeight; }
    int getRowHeight() const { return std::max (output.getPreferredHeight(), phase.getPreferredHeight() + labelLineHeight); }

    void layOutInRow (bool shouldBeInRow)
    {
        if (std::exchange (inRow, shouldBeInRow) != shouldBeInRow)
            resized();
    }

    bool isInRow() const noexcept { return inRow; }

    void resized() override
    {
        auto area = getLocalBounds();

        if (inRow)
        {
            output.setBounds (area.removeFromLeft (output.getPreferredWidth()).withHeight (output.getPreferredHeight()));
            area = area.withWidth (std::min (area.getWidth(), phase.getPreferredWidth()));
        }
        else
        {
            output.setBounds (area.removeFromTop (output.getPreferredHeight()));
        }

        phase.setBounds (area.removeFromTop (phase.getPreferredHeight()));
        latency.setBounds (area.removeFromTop (labelLineHeight));
    }

    ParameterControls& output;
    ParameterControls& phase;
    juce::Label latency;

private:
    bool inRow = false;
};

//==============================================================================
// The selected band's Dynamic switch: faint and still for a shape without a gain, as a grid's control that does nothing is
// (ParameterControls), its press, click and keys taken and no wash under the pointer, while the right-click's menu, which its
// ParameterMenuClicks hears after the button, still opens.
class EqEditor::DynamicSwitch : public juce::TextButton
{
public:
    DynamicSwitch()
        : juce::TextButton (juce::String (words::eqEditor::texts::dynamic))
    {
    }

    bool isStill() const noexcept { return still; }

    void setStill (bool shouldBeStill)
    {
        if (std::exchange (still, shouldBeStill) == shouldBeStill)
            return;

        setAlpha (still ? SwitchTint::partOff : 1.0f);
        setWantsKeyboardFocus (! still);

        if (still && hasKeyboardFocus (true))
            giveAwayKeyboardFocus();

        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! still)
            juce::TextButton::mouseDown (e);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! still)
            juce::TextButton::mouseUp (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! still)
            juce::TextButton::mouseDrag (e);
    }

    bool keyPressed (const juce::KeyPress& key) override { return ! still && juce::TextButton::keyPressed (key); }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
    {
        juce::TextButton::paintButton (g, isMouseOver && ! still, isMouseDown && ! still);
    }

private:
    bool still = false;
};

//==============================================================================
// The selected band's title, at the head of its row: its key, which switches the band in or out of the sound as a part's
// switch does its part (DeviceEditorBase::makePartSwitch(): the row's controls faint while it is off), Space::xs clear of the
// band's name, drawn as a part's title is (DeviceLayout::getTitleFont()), faint while the band is off.
class EqEditor::BandTitle : public juce::Component
{
public:
    explicit BandTitle (juce::Button& bandKey)
        : key (bandKey)
    {
        addAndMakeVisible (key);
    }

    void setBand (int band)
    {
        name.setText (juce::String (words::eqEditor::bands::name (band + 1)));
        repaint();
    }

    // As wide as its key and the widest band's name.
    static int getPreferredWidth()
    {
        auto widest = 0.0f;

        for (int band = 0; band < Eq::numBands; ++band)
            widest = std::max (widest, juce::GlyphArrangement::getStringWidth (DeviceLayout::getTitleFont(),
                                                                               juce::String (words::eqEditor::bands::name (band + 1))));

        return keyWidth + Space::xs + (int) std::ceil (widest);
    }

    static int getKeyWidth() noexcept { return keyWidth; } // its key alone, where the row has no room for its name

    void paint (juce::Graphics& g) override
    {
        const auto nameArea = getLocalBounds().withTrimmedLeft (keyWidth + Space::xs);

        if (nameArea.isEmpty())
            return;

        g.setColour (getPalette (*this).text.withMultipliedAlpha (key.getToggleState() ? 1.0f : SwitchTint::partOff));
        name.draw (g, nameArea, juce::Justification::centredLeft, true);
    }

    void resized() override { key.setBounds (getLocalBounds().removeFromLeft (keyWidth)); }

    juce::Button& key;

private:
    static constexpr int keyWidth = SwitchTint::trackHitSize;
    KeptText name { juce::Font (DeviceLayout::getTitleFont()), {} };
};

//==============================================================================
// The EQ's one part: the band tabs along its top, the graph under them with the corner at its right, as tall as they are, a
// line between; and under both, across the whole width, the selected band's row. Where the graph at its least and the corner
// don't fit side by side, the graph takes the whole width and the corner is a row of its own under it, over the band's row.
class EqEditor::Panel : public juce::Component
{
public:
    explicit Panel (EqEditor& e)
        : editor (e)
    {
        addAndMakeVisible (*editor.graph);

        for (auto* tab : editor.bandTabs)
            addAndMakeVisible (tab);

        // The band's row: its controls in one component, which its key shows faint while the band is off, under its title.
        addAndMakeVisible (*editor.bandRow);
        editor.bandRow->setInterceptsMouseClicks (false, true);
        editor.bandRow->addAndMakeVisible (*editor.choices);
        editor.bandRow->addAndMakeVisible (*editor.knobs);
        editor.bandRow->addAndMakeVisible (*editor.dynamicSwitch);
        editor.bandRow->addChildComponent (*editor.dynamics);
        addAndMakeVisible (*editor.bandTitle);
        addAndMakeVisible (*editor.corner);
    }

    // How the band's row lies at a width: in one row, its title and choices beside its knobs; else those over its knobs, and
    // the Dynamic's knobs, while they show, beside those or in a row of their own; and how tall it is.
    struct Rows
    {
        bool one = false, dynamicOwnRow = false;
        int height = 0;
    };

    Rows getRows (int width, bool dynamicShown) const
    {
        const auto knobRow = ParameterControls::getCellHeight (ParameterControls::Size::compact);
        const auto knobsWidth = editor.knobs->getPreferredWidth() + getSwitchWidth();
        const auto dynamicWidth = dynamicShown ? editor.dynamics->getPreferredWidth() : 0;
        const auto rowWidth = getHeadWidth() + Space::m + knobsWidth;

        if (rowWidth + dynamicWidth <= width)
            return { true, false, knobRow };

        if (rowWidth <= width)
            return { true, true, 2 * knobRow };

        if (knobsWidth + dynamicWidth <= width || ! dynamicShown)
            return { false, false, ParameterControls::getShortRowHeight() + knobRow };

        return { false, true, ParameterControls::getShortRowHeight() + 2 * knobRow };
    }

    // Its width: the band's row's in one row, the Dynamic's knobs counted, so that its own window opens with the row whole,
    // or the graph's and the corner's where that is wider; its heights at a width, the Dynamic's knobs counted, so that it
    // keeps its height as they come and go, the graph at least as tall as the corner beside it needs.
    int getPreferredWidth() const
    {
        return std::max (graphWidth + getCornerWidth(), getHeadWidth() + Space::m + editor.knobs->getPreferredWidth() + getSwitchWidth()
                                                            + editor.dynamics->getPreferredWidth());
    }

    DeviceLayout::Part::Heights getHeightsAt (int width) const
    {
        const auto cornerRow = isCornerUnder (width) ? editor.corner->getRowHeight() + Space::xs : 0;
        const auto around = ChoiceTabs::height + 2 * Space::xs + cornerRow + getRows (width, true).height;
        const auto least = isCornerUnder (width) ? GraphTint::leastHeightOverRow
                                                 : std::max (GraphTint::leastHeightOverRow,
                                                             editor.corner->getPreferredHeight() - ChoiceTabs::height - Space::xs);
        return { around + GraphTint::height, around + least };
    }

    int getSwitchWidth() const { return editor.dynamicSwitch->getBestWidthForHeight (controlHeight) + Space::s; }
    int getHeadWidth() const { return BandTitle::getPreferredWidth() + Space::m + editor.choices->getPreferredWidth(); } // title, choices

    // The choices' width at a width of the row: their own, and as much more as their Type's buttons want where the row has it
    // to spare (ParameterControls::getWidthShowingButtons()), the Dynamic's knobs counted where they would share its line, so
    // that the Type stays as it is as they come and go.
    int getChoicesWidthAt (int width) const
    {
        const auto own = editor.choices->getPreferredWidth();
        const auto rows = getRows (width, true);
        const auto used = rows.one ? getHeadWidth() + Space::m + editor.knobs->getPreferredWidth() + getSwitchWidth()
                                         + (rows.dynamicOwnRow ? 0 : editor.dynamics->getPreferredWidth())
                                   : getHeadWidth();
        return own + std::clamp (width - used, 0, editor.choices->getWidthShowingButtons() - own);
    }
    int getCornerWidth() const { return editor.corner->getPreferredWidth() + DeviceLayout::columnGap; }
    bool isCornerUnder (int width) const { return width < GraphTint::minimumWidth + getCornerWidth(); }

    void paint (juce::Graphics& g) override
    {
        // The line between the graph and the corner, as between a device's columns; over the corner where it is a row.
        const auto cornerArea = editor.corner->getBounds();
        const auto divider =
            editor.corner->isInRow()
                ? juce::Rectangle<int> { cornerArea.getX(), cornerArea.getY() - Space::xs / 2, cornerArea.getWidth(), 1 }
                : juce::Rectangle<int> { cornerArea.getX() - DeviceLayout::columnGap / 2, cornerArea.getY(), 1, cornerArea.getHeight() };
        drawPlate (g, getLook (*this), getPalette (*this), { .kind = PlateKind::column, .area = cornerArea.toFloat(), .divider = divider });
    }

    void resized() override
    {
        auto area = getLocalBounds();

        // The band's row at the foot, across the whole width; the corner at the right of what is left, the band tabs and the
        // graph beside it; or the corner in a row over the band's, the graph as wide as the part.
        const auto dynamicShown = editor.showsDynamicKnobs();
        const auto rows = getRows (area.getWidth(), dynamicShown);
        auto row = area.removeFromBottom (rows.height);
        area.removeFromBottom (Space::xs);
        const auto under = isCornerUnder (area.getWidth());
        editor.corner->layOutInRow (under);

        if (under)
        {
            editor.corner->setBounds (area.removeFromBottom (editor.corner->getRowHeight()));
            area.removeFromBottom (Space::xs);
        }
        else
        {
            editor.corner->setBounds (area.removeFromRight (editor.corner->getPreferredWidth()));
            area.removeFromRight (DeviceLayout::columnGap);
        }

        // The band tabs in one row, sharing it, the last taking what is left.
        auto tabRow = area.removeFromTop (ChoiceTabs::height);
        const auto tabWidth = tabRow.getWidth() / Eq::numBands;

        for (int band = 0; band < Eq::numBands; ++band)
            editor.bandTabs[band]->setBounds (band + 1 < Eq::numBands ? tabRow.removeFromLeft (tabWidth) : tabRow);

        area.removeFromTop (Space::xs);
        editor.graph->setBounds (area);

        // The row's controls in its own component, which covers the row (the title in front of it, at its head); each placed
        // where it lies in the panel.
        editor.bandRow->setBounds (row);
        const auto origin = row.getPosition();
        const auto place = [origin] (juce::Component& component, juce::Rectangle<int> where) { component.setBounds (where - origin); };

        const auto knobRow = ParameterControls::getCellHeight (ParameterControls::Size::compact);
        const auto controlTop = (compactKnobSize - controlHeight) / 2; // a list's and a switch's beside the knobs, as a grid's
        const auto choicesWidth = getChoicesWidthAt (row.getWidth());
        const auto headWidth = getHeadWidth() + choicesWidth - editor.choices->getPreferredWidth();
        auto headLine = row;
        auto knobLine = row;

        if (rows.one)
        {
            knobLine = row.removeFromTop (knobRow);
            headLine = knobLine.removeFromLeft (std::min (knobLine.getWidth(), headWidth))
                           .withTrimmedTop (controlTop)
                           .withHeight (ParameterControls::getShortRowHeight());
            knobLine.removeFromLeft (Space::m);
        }
        else
        {
            headLine = row.removeFromTop (ParameterControls::getShortRowHeight());
            knobLine = row.removeFromTop (knobRow);
        }

        // The title on the line of the choices' boxes, their names under them; its key alone where the line has no room for
        // the band's name too (a third of the dock), the tab over the graph saying which band it is.
        const auto named = headLine.getWidth() >= getHeadWidth();
        editor.bandTitle->setBounds (
            headLine.removeFromLeft (std::min (headLine.getWidth(), named ? BandTitle::getPreferredWidth() : BandTitle::getKeyWidth()))
                .withHeight (controlHeight));
        headLine.removeFromLeft (named ? Space::m : Space::s);
        place (*editor.choices, headLine.withWidth (std::min (headLine.getWidth(), choicesWidth)));

        place (*editor.knobs, knobLine.removeFromLeft (std::min (knobLine.getWidth(), editor.knobs->getPreferredWidth())));
        place (*editor.dynamicSwitch, knobLine.removeFromLeft (std::min (knobLine.getWidth(), getSwitchWidth()))
                                          .withTrimmedRight (Space::s)
                                          .withTrimmedTop (controlTop)
                                          .withHeight (controlHeight));
        const auto dynamicLine = rows.dynamicOwnRow ? row : knobLine;
        editor.dynamics->setVisible (dynamicShown);
        place (*editor.dynamics,
               dynamicLine.withWidth (std::min (dynamicLine.getWidth(), editor.dynamics->getPreferredWidth())).withHeight (knobRow));
    }

private:
    EqEditor& editor;
};

//==============================================================================
EqEditor::EqEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    parameters = getAllParameters (device, Eq::info);
    values = getDefaultValues (Eq::info);
    playing = values;
    graph = std::make_unique<Graph> (*this);

    for (int band = 0; band < Eq::numBands; ++band)
    {
        auto* button = bandTabs.add (new BandTab (band));
        button->setTitle (words::eqEditor::bands::name (band + 1));
        button->setTooltip (words::eqEditor::bands::showsControls (band + 1));
        button->setRadioGroupId (bandsGroup);
        button->setClickingTogglesState (true);
        button->onClick = [this, band] { selectBand (band); };
    }

    // The selected band's row: what it does with the sound as the band is set now, read from the device's values.
    const auto selectedHasGain = [this] (const std::vector<float>& shown) { return hasGain (BandValues (shown, selectedBand).type); };
    const auto selectedIsCut = [this] (const std::vector<float>& shown)
    { return isCut (devices::choice<int> (shown, indexOf (selectedBand, Eq::type))); };
    const auto bandName = juce::String (words::eqEditor::bands::name (selectedBand + 1));
    using Shown = ParameterEntry::Shown;

    // A cut's Slope in its Gain's cell, a stepped knob; the Gain faint and still for a notch, which has none.
    choices = &makeControls ({ ParameterEntry (indexOf (selectedBand, Eq::type)).showAsPicturesWhereRoom (makeTypePicture),
                               ParameterEntry (indexOf (selectedBand, Eq::placement)).showAs (Shown::list) },
                             2, ParameterControls::Size::compact, bandName);
    knobs = &makeControls ({ ParameterEntry (indexOf (selectedBand, Eq::frequency)),
                             ParameterEntry (indexOf (selectedBand, Eq::gain))
                                 .doingSomethingWhile (selectedHasGain)
                                 .swapsWith (ParameterEntry (indexOf (selectedBand, Eq::slope)), selectedIsCut),
                             ParameterEntry (indexOf (selectedBand, Eq::q)) },
                           3, ParameterControls::Size::compact, bandName);
    dynamics = &makeControls (
        { ParameterEntry (indexOf (selectedBand, Eq::dynamic), words::eqEditor::texts::amount).doingSomethingWhile (selectedHasGain),
          ParameterEntry (indexOf (selectedBand, Eq::threshold)).doingSomethingWhile (selectedHasGain) },
        2, ParameterControls::Size::compact, bandName);

    // The band's key, at its title (S1 of the switch audit, the owner, 2026-12-20): a band is a thing with controls of its own,
    // switched in or out of the sound; its tab dims with it, and its dot's menu turns it on or off too.
    auto& row = keep (std::make_unique<juce::Component>());
    bandRow = &row;
    bandSwitch = dynamic_cast<juce::Button*> (&makePartSwitch (indexOf (selectedBand, Eq::on), row));
    jassert (bandSwitch != nullptr); // a PowerSwitch
    bandTitle = &keep (std::make_unique<BandTitle> (*bandSwitch));

    dynamicSwitch = std::make_unique<DynamicSwitch>();
    setButtonIntent (*dynamicSwitch, ButtonIntent::toggle);
    dynamicSwitch->setTooltip (words::eqEditor::dynamicSwitch);
    dynamicMenu = std::make_unique<ParameterMenuClicks> (*dynamicSwitch, dynamicParameter);
    dynamicSwitch->onClick = [this]
    {
        if (dynamicMenu->isMenuClick() || dynamicSwitch->isStill())
            return; // a right-click showed the menu; or still, a click does nothing

        if (std::abs (values[(size_t) indexOf (selectedBand, Eq::dynamic)]) > 0.0f)
            getParameterOf (device, indexOf (selectedBand, Eq::dynamic), words::eqEditor::bands::noDynamic (selectedBand + 1))
                .setValue (0.0f);
        else
            makeDynamic (selectedBand);
    };

    // The corner, at the right of the graph rather than the frame's down the whole height, so that the band's row takes the
    // whole width under both: the Output, and the Phase as two buttons, each saying what it does.
    auto& outputGrid = makeControls ({ ParameterEntry (Eq::outputParameter) }, 1);
    auto& phaseGrid =
        makeControls ({ ParameterEntry (Eq::phaseParameter)
                            .showAs (Shown::buttons, { words::eqEditor::texts::minimumShort, words::eqEditor::texts::linearShort }) },
                      1);

    if (auto* phaseButtons = dynamic_cast<ChoiceButtons*> (phaseGrid.findControl (Eq::phaseParameter)))
    {
        phaseButtons->getButton (0).setTooltip (words::eqEditor::texts::minimumPhaseNoLatency);
        phaseButtons->getButton (1).setTooltip (words::eqEditor::texts::linearPhaseEveryFrequency);
    }

    auto& cornerMade = keep (std::make_unique<Corner> (outputGrid, phaseGrid));
    corner = &cornerMade;
    auto& made = keep (std::make_unique<Panel> (*this));
    panel = &made;

    // One part, the curve with the chosen band's row: named for a screen reader by the bands it shows.
    const auto heights = panel->getHeightsAt (panel->getPreferredWidth());
    setParts ({ { { .name = words::eqEditor::parts::bands,
                    .content = panel,
                    .width = panel->getPreferredWidth(),
                    .height = heights.height,
                    .minimumHeight = heights.minimum,
                    .grows = true,
                    .minimumWidth = GraphTint::minimumWidth,
                    .heightsAt = [this] (int width) { return panel->getHeightsAt (width); },
                    .takesWidth = true } } });

    selectBand (selectedBand);
    refresh();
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

juce::String EqEditor::getLatencyText() const
{
    return corner->latency.getText();
}

juce::Button& EqEditor::getDynamicSwitch() const
{
    return *dynamicSwitch;
}

bool EqEditor::isDynamicSwitchStill() const
{
    return dynamicSwitch->isStill();
}

bool EqEditor::showsDynamicKnobs() const
{
    return std::abs (values[(size_t) indexOf (selectedBand, Eq::dynamic)]) > 0.0f;
}

bool EqEditor::isBandRowOne() const
{
    return panel->getRows (panel->getWidth(), showsDynamicKnobs()).one;
}

bool EqEditor::hasDynamicRowOfItsOwn() const
{
    return panel->getRows (panel->getWidth(), showsDynamicKnobs()).dynamicOwnRow;
}

double EqEditor::getSampleRate() const
{
    if (auto* eq = device.getProcessor<Eq>(); eq != nullptr && eq->getSampleRate() > 0.0)
        return eq->getSampleRate();

    return defaultSampleRate;
}

std::vector<devices::DeviceParameter> EqEditor::getBandParameters (std::initializer_list<int> fields) const
{
    std::vector<devices::DeviceParameter> shown;

    for (const auto field : fields)
        shown.push_back (indexOf (selectedBand, (Eq::Field) field));

    return shown;
}

void EqEditor::selectBand (int band)
{
    selectedBand = juce::jlimit (0, Eq::numBands - 1, band);
    bandTabs[selectedBand]->setToggleState (true, juce::dontSendNotification);

    // The row's controls change the band's parameters, its key and title the band's.
    setPartSwitchParameter (*bandSwitch, indexOf (selectedBand, Eq::on));
    bandTitle->setBand (selectedBand);
    choices->showParameters (device, getBandParameters ({ Eq::type, Eq::placement }));
    knobs->showParameters (device, getBandParameters ({ Eq::frequency, Eq::gain, Eq::q }), {},
                           { std::nullopt, indexOf (selectedBand, Eq::slope), std::nullopt });
    dynamics->showParameters (device, getBandParameters ({ Eq::dynamic, Eq::threshold }));

    // The Dynamic switch titled and its menu shown for the band's Dynamic.
    dynamicParameter = getParameterOf (device, indexOf (selectedBand, Eq::dynamic));

    if (const auto* info = findParameterInfo (device, indexOf (selectedBand, Eq::dynamic)))
        dynamicSwitch->setTitle (toString (info->name));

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

    // The row's controls as the device is set now, from the values read once for them all, and each band's tab its shape.
    for (auto* grid :
         { choices, knobs, dynamics, corner != nullptr ? &corner->output : nullptr, corner != nullptr ? &corner->phase : nullptr })
        if (grid != nullptr)
            grid->refresh (values);

    for (int band = 0; band < Eq::numBands; ++band)
    {
        const BandValues shown (values, band);
        bandTabs[band]->setShape (shown.on, shown.type, shown.gain < 0.0f);
    }

    if (std::exchange (titleShowsOn, BandValues (values, selectedBand).on) != titleShowsOn)
        bandTitle->repaint(); // its name faint while the band is off

    // The Dynamic switch, lit while the band's Dynamic isn't 0, faint and still for a shape without a gain; and its knobs with
    // it, as the row makes room for them or not.
    const BandValues selected (values, selectedBand);
    dynamicSwitch->setToggleState (std::abs (selected.dynamic) > 0.0f, juce::dontSendNotification);
    dynamicSwitch->setStill (! hasGain (selected.type));

    if (panel != nullptr && panel->isVisible() && dynamics->isVisible() != showsDynamicKnobs())
        panel->resized();

    // The latency it reports, while it plays Linear.
    const auto latency =
        eq != nullptr && eq->isLinear() && eq->getSampleRate() > 0.0
            ? juce::String (units::milliseconds (juce::roundToInt (1000.0 * eq->getLatencySamples() / eq->getSampleRate())))
            : juce::String();

    if (corner != nullptr)
        corner->latency.setText (latency, juce::dontSendNotification);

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
} // namespace phazite::ui
