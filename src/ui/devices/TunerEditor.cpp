// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TunerEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "devices/core/DeviceScope.h"
#include "devices/tuner/PitchDetector.h"
#include "devices/tuner/Tuner.h"
#include "ui/components/DisplayTicker.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <cmath>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Tuner;

    constexpr int pulled = 4096;        // pairs taken from the scope at a time
    constexpr int forgetAfterTicks = 3; // refreshes without a sample (the device off, or asleep) before the dial shows nothing
    constexpr double glide = 0.45;      // of the way to the cents measured that the marker goes at each refresh
    constexpr double landing = 0.25;    // in cents: so near what is measured that the marker stays, and nothing repaints
    constexpr double scaleCents = 50.0; // the scale's each way
    constexpr double tickCents = 10.0;  // between its ticks
    constexpr float noteShare = 0.85f;  // of the note's area that its name's height takes, up to the largest it is drawn
    constexpr float largestNote = 3.0f; // times the headings' size
    constexpr float arrowShare = 0.35f; // of the note's area's height: an arrow's
    constexpr float tickShare = 0.35f;  // of the scale's height: a tick's, the middle's twice as long

    juce::String getNoteName (int note)
    {
        return juce::MidiMessage::getMidiNoteName (note, true, false, 4); // with sharps, as the piano roll names its keys
    }

    juce::String getOctave (int note)
    {
        return juce::String (note / 12 - 1); // middle C, 60, is C4, as the piano roll's keys say
    }

    juce::String formatHertz (double hertz)
    {
        return units::hertz (juce::String (hertz, hertz < 100.0 ? 2 : (hertz < 1000.0 ? 1 : 0)));
    }

    juce::String formatCents (double cents)
    {
        const auto whole = (int) std::lround (cents);
        return units::cents ((whole > 0 ? "+" : "") + juce::String (whole));
    }
} // namespace

class TunerEditor::Dial : public juce::Component,
                          private DisplayTicker::Display
{
public:
    explicit Dial (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          reference (getParameterOf (device, Tuner::reference)),
          lefts ((size_t) pulled),
          rights ((size_t) pulled)
    {
        setTitle (words::tunerEditor::titles::tuner);
        setDescription (words::tunerEditor::descriptions::thePitchOfWhat);
    }

    ~Dial() override
    {
        if (auto* scope = device.getScope())
            scope->setListening (false);
    }

    const TunerEditor::Shown& getShown() const noexcept { return shown; }

    juce::String getValueText() const
    {
        if (! shown.hasPitch)
            return words::tunerEditor::texts::noPitch;

        const auto cents = (int) std::lround (shown.cents);
        const auto name = getNoteName (shown.note) + getOctave (shown.note);

        if (std::abs (shown.cents) <= TunerEditor::inTuneCents)
            return words::tunerEditor::pitch::inTune (name);

        return cents < 0 ? words::tunerEditor::pitch::flat (std::abs (cents), name)
                         : words::tunerEditor::pitch::sharp (std::abs (cents), name);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        auto area = getLocalBounds().toFloat();
        graph::paintBackground (g, p, area);
        area = area.reduced ((float) Space::s);

        // From the bottom: the numbers, then the scale; the note takes what is left.
        const auto numbers = area.removeFromBottom (TextSize::body + (float) Space::xs);
        area.removeFromBottom ((float) Space::xs);
        const auto scaleArea = area.removeFromBottom ((float) controlHeight);
        area.removeFromBottom ((float) Space::xs);
        paintNote (g, p, area);
        paintScale (g, p, tint, scaleArea);

        if (shown.hasPitch)
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::body));
            g.drawText (formatHertz (getMarkerHertz()), numbers, juce::Justification::centredLeft, false);
            g.drawText (formatCents (shown.markerCents), numbers, juce::Justification::centredRight, false);
        }
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        // Screen readers read the note and the cents as a value that can't be changed.
        class Value final : public juce::AccessibilityTextValueInterface
        {
        public:
            explicit Value (const Dial& d)
                : dial (d)
            {
            }

            bool isReadOnly() const override { return true; }
            juce::String getCurrentValueAsString() const override { return dial.getValueText(); }
            void setValueAsString (const juce::String&) override {}

        private:
            const Dial& dial;
        };

        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::progressBar, juce::AccessibilityActions(),
                                                             juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
    }

private:
    DeviceHandle device;
    ParameterHandle reference;
    devices::PitchDetector detector;
    std::vector<float> lefts, rights;
    devices::PitchDetector::Reading reading;
    TunerEditor::Shown shown;
    int ticksWithout = 0;
    DrawnNumbers drawn;
    juce::String spoken;

    // Shown again: the pitch of what comes now, not of what played while nobody looked.
    void shownAgain() override
    {
        if (auto* scope = device.getScope())
            scope->drain();

        detector.clear();
        reading = {};
        shown = {};
    }

    void tick() override
    {
        auto heard = false;

        if (auto* scope = device.getScope())
        {
            scope->setListening (true);
            detector.setSampleRate (scope->getSampleRate());

            if (auto* tap = scope->getInput())
            {
                for (int n; (n = tap->pull (lefts.data(), rights.data(), pulled)) > 0;)
                {
                    detector.add (lefts.data(), rights.data(), n);
                    heard = true;
                }
            }
        }

        // A frame analyzed at each refresh that brought sound; none for a while (the device off, or asleep on silence), and
        // what it heard last is forgotten.
        if (heard)
        {
            ticksWithout = 0;
            reading = detector.analyze();
        }
        else if (++ticksWithout >= forgetAfterTicks)
        {
            detector.clear();
            reading = {};
        }

        show();
        const auto markerShown = std::round (shown.markerCents * 10.0) / 10.0;
        const auto frequencyShown = formatHertz (getMarkerHertz()).getDoubleValue();

        if (drawn.changed ({ shown.hasPitch ? 1.0f : 0.0f, (float) shown.note, (float) markerShown, (float) std::lround (shown.markerCents),
                             (float) frequencyShown, shown.inTune ? 1.0f : 0.0f }))
            repaint();

        if (const auto text = getValueText(); text != spoken)
        {
            spoken = text;

            if (auto* handler = getAccessibilityHandler())
                handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
        }
    }

    // The frequency where the marker is: what the numbers show, gliding with it.
    double getMarkerHertz() const
    {
        return reference.getValue() * std::exp2 ((double) (shown.note - 69) / 12.0 + shown.markerCents / 1200.0);
    }

    // The note and how far off it is, against the Reference; the marker gliding there within a note (staying put within a
    // quarter of a cent: a steady tone's readings differ by hundredths of a cent, which would only make it shiver), and at a
    // new note starting where it is in it.
    void show()
    {
        if (! reading.hasPitch)
        {
            shown = {};
            return;
        }

        const auto note = Tuner::findNote (reading.frequency, reference.getValue());

        if (! shown.hasPitch || note.number != shown.note)
            shown.markerCents = note.cents;
        else if (std::abs (note.cents - shown.markerCents) > landing)
            shown.markerCents += glide * (note.cents - shown.markerCents);

        shown.hasPitch = true;
        shown.note = note.number;
        shown.cents = note.cents;
        shown.frequency = reading.frequency;
        shown.inTune = std::abs (note.cents) <= TunerEditor::inTuneCents;
    }

    void paintNote (juce::Graphics& g, const Palette& p, juce::Rectangle<float> area)
    {
        // A flat arrow at the left, pointing up the scale, and a sharp one at the right, pointing down it: lit while the note is
        // under or over by more than in tune.
        const auto arrowSize = area.getHeight() * arrowShare;
        const auto flatLit = shown.hasPitch && ! shown.inTune && shown.cents < 0.0;
        const auto sharpLit = shown.hasPitch && ! shown.inTune && shown.cents > 0.0;

        for (const auto flat : { true, false })
        {
            const auto box = (flat ? area.withWidth (arrowSize) : area.withLeft (area.getRight() - arrowSize))
                                 .withSizeKeepingCentre (arrowSize, arrowSize);
            juce::Path arrow;
            arrow.addTriangle (flat ? box.getTopLeft() : box.getTopRight(), flat ? box.getBottomLeft() : box.getBottomRight(),
                               { flat ? box.getRight() : box.getX(), box.getCentreY() });
            g.setColour ((flat ? flatLit : sharpLit) ? p.warning : p.text.withAlpha (GraphTint::unlit));
            g.fillPath (arrow);
        }

        // The note's name, large, with its octave after it, smaller; a dash with no pitch.
        const auto height = std::min (area.getHeight() * noteShare, TextSize::heading * largestNote);
        const juce::Font noteFont { juce::FontOptions (height, juce::Font::bold) };
        const juce::Font octaveFont { juce::FontOptions (TextSize::title) };
        g.setColour (shown.inTune ? p.playing : p.text);

        if (! shown.hasPitch)
        {
            g.setColour (p.textMuted);
            g.setFont (noteFont);
            g.drawText (words::tunerEditor::pitch::none, area, juce::Justification::centred, false);
            return;
        }

        const auto name = getNoteName (shown.note), octave = getOctave (shown.note);
        const auto nameWidth = juce::GlyphArrangement::getStringWidth (noteFont, name);
        const auto octaveWidth = juce::GlyphArrangement::getStringWidth (octaveFont, octave);
        const auto left = area.getCentreX() - 0.5f * (nameWidth + octaveWidth);
        g.setFont (noteFont);
        g.drawText (name, juce::Rectangle<float> (left, area.getY(), nameWidth + 1.0f, area.getHeight()), juce::Justification::centred,
                    false);
        g.setFont (octaveFont);
        g.drawText (octave, juce::Rectangle<float> (left + nameWidth, area.getCentreY(), octaveWidth + 1.0f, 0.5f * height),
                    juce::Justification::topLeft, false);
    }

    void paintScale (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Rectangle<float> area)
    {
        const auto xFor = [&area] (double cents)
        { return area.getX() + (float) ((cents + scaleCents) / (2.0 * scaleCents)) * area.getWidth(); };

        // Where the note is in tune, shaded; the ticks every 10 cents, the middle's longest.
        g.setColour (p.playing.withAlpha (GraphTint::spectrumFill));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (-TunerEditor::inTuneCents), area.getY(),
                                                                xFor (TunerEditor::inTuneCents), area.getBottom()));

        for (auto cents = -scaleCents; cents <= scaleCents; cents += tickCents)
        {
            const auto middle = std::abs (cents) < 0.5 * tickCents;
            const auto length = area.getHeight() * tickShare * (middle ? 2.0f : 1.0f);
            g.setColour (p.text.withAlpha (middle ? GraphTint::marker : GraphTint::zeroLine));
            g.fillRect (juce::Rectangle<float> (GraphTint::guideWidth, length)
                            .withCentre ({ std::round (xFor (cents)) + 0.5f * GraphTint::guideWidth, area.getCentreY() }));
        }

        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        const auto scaleEnd = juce::String (juce::roundToInt (scaleCents));
        g.drawText ("-" + scaleEnd, area, juce::Justification::bottomLeft, false);
        g.drawText ("+" + scaleEnd, area, juce::Justification::bottomRight, false);

        if (! shown.hasPitch)
            return;

        g.setColour (shown.inTune ? p.playing : tint);
        g.fillRoundedRectangle (
            juce::Rectangle<float> (GraphTint::needleWidth, area.getHeight()).withCentre ({ xFor (shown.markerCents), area.getCentreY() }),
            GraphTint::markCorner);
    }
};

//==============================================================================
TunerEditor::TunerEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    auto& shownDial = keep (std::make_unique<Dial> (device));
    dial = &shownDial;

    const DeviceLayout::Part dialPart { .title = words::tunerEditor::texts::pitch,
                                        .content = &shownDial,
                                        .width = 300,
                                        .height = 196,
                                        .minimumHeight = 150,
                                        .grows = true,
                                        .minimumWidth = GraphTint::minimumWidth };
    const auto tuning = makeControlsPart (
        words::tunerEditor::texts::tuning,
        { { Tuner::reference, words::tunerEditor::texts::reference }, { Tuner::mute, words::tunerEditor::texts::mute } }, 1);
    setParts ({ { dialPart }, { tuning } });
}

TunerEditor::~TunerEditor() = default;

juce::Component& TunerEditor::getDial() const noexcept
{
    return *dial;
}

TunerEditor::Shown TunerEditor::getShown() const
{
    return dial->getShown();
}

juce::String TunerEditor::getValueText() const
{
    return dial->getValueText();
}

juce::String TunerEditor::getNoteText() const
{
    return getShown().hasPitch ? getNoteName (getShown().note) : juce::String();
}

juce::String TunerEditor::getOctaveText() const
{
    return getShown().hasPitch ? getOctave (getShown().note) : juce::String();
}
} // namespace phazite::ui
