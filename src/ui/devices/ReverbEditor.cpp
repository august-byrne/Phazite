// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ReverbEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphDot.h"
#include "devices/reverb/Reverb.h"
#include "ui/theme/LookAndFeel.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace phazite::ui
{
namespace
{
    using devices::Reverb;

    constexpr double lowestPitch = 50.0, highestPitch = 16000.0; // the map's frequencies, bottom to top
    constexpr int rows = 40;                                     // bands of pitch drawn
    constexpr int historyTicks = 6 * DisplayTicker::ticksPerSecond;

    const juce::String about ("How the tail fades: time across, pitch up, each pitch lit until it has faded. Drag the wedge's end, or "
                              "anywhere in the tail, for the decay; the gap at its start for the pre-delay; its top corner for the "
                              "damping; its floor for the low cut and its ceiling for the high cut.");

    // What the hint bar says of the handle a press takes, by its parameter (-1 for none).
    juce::String describe (int handle)
    {
        switch (handle)
        {
            case Reverb::decay:
                return "Drag sideways for the decay: how long the tail takes to fade away. A drag anywhere in the tail moves its "
                       "end.";
            case Reverb::predelay:
                return "Drag sideways for the pre-delay: the gap before the tail starts.";
            case Reverb::damping:
                return "Drag up or down for the damping: the pitch above which the tail fades sooner.";
            case Reverb::lowCut:
                return "Drag up or down for the low cut: the tail keeps nothing below it.";
            case Reverb::highCut:
                return "Drag up or down for the high cut: the tail keeps nothing above it.";
            default:
                return about;
        }
    }
} // namespace

class ReverbEditor::Graph : public juce::Component,
                            public juce::TooltipClient,
                            private DisplayTicker::Display
{
public:
    explicit Graph (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          hits (historyTicks, 0.0f)
    {
        setTitle ("Reverb decay");
        setDescription (about);

        parameters = getAllParameters (device, Reverb::info);
        values = getDefaultValues (Reverb::info);

        readValues();

        drag.onCancelled = [this]
        {
            readValues();
            repaint();
        };

        drag.describeElsewhere (about);
        drag.makeHandles = [this] { return makeHandles(); };

        // Its shapes worked out again since (a paint may find the sample rate changed): its handles where they have them now.
        drag.handlesMoved = [this] { return shapesWorkedOut != placedShapes; };
    }

    ~Graph() override
    {
        if (auto* scope = device.getScope())
            scope->setListening (false);
    }

    // The values as they play, and the tail's shape worked out from them again only when they change (known bug 130): not at
    // each repaint, which hits drifting in make 30 times a second.
    void readValues()
    {
        ui::readValues (parameters, values);

        // The tail's shape worked out again for new values (or a new sample rate): its handles where the shape has them now.
        const auto worked = shapesWorkedOut;
        getDecays();

        if (shapesWorkedOut != worked)
            drag.handlesChanged();
    }

    int getShapesWorkedOut() const noexcept { return shapesWorkedOut; }

    double getSampleRate() const
    {
        auto* scope = device.getScope();
        return scope != nullptr ? scope->getSampleRate() : 48000.0;
    }

    double getPredelaySeconds() const { return values[Reverb::predelay] * 0.001; }

    // The decays the map draws, each worked out once for the values and the sample rate: a paint, and every handle a press
    // or a pointer asks for, take them from here.
    struct Decays
    {
        std::vector<float> values; // what they were worked out for
        double sampleRate = 0.0;
        std::array<double, rows> byRow {};
        double slowest = 0.0, bass = 0.0, damping = 0.0, middle = 0.0;
    };

    const Decays& getDecays() const
    {
        const auto rate = getSampleRate();
        if (values != decays.values || ! juce::exactlyEqual (rate, decays.sampleRate))
        {
            decays.values = values;
            decays.sampleRate = rate;
            ++shapesWorkedOut;
            decays.slowest = 0.0;

            for (int row = 0; row < rows; ++row)
            {
                decays.byRow[(size_t) row] = Reverb::getDecayAt (values, getPitch ((float) row + 0.5f), rate, lineUpdates);
                decays.slowest = std::max (decays.slowest, decays.byRow[(size_t) row]);
            }

            decays.bass = Reverb::getDecayAt (values, getBassPitch(), rate, lineUpdates);
            decays.damping = Reverb::getDecayAt (values, (double) values[Reverb::damping], rate, lineUpdates);
            decays.middle = Reverb::getDecayAt (values, 500.0, rate, lineUpdates);
        }

        return decays;
    }

    // The work its decays have taken, in the reverb's lines' energies worked out (Reverb::getDecayAt()).
    std::int64_t getDecayLineUpdates() const noexcept { return lineUpdates; }

    double getShownSeconds() const { return (getPredelaySeconds() + getDecays().slowest) * 1.15; }

    juce::Rectangle<float> getMapArea() const
    {
        return getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom ((float) TextSize::small + 2.0f);
    }

    float xFor (double seconds) const
    {
        const auto area = getMapArea();
        return area.getX() + (float) (seconds / getShownSeconds()) * area.getWidth();
    }

    double secondsAt (float x) const
    {
        const auto area = getMapArea();
        return (double) ((x - area.getX()) / std::max (1.0f, area.getWidth())) * getShownSeconds();
    }

    // Pitches up the map, on a log scale.
    float yFor (double pitch) const
    {
        const auto area = getMapArea();
        return area.getBottom() - (float) (std::log (pitch / lowestPitch) / std::log (highestPitch / lowestPitch)) * area.getHeight();
    }

    double pitchAt (float y) const
    {
        const auto area = getMapArea();
        return lowestPitch * std::pow (highestPitch / lowestPitch, (double) ((area.getBottom() - y) / std::max (1.0f, area.getHeight())));
    }

    double getPitch (float row) const { return lowestPitch * std::pow (highestPitch / lowestPitch, (double) row / rows); }

    // Where the decay's handle sits up the map: in the bass, above the low cut.
    double getBassPitch() const { return std::max (lowestPitch, (double) values[Reverb::lowCut]) * 1.5; }

    juce::Point<float> getDecayHandle() const
    {
        const auto bass = getBassPitch();
        return { xFor (getPredelaySeconds() + getDecays().bass), yFor (bass) };
    }

    juce::Point<float> getPredelayHandle() const { return { xFor (getPredelaySeconds()), getMapArea().getCentreY() }; }

    juce::Point<float> getDampingHandle() const
    {
        const auto damping = (double) values[Reverb::damping];
        return { xFor (getPredelaySeconds() + getDecays().damping), yFor (damping) };
    }

    float getLowCutY() const { return yFor (std::max (lowestPitch, (double) values[Reverb::lowCut])); }
    float getHighCutY() const { return yFor (std::min (highestPitch, (double) values[Reverb::highCut])); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto area = getMapArea();
        graph::paintBackground (g, p, getLocalBounds().toFloat());

        // Each band of pitch, lit from the pre-delay to where it has faded, fading as it goes.
        const auto start = xFor (getPredelaySeconds());
        const auto rowHeight = area.getHeight() / rows;

        const auto& decayed = getDecays();

        for (int row = 0; row < rows; ++row)
        {
            const auto pitch = getPitch ((float) row + 0.5f);

            if (pitch < values[Reverb::lowCut] || pitch > values[Reverb::highCut])
                continue;

            const auto end = xFor (getPredelaySeconds() + decayed.byRow[(size_t) row]);
            const auto band = juce::Rectangle<float>::leftTopRightBottom (start, area.getBottom() - (float) (row + 1) * rowHeight, end,
                                                                          area.getBottom() - (float) row * rowHeight);
            g.setGradientFill (
                juce::ColourGradient (tint.withAlpha (0.55f), band.getX(), 0.0f, tint.withAlpha (0.05f), band.getRight(), 0.0f, false));
            g.fillRect (band.reduced (0.0f, 0.5f));
        }

        // What played, drifting in after the pre-delay and fading: each peak across the time it covers, since the one before,
        // at its age when it was taken.
        const auto newest = hits.getTime (hits.size() - 1);

        for (int i = 0; i < hits.size(); ++i)
        {
            const auto taken = hits.getTime (i);

            if (taken <= 0.0)
                continue;

            const auto age = (newest - taken) / 1000.0;
            const auto before = i > 0 && hits.getTime (i - 1) > 0.0 ? hits.getTime (i - 1) : taken;
            const auto level = hits.get (i);
            const auto decay = decayed.middle;

            if (level < 0.02f || age > decay)
                continue;

            const auto x = xFor (getPredelaySeconds() + age);
            const auto end = xFor (getPredelaySeconds() + (newest - before) / 1000.0);
            const auto fade = (float) std::pow (10.0, -3.0 * age / decay);
            g.setColour (p.text.withAlpha (std::min (0.6f, level * fade)));
            g.fillRect (juce::Rectangle<float> (x, area.getY(), std::max (2.0f, end - x), area.getHeight()));
        }

        // The edges that drag: the decay's end, the pre-delay's gap, the damping's corner, the low cut's floor and the high
        // cut's ceiling; the one a press takes, under the pointer or dragged, lit.
        const auto lit = drag.getLit().value_or (-1);
        const auto paintLine = [&] (int handle, bool across, float at)
        {
            const auto place = (float) juce::roundToInt (at), thickness = handle == lit ? GraphTint::litWidth : 1.0f;
            g.setColour (handle == lit ? p.text : p.text.withAlpha (GraphTint::marker));
            g.fillRect (across ? juce::Rectangle<float> (area.getX(), place, area.getWidth(), thickness)
                               : juce::Rectangle<float> (place, area.getY(), thickness, area.getHeight()));
        };

        paintLine (Reverb::predelay, false, start);
        paintLine (Reverb::lowCut, true, getLowCutY());
        paintLine (Reverb::highCut, true, getHighCutY());

        for (const auto handle : { (int) Reverb::decay, (int) Reverb::damping })
        {
            const auto at = handle == Reverb::decay ? getDecayHandle() : getDampingHandle();
            g.setColour (tint);
            g.fillEllipse (juce::Rectangle<float> (2.0f * GraphTint::levelDotRadius, 2.0f * GraphTint::levelDotRadius).withCentre (at));

            if (handle == lit)
                paintLitRing (g, p, at, GraphTint::levelDotRadius);
        }

        // Its time scale, and what it says.
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        const auto seconds = getShownSeconds();
        const auto step = seconds > 8.0 ? 2.0 : seconds > 3.0 ? 1.0 : 0.5;

        for (auto t = step; t < seconds; t += step)
            g.drawText (juce::String (t, step < 1.0 ? 1 : 0) + " s",
                        juce::Rectangle<float> (xFor (t) - 20.0f, area.getBottom(), 40.0f, TextSize::small + 2.0f),
                        juce::Justification::centred, false);

        graph::paintReadouts (g, p, area, getModeText(),
                              juce::String (values[Reverb::decay], 1) + " s  Pre-delay "
                                  + juce::String (juce::roundToInt (values[Reverb::predelay])) + " ms");
    }

    // The mode, and what a plate holds back: its diffusion where the decay is shorter than its filters would ring, and its
    // size where the decay is shorter than a plate so large fades in (Reverb::getPlateSetting()).
    juce::String getModeText() const
    {
        const auto& modes = Reverb::info.parameters[Reverb::mode].choices;
        const auto kind = Reverb::getMode (values);
        const auto isPlate = kind == Reverb::plate;
        const auto name = modes[(size_t) kind];
        juce::String text (name.data(), name.size());

        if (isPlate)
        {
            const auto setting = Reverb::getPlateSetting (values);
            const auto size = Reverb::getPlateSize (setting.scale);

            if (setting.diffusion < (double) values[Reverb::diffusion] - 0.005)
                text << "  Diffusion " << juce::roundToInt (setting.diffusion * 100.0) << "%";

            if (size < (double) values[Reverb::size] - 0.005)
                text << "  Size " << juce::roundToInt (size * 100.0) << "%";
        }

        return text;
    }

    // The handles a press takes, by their parameters: within reach of the decay's end, the damping's corner (the graphs' grab
    // distance), the pre-delay's gap, the low cut's floor and the high cut's ceiling (half of it, as every graph's lines), the first
    // of them; anywhere else in the tail, its length. The pointer says which way each moves, and the hint bar what it does; a
    // value typed opens on the handle it sets (in the tail, at the pointer).
    std::vector<graph::Handle> makeHandles()
    {
        using Shape = graph::Handle::Shape;
        constexpr auto sideways = juce::MouseCursor::LeftRightResizeCursor, upAndDown = juce::MouseCursor::UpDownResizeCursor;
        const auto handleOf = [this] (int parameter, Shape shape, juce::Point<float> at, int rank, auto shownCursor)
        {
            return graph::Handle { .id = parameter,
                                   .parameters = { &parameters[(size_t) parameter] },
                                   .shape = shape,
                                   .at = at,
                                   .reach = shape == Shape::point ? GraphTint::grabDistance : GraphTint::grabDistance * 0.5f,
                                   .rank = rank,
                                   .fieldAtPointer = shape == Shape::area,
                                   .cursor = shownCursor,
                                   .about = [parameter] { return describe (parameter); } };
        };

        const auto predelayX = getPredelayHandle().x; // the shapes worked out for the values and the sample rate now
        placedShapes = shapesWorkedOut;
        auto tail = handleOf (Reverb::decay, Shape::area, {}, 0, sideways);
        tail.across = { graph::justAfter (predelayX), std::numeric_limits<float>::max() };
        return { handleOf (Reverb::decay, Shape::point, getDecayHandle(), 5, sideways),
                 handleOf (Reverb::damping, Shape::point, getDampingHandle(), 4, upAndDown),
                 handleOf (Reverb::predelay, Shape::verticalLine, { predelayX, 0.0f }, 3, sideways),
                 handleOf (Reverb::lowCut, Shape::horizontalLine, { 0.0f, getLowCutY() }, 2, upAndDown),
                 handleOf (Reverb::highCut, Shape::horizontalLine, { 0.0f, getHighCutY() }, 1, upAndDown),
                 tail };
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    // A press takes the handle and changes nothing; the drag moves it from its value set by hand as far as the pointer goes
    // (graph::HandleDrag), so that a press near a line doesn't move it.
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
        {
            dragStartSeconds = getShownSeconds(); // the scale stays as it was while dragging
            drag.take (*handle);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto dragged = drag.getDragged().value_or (-1);

        if (dragged < 0 || ! drag.isTaken())
            return;

        // The decay and the pre-delay sideways, by the time the pointer moved across at the scale the drag began with; the
        // pitches up and down.
        const auto secondsMoved = (double) (drag.getMoved (e).x / std::max (1.0f, getMapArea().getWidth())) * dragStartSeconds;

        if (dragged == Reverb::decay)
            drag.set (0, (float) std::max (0.0, drag.getStart (0) + secondsMoved));
        else if (dragged == Reverb::predelay)
            drag.set (0, (float) (drag.getStart (0) + secondsMoved * 1000.0));
        else
            drag.moveAlong (
                0, drag.getMoved (e).y, [this] (float pitch) { return yFor (pitch); }, [this] (float y) { return (float) pitchAt (y); });

        readValues();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

private:
    DeviceHandle device;
    std::vector<ParameterHandle> parameters; // every parameter, in the reverb's order, for the map
    graph::HandleDrag drag { *this };        // after the handles it moves
    std::vector<float> values;
    mutable int shapesWorkedOut = 0; // the times the decays were worked out again
    int placedShapes = -1;           // and how many times as its handles were made
    graph::LevelHistory hits;        // what came in, a peak a tick, as a gain
    double dragStartSeconds = 1.0;
    mutable Decays decays;
    mutable std::int64_t lineUpdates = 0;
    DrawnNumbers drawn;

    void tick() override
    {
        readValues();

        if (auto* scope = device.getScope())
        {
            scope->setListening (true);
            hits.push (juce::Decibels::decibelsToGain (scope->getInputPeak().take(), devices::DeviceScope::silentDecibels),
                       juce::Time::getMillisecondCounterHiRes());
        }

        auto numbers = values;
        numbers.push_back ((float) getSampleRate());
        hits.appendTo (numbers);

        if (drawn.changed (std::move (numbers)))
            repaint();
    }

    // Its editor shown again: what came in while nobody looked doesn't drift in.
    void shownAgain() override
    {
        if (auto* scope = device.getScope())
            scope->drain();

        hits.clear (0.0f);
    }

public:
    // The loudest of what came in that it shows drifting in, as a gain (0 for none).
    float getLoudestHit() const
    {
        auto loudest = 0.0f;

        for (int i = 0; i < hits.size(); ++i)
            if (hits.getTime (i) > 0.0)
                loudest = std::max (loudest, hits.get (i));

        return loudest;
    }
};

//==============================================================================
ReverbEditor::ReverbEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    auto& shown = keep (std::make_unique<Graph> (device));
    graph = &shown;

    const auto space = makeControlsPart ("Space", { Reverb::decay, Reverb::size }, 2, ParameterControls::Size::large);
    const auto shape = makeControlsPart ("Shape", { Reverb::mode, Reverb::diffusion, Reverb::predelay }, 3);
    const auto tone = makeControlsPart ("Tone",
                                        { { Reverb::lowCut, "Low Cut" },
                                          { Reverb::highCut, "High Cut" },
                                          { Reverb::damping, "Damping" },
                                          { Reverb::width, "Width" },
                                          { Reverb::highCutSlope, "Slope" } },
                                        3);
    const DeviceLayout::Part decayPart { .title = "Decay",
                                         .content = &shown,
                                         .width = 300,
                                         .height = 196,
                                         .minimumHeight = 110,
                                         .grows = true,
                                         .minimumWidth = GraphTint::minimumWidth };
    setParts ({ { decayPart }, { space, shape }, { tone } });
}

ReverbEditor::~ReverbEditor() = default;

juce::Component& ReverbEditor::getGraph() const noexcept
{
    return *graph;
}

double ReverbEditor::getShownSeconds() const
{
    return graph->getShownSeconds();
}

juce::Point<float> ReverbEditor::getDecayHandle() const
{
    return graph->getDecayHandle();
}

juce::Point<float> ReverbEditor::getPredelayHandle() const
{
    return graph->getPredelayHandle();
}

juce::Point<float> ReverbEditor::getDampingHandle() const
{
    return graph->getDampingHandle();
}

juce::String ReverbEditor::getModeText() const
{
    return graph->getModeText();
}

int ReverbEditor::getShapesWorkedOut() const noexcept
{
    return graph->getShapesWorkedOut();
}

float ReverbEditor::getLoudestHit() const
{
    return graph->getLoudestHit();
}

std::int64_t ReverbEditor::getDecayLineUpdates() const
{
    return graph->getDecayLineUpdates();
}

void ReverbEditor::refresh()
{
    graph->readValues();
    graph->repaint();
}
} // namespace phazite::ui
