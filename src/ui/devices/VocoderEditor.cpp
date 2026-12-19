// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VocoderEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "SidechainMenus.h"
#include "devices/core/Values.h"
#include "devices/vocoder/Vocoder.h"
#include "model/base/Numbers.h"
#include "model/project/ProjectContext.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Vocoder;

    constexpr float quietest = -60.0f;  // the bottom of a column, in decibels
    constexpr float lightHeight = 4.0f; // each light in a column, and the gap above it
    constexpr float lightGap = 2.0f;
    constexpr float markHeight = 8.0f; // where a band listens, along the bottom
    constexpr float lightFall = 0.8f;  // of a column's height, kept per refresh, so that it falls smoothly
    constexpr int buzzNote = 48;       // C3 (middle C is C4, as the piano roll names it): the buzz at no pitch
    constexpr float consonantRadius = 5.0f;
    constexpr float carrierBarWidth = 64.0f; // how loud the carrier plays, under its name
    constexpr float carrierBarHeight = 3.0f;
    constexpr int trackPickerWidth = 112; // the carrier track's picker, beside the carrier's controls
} // namespace

class VocoderEditor::Bands : public juce::Component,
                             public juce::SettableTooltipClient,
                             private DisplayTicker::Display
{
public:
    explicit Bands (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          formant (getParameterOf (device, Vocoder::formant))
    {
        setTitle (words::vocoderEditor::titles::vocoderBands);
        setDescription (words::vocoderEditor::descriptions::theVoicesLevelIn);

        // The whole picture moves the carrier's bands: a left-and-right arrow over it, and the hint bar says so.
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        setTooltip (words::vocoderEditor::tooltips::dragSidewaysToMove);

        parameters = getAllParameters (device, Vocoder::info);
        values = getDefaultValues (Vocoder::info);

        readValues();

        drag.onCancelled = [this]
        {
            readValues();
            repaint();
        };

        // One handle, all of it: the Formant.
        drag.makeHandles = [this]
        {
            return std::vector<graph::Handle> { { .parameters = { &formant },
                                                  .shape = graph::Handle::Shape::area,
                                                  .fieldAtPointer = true,
                                                  .cursor = juce::MouseCursor::LeftRightResizeCursor } };
        };
    }

    float getShownLevel (int band) const { return shown[(size_t) band]; }
    float getShownConsonant() const { return consonant; }

    juce::String getCarrierText() const
    {
        switch (devices::choice<Vocoder::Carrier> (values, Vocoder::carrier, (int) Vocoder::Carrier::track + 1))
        {
            case Vocoder::Carrier::buzz:
                return words::vocoderEditor::carriers::buzz (
                    juce::MidiMessage::getMidiNoteName (buzzNote + juce::roundToInt (values[Vocoder::pitch]), true, true, 4));
            case Vocoder::Carrier::noise:
                return words::vocoderEditor::texts::noise;
            case Vocoder::Carrier::voice:
                return words::vocoderEditor::texts::voice;
            case Vocoder::Carrier::track:
                break;
        }

        const auto source = device.getSidechainSource();
        return source.track.isValid() ? juce::String (words::vocoderEditor::carriers::track (source.name))
                                      : juce::String (words::vocoderEditor::carriers::noTrack);
    }

    // Under the pointer, or dragged: the lines from the marks to the columns, which a drag leans, light up.
    bool isLit() const { return drag.getLit().has_value(); }

    bool needsTrack() const
    {
        return devices::choice<Vocoder::Carrier> (values, Vocoder::carrier) == Vocoder::Carrier::track
               && ! device.getSidechainSource().track.isValid();
    }

    graph::FrequencyAxis getFrequencies() const { return { getLocalBounds().toFloat().reduced (1.0f) }; }

    juce::Point<float> getColumnPosition (int band) const
    {
        const auto area = getColumnArea();
        return { getFrequencies().xFor (Vocoder::getCarrierBandFrequency (values, band, getSampleRate())), area.getBottom() };
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto frequencies = getFrequencies();
        graph::paintBackground (g, p, getLook (*this), area);
        graph::paintFrequencyGrid (g, p, frequencies, true);

        const auto count = Vocoder::getNumBands (values);
        const auto columns = getColumnArea();
        const auto spacing = columns.getWidth() / (float) std::max (1, count);
        const auto columnWidth = juce::jlimit (3.0f, 12.0f, spacing * 0.6f);
        const auto numLights = std::max (1, (int) (columns.getHeight() / (lightHeight + lightGap)));
        for (int band = 0; band < count; ++band)
        {
            const auto x = getColumnPosition (band).x;
            const auto listensAt = frequencies.xFor (Vocoder::getBandFrequency (values, band));

            // Where it listens, and the lean from there to where it plays: lit while a drag would lean it.
            g.setColour (isLit() ? p.text : p.textMuted.withAlpha (GraphTint::marker));
            g.drawLine (listensAt, area.getBottom() - 1.0f, x, columns.getBottom() + 1.0f, isLit() ? 1.5f : 1.0f);

            // Its column: every light, faint; those the voice reaches, lit.
            const auto decibels = juce::Decibels::gainToDecibels (shown[(size_t) band], quietest);
            const auto lit =
                roundToNearestInt ((decibels - quietest) / -quietest * (float) numLights); // a plug-in's sound may be no number

            for (int light = 0; light < numLights; ++light)
            {
                const auto y = columns.getBottom() - (float) (light + 1) * (lightHeight + lightGap) + lightGap;
                g.setColour (light < lit ? tint : tint.withAlpha (GraphTint::grid * 1.2f));
                g.fillRect (juce::Rectangle<float> (x - columnWidth * 0.5f, y, columnWidth, lightHeight));
            }
        }

        // What it says, and the carrier, in the warning colour when it needs a track; the consonant light.
        namespace readouts = words::vocoderEditor::readouts;
        const auto low = graph::formatFrequency (values[Vocoder::lowFrequency]);
        const auto high = graph::formatFrequency (values[Vocoder::highFrequency]);
        const auto readout =
            std::abs (values[Vocoder::formant]) > 0.05f
                ? juce::String (readouts::bandsAndFormant (count, low, high,
                                                           units::semitones (juce::String (values[Vocoder::formant] > 0.0f ? "+" : "")
                                                                             + juce::String (values[Vocoder::formant], 1))))
                : juce::String (readouts::bands (count, low, high));
        graph::paintReadout (g, p, area, readout, juce::Justification::topLeft);

        if (needsTrack())
        {
            g.setColour (p.warning);
            g.setFont (juce::FontOptions (TextSize::small));
            g.drawText (getCarrierText(), area.reduced ((float) Space::xs), juce::Justification::topRight, true);
        }
        else
        {
            graph::paintReadout (g, p, area, getCarrierText(), juce::Justification::topRight);
        }

        // How loud the carrier plays, under its name: nothing while it is silent.
        const auto bar =
            juce::Rectangle<float> (area.getRight() - (float) Space::xs - carrierBarWidth,
                                    area.getY() + (float) Space::xs + TextSize::small + 1.0f, carrierBarWidth, carrierBarHeight);
        const auto carrierDecibels = juce::Decibels::gainToDecibels (carrierLevel, quietest);
        g.setColour (tint.withAlpha (GraphTint::grid * 1.2f));
        g.fillRect (bar);
        g.setColour (tint);
        g.fillRect (bar.withWidth (bar.getWidth() * (carrierDecibels - quietest) / -quietest));

        const auto light = juce::Rectangle<float> (2.0f * consonantRadius, 2.0f * consonantRadius)
                               .withCentre ({ area.getRight() - (float) Space::s - consonantRadius,
                                              area.getY() + (float) Space::xs + TextSize::small + (float) Space::s + 4.0f });
        g.setColour (tint.withAlpha (GraphTint::grid + (1.0f - GraphTint::grid) * consonant));
        g.fillEllipse (light);
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (words::vocoderEditor::texts::consonant,
                    light.withRightX (light.getX() - (float) Space::xs).withLeft (area.getX()).expanded (0.0f, 4.0f),
                    juce::Justification::centredRight, true);
    }

    // A drag sideways moves the carrier's bands by as far as the pointer goes, in semitones, as one undo step.
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto* handle = drag.findAt (e.position);

        if (handle == nullptr || e.mods.isPopupMenu())
            return;

        drag.take (*handle); // from its value set by hand (graph::HandleDrag)
        startHertz = getFrequencies().frequencyAt (e.position.x);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto semitones = 12.0 * std::log2 (getFrequencies().frequencyAt (e.mouseDownPosition.x + drag.getMoved (e).x) / startHertz);
        drag.set (0, drag.getStart (0) + (float) semitones);
        readValues();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

private:
    DeviceHandle device;
    ParameterHandle formant;
    std::vector<ParameterHandle> parameters; // every parameter, in the vocoder's order
    std::vector<float> values;
    std::array<float, Vocoder::maxBands> shown {};
    float consonant = 0.0f, carrierLevel = 0.0f;
    DrawnNumbers drawn;
    graph::HandleDrag drag { *this }; // after the handle it moves
    double startHertz = 1000.0;

    juce::Rectangle<float> getColumnArea() const
    {
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        area.removeFromTop (TextSize::small + 2.0f * (float) Space::xs + 2.0f * consonantRadius + (float) Space::s + 4.0f);
        area.removeFromBottom (markHeight);
        return area;
    }

    double getSampleRate() const
    {
        auto* scope = device.getScope();
        return scope != nullptr ? scope->getSampleRate() : 48000.0;
    }

    void readValues() { ui::readValues (parameters, values); }

    void tick() override
    {
        readValues();

        if (auto* vocoder = device.getProcessor<Vocoder>())
        {
            // Each column rises at once and falls smoothly, until it is out.
            const auto fall = [] (float now, float before)
            {
                const auto level = std::max (now, before * lightFall);
                return level < 1.0e-4f ? 0.0f : level;
            };

            for (int band = 0; band < Vocoder::maxBands; ++band)
                shown[(size_t) band] = fall (vocoder->getBandLevel (band).get(), shown[(size_t) band]);

            consonant = fall (vocoder->getConsonant().get(), consonant);
            carrierLevel = fall (vocoder->getCarrierLevel().get(), carrierLevel);
        }

        auto numbers = values;
        numbers.insert (numbers.end(), shown.begin(), shown.end());
        numbers.insert (numbers.end(), { consonant, carrierLevel, (float) getSampleRate(), (float) getCarrierText().hashCode(),
                                         needsTrack() ? 1.0f : 0.0f });

        if (drawn.changed (std::move (numbers)))
            repaint();
    }
};

//==============================================================================
//==============================================================================
// The carrier's controls and, given the project, beside them the track that carries (the vocoder's sidechain): its picker,
// level with the carrier's list, its name under it as the knobs' names are. Picking a track makes Track the carrier, in the
// same undo step (model/mixer/MixerModel.h: setSidechainSource()). The picker shows the track again as the song changes (an
// undo, a track renamed).
class VocoderEditor::CarrierPart : public juce::Component,
                                   private DisplayTicker::Display
{
public:
    CarrierPart (ParameterControls& c, const DeviceHandle& d, ProjectContext* projectContext, DeviceID id)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          controls (c),
          picker (projectContext != nullptr ? std::make_unique<SidechainButton> (*projectContext, id) : nullptr),
          device (d),
          context (projectContext)
    {
        addAndMakeVisible (controls);

        if (picker != nullptr)
        {
            picker->setTitle (words::vocoderEditor::titles::carrierTrack);
            picker->setNoneMeaning ({});
            name.setFont (juce::FontOptions (TextSize::small));
            name.setJustificationType (juce::Justification::centred);
            name.setAccessible (false); // the picker's title says it
            name.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (name);
            addAndMakeVisible (*picker);
        }
    }

    int getPreferredWidth() const { return controls.getPreferredWidth() + (picker != nullptr ? Space::xs + trackPickerWidth : 0); }
    int getPreferredHeight() const { return controls.getPreferredHeight(); }

    void resized() override
    {
        auto area = getLocalBounds();
        controls.setBounds (area.removeFromLeft (controls.getPreferredWidth()));

        if (picker == nullptr)
            return;

        area.removeFromLeft (Space::xs);
        const auto top = area.removeFromTop (compactKnobSize);
        picker->setBounds (top.withSizeKeepingCentre (top.getWidth(), controlHeight));
        name.setBounds (area.removeFromTop (nameHeight));
    }

    ParameterControls& controls;
    const std::unique_ptr<SidechainButton> picker; // given the project

private:
    DeviceHandle device;
    ProjectContext* const context;
    int shownSongVersion = -1;
    juce::Label name { {}, words::vocoderEditor::texts::track };
    const int nameHeight = juce::roundToInt (TextSize::small) + Space::xs; // as ParameterControls' names

    void tick() override
    {
        if (picker == nullptr || context->getSongVersion() == shownSongVersion)
            return;

        shownSongVersion = context->getSongVersion();
        picker->show (device.getSidechainSource());
    }
};

//==============================================================================
VocoderEditor::VocoderEditor (const DeviceHandle& handle, ProjectContext* context, DeviceID id)
    : DeviceEditorBase (handle)
{
    auto& shown = keep (std::make_unique<Bands> (device));
    bands = &shown;

    auto& carrierControls = makeControls (
        { { Vocoder::carrier, words::vocoderEditor::texts::carrier }, { Vocoder::pitch, words::vocoderEditor::texts::pitch } }, 2,
        ParameterControls::Size::compact, words::vocoderEditor::texts::carrier);
    auto& shownCarrier = keep (std::make_unique<CarrierPart> (carrierControls, device, context, id));
    trackPicker = shownCarrier.picker.get();
    const DeviceLayout::Part carrier { .title = words::vocoderEditor::texts::carrier,
                                       .content = &shownCarrier,
                                       .width = shownCarrier.getPreferredWidth(),
                                       .height = shownCarrier.getPreferredHeight(),
                                       .minimumHeight = shownCarrier.getPreferredHeight() };
    const auto voice =
        makeControlsPart (words::vocoderEditor::texts::voice, { Vocoder::formant, Vocoder::unvoiced }, 2, ParameterControls::Size::large);
    const auto range = makeControlsPart (words::vocoderEditor::texts::range,
                                         { { Vocoder::bands, words::vocoderEditor::texts::bands },
                                           { Vocoder::lowFrequency, words::vocoderEditor::texts::low },
                                           { Vocoder::highFrequency, words::vocoderEditor::texts::high },
                                           { Vocoder::bandWidth, words::vocoderEditor::texts::bandWidth } },
                                         4);
    const auto response = makeControlsPart (words::vocoderEditor::texts::response,
                                            { { Vocoder::attack, words::vocoderEditor::texts::attack },
                                              { Vocoder::release, words::vocoderEditor::texts::release },
                                              { Vocoder::brightness, words::vocoderEditor::texts::brightness },
                                              { Vocoder::stereo, words::vocoderEditor::texts::width },
                                              { Vocoder::output, words::vocoderEditor::texts::output } },
                                            5);
    const DeviceLayout::Part bandsPart { .title = words::vocoderEditor::texts::bands,
                                         .content = &shown,
                                         .width = 340,
                                         .height = 226,
                                         .minimumHeight = 140,
                                         .grows = true,
                                         .minimumWidth = GraphTint::minimumWidth };
    setParts ({ { bandsPart }, { carrier, voice }, { range, response } });
}

VocoderEditor::~VocoderEditor() = default;

juce::Component& VocoderEditor::getBands() const noexcept
{
    return *bands;
}

bool VocoderEditor::isBandsLit() const
{
    return bands->isLit();
}

float VocoderEditor::getShownLevel (int band) const
{
    return bands->getShownLevel (band);
}

float VocoderEditor::getShownConsonant() const
{
    return bands->getShownConsonant();
}

juce::String VocoderEditor::getCarrierText() const
{
    return bands->getCarrierText();
}

juce::Point<float> VocoderEditor::getColumnPosition (int band) const
{
    return bands->getColumnPosition (band);
}
} // namespace phazite::ui
