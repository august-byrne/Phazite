// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SaturatorEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphChoice.h"
#include "GraphDot.h"
#include "devices/core/Values.h"
#include "devices/saturation/Saturator.h"
#include "model/base/Utf8.h"
#include "player/devices/PlayedDevice.h"
#include "text/Text.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Saturator;

    constexpr int scopeLength = 2048;   // samples kept for the wave
    constexpr float reachFall = 0.05f;  // of the reach, per refresh, as it falls back
    constexpr float driveRange = 36.0f; // decibels a drag the curve's height turns the drive
    constexpr float levelStep = 12.0f;  // the band's spectra's lines and numbers, every so many decibels

    const devices::ParameterInfo& getInfo (int index)
    {
        return Saturator::info.parameters[(size_t) index];
    }

    // The curve as it plays, for an input from -extent to extent, as a path across an area.
    juce::Path makeShape (Saturator::Shape shape, float driveDecibels, float colour, juce::Rectangle<float> area, float extent)
    {
        return graph::makeCurve (area,
                                 [&] (float x)
                                 {
                                     const auto in = ((x - area.getX()) / area.getWidth() * 2.0f - 1.0f) * extent;
                                     const auto out = juce::jlimit (-1.2f, 1.2f, Saturator::playCurve (shape, in, driveDecibels, colour));
                                     return area.getCentreY() - out / 1.2f * area.getHeight() * 0.5f;
                                 });
    }

    Saturator::Shape toShape (int option)
    {
        return (Saturator::Shape) juce::jlimit (0, (int) Saturator::Shape::crush, option);
    }

    // Each shape's picture on the curve: its curve, driven as far as shows what sets it apart at an icon's size (Tape's long
    // rounding, Hard's corners, Fold's fold back, Crush's steps).
    juce::Path drawShape (int option, juce::Rectangle<float> box)
    {
        const auto shape = toShape (option);
        const auto driveDecibels = [shape]
        {
            switch (shape)
            {
                case Saturator::Shape::tape:
                case Saturator::Shape::fold:
                    return 10.0f;
                case Saturator::Shape::tube:
                    return 8.0f;
                case Saturator::Shape::crush:
                    return 36.0f; // two steps each side, large enough to see
                case Saturator::Shape::soft:
                case Saturator::Shape::hard:
                    break;
            }

            return 6.0f;
        }();

        return makeShape (shape, driveDecibels, 0.0f, box, 1.0f);
    }

    // Each shape's tooltip: its name and how it sounds.
    std::vector<juce::String> describeShapes()
    {
        namespace shapes = words::saturatorEditor::shapes;
        std::vector<juce::String> tips;

        for (const auto& choice : getInfo (Saturator::shape).choices)
        {
            const auto name = phazite::toString (choice);

            switch (toShape ((int) tips.size()))
            {
                case Saturator::Shape::soft:
                    tips.push_back (shapes::soft (name));
                    break;
                case Saturator::Shape::tape:
                    tips.push_back (shapes::tape (name));
                    break;
                case Saturator::Shape::tube:
                    tips.push_back (shapes::tube (name));
                    break;
                case Saturator::Shape::hard:
                    tips.push_back (shapes::hard (name));
                    break;
                case Saturator::Shape::fold:
                    tips.push_back (shapes::fold (name));
                    break;
                case Saturator::Shape::crush:
                    tips.push_back (shapes::crush (name));
                    break;
            }
        }

        return tips;
    }
} // namespace

//==============================================================================
class SaturatorEditor::CurveView : public juce::Component,
                                   public juce::TooltipClient,
                                   private DisplayTicker::Display
{
public:
    explicit CurveView (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          drive (getParameterOf (device, Saturator::drive)),
          shape (getParameterOf (device, Saturator::shape)),
          colour (getParameterOf (device, Saturator::colour)),
          inputs ((size_t) scopeLength, 0.0f),
          outputs ((size_t) scopeLength, 0.0f),
          lefts ((size_t) scopeLength),
          rights ((size_t) scopeLength),
          shapes (device, Saturator::shape, drawShape, describeShapes())
    {
        addAndMakeVisible (shapes);
        setTitle (words::saturatorEditor::titles::saturationCurve);
        setDescription (words::saturatorEditor::descriptions::theCurveTheSound);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        drag.onCancelled = [this] { repaint(); };

        // One handle, all of it: the drive.
        drag.makeHandles = [this]
        {
            return std::vector<graph::Handle> { { .parameters = { &drive },
                                                  .shape = graph::Handle::Shape::area,
                                                  .fieldAtPointer = true,
                                                  .cursor = juce::MouseCursor::UpDownResizeCursor } };
        };

        makeLegend();
    }

    ~CurveView() override
    {
        if (auto* scope = findScope (device))
            scope->setListening (false);
    }

    float getReach() const noexcept { return reach; }
    GraphChoice& getShapes() noexcept { return shapes; }

    // The curve over the wave, at every size (the owner, 2026-12-20: the two stacked look better, and gain nothing by
    // growing; the band's spectrum takes the width to spare).
    juce::Rectangle<float> getCurveArea() const
    {
        const auto area = getLocalBounds().toFloat();
        return area.withHeight ((area.getHeight() - (float) Space::s) * 0.5f);
    }

    juce::Rectangle<float> getWaveArea() const
    {
        return getLocalBounds().toFloat().withTrimmedTop (getCurveArea().getHeight() + (float) Space::s);
    }

    // Where the curve is plotted: inside its frame, under the shapes' row, which spans past its middle (where its top is) at
    // every size.
    juce::Rectangle<float> getPlotArea() const
    {
        const auto inner = getCurveArea().reduced ((float) Space::xs);
        return inner.withTop (std::min (inner.getBottom(), (float) (shapesRow.getBottom() + Space::xs)));
    }

    void resized() override { shapesRow = shapes.placeIn (getCurveArea().toNearestInt()); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        paintCurve (g, p, tint);
        paintWave (g, p, tint);
    }

    // A drag up or down turns the drive from where it is set by hand, as one undo step (graph::HandleDrag).
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
            drag.take (*handle);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto moved = -drag.getMoved (e).y / std::max (1.0f, (float) getHeight()) * driveRange;
        drag.set (0, drag.getStart (0) + moved);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }
    juce::String getTooltip() override { return drag.getTooltip(); }
    void lookAndFeelChanged() override { makeLegend(); }

private:
    DeviceHandle device;
    ParameterHandle drive, shape, colour;
    graph::HandleDrag drag { *this }; // after the handle it moves
    float reach = 0.0f;
    std::vector<float> inputs, outputs; // the newest samples, oldest first
    std::vector<float> lefts, rights;   // pulled from the taps
    DrawnNumbers curveDrawn, waveDrawn; // each repainted alone when what it draws moved
    juce::String legendIn, legendOut;   // the wave's legend, made once, as its font, again with the look
    juce::Font legendFont { juce::FontOptions (TextSize::small) };
    float legendInWidth = 0.0f;
    GraphChoice shapes;             // on the curve, at its top left
    juce::Rectangle<int> shapesRow; // their row across the curve's frame

    void makeLegend()
    {
        legendIn = words::saturatorEditor::texts::waveIn;
        legendOut = words::saturatorEditor::texts::waveOut;
        legendFont = juce::Font (juce::FontOptions (TextSize::small));
        legendInWidth = juce::GlyphArrangement::getStringWidth (legendFont, legendIn);
        repaint();
    }

    Saturator::Shape getShape() const { return devices::choice<Saturator::Shape> (shape.getValue()); }
    float getDriveGain() const { return juce::Decibels::decibelsToGain (drive.getValue()); }

    // Takes a tap's newest samples into a store of the last ones, both channels averaged.
    void pull (devices::StereoTap& tap, std::vector<float>& store)
    {
        for (int n; (n = tap.pull (lefts.data(), rights.data(), (int) lefts.size())) > 0;)
        {
            const auto kept = std::min (n, scopeLength);
            std::move (store.begin() + kept, store.end(), store.begin());

            for (int i = 0; i < kept; ++i)
                store[(size_t) (scopeLength - kept + i)] = 0.5f * (lefts[(size_t) (n - kept + i)] + rights[(size_t) (n - kept + i)]);
        }
    }

    // Shown again: the sound now and how far it reaches now, not what played while nobody looked.
    void shownAgain() override
    {
        if (auto* scope = findScope (device))
            scope->drain();

        reach = 0.0f;
    }

    void tick() override
    {
        if (auto* scope = findScope (device))
        {
            scope->setListening (true);

            if (auto* in = scope->getInput())
                pull (*in, inputs);

            if (auto* out = scope->getOutput())
                pull (*out, outputs);

            // How far the loudest coming in reaches into the curve once driven: up at once, falling back slowly, and gone once
            // it is too low to light any.
            const auto peak = juce::Decibels::decibelsToGain (scope->getInputPeak().take(), devices::DeviceScope::silentDecibels);
            reach = std::max (peak * getDriveGain(), reach * (1.0f - reachFall));
            reach = reach < 1.0e-3f ? 0.0f : reach;
        }

        if (curveDrawn.changed ({ drive.getValue(), shape.getValue(), colour.getValue(), reach }))
            repaint (getCurveArea().getSmallestIntegerContainer());

        auto* saturator = findProcessor<Saturator> (device);
        std::vector<float> waveNumbers { (float) (saturator != nullptr ? saturator->getLatencySamples() : 0),
                                         (float) (findScope (device) != nullptr ? findScope (device)->getSampleRate() : 48000.0) };
        waveNumbers.insert (waveNumbers.end(), inputs.begin(), inputs.end());
        waveNumbers.insert (waveNumbers.end(), outputs.begin(), outputs.end());

        if (waveDrawn.changed (std::move (waveNumbers)))
            repaint (getWaveArea().getSmallestIntegerContainer());
    }

    void paintCurve (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getCurveArea();
        graph::paintBackground (g, p, getLook (*this), area);
        const auto inner = getPlotArea();

        // Its axes, and in equals out.
        g.setColour (p.text.withAlpha (GraphTint::grid * 2.0f));
        g.drawHorizontalLine (juce::roundToInt (inner.getCentreY()), inner.getX(), inner.getRight());
        g.drawVerticalLine (juce::roundToInt (inner.getCentreX()), inner.getY(), inner.getBottom());

        // The curve for an input up to full scale (faint, but under the pointer or dragged), then lit as far as the sound
        // reaches.
        constexpr float extent = 1.0f;
        const auto driveGain = getDriveGain();
        g.setColour (drag.getLit().has_value() || drive.isInGesture() ? tint : tint.withAlpha (GraphTint::partOff));
        const auto curve = makeShape (getShape(), drive.getValue(), colour.getValue(), inner, extent);
        g.strokePath (curve, juce::PathStrokeType (GraphTint::curveWidth));

        if (const auto lit = juce::jlimit (0.0f, extent, reach / std::max (driveGain, 1.0e-3f)); lit > 0.01f)
        {
            g.saveState();
            g.reduceClipRegion (inner.withSizeKeepingCentre (inner.getWidth() * lit / extent, inner.getHeight()).toNearestInt());
            g.setColour (tint);
            g.strokePath (curve, juce::PathStrokeType (GraphTint::curveWidth + 1.0f));
            g.restoreState();
        }

        // Its readout, after the shapes in their row: the drive while the pointer is over the curve or drags it (the Drive knob
        // says it otherwise), else the shape's name where its pictures show (their list says it), where it fits whole there;
        // the drive at the plot's top left where it doesn't.
        const auto readout = drag.getReadout();
        const auto named = readout.isNotEmpty() ? readout : shapes.showsButtons() ? shapes.getChosenName() : juce::String();

        if (! shapes.paintReadoutBeside (g, p, named))
            graph::paintReadout (g, p, inner.expanded ((float) Space::xs), readout, juce::Justification::topLeft);
    }

    void paintWave (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getWaveArea();
        graph::paintBackground (g, p, getLook (*this), area);
        const auto inner = area.reduced ((float) Space::xs);
        g.setColour (p.text.withAlpha (GraphTint::grid * 2.0f));
        g.drawHorizontalLine (juce::roundToInt (inner.getCentreY()), inner.getX(), inner.getRight());

        // About 10 ms, from where the wave coming in last rose through zero, so that it stands still.
        const auto shown = std::min (
            scopeLength / 2, juce::roundToInt (0.01 * (findScope (device) != nullptr ? findScope (device)->getSampleRate() : 48000.0)));
        auto start = scopeLength - shown;

        for (int i = scopeLength - shown - 1; i > 0; --i)
        {
            if (inputs[(size_t) i - 1] < 0.0f && inputs[(size_t) i] >= 0.0f)
            {
                start = i;
                break;
            }
        }

        // What goes out comes later by the saturator's latency.
        auto* saturator = findProcessor<Saturator> (device);
        const auto latency = saturator != nullptr ? saturator->getLatencySamples() : 0;

        const auto trace = [&inner, shown] (const std::vector<float>& samples, int from)
        {
            juce::Path path;

            for (int i = 0; i < shown; ++i)
            {
                const auto index = juce::jlimit (0, scopeLength - 1, from + i);
                const juce::Point<float> point {
                    inner.getX() + (float) i / (float) (shown - 1) * inner.getWidth(),
                    inner.getCentreY() - juce::jlimit (-1.2f, 1.2f, samples[(size_t) index]) / 1.2f * inner.getHeight() * 0.5f
                };

                if (i == 0)
                    path.startNewSubPath (point);
                else
                    path.lineTo (point);
            }

            return path;
        };

        g.setColour (p.textMuted.withAlpha (GraphTint::marker));
        g.strokePath (trace (inputs, start), juce::PathStrokeType (1.0f));
        g.setColour (tint);
        g.strokePath (trace (outputs, std::min (start + latency, scopeLength - shown)), juce::PathStrokeType (GraphTint::curveWidth));

        // Its legend, at its top left: what comes in, in the pale of its trace, and what goes out, in its colour.
        auto legend = inner.reduced ((float) Space::xs).removeFromTop (TextSize::small);
        g.setFont (legendFont);
        g.setColour (p.textMuted);
        g.drawText (legendIn, legend.removeFromLeft (legendInWidth), juce::Justification::centredLeft, false);
        legend.removeFromLeft ((float) Space::s);
        g.setColour (tint);
        g.drawText (legendOut, legend, juce::Justification::centredLeft, false);
    }
};

//==============================================================================
// The Band: the spectrum of what comes in (pale) and of what goes out (in the device's colour), with the band lit between
// Low Cut and High Cut as it plays (High Cut an octave above Low Cut at least), its edges drawn as bars. A press takes the
// nearer edge, which the drag moves sideways from where it is drawn, as one undo step (graph::HandleDrag): Escape takes it
// back. Low Cut pushes High Cut up ahead of it, so that the knobs show what plays.
class SaturatorEditor::BandView : public juce::Component,
                                  public juce::TooltipClient,
                                  public graph::AxisLabels,
                                  private DisplayTicker::Display
{
public:
    explicit BandView (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d)
    {
        setTitle (words::saturatorEditor::titles::band);
        setDescription (about);

        parameters = getAllParameters (device, Saturator::info);
        values = getDefaultValues (Saturator::info);

        readValues();
        drag.onCancelled = [this]
        {
            readValues();
            repaint();
        };

        // The nearer edge, anywhere on it, as the band is one control of two edges; of two as near, Low Cut, which can always move:
        // High Cut shows an octave above Low Cut at least (Saturator::getBand()), and one held there by Low Cut doesn't move down.
        drag.makeHandles = [this]
        {
            std::vector<graph::Handle> edges;
            edges.reserve (2);

            for (const auto edge : { Saturator::bandHigh, Saturator::bandLow })
                edges.push_back ({ .id = edge,
                                   .parameters = { &parameters[(size_t) edge] },
                                   .shape = graph::Handle::Shape::verticalLine,
                                   .at = { getEdgeX (edge == Saturator::bandHigh), 0.0f },
                                   .cursor = juce::MouseCursor::LeftRightResizeCursor });

            return edges;
        };
    }

    ~BandView() override
    {
        if (auto* scope = findScope (device))
            scope->setListening (false);
    }

    graph::FrequencyAxis getAxis() const { return { getLocalBounds().toFloat().reduced (1.0f) }; }
    graph::LevelAxis getLevels() const { return graph::SpectrumTrace::getLevels (getLocalBounds().toFloat().reduced (1.0f)); }

    // Its numbers, the spectra's levels every 12 dB and the frequencies' (graph::placeAxisLabels()), under the readout's row
    // where the edge under the pointer is named: placed again only at a new size and with another look's fonts.
    void resized() override { placeLabels(); }
    void lookAndFeelChanged() override { placeLabels(); }

    void placeLabels()
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        placeAxisLabels (getAxis(), getLevels(), levelStep, area, area.withBottom (graph::getReadoutRow (area).getBottom()));
    }

    float getEdgeX (bool high) const
    {
        const auto band = Saturator::getBand (values);
        return getAxis().xFor (high ? band.to : band.from);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto axis = getAxis();
        graph::paintBackground (g, p, getLook (*this), area);
        graph::paintFrequencyGrid (g, p, axis);
        graph::paintLevelLines (g, p, getLevels(), levelStep);

        // The band, lit, under the spectra.
        const auto lowX = getEdgeX (false), highX = getEdgeX (true);
        g.setColour (tint.withAlpha (GraphTint::spectrumFill));
        g.fillRect (area.withX (lowX).withRight (std::max (lowX + 1.0f, highX)));

        // What comes in, faint; what goes out, in its colour.
        const auto levels = getLevels();
        input.paint (g, axis, levels, p.textMuted.withAlpha (GraphTint::spectrumFill), p.textMuted.withAlpha (GraphTint::spectrumLine));
        output.paint (g, axis, levels, tint.withAlpha (GraphTint::spectrumFill), tint.withAlpha (GraphTint::spectrumLine));
        paintAxisLabels (g, p);

        // Its edges, the one a press takes ringed.
        for (const auto high : { false, true })
        {
            const auto end = juce::Rectangle<float> (edgeWidth, area.getHeight() - 2.0f * (float) Space::xs)
                                 .withCentre ({ high ? highX : lowX, area.getCentreY() });
            g.setColour (tint);
            g.fillRoundedRectangle (end, getShapeCorner (*this, cornerRadius));

            if (drag.isLit (high ? Saturator::bandHigh : Saturator::bandLow))
                paintLitRing (g, p, end, getShapeCorner (*this, cornerRadius));
        }

        // The edge under the pointer or dragged: Low Cut's and High Cut's knobs say them otherwise.
        graph::paintReadout (g, p, area, drag.getReadout(), juce::Justification::centredTop);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        // The edge pressed alone: taking the other too would begin its gesture, which on a track in Touch punches it in while
        // the song plays, though it may never move. Of the other, its value as the press finds it.
        const auto* handle = drag.findAt (e.position);

        if (handle == nullptr)
            return;

        dragged = handle->id;
        const auto other = dragged == Saturator::bandLow ? Saturator::bandHigh : Saturator::bandLow;
        otherAtPress = parameters[(size_t) other].getBaseValue();
        pushed = false;
        drag.take (*handle);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        // High Cut stays an octave above Low Cut, as the saturator plays it: so a drag of High Cut starts from where its edge is drawn
        // (above its knob's value, if that is set under the octave) and stops an octave above Low Cut, and a drag of Low Cut
        // pushes High Cut up ahead of it, back as Low Cut comes down again; after either, the knobs show what plays.
        const auto moved = drag.getMoved (e).x;
        const auto axis = getAxis();
        auto& toEdge = parameters[(size_t) Saturator::bandHigh];
        const auto toRange = toEdge.getRange();

        if (dragged == Saturator::bandLow)
        {
            drag.moveAlong (
                0, moved, [&axis] (float hertz) { return axis.xFor (hertz); }, [&axis] (float x) { return (float) axis.frequencyAt (x); });

            // High Cut is written only as Low Cut pushes it or lets it back (while its lane plays, its value follows the lane, which
            // the drag mustn't write into its step). Set outside a gesture of its own, the change joins Low Cut's step, which
            // Escape takes back whole, and begins no recording of High Cut.
            const auto least = 2.0f * parameters[(size_t) Saturator::bandLow].getBaseValue();

            if (least > otherAtPress)
            {
                if (const auto pushing = juce::jlimit (toRange.start, toRange.end, least);
                    ! pushed || ! juce::exactlyEqual (pushing, pushedTo))
                {
                    toEdge.setValue (pushing);
                    pushedTo = pushing;
                    pushed = true;
                }
            }
            else if (pushed)
            {
                toEdge.setValue (otherAtPress);
                pushed = false;
            }
        }
        else
        {
            const auto least = 2.0f * otherAtPress;
            const auto shown = juce::jlimit (toRange.start, toRange.end, std::max (drag.getStart (0), least));
            const auto to = juce::exactlyEqual (moved, 0.0f) ? shown : (float) axis.frequencyAt (axis.xFor (shown) + moved);
            drag.set (0, std::max (to, least));
        }

        readValues();
        repaint();
    }

    // Over the picture, the pointer that moves sideways, and the nearer edge lit, which a press takes (the drag's).
    void mouseUp (const juce::MouseEvent&) override { drag.end(); }
    juce::String getTooltip() override { return drag.getTooltip(); }

private:
    static constexpr float edgeWidth = 4.0f;
    static constexpr text::Text about = words::saturatorEditor::texts::theSpectrumOfWhat;

    DeviceHandle device;
    std::vector<ParameterHandle> parameters; // every parameter, in the saturator's order
    std::vector<float> values;
    graph::HandleDrag drag { *this }; // after the handles it moves
    graph::SpectrumTrace input, output;
    int dragged = Saturator::bandLow;
    float otherAtPress = 0.0f; // the other edge's value as the press found it
    bool pushed = false;       // Low Cut has pushed High Cut in this drag, to pushedTo
    float pushedTo = 0.0f;
    DrawnNumbers drawn;

    // The values as they play; where the band's edges moved, its handles with them.
    void readValues()
    {
        const auto was = Saturator::getBand (values);
        ui::readValues (parameters, values);

        if (const auto now = Saturator::getBand (values);
            ! juce::exactlyEqual (now.from, was.from) || ! juce::exactlyEqual (now.to, was.to))
            drag.handlesChanged();
    }

    // Shown again: the spectra of the sound now, not of what played while nobody looked.
    void shownAgain() override
    {
        if (auto* scope = findScope (device))
            scope->drain();

        input.clear();
        output.clear();
    }

    void tick() override
    {
        readValues();
        auto spectraMoved = false;

        if (auto* scope = findScope (device))
        {
            scope->setListening (true);

            for (auto* trace : { &input, &output })
                trace->setSampleRate (scope->getSampleRate());

            if (auto* tap = scope->getInput())
                input.pull (*tap);

            if (auto* tap = scope->getOutput())
                output.pull (*tap);

            spectraMoved = input.update();
            spectraMoved = output.update() || spectraMoved;
        }

        if (drawn.changed (std::vector<float> (values)) || spectraMoved)
            repaint();
    }
};

//==============================================================================
// The Band's part: its picture, as wide as what is under it and growing with the width and height there is to spare, over
// Low Cut and High Cut and, at their right, Band over Listen, the band's two named lit options, a gap between. While Listen
// is on and the editor shows, the saturator plays the band alone (Saturator::listenToBand(), which the editor asks for again
// at each refresh); hidden, or with the editor gone, the sound comes back within half a second.
class SaturatorEditor::BandPart : public juce::Component
{
public:
    BandPart (BandView& view, ParameterControls& cuts, ParameterControls& bandSwitch)
        : picture (view),
          controls (cuts),
          band (bandSwitch)
    {
        setButtonIntent (listen, ButtonIntent::toggle);
        listen.setTitle (words::saturatorEditor::titles::listen);
        listen.setTooltip (words::saturatorEditor::tooltips::playsTheBandAlone);
        listen.setClickingTogglesState (true);
        addAndMakeVisible (picture);
        addAndMakeVisible (controls);
        addAndMakeVisible (band);
        addAndMakeVisible (listen);
    }

    int getPreferredWidth() const { return controls.getPreferredWidth() + Space::xs + getButtonsWidth(); }

    // As tall as the cuts' knobs, or as Band and Listen one over the other, whichever is taller.
    int getControlsHeight() const
    {
        return std::max (controls.getPreferredHeight(), band.getPreferredHeight() + Space::xs + controlHeight);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto row = area.removeFromBottom (getControlsHeight());
        area.removeFromBottom (Space::xs);
        picture.setBounds (area);
        controls.setBounds (row.removeFromLeft (controls.getPreferredWidth()).withHeight (controls.getPreferredHeight()));
        row.removeFromLeft (Space::xs);

        // Band over Listen, the two at the cuts' right, in the row's middle from top to bottom, wherever the picture is wider.
        row = row.withWidth (std::min (row.getWidth(), getButtonsWidth()));
        auto buttons = row.withSizeKeepingCentre (row.getWidth(), band.getPreferredHeight() + Space::xs + controlHeight);
        band.setBounds (buttons.removeFromTop (band.getPreferredHeight()));
        buttons.removeFromTop (Space::xs);
        listen.setBounds (buttons.removeFromTop (controlHeight));
    }

    BandView& picture;
    ParameterControls& controls;
    ParameterControls& band;
    juce::TextButton listen { words::saturatorEditor::texts::listen };

    static constexpr int listenWidth = 64;

    int getButtonsWidth() const { return std::max (listenWidth, band.getPreferredWidth()); }
};

//==============================================================================
SaturatorEditor::SaturatorEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    // The curve over the wave first, its shapes on it as pictures of their curves, no wider at a wide dock than at the default
    // one; then the Drive, large, over Colour and Tone; then the Band, taking the width there is, and under it, at the right
    // edge, what goes out: Output and Auto Gain. More: the Quality. Where each shows alone (a third of the dock), the Curve,
    // the Saturation and the Options name the pages; under tabs (a shorter dock), the Amount names the Drive and the Timbre
    // the Colour and the Tone, as they do to a screen reader, and the Gain what goes out.
    auto& curveView = keep (std::make_unique<CurveView> (device));
    display = &curveView;
    addControl (Saturator::shape, curveView.getShapes());
    const DeviceLayout::Part curvePart { .name = words::saturatorEditor::parts::curve,
                                         .content = &curveView,
                                         .width = 260,
                                         .height = 196,
                                         .minimumHeight = 80,
                                         .grows = true,
                                         .minimumWidth = GraphTint::minimumWidth };
    const auto driveControl =
        makeControlsPart ({}, { Saturator::drive }, 1, ParameterControls::Size::large).withName (words::saturatorEditor::parts::amount);
    const auto colour = makeControlsPart ({}, { Saturator::colour, Saturator::tone }, 2).withName (words::saturatorEditor::parts::timbre);

    // The Band: an option, a named lit button as the Sampler's Loop is, since it changes which frequencies the saturation works
    // on and takes no stage out, over Listen at the cuts' right; the cuts faint and still while it is off.
    auto& view = keep (std::make_unique<BandView> (device));
    bandView = &view;
    const auto banded = [] (const std::vector<float>& shown) { return devices::isOn (shown, Saturator::band); };
    auto& edges =
        makeControls ({ ParameterEntry (Saturator::bandLow, words::saturatorEditor::texts::lowCut).doingSomethingWhile (banded),
                        ParameterEntry (Saturator::bandHigh, words::saturatorEditor::texts::highCut).doingSomethingWhile (banded) },
                      2);
    auto& bandSwitch = makeControls ({ { Saturator::band, words::saturatorEditor::texts::band } }, 1);

    auto& part = keep (std::make_unique<BandPart> (view, edges, bandSwitch));
    bandPart = &part;
    constexpr int pictureHeight = 90, pictureLeast = 40;
    const DeviceLayout::Part band { .title = {},
                                    .name = words::saturatorEditor::parts::range, // not Band, its button's name
                                    .content = &part,
                                    .width = part.getPreferredWidth(),
                                    .height = pictureHeight + Space::xs + part.getControlsHeight(),
                                    .minimumHeight = pictureLeast + Space::xs + part.getControlsHeight(),
                                    .grows = true,
                                    .takesWidth = true };

    auto output = makeControlsPart ({}, { Saturator::output, Saturator::autoGain }, 2).withName (words::saturatorEditor::parts::gain);
    output.standsAtEnd = true;

    const auto quality = makeControlsPart ({}, { ParameterEntry (Saturator::quality).showAs (ParameterEntry::Shown::buttons) }, 1);
    setParts ({ { curvePart }, { driveControl, colour }, { band, output } }, { { quality } });
    nameColumnOf (*colour.content, words::saturatorEditor::parts::saturation);
    nameColumnOf (*output.content, words::saturatorEditor::parts::options);
}

SaturatorEditor::~SaturatorEditor() = default;

juce::Component& SaturatorEditor::getCurve() const noexcept
{
    return *display;
}

juce::Rectangle<float> SaturatorEditor::getCurveFrame() const
{
    return display->getCurveArea();
}

juce::Rectangle<float> SaturatorEditor::getWaveFrame() const
{
    return display->getWaveArea();
}

GraphChoice& SaturatorEditor::getShapes() const noexcept
{
    return display->getShapes();
}

juce::Button& SaturatorEditor::getShapeButton (int shape) const
{
    return display->getShapes().getButtons().getButton (shape);
}

float SaturatorEditor::getShownReach() const
{
    return display->getReach();
}

juce::Component& SaturatorEditor::getBandView() const noexcept
{
    return *bandView;
}

float SaturatorEditor::getEdgeX (bool high) const
{
    return bandView->getEdgeX (high);
}

juce::Button& SaturatorEditor::getListenButton() const noexcept
{
    return bandPart->listen;
}

// Listen: the band alone, for as long as the editor shows and asks.
void SaturatorEditor::tick()
{
    if (bandPart->listen.getToggleState())
        if (auto* saturator = findProcessor<Saturator> (device))
            saturator->listenToBand();
}
} // namespace phazite::ui
