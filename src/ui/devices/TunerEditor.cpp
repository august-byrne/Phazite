// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TunerEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "devices/core/DeviceScope.h"
#include "devices/tuner/PitchDetector.h"
#include "devices/tuner/Tuner.h"
#include "model/base/Utf8.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Tuner;

    constexpr int pulled = 4096;               // pairs taken from the scope at a time
    constexpr int forgetAfterTicks = 3;        // refreshes without a sample (the device off, or asleep) before the dial shows nothing
    constexpr double glide = 0.45;             // of the way to the cents measured that the marker goes at each refresh
    constexpr double landing = 0.25;           // in cents: so near what is measured that the marker stays, and nothing repaints
    constexpr double scaleCents = 50.0;        // the scale's each way
    constexpr double tickCents = 10.0;         // between its ticks
    constexpr float arrowShare = 0.35f;        // of the note's area's height: an arrow's
    constexpr float octaveShare = 1.0f / 3.0f; // of the note's size: its octave's, at most, in whole steps of the heading's
    constexpr float tickShare = 0.35f;         // of the scale's height: a tick's, the middle's twice as long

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
        if (auto* scope = findScope (device))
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

    // The sizes of the note's name and of its octave after it, as drawn now.
    float getNoteSize() const noexcept { return noteSize; }
    float getOctaveSize() const noexcept { return octaveSize; }

    // The note's name as large as its area allows, so that it reads from across the room: in whole steps of the heading's
    // size, as the text's sizes are steps, and never smaller than its own least (TunerTint::noteSize), its widest name and
    // octave between the arrows; its octave a third as large, in whole steps of the heading's too (the title's size at the
    // least).
    void resized() override
    {
        const auto area = getAreas().note;
        const auto arrowRoom = 2.0f * (area.getHeight() * arrowShare + (float) Space::s);
        const auto octaveFor = [] (float size)
        {
            const auto steps = std::floor (size * octaveShare / TextSize::heading);
            return size <= TunerTint::noteSize || steps < 1.0f ? TextSize::title : steps * TextSize::heading;
        };
        const auto widestAt = [&octaveFor] (float size)
        {
            const juce::Font noteFont { juce::FontOptions (size, juce::Font::bold) };
            const juce::Font octaveFont { juce::FontOptions (octaveFor (size)) };
            auto widest = 0.0f;

            for (int note = 60; note < 72; ++note)
                widest = std::max (widest, juce::GlyphArrangement::getStringWidth (noteFont, getNoteName (note))
                                               + juce::GlyphArrangement::getStringWidth (octaveFont, getOctave (note)));

            return widest;
        };

        noteSize = TunerTint::noteSize;

        for (auto size = std::floor (area.getHeight() / TextSize::heading) * TextSize::heading; size > TunerTint::noteSize;
             size -= TextSize::heading)
        {
            if (widestAt (size) + arrowRoom <= area.getWidth())
            {
                noteSize = size;
                break;
            }
        }

        octaveSize = octaveFor (noteSize);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());
        const auto [area, scaleArea, numbers] = getAreas();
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
    // Inside its edge, from the bottom: the numbers, then the scale; the note takes what is left.
    struct Areas
    {
        juce::Rectangle<float> note, scale, numbers;
    };

    Areas getAreas() const
    {
        auto area = getLocalBounds().toFloat().reduced ((float) Space::s);
        const auto numbers = area.removeFromBottom (TextSize::body + (float) Space::xs);
        area.removeFromBottom ((float) Space::xs);
        const auto scale = area.removeFromBottom ((float) controlHeight);
        area.removeFromBottom ((float) Space::xs);
        return { area, scale, numbers };
    }

    DeviceHandle device;
    ParameterHandle reference;
    devices::PitchDetector detector;
    std::vector<float> lefts, rights;
    devices::PitchDetector::Reading reading;
    TunerEditor::Shown shown;
    int ticksWithout = 0;
    DrawnNumbers drawn;
    juce::String spoken;
    float noteSize = TunerTint::noteSize, octaveSize = TextSize::title; // as resized() fits them

    // Shown again: the pitch of what comes now, not of what played while nobody looked.
    void shownAgain() override
    {
        if (auto* scope = findScope (device))
            scope->drain();

        detector.clear();
        reading = {};
        shown = {};
    }

    void tick() override
    {
        auto heard = false;

        if (auto* scope = findScope (device))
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
        const auto height = noteSize;
        const juce::Font noteFont { juce::FontOptions (height, juce::Font::bold) };
        const juce::Font octaveFont { juce::FontOptions (octaveSize) };
        g.setColour (shown.inTune ? p.playing : p.text);

        if (! shown.hasPitch)
        {
            g.setColour (p.textMuted);
            g.setFont (noteFont);
            g.drawText (units::noValue, area, juce::Justification::centred, false);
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
            getShapeCorner (*this, GraphTint::markCorner));
    }
};

//==============================================================================
// The Reference, in the header: its name, where the header has room for it beside the field, then its value as a field
// ("440.0 Hz"), which a value typed sets exactly (a frequency, or a note: "A4"), a drag up or down moves, the wheel and the
// arrow keys step and a right-click shows its menu (Type a Value..., Automate, Modulate); each change one undo step
// (ParameterAttachment). The DisplayTicker shows changes made elsewhere (an undo, automation).
class TunerEditor::ReferenceField : public juce::Component,
                                    private DisplayTicker::Display
{
    const devices::ParameterInfo* const info; // first, as the field and its name are made from it
    const juce::String shownName;             // drawn beside the field where there is room

public:
    explicit ReferenceField (const DeviceHandle& device)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          info (findParameterInfo (device, Tuner::reference)),
          shownName (getName (info)),
          field (shownName, info != nullptr ? info->minimum : 0.0, info != nullptr ? info->maximum : 1.0, step,
                 info != nullptr ? info->defaultValue : 0.0)
    {
        auto handle = getParameterOf (device, Tuner::reference);

        if (info != nullptr)
            field.setTooltip (describeParameter (*info, handle));

        attachment.setParameter (std::move (handle));
        attachment.showDeviceText();
        attachment.update();
        addAndMakeVisible (field);
        fieldWidth = getWidestValueWidth (field, juce::Font (juce::FontOptions (TextSize::body))) + 2 * Space::s;
        nameWidth = juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (TextSize::small), shownName)))
                    + Space::s;
    }

    NumberField field;

    // Its name beside the field; the field alone at its least.
    int getPreferredWidth() const { return nameWidth + fieldWidth; }
    int getLeastWidth() const { return fieldWidth; }

    void resized() override { field.setBounds (getLocalBounds().withTrimmedLeft (showsName() ? nameWidth : 0)); }

    void paint (juce::Graphics& g) override
    {
        if (! showsName())
            return;

        g.setColour (getPalette (*this).textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (shownName, getLocalBounds().withWidth (nameWidth), juce::Justification::centredLeft);
    }

private:
    static constexpr double step = 0.1; // in hertz, which a drag, the wheel and the keys move it by
    ParameterAttachment attachment { field };
    int fieldWidth = 0, nameWidth = 0;

    static juce::String getName (const devices::ParameterInfo* parameter)
    {
        return parameter != nullptr ? phazite::toString (parameter->name) : juce::String();
    }

    bool showsName() const { return getWidth() >= nameWidth + fieldWidth; }
    void tick() override { attachment.update(); }
};

//==============================================================================
TunerEditor::TunerEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    // The header: the Reference, as a field to type in, and Mute.
    auto& field = keep (std::make_unique<ReferenceField> (device));
    referenceField = &field;
    addControl (Tuner::reference, field.field);
    addToHeader (field, field.getPreferredWidth(), field.getLeastWidth());
    addHeaderSwitch (Tuner::mute);

    // Under it, the dial, the whole of the editor, untitled, as the note names what it shows.
    auto& shownDial = keep (std::make_unique<Dial> (device));
    dial = &shownDial;
    const DeviceLayout::Part dialPart { .title = {},
                                        .content = &shownDial,
                                        .width = 300,
                                        .height = 196,
                                        .minimumHeight = 150,
                                        .grows = true,
                                        .minimumWidth = GraphTint::minimumWidth,
                                        .titleSwitch = nullptr,
                                        .heightsAt = nullptr,
                                        .takesWidth = true };
    setParts ({ { dialPart } });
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

float TunerEditor::getNoteSize() const
{
    return dial->getNoteSize();
}

float TunerEditor::getOctaveSize() const
{
    return dial->getOctaveSize();
}

juce::Slider& TunerEditor::getReferenceField() const noexcept
{
    return referenceField->field;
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
