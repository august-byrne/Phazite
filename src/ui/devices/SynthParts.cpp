// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SynthParts.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "WavePicture.h"
#include "devices/core/Values.h"
#include "devices/dsp/Envelopes.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/dsp/Oscillators.h"
#include "player/devices/PlayedDevice.h"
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
    constexpr float lowestGain = -36.0f, highestGain = 24.0f; // a filter's response, in decibels
    constexpr float gainStep = 12.0f;                         // its grid's lines and numbers, every so many: a 12 dB slope's octave
    constexpr float heldRandomLevel = 0.6f;                   // the random LFO's picture: one value it might hold

    void paintFrame (juce::Graphics& g, const juce::Component& c)
    {
        graph::paintBackground (g, getPalette (c), getLook (c), c.getLocalBounds().toFloat());
    }
} // namespace

//==============================================================================
EnvelopeView::EnvelopeView (const juce::String& title, ParameterHandle a, ParameterHandle d, ParameterHandle s, ParameterHandle r,
                            std::function<float()> newestLevel)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      attack (std::move (a)),
      decay (std::move (d)),
      sustain (std::move (s)),
      release (std::move (r)),
      level (std::move (newestLevel))
{
    setTitle (title);
    setDescription (words::synthParts::descriptions::envelopeShape);

    drag.onCancelled = [this] { repaint(); };
    drag.makeHandles = [this] { return makeHandles(); };
    drag.handlesMoved = [this] { return getShape() != placed; };
}

void EnvelopeView::setCurves (ParameterHandle a, ParameterHandle d, ParameterHandle r)
{
    attackCurve = std::move (a);
    decayCurve = std::move (d);
    releaseCurve = std::move (r);
    setDescription (words::synthParts::descriptions::envelopeShapeWithNote);
    drag.handlesChanged();
    repaint();
}

void EnvelopeView::tick()
{
    shownLevel = level != nullptr ? level() : 0.0f;

    if (drawn.changed ({ attack.getValue(), decay.getValue(), sustain.getValue(), release.getValue(), getCurve (Point::attack),
                         getCurve (Point::decay), getCurve (Point::release), shownLevel }))
        repaint();
}

std::vector<graph::Handle> EnvelopeView::makeHandles()
{
    // A point: its time (the decay's corner its sustain too); a bend handle: its stage's curve. The nearest within reach; of two
    // as near, the later: a stage's handle over its point.
    placed = getShape();
    std::vector<graph::Handle> handles;
    handles.reserve (6);

    for (const auto point : { Point::attack, Point::decay, Point::release })
    {
        auto times = std::vector<ParameterHandle*> { &getTimeOf (point) };

        if (point == Point::decay)
            times.push_back (&sustain);

        handles.push_back ({ .id = getID ({ point, false }),
                             .parameters = std::move (times),
                             .at = getPointPosition (point),
                             .reach = GraphTint::grabDistance,
                             .cursor = juce::MouseCursor::DraggingHandCursor });

        if (const auto bend = getBendPosition (point))
            handles.push_back ({ .id = getID ({ point, true }),
                                 .parameters = { &getCurveOf (point) },
                                 .at = *bend,
                                 .reach = GraphTint::grabDistance,
                                 .cursor = juce::MouseCursor::UpDownResizeCursor });
    }

    return handles;
}

std::array<float, 7> EnvelopeView::getShape() const
{
    return { attack.getValue(),        decay.getValue(),        sustain.getValue(),       release.getValue(),
             getCurve (Point::attack), getCurve (Point::decay), getCurve (Point::release) };
}

std::optional<EnvelopeView::Target> EnvelopeView::getDragged() const
{
    const auto id = drag.getDragged();
    return id.has_value() ? std::optional<Target> (Target { (Point) (*id / 2), *id % 2 == 1 }) : std::nullopt;
}

EnvelopeView::Layout EnvelopeView::getLayout() const
{
    Layout layout;
    layout.area = getLocalBounds().toFloat().reduced (GraphTint::handleRadius + 2.0f);
    layout.attack = std::max (5.0f, attack.getValue());
    layout.decay = std::max (5.0f, decay.getValue());
    layout.release = std::max (5.0f, release.getValue());

    // While a point is dragged, the scale it had as the drag began.
    const auto dragged = getDragged();
    const auto keepsScale = dragged.has_value() && ! dragged->bend;
    layout.hold = keepsScale ? dragHold : (layout.attack + layout.decay + layout.release) * 0.4f;
    layout.total = keepsScale ? dragTotal : layout.attack + layout.decay + layout.hold + layout.release;
    return layout;
}

juce::Point<float> EnvelopeView::getPointPosition (Point point) const
{
    const auto layout = getLayout();
    const auto held = juce::jlimit (0.0f, 1.0f, sustain.getValue());

    switch (point)
    {
        case Point::attack:
            return { layout.x (layout.attack), layout.y (1.0f) };
        case Point::decay:
            return { layout.x (layout.attack + layout.decay), layout.y (held) };
        case Point::release:
        default:
            return { layout.x (layout.attack + layout.decay + layout.hold + layout.release), layout.y (0.0f) };
    }
}

float EnvelopeView::getCurve (Point stage) const
{
    const auto& curve = stage == Point::attack ? attackCurve : stage == Point::decay ? decayCurve : releaseCurve;

    if (curve.isValid())
        return curve.getValue();

    return stage == Point::attack ? devices::dsp::Adsr::analogAttackCurve : devices::dsp::Adsr::analogSettleCurve;
}

float EnvelopeView::getStageLevel (Point stage, float fraction) const
{
    const auto held = juce::jlimit (0.0f, 1.0f, sustain.getValue());
    const auto shape = devices::dsp::Adsr::getShape (getCurve (stage), fraction);

    switch (stage)
    {
        case Point::attack:
            return shape;
        case Point::decay:
            return 1.0f + (held - 1.0f) * shape;
        case Point::release:
        default:
            return held * (1.0f - shape);
    }
}

std::optional<juce::Point<float>> EnvelopeView::getBendPosition (Point stage) const
{
    const auto held = juce::jlimit (0.0f, 1.0f, sustain.getValue());
    const auto& curve = stage == Point::attack ? attackCurve : stage == Point::decay ? decayCurve : releaseCurve;

    if (! curve.isValid() || (stage == Point::decay && held >= 1.0f) || (stage == Point::release && held <= 0.0f))
        return {};

    const auto layout = getLayout();
    const auto starts = stage == Point::attack ? 0.0f : stage == Point::decay ? layout.attack : layout.attack + layout.decay + layout.hold;
    const auto lasts = stage == Point::attack ? layout.attack : stage == Point::decay ? layout.decay : layout.release;
    return juce::Point<float> { layout.x (starts + lasts / 2.0f), layout.y (getStageLevel (stage, 0.5f)) };
}

std::optional<EnvelopeView::Point> EnvelopeView::findStage (float x) const
{
    const auto layout = getLayout();

    if (x <= layout.x (layout.attack))
        return Point::attack;

    if (x <= layout.x (layout.attack + layout.decay))
        return Point::decay;

    if (x >= layout.x (layout.attack + layout.decay + layout.hold) && x <= getPointPosition (Point::release).x)
        return Point::release;

    return {}; // the held sustain, or past the end
}

ParameterHandle& EnvelopeView::getTimeOf (Point point)
{
    return point == Point::attack ? attack : point == Point::decay ? decay : release;
}

ParameterHandle& EnvelopeView::getCurveOf (Point point)
{
    return point == Point::attack ? attackCurve : point == Point::decay ? decayCurve : releaseCurve;
}

float EnvelopeView::getUpward (Point stage)
{
    // Below 0 a stage moves fast at first: the rising attack bulges up, the falling stages sag.
    return stage == Point::attack ? -1.0f : 1.0f;
}

void EnvelopeView::paint (juce::Graphics& g)
{
    paintFrame (g, *this);
    const auto& p = getPalette (*this);
    const auto tint = getDeviceTint (*this);
    const auto layout = getLayout();
    const auto a = layout.attack, d = layout.decay, hold = layout.hold;
    const auto x = [&layout] (float time) { return layout.x (time); };
    const auto y = [&layout] (float value) { return layout.y (value); };
    const auto held = juce::jlimit (0.0f, 1.0f, sustain.getValue());

    // Each stage along its curve, a couple of pixels at a time.
    juce::Path shape;
    shape.startNewSubPath (x (0.0f), y (0.0f));

    const auto addStage = [&] (Point stage, float starts, float lasts)
    {
        const auto steps = std::max (2, juce::roundToInt ((x (starts + lasts) - x (starts)) / 2.0f));

        for (int i = 1; i <= steps; ++i)
        {
            const auto fraction = (float) i / (float) steps;
            shape.lineTo (x (starts + lasts * fraction), y (getStageLevel (stage, fraction)));
        }
    };

    addStage (Point::attack, 0.0f, a);
    addStage (Point::decay, a, d);
    shape.lineTo (x (a + d + hold), y (held));
    addStage (Point::release, a + d + hold, layout.release);

    // A point dragged past the picture's end goes out of sight rather than over its frame.
    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (getLocalBounds().reduced (1));

    auto filled = shape;
    filled.lineTo (x (0.0f), y (0.0f));
    filled.closeSubPath();
    g.setColour (tint.withAlpha (GraphTint::partCurve));
    g.fillPath (filled);
    g.setColour (tint);
    g.strokePath (shape, juce::PathStrokeType (GraphTint::curveWidth));

    // The newest note's level.
    if (shownLevel > 0.001f)
    {
        g.setColour (p.text.withAlpha (GraphTint::marker));
        g.drawHorizontalLine (juce::roundToInt (y (shownLevel)), layout.area.getX(), layout.area.getRight());
        g.setColour (p.text);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ layout.area.getRight() - 3.0f, y (shownLevel) }));
    }

    // Its points filled and its stages' handles hollow, larger under the pointer and while dragged.
    const auto paintHandle = [&] (Target target, juce::Point<float> at)
    {
        const auto radius = drag.isLit (getID (target)) ? GraphTint::handleRadius * 1.5f : GraphTint::handleRadius;
        const auto dot = juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (at);
        g.setColour (p.background);
        g.fillEllipse (dot.expanded (1.0f));
        g.setColour (tint);

        if (target.bend)
            g.drawEllipse (dot.reduced (GraphTint::handleOutline / 2.0f), GraphTint::handleOutline);
        else
            g.fillEllipse (dot);
    };

    for (const auto point : { Point::attack, Point::decay, Point::release })
    {
        if (const auto bend = getBendPosition (point))
            paintHandle ({ point, true }, *bend);

        paintHandle ({ point, false }, getPointPosition (point));
    }

    // What the point under the pointer, or dragged, is set to.
    graph::paintReadout (g, p, getLocalBounds().toFloat(), drag.getReadout(), juce::Justification::topRight);
}

void EnvelopeView::mouseDown (const juce::MouseEvent& e)
{
    const auto* handle = drag.findAt (e.position);

    if (handle == nullptr || e.mods.isPopupMenu())
        return;

    // The scale stays as it is while a point moves, so that the point stays under the pointer.
    const auto layout = getLayout();
    dragTotal = layout.total;
    dragHold = layout.hold;

    // Each from its value set by hand (graph::HandleDrag).
    drag.take (*handle);
}

void EnvelopeView::mouseDrag (const juce::MouseEvent& e)
{
    const auto dragged = getDragged();

    if (! dragged.has_value() || ! drag.isTaken())
        return;

    // As far as the pointer went, a fifth as far while Shift was held.
    const auto layout = getLayout();
    const auto moved = drag.getMoved (e);
    const auto rise = -moved.y / std::max (1.0f, layout.area.getHeight());

    if (dragged->bend)
    {
        // Up bends it up: twice the picture's height takes a curve across its whole range.
        drag.set (0, drag.getStart (0) + getUpward (dragged->point) * rise);
        repaint();
        return;
    }

    drag.set (0, drag.getStart (0) + moved.x / std::max (1.0f, layout.area.getWidth()) * dragTotal);

    if (dragged->point == Point::decay)
        drag.set (1, juce::jlimit (0.0f, 1.0f, drag.getStart (1) + rise));

    repaint();
}

void EnvelopeView::mouseUp (const juce::MouseEvent&)
{
    drag.end(); // repainted at its own scale again
}

void EnvelopeView::mouseDoubleClick (const juce::MouseEvent& e)
{
    // A point or a bend handle is the drag's (its defaults); elsewhere on a stage that bends, its curve back, one undo step.
    if (drag.findAt (e.position) != nullptr)
        return;

    if (const auto stage = findStage (e.position.x); stage.has_value() && getBendPosition (*stage).has_value())
        drag.revert ({ &getCurveOf (*stage) });
}

float getDrawnLfoValue (int shape, float phase)
{
    using devices::dsp::LfoShape;
    const auto lfoShape = (LfoShape) juce::jlimit (0, (int) LfoShape::random, shape);

    // A random value held for the whole cycle, as dsp::Lfo plays it: one level across the cycle the picture shows.
    if (lfoShape == LfoShape::random)
        return heldRandomLevel;

    return devices::dsp::Lfo::getValue (lfoShape, phase);
}

//==============================================================================
LfoView::LfoView (const juce::String& title, std::function<float (float)> shape, std::function<float()> now)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      shapeAt (std::move (shape)),
      phase (std::move (now))
{
    setTitle (title);
    setDescription (words::synthParts::descriptions::theLfosWaveOne);
    drag.onCancelled = [this] { repaint(); };

    // All of it: the depth (where it has one), and the wheel its rate, or its note value while in time.
    drag.makeHandles = [this]
    {
        declaredWheel = getWheelParameter();

        if (! depth.exists() && declaredWheel == nullptr)
            return std::vector<graph::Handle>();

        return std::vector<graph::Handle> {
            { .parameters = depth.exists() ? std::vector<ParameterHandle*> { &depth } : std::vector<ParameterHandle*> {},
              .wheel = declaredWheel,
              .shape = graph::Handle::Shape::area,
              .fieldAtPointer = true,
              .cursor = depth.exists() ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor }
        };
    };

    // Its sync switched: the wheel turns the other.
    drag.handlesMoved = [this] { return getWheelParameter() != declaredWheel; };
}

void LfoView::setControls (ParameterHandle newDepth, ParameterHandle newRate, ParameterHandle newSync, ParameterHandle newDivision)
{
    depth = std::move (newDepth);
    rate = std::move (newRate);
    sync = std::move (newSync);
    division = std::move (newDivision);
    setDescription (depth.exists() ? words::synthParts::lfoPicture::withDepth : words::synthParts::lfoPicture::rateOnly);
    setMouseCursor (depth.exists() ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    drag.handlesChanged();
}

float LfoView::getDrawnDepth() const
{
    return depth.exists() ? juce::jlimit (0.0f, 1.0f, depth.getValue()) : 1.0f;
}

void LfoView::tick()
{
    // Where it is, and its wave across a cycle, which its settings change.
    shownPhase = phase != nullptr ? phase() : -1.0f;
    std::vector<float> numbers { shownPhase, getDrawnDepth() };

    for (int i = 0; i < drawnWavePoints; ++i)
        numbers.push_back (shapeAt ((float) i / (float) drawnWavePoints));

    if (drawn.changed (std::move (numbers)))
        repaint();
}

void LfoView::paint (juce::Graphics& g)
{
    paintFrame (g, *this);
    const auto& p = getPalette (*this);
    const auto tint = getDeviceTint (*this);
    const auto area = getLocalBounds().toFloat().reduced (4.0f);
    const auto height = area.getHeight() * 0.45f * getDrawnDepth();
    const auto yFor = [&area, height] (float value) { return area.getCentreY() - juce::jlimit (-1.0f, 1.0f, value) * height; };

    g.setColour (p.text.withAlpha (GraphTint::grid * 2.0f));
    g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());

    const auto curve = graph::makeCurve (area, [&] (float x) { return yFor (shapeAt ((x - area.getX()) / area.getWidth())); }, 1.0f);
    g.setColour (tint);
    g.strokePath (curve, juce::PathStrokeType (GraphTint::curveWidth));

    if (shownPhase >= 0.0f)
    {
        const juce::Point<float> dot { area.getX() + shownPhase * area.getWidth(), yFor (shapeAt (shownPhase)) };
        g.setColour (p.text);
        g.fillEllipse (juce::Rectangle<float> (2.0f * GraphTint::levelDotRadius, 2.0f * GraphTint::levelDotRadius).withCentre (dot));
    }

    // Under the pointer or dragged, its depth and rate.
    graph::paintReadout (g, p, getLocalBounds().toFloat(), drag.getReadout(), juce::Justification::topLeft);
}

void LfoView::mouseDown (const juce::MouseEvent& e)
{
    const auto* handle = drag.findAt (e.position);

    if (handle == nullptr || ! depth.exists() || e.mods.isPopupMenu())
        return;

    drag.take (*handle); // its depth, from its value set by hand
}

void LfoView::mouseDrag (const juce::MouseEvent& e)
{
    if (! drag.isTaken())
        return;

    // Up for more, the whole height for the whole range; Shift in fine steps.
    const auto change = -drag.getMoved (e).y / std::max (1.0f, (float) getHeight());
    drag.set (0, juce::jlimit (0.0f, 1.0f, drag.getStart (0) + change));
    repaint();
}

void LfoView::mouseUp (const juce::MouseEvent&)
{
    drag.end();
}

ParameterHandle* LfoView::getWheelParameter()
{
    if (sync.exists() && devices::isOn (sync.getValue()) && division.exists())
        return &division;

    return rate.exists() ? &rate : nullptr;
}

void LfoView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& details)
{
    auto* turned = getWheelParameter();

    if (turned == nullptr)
    {
        drag.passWheelOn (e, details);
        return;
    }

    if (! wheel.takes (e, details))
        return;

    const auto step = details.deltaY > 0.0f ? 1 : details.deltaY < 0.0f ? -1 : 0;

    if (step == 0)
        return;

    // A note value a notch while synced; otherwise a tenth faster or slower a notch (Shift: a fiftieth).
    if (turned == &division)
    {
        const auto range = division.getRange();
        wheel.turn (division, juce::jlimit (range.start, range.end, division.getBaseValue() + (float) step));
    }
    else
    {
        const auto range = rate.getRange();
        const auto factor = std::pow (e.mods.isShiftDown() ? 1.02f : 1.1f, (float) step);
        wheel.turn (rate, juce::jlimit (range.start, range.end, rate.getBaseValue() * factor));
    }
}

//==============================================================================
FilterView::FilterView (const juce::String& title, ParameterHandle c, ParameterHandle r, std::function<std::vector<float>()> read,
                        Response response, std::function<float()> nowPlaying)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      cutoff (std::move (c)),
      resonance (std::move (r)),
      readValues (std::move (read)),
      magnitude (std::move (response)),
      playing (std::move (nowPlaying))
{
    setTitle (title);
    setDescription (words::synthParts::descriptions::theFiltersResponseAnd);

    shownValues = readValues();

    // A drag moves the dot, both values as one undo step: sideways the cutoff, up and down the resonance, from none at the
    // bottom to all at the top, as far as the pointer goes (the dot itself rides the curve, wherever the resonance puts it).
    const auto area = [this] { return getCurveArea(); };
    dot.setDrag ({ &cutoff, [this] (float hertz) { return getFrequencies().xFor (hertz); },
                   [this] (float x) { return (float) getFrequencies().frequencyAt (x); } },
                 { &resonance, [area] (float amount) { return area().getBottom() - amount * area().getHeight(); },
                   [area] (float y) { return juce::jlimit (0.0f, 1.0f, (area().getBottom() - y) / std::max (1.0f, area().getHeight())); } },
                 [this]
                 {
                     shownValues = readValues();
                     repaint();
                 });
}

void FilterView::setFold (Fold newFold)
{
    fold = std::move (newFold);
    repaint();
}

juce::Rectangle<float> FilterView::getCurveArea() const
{
    return getLocalBounds().toFloat().reduced (2.0f);
}

graph::FrequencyAxis FilterView::getFrequencies() const
{
    return { getCurveArea() };
}

graph::LevelAxis FilterView::getLevels() const
{
    return { getCurveArea(), lowestGain, highestGain };
}

void FilterView::resized()
{
    placeLabels();
}

void FilterView::lookAndFeelChanged()
{
    placeLabels();
}

void FilterView::placeLabels()
{
    // Over the whole picture: its readout shows only under the pointer, and the numbers it meets then give way to it.
    placeAxisLabels (getFrequencies(), getLevels(), gainStep, getCurveArea(), {});
}

float FilterView::getDecibels (double cutoffHertz, double frequency) const
{
    const auto gain = magnitude (shownValues, cutoffHertz, frequency);
    return (float) juce::Decibels::gainToDecibels (gain, (double) lowestGain - 1.0);
}

float FilterView::getCurveDecibels (double frequency) const
{
    return getDecibels (cutoff.getValue(), frequency);
}

juce::Point<float> FilterView::getDotPosition() const
{
    const auto area = getCurveArea();
    const auto hertz = cutoff.getValue();
    const auto levels = getLevels();
    return graph::placeOnCurve (area, getFrequencies().xFor (hertz), levels.yFor (getDecibels (hertz, hertz)), GraphTint::levelDotRadius);
}

void FilterView::setReadoutWord (std::function<juce::String (const std::vector<float>&)> word)
{
    readoutWord = std::move (word);
    repaint();
}

juce::String FilterView::getReadout() const
{
    const auto word = readoutWord != nullptr ? readoutWord (readValues()) : juce::String();

    // Under the pointer or dragged, what its dot moves, by name; otherwise the cutoff.
    const auto moved = dot.getDrag().getReadout();
    return (word.isEmpty() ? juce::String() : word + "  ") + (moved.isNotEmpty() ? moved : graph::formatFrequency (cutoff.getValue()));
}

bool FilterView::isReadoutShown() const
{
    // The dot's drag lights a handle wherever the pointer is over the picture (the rest of it moves the dot too) and while a
    // drag holds it, and repaints the picture as that changes: as the pointer comes and goes, and as a drag starts and ends.
    return dot.getDrag().getLit().has_value();
}

juce::Rectangle<float> FilterView::getReadoutBox() const
{
    return isReadoutShown() ? placeReadout (getReadout()) : juce::Rectangle<float>();
}

juce::Rectangle<float> FilterView::placeReadout (const juce::String& text) const
{
    // At the right end of the readout's row (graph::paintReadout() right-aligned), away from the levels' numbers at the left.
    const auto row = graph::getReadoutRow (getCurveArea());
    const auto width = std::ceil (juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (TextSize::small)), text)) + 1.0f;
    return row.withLeft (std::max (row.getX(), row.getRight() - width));
}

void FilterView::tick()
{
    shownPlaying = playing != nullptr ? playing() : 0.0f;
    shownValues = readValues();
    auto numbers = shownValues;
    numbers.insert (numbers.end(), { cutoff.getValue(), resonance.getValue(), shownPlaying });

    if (drawn.changed (std::move (numbers)))
        repaint();
}

void FilterView::paint (juce::Graphics& g)
{
    paintFrame (g, *this);
    const auto& p = getPalette (*this);
    const auto tint = getDeviceTint (*this);
    const auto area = getCurveArea();
    const auto frequencies = getFrequencies();
    const auto levels = getLevels();
    graph::paintFrequencyGrid (g, p, frequencies);
    graph::paintLevelLines (g, p, levels, gainStep);
    shownValues = readValues();

    // The curve with the cutoff at a frequency, up to where it folds back what comes in (Sample & Hold's cutoff), if it does.
    const auto getFold = [&] (double at) { return fold != nullptr ? fold (shownValues, at) : 0.0; };
    const auto curveAt = [&] (double at)
    {
        const auto band = graph::getFoldBand (frequencies, getFold (at));
        return graph::makeCurve (band.isEmpty() ? area : area.withRight (band.getX()),
                                 [&] (float x) { return levels.yFor (getDecibels (at, frequencies.frequencyAt (x))); });
    };

    // The band it folds back, as set.
    graph::paintFoldBand (g, p, frequencies, getFold (cutoff.getValue()), tint, getAxisLabels());

    // The readout only under the pointer or while dragged, the numbers it meets giving way to it meanwhile.
    const auto readout = isReadoutShown() ? getReadout() : juce::String();
    paintAxisLabels (g, p, readout.isEmpty() ? juce::Rectangle<float>() : placeReadout (readout));

    // Where the newest note plays it, faint; then the curve as set.
    if (shownPlaying > 0.0f)
    {
        g.setColour (p.text.withAlpha (GraphTint::marker));
        g.strokePath (curveAt (shownPlaying), juce::PathStrokeType (1.0f));
    }

    g.setColour (tint);
    g.strokePath (curveAt (cutoff.getValue()), juce::PathStrokeType (GraphTint::curveWidth));

    // The dot on the curve, ringed under the pointer and while dragged.
    const auto at = getDotPosition();
    g.fillEllipse (juce::Rectangle<float> (2.0f * GraphTint::levelDotRadius, 2.0f * GraphTint::levelDotRadius).withCentre (at));

    if (dot.isLit())
        paintLitRing (g, p, at, GraphTint::levelDotRadius);

    graph::paintReadout (g, p, area, readout, juce::Justification::topRight);
}

//==============================================================================
SynthEditorBase::SynthEditorBase (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
}

FilterView& SynthEditorBase::makeFilterView (const FilterParameters& filter, const devices::DeviceInfo& info, Magnitude magnitude,
                                             std::function<float()> playing)
{
    // The device's values, read through their handles once for each drawing.
    struct Values
    {
        std::vector<ParameterHandle> parameters;
        std::vector<float> values;
    };

    auto read = std::make_shared<Values> (Values { getAllParameters (device, info), getDefaultValues (info) });

    auto& view = keep (std::make_unique<FilterView> (
        words::synthParts::texts::filterResponse, getParameterOf (device, filter.cutoff), getParameterOf (device, filter.resonance),
        [read]
        {
            readValues (read->parameters, read->values);
            return read->values;
        },
        [this, magnitude] (const std::vector<float>& values, double cutoffHertz, double frequency)
        {
            auto* scope = findScope (device);
            return magnitude (values, cutoffHertz, frequency, scope != nullptr ? scope->getSampleRate() : 48000.0);
        },
        std::move (playing)));

    // Sample & Hold folds back what is above its cutoff (up to half the rate: whatever the rate the synth plays its filter at,
    // above the graph's 20 kHz there).
    view.setFold (
        [this, type = (size_t) filter.type.getIndex()] (const std::vector<float>& values, double cutoffHertz)
        {
            using devices::dsp::FilterMode;

            if (type >= values.size() || devices::dsp::toFilterMode (values[type]) != FilterMode::sampleAndHold)
                return 0.0;

            auto* scope = findScope (device);
            const auto rate = scope != nullptr ? scope->getSampleRate() : 48000.0;
            return devices::dsp::getFoldFrequency (
                devices::dsp::makeMultimode ({ .mode = FilterMode::sampleAndHold, .frequency = cutoffHertz }, rate), rate);
        });

    return view;
}

namespace
{
    // Whether a switch is on, by the device's values.
    ParameterEntry::Test isOnIn (devices::DeviceParameter parameter)
    {
        return [index = (size_t) parameter.getIndex()] (const std::vector<float>& values)
        { return index < values.size() && devices::isOn (values[index]); };
    }

    // A block's controls, then the device's own after them.
    std::vector<ParameterEntry> withMore (std::vector<ParameterEntry> shown, const std::vector<ParameterEntry>& more)
    {
        shown.insert (shown.end(), more.begin(), more.end());
        return shown;
    }
} // namespace

ParameterEntry::Test SynthEditorBase::isClassicType (devices::DeviceParameter type)
{
    return [index = (size_t) type.getIndex()] (const std::vector<float>& values)
    { return index < values.size() && devices::dsp::toFilterMode (values[index]) <= devices::dsp::FilterMode::notch; };
}

std::vector<ParameterEntry> SynthEditorBase::getFilterControls (const FilterParameters& filter)
{
    // The filter modes as pictures of their responses, buttons where the cell holds them all, else a list with them. The
    // slope faint for a type it doesn't shape.
    std::vector<ParameterEntry> shown {
        ParameterEntry (filter.type, words::synthParts::texts::type).showAsPicturesWhereRoom (graph::makeFilterTypePicture)
    };

    if (filter.slope.has_value())
        shown.push_back (ParameterEntry (*filter.slope, words::synthParts::texts::slope).doingSomethingWhile (isClassicType (filter.type)));

    shown.push_back ({ filter.cutoff, words::synthParts::texts::cutoff });
    shown.push_back ({ filter.resonance, words::synthParts::texts::resonance });

    if (filter.keyTracking.has_value())
        shown.push_back ({ *filter.keyTracking, words::synthParts::texts::key });

    for (const auto& entry : filter.more)
        shown.push_back (entry);

    return shown;
}

DeviceLayout::Part SynthEditorBase::makeFilterPart (const FilterParameters& filter, FilterView& view, int columns)
{
    auto part = makePicturePart (words::synthParts::texts::filter, view, 70, 40, getFilterControls (filter), columns);

    if (filter.on.has_value())
        part.titleSwitch = &makePartSwitch (*filter.on, *part.content);

    return part;
}

std::vector<ParameterEntry> SynthEditorBase::getEnvelopeControls (const EnvelopePart& envelope)
{
    return withMore ({ { envelope.attack, words::synthParts::texts::attack },
                       { envelope.decay, words::synthParts::texts::decay },
                       { envelope.sustain, words::synthParts::texts::sustain },
                       { envelope.release, words::synthParts::texts::release },
                       { envelope.attackCurve, words::synthParts::texts::attackCurve },
                       { envelope.decayCurve, words::synthParts::texts::decayCurve },
                       { envelope.releaseCurve, words::synthParts::texts::releaseCurve } },
                     envelope.more);
}

SynthEditorBase::MadeEnvelope SynthEditorBase::makeEnvelopePart (const EnvelopePart& envelope)
{
    auto& view = keep (std::make_unique<EnvelopeView> (envelope.pictureTitle, getParameterOf (device, envelope.attack),
                                                       getParameterOf (device, envelope.decay), getParameterOf (device, envelope.sustain),
                                                       getParameterOf (device, envelope.release), envelope.level));
    view.setCurves (getParameterOf (device, envelope.attackCurve), getParameterOf (device, envelope.decayCurve),
                    getParameterOf (device, envelope.releaseCurve));

    auto part =
        makePicturePart (envelope.title, view, envelope.pictureHeight, envelope.pictureMinimumHeight, getEnvelopeControls (envelope), 4);

    if (envelope.partSwitch.has_value())
        part.titleSwitch = &makePartSwitch (*envelope.partSwitch, *part.content);

    return { part, view };
}

std::vector<ParameterEntry> SynthEditorBase::getLfoControls (const LfoPart& lfo)
{
    // Its rate, or while it keeps time with the song, its note value in the same cell: Sync picks which.
    ParameterEntry rate (lfo.rate, words::synthParts::texts::rate);

    if (lfo.sync.has_value() && lfo.division.has_value())
        rate.swapsWith ({ *lfo.division, words::synthParts::texts::note }, isOnIn (*lfo.sync));

    // Its shapes as pictures of their waves, buttons where the cell holds all six, else a list with them.
    std::vector<ParameterEntry> shown {
        ParameterEntry (lfo.shape, words::synthParts::texts::shape).showAsPicturesWhereRoom (getWavePictures (WaveSet::lfo)), rate
    };

    if (lfo.sync.has_value())
        shown.push_back ({ *lfo.sync, words::synthParts::texts::sync });

    if (lfo.depth.has_value())
        shown.push_back ({ *lfo.depth, words::synthParts::texts::depth });

    return withMore (std::move (shown), lfo.more);
}

DeviceLayout::Part SynthEditorBase::makeLfoPart (const LfoPart& lfo)
{
    auto shape = std::make_shared<ParameterHandle> (getParameterOf (device, lfo.shape));
    auto& view = keep (std::make_unique<LfoView> (
        lfo.pictureTitle, [shape] (float phase) { return getDrawnLfoValue (devices::choice<int> (shape->getValue()), phase); }, lfo.phase));

    // An empty handle for what it hasn't.
    const auto handleOf = [this] (std::optional<devices::DeviceParameter> parameter)
    { return parameter.has_value() ? getParameterOf (device, *parameter) : ParameterHandle(); };
    view.setControls (handleOf (lfo.depth), handleOf (lfo.rate), handleOf (lfo.sync), handleOf (lfo.division));

    auto part = makePicturePart (lfo.title, view, lfo.pictureHeight, lfo.pictureMinimumHeight, getLfoControls (lfo), lfo.columns);

    if (lfo.partSwitch.has_value())
        part.titleSwitch = &makePartSwitch (*lfo.partSwitch, *part.content);

    return part;
}

std::vector<ParameterEntry> SynthEditorBase::getVoiceControls (const VoiceParameters& voice)
{
    std::vector<ParameterEntry> shown { { voice.mode, words::synthParts::texts::mode }, { voice.glide, words::synthParts::texts::glide } };

    if (voice.glideMode.has_value())
        shown.push_back (ParameterEntry (*voice.glideMode, words::synthParts::texts::glideMode).showAs (ParameterEntry::Shown::buttons));

    shown.push_back ({ voice.bend, words::synthParts::texts::bend });
    return withMore (std::move (shown), voice.more);
}

DeviceLayout::Part SynthEditorBase::makeVoicePart (const VoiceParameters& voice)
{
    return makeControlsPart (words::synthParts::texts::voice, getVoiceControls (voice), voice.columns);
}
} // namespace phazite::ui
