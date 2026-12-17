// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CompressorEditor.h"
#include "DeviceTint.h"
#include "SidechainMenus.h"
#include "devices/dsp/Math.h"
#include "devices/dynamics/Compressor.h"
#include "model/base/Utf8.h"
#include "model/project/ProjectContext.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Compressor;

    constexpr float meterRange = 24.0f; // the meter shows the sound turned down, or up, by up to this many dB
    constexpr float meterFall = 0.5f;   // dB per refresh: 15 dB a second
    constexpr float silence = -120.0f;
    constexpr float historyLowest = -60.0f; // the history's levels, from here to 0 dB: a ducking threshold's whole range

    // Its pages' widths: the curve's column, as narrow as its characters' row takes; and the knobs', each at least a knob wide.
    constexpr int curveWidth = 300, narrowestCurve = 216;
    constexpr int historyWidth = 400;
    constexpr int narrowestKnob = 40;

    const devices::ParameterInfo& getInfo (int index)
    {
        return Compressor::info.parameters[(size_t) index];
    }

    // What each character is for, as its button's tooltip says.
    const std::vector<juce::String> characterTips {
        words::compressorEditor::texts::cleanHearsEachPeak,  words::compressorEditor::texts::vcaHearsTheAverage,
        words::compressorEditor::texts::fetHearsEachPeak,    words::compressorEditor::texts::optoHearsTheAverage,
        words::compressorEditor::texts::tubeHearsTheAverage,
    };

    // What each mode does, as its tab's tooltip says.
    const std::vector<juce::String> modeTips {
        words::compressorEditor::texts::compressTurnsTheSound,
        words::compressorEditor::texts::duckTurnsTheSound,
        words::compressorEditor::texts::transientTurnsEachHits,
    };

    // How far the history shows Transient's gain up and down from its middle, in decibels: as far as it turns.
    constexpr float transientRange = 24.0f;
} // namespace

//==============================================================================
// The curve over its tools and Auto Makeup's switch, with the meter beside it of how far the sound goes down (from its middle
// down, in the warning colour) or up (from its middle up), and that as a number by the tools.
class CompressorEditor::CurvePart : public juce::Component
{
public:
    explicit CurvePart (CompressorEditor& e)
        : editor (e),
          curve (e.device, e.values),
          tools (curve),
          autoMakeup (e.device, Compressor::autoMakeup, words::compressorEditor::texts::autoText,
                      words::compressorEditor::texts::autoMakeupTurnsThe)
    {
        curve.setCurve (Compressor::points);
        curve.onEdit = [this] { editor.refresh(); };
        addAndMakeVisible (curve);
        addAndMakeVisible (tools);
        addAndMakeVisible (autoMakeup);
    }

    void resized() override
    {
        // The curve square, the meter right beside it, and the tools and the switch under both, the number at their right,
        // with room for it.
        auto area = getLocalBounds();
        auto toolbar = area.removeFromBottom (controlHeight);
        area.removeFromBottom (Space::xs);
        const auto side = std::min (area.getWidth() - GraphTint::meterWidth - Space::s, area.getHeight());
        curve.setBounds (area.removeFromLeft (side).withHeight (side));
        area.removeFromLeft (Space::s);
        meter = area.removeFromLeft (GraphTint::meterWidth).withHeight (side).toFloat();
        const auto switchWidth = autoMakeup.getPreferredWidth();
        toolbar.setWidth (
            std::max (side + Space::s + GraphTint::meterWidth, tools.getPreferredWidth() + Space::xs + switchWidth + readoutWidth));
        tools.setBounds (toolbar.removeFromLeft (tools.getPreferredWidth()));
        toolbar.removeFromLeft (Space::xs);
        autoMakeup.setBounds (toolbar.removeFromLeft (switchWidth));
        readout = toolbar.toFloat();
    }

    // The least width its toolbar takes.
    int getNarrowestWidth() { return tools.getPreferredWidth() + Space::xs + autoMakeup.getPreferredWidth() + readoutWidth; }

    void paint (juce::Graphics& g) override
    {
        const auto& palette = getPalette (*this);
        g.setColour (palette.background);
        g.fillRoundedRectangle (meter, getShapeCorner (*this, cornerRadius));
        const auto middle = meter.getCentreY();
        const auto halfHeight = meter.getHeight() / 2.0f;
        const auto reduction = juce::jlimit (0.0f, 1.0f, editor.shownReduction / meterRange) * halfHeight;
        const auto boost = juce::jlimit (0.0f, 1.0f, editor.shownBoost / meterRange) * halfHeight;
        g.setColour (palette.warning);
        g.fillRect (meter.withTop (middle).withHeight (reduction));
        g.setColour (getDeviceTint (*this));
        g.fillRect (meter.withTop (middle - boost).withHeight (boost));
        g.setColour (palette.text.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (middle), meter.getX(), meter.getRight());

        const auto gain = editor.shownBoost > editor.shownReduction ? editor.shownBoost : -editor.shownReduction;
        g.setColour (palette.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (
            units::decibels (std::abs (gain) >= 0.05f ? (gain > 0.0f ? "+" : "-") + juce::String (std::abs (gain), 1) : juce::String ("0")),
            readout, juce::Justification::centredRight);
    }

    CompressorEditor& editor;
    DynamicsCurve curve;
    DynamicsCurveTools tools;
    ParameterSwitch autoMakeup;

private:
    juce::Rectangle<float> meter, readout;
    static constexpr int readoutWidth = 56;
};

//==============================================================================
// What the compressor listens to while it compresses or ducks, under its part's title, Sidechain: the track picked (given the
// project), as the multiband's Sidechain part shows its own, and under it the sidechain's cuts, and Listen beside them: while
// it is on and shows, the compressor plays what its detector hears, through its cuts, instead of the sound
// (Compressor::listenToKey(), which the refresh asks for again and again), to hear what makes it duck or compress. Hidden,
// or with the editor gone, the sound comes back within half a second.
class CompressorEditor::KeyPart : public juce::Component
{
public:
    KeyPart (ParameterControls& c, std::unique_ptr<SidechainButton> shownPicker)
        : controls (c),
          picker (std::move (shownPicker))
    {
        setButtonIntent (listen, ButtonIntent::toggle);
        listen.setTitle (words::compressorEditor::titles::listen);
        listen.setTooltip (words::compressorEditor::tooltips::playsWhatTheCompressor);
        listen.setClickingTogglesState (true);
        addAndMakeVisible (controls);
        addAndMakeVisible (listen);

        if (picker != nullptr)
            addAndMakeVisible (*picker);
    }

    int getPreferredWidth() const
    {
        const auto cuts = controls.getPreferredWidth() + Space::xs + listenWidth;
        return picker != nullptr ? std::max (cuts, SidechainButton::minimumWidth) : cuts;
    }

    int getPreferredHeight() const { return (picker != nullptr ? controlHeight + Space::xs : 0) + controls.getPreferredHeight(); }

    void resized() override
    {
        // The track picked along the top, then the cuts and Listen.
        auto area = getLocalBounds();

        if (picker != nullptr)
        {
            picker->setBounds (area.removeFromTop (controlHeight));
            area.removeFromTop (Space::xs);
        }

        controls.setBounds (area.removeFromLeft (controls.getPreferredWidth()));
        area.removeFromLeft (Space::xs);
        listen.setBounds (area.withSizeKeepingCentre (std::min (area.getWidth(), listenWidth), controlHeight));
    }

    ParameterControls& controls;
    const std::unique_ptr<SidechainButton> picker; // given the project
    juce::TextButton listen { words::compressorEditor::texts::listen };

private:
    static constexpr int listenWidth = 64;
};

//==============================================================================
CompressorEditor::CompressorEditor (const DeviceHandle& handle, ProjectContext* projectContext, DeviceID id)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      context (projectContext),
      threshold (getParameterOf (handle, Compressor::threshold)),
      shownLevel (silence)
{
    parameters = getAllParameters (device, Compressor::info);
    values = getDefaultValues (Compressor::info);
    ui::readValues (parameters, values);

    // What both pages show: its history, scrolling; each mode shows it its own way (modeShown()).
    auto& shownHistory =
        keep (std::make_unique<LevelHistoryView> (words::compressorEditor::texts::compressorHistory, historyLowest, meterRange));
    history = &shownHistory;
    const DeviceLayout::Part historyPart { .title = words::compressorEditor::texts::history,
                                           .content = &shownHistory,
                                           .width = historyWidth,
                                           .height = 260,
                                           .minimumHeight = 96,
                                           .grows = true,
                                           .minimumWidth = GraphTint::minimumWidth };

    // Compress: the characters over the curve, beside the history over the knobs and the key it hears.
    auto& shownCurve = keep (std::make_unique<CurvePart> (*this));
    curvePart = &shownCurve;
    addControl (Compressor::autoMakeup, shownCurve.autoMakeup);
    auto& shownCharacters =
        keep (std::make_unique<ChoiceButtons> (device, Compressor::character, ChoiceButtons::Direction::across, characterTips));
    characters = &shownCharacters;
    addControl (Compressor::character, shownCharacters);

    const std::vector<ParameterEntry> compressParameters { { Compressor::attack, words::compressorEditor::texts::attack },
                                                           { Compressor::release, words::compressorEditor::texts::release },
                                                           { Compressor::levelHold, words::compressorEditor::texts::hold },
                                                           { Compressor::lookahead, words::compressorEditor::texts::lookAhead },
                                                           { Compressor::inputGain, words::compressorEditor::texts::in },
                                                           { Compressor::drive, words::compressorEditor::texts::drive },
                                                           { Compressor::makeup, words::compressorEditor::texts::out } };
    auto compressKnobs = makeControlsPart (words::compressorEditor::texts::compress, compressParameters, 0);
    compressKnobs.minimumWidth = (int) compressParameters.size() * narrowestKnob;

    const auto characterWidth = std::max (curveWidth, shownCharacters.getPreferredWidth());
    const auto narrowest = std::max (narrowestCurve, shownCurve.getNarrowestWidth());

    // Duck: the key over its cuts and Listen, beside the history over the knobs.
    auto& cuts = makeControls ({ { Compressor::keyLowCut, words::compressorEditor::texts::lowCut },
                                 { Compressor::keyHighCut, words::compressorEditor::texts::highCut } },
                               2, ParameterControls::Size::compact, getSidechainLabel());
    auto& shownKey =
        keep (std::make_unique<KeyPart> (cuts, context != nullptr ? std::make_unique<SidechainButton> (*context, id) : nullptr));
    keyPart = &shownKey;
    keyPicker = shownKey.picker.get();

    // What the Attack and the Release say of a gate (their help) is Compress's curve's; Duck takes a millisecond at least to
    // come back, under the Release's floor, which is the gates': its Release says that instead.
    auto duckKnobs = makeControlsPart (
        words::compressorEditor::texts::duck,
        { { Compressor::threshold, words::compressorEditor::texts::threshold },
          { Compressor::depth, words::compressorEditor::texts::depth },
          { Compressor::attack, words::compressorEditor::texts::attack, juce::String() },
          { Compressor::hold, words::compressorEditor::texts::hold },
          { Compressor::release, words::compressorEditor::texts::release, words::compressorEditor::texts::theTimeTheSound },
          { Compressor::releaseCurve, words::compressorEditor::texts::curve } },
        0);
    duckKnobs.minimumWidth = 6 * narrowestKnob;

    // Transient: the history, beside its punch and sustain, large, over its speed, makeup and low cut.
    const auto punchAndSustain = makeControlsPart (words::compressorEditor::texts::transient, { Compressor::punch, Compressor::sustain }, 0,
                                                   ParameterControls::Size::large);
    auto transientKnobs = makeControlsPart (words::compressorEditor::texts::earAndOut,
                                            { { Compressor::speed, words::compressorEditor::texts::speed },
                                              { Compressor::keyLowCut, words::compressorEditor::texts::lowCut },
                                              { Compressor::makeup, words::compressorEditor::texts::out } },
                                            0);

    const DeviceLayout::Part charactersPart { .title = words::compressorEditor::texts::character,
                                              .content = &shownCharacters,
                                              .width = characterWidth,
                                              .height = controlHeight,
                                              .minimumHeight = controlHeight,
                                              .minimumWidth = narrowest };
    const DeviceLayout::Part curveGraph { .title = words::compressorEditor::texts::curve,
                                          .content = &shownCurve,
                                          .width = characterWidth,
                                          .height = 300,
                                          .minimumHeight = 150,
                                          .grows = true,
                                          .minimumWidth = narrowest };
    const auto keyHeight = shownKey.getPreferredHeight();
    const DeviceLayout::Part sidechainPart { .title = words::compressorEditor::texts::sidechain,
                                             .content = &shownKey,
                                             .width = shownKey.getPreferredWidth(),
                                             .height = keyHeight,
                                             .minimumHeight = keyHeight };
    setModes (Compressor::mode,
              { { { charactersPart, curveGraph }, { historyPart, compressKnobs, sidechainPart } },
                { { sidechainPart }, { historyPart, duckKnobs } },
                { { historyPart }, { punchAndSustain, transientKnobs } } },
              modeTips);

    // The meters' first readings would show what played before the editor opened.
    shownAgain();
    refresh();
}

CompressorEditor::~CompressorEditor()
{
    history->setLine (nullptr, {}); // the threshold's handle goes before it

    if (auto* compressor = device.getProcessor<Compressor>())
        compressor->getTrail().setListening (false);
}

juce::Button& CompressorEditor::getModeTab (int mode)
{
    return getModeTabs()->getTab (mode);
}

bool CompressorEditor::isDucking() const noexcept
{
    return getShownMode() == (int) Compressor::Mode::duck;
}

DynamicsCurve& CompressorEditor::getCurve()
{
    return curvePart->curve;
}

LevelHistoryView& CompressorEditor::getHistory()
{
    return *history;
}

juce::Button& CompressorEditor::getListenButton()
{
    return keyPart->listen;
}

juce::Button& CompressorEditor::getCharacterButton (int character)
{
    return characters->getButton (character);
}

bool CompressorEditor::isShapingTransients() const noexcept
{
    return getShownMode() == (int) Compressor::Mode::transient;
}

void CompressorEditor::modeShown (int)
{
    // Compressing, what comes in and what goes out, how far it turns down from the top over half the height, or with a key,
    // the key; ducking, the sound it ducks as it comes in and goes out, with the key (without one, how far it turns down, on
    // the levels' own scale) and the threshold's line; shaping transients, how far it turns up and down about the middle.
    const auto ducking = isDucking();
    const auto lineName = getInfo (Compressor::threshold).name;
    history->setLine (ducking ? &threshold : nullptr, phazite::toString (lineName));
    history->setReductionScale (ducking ? -historyLowest : meterRange, ducking ? 1.0f : 0.5f);
    history->setGainAroundMiddle (isShapingTransients() ? transientRange : 0.0f);
    showKey();

    // Where Compress's page is too short for its history, its knobs and its key one over another (the default dock), its
    // knobs show first, under their tab beside the history's and the key's.
    if (getShownMode() == (int) Compressor::Mode::compress && ! knobsChosen)
    {
        knobsChosen = true;
        getLayout().showPart (1, 1);
    }
}

void CompressorEditor::showKey()
{
    const auto key = device.getSidechainSource();
    history->setKey (isShapingTransients() ? juce::String() : key.name, key.colour);

    if (keyPicker != nullptr)
        keyPicker->show (key);
}

void CompressorEditor::shownAgain()
{
    // What played while nobody looked (or before the editor opened) isn't shown: the meters and the peaks start from now, and
    // the history from its next reading.
    if (auto* compressor = device.getProcessor<Compressor>())
    {
        compressor->getLevelMeter().take();
        compressor->getReductionMeter().take();
        compressor->getBoostMeter().take();
        compressor->getTrail().drain();
    }

    shownLevel = silence;
    shownReduction = 0.0f;
    shownBoost = 0.0f;
    history->clear();
}

void CompressorEditor::refresh()
{
    ui::readValues (parameters, values);
    curvePart->curve.valuesRead();

    characters->refresh();

    // The meters jump up and fall back smoothly; the history takes the trail's readings since the last refresh, a reading
    // every half millisecond.
    auto level = silence, reduction = 0.0f, boost = 0.0f;
    auto* compressor = device.getProcessor<Compressor>();

    if (compressor != nullptr)
    {
        level = compressor->getLevelMeter().take();
        reduction = compressor->getReductionMeter().take();
        boost = compressor->getBoostMeter().take();

        // Listen: what the detector hears, for as long as the editor shows Listen, on Compress's page or Duck's, and asks.
        if (! isShapingTransients() && keyPart->listen.getToggleState() && keyPart->listen.isShowing())
            compressor->listenToKey();
    }

    shownLevel = std::max (level, shownLevel - meterFall);
    shownReduction = std::max (reduction, shownReduction - meterFall);
    shownBoost = std::max (boost, shownBoost - meterFall);

    // The sound's peak as it came in and as it went out, as each mode's page shows them; with a key, also the key as the
    // detector heard it (ducking, against the threshold). Compressing without one, the detector's level is the curve's dot
    // and the meter's alone: after the input gain and the key's low cut, and for some characters an average, it isn't what
    // came in. Shaping transients, how far it turned up (below 0) or down, whichever went further.
    const auto transients = isShapingTransients();
    const auto keyed = ! transients && (isDucking() || history->getKeyName().isNotEmpty());
    const auto toDecibels = [] (float amplitude) { return devices::dsp::gainToDecibels (amplitude); }; // silence at -120 dB

    trailReader.push (compressor != nullptr ? &compressor->getTrail() : nullptr, *history, juce::Time::getMillisecondCounterHiRes(),
                      device.getSongTime(), { silence, silence, 0.0f, keyed ? silence : LevelHistoryView::Levels().key },
                      [&] (const devices::LevelReading& reading) -> LevelHistoryView::Levels
                      {
                          return { toDecibels (reading.input), toDecibels (reading.output),
                                   transients && reading.up > reading.down ? -reading.up : reading.down,
                                   keyed ? toDecibels (reading.heard) : LevelHistoryView::Levels().key };
                      });

    // What it listens to, in its colour and named in the history, and in the picker: again as the song changes (its own
    // undo, Duck Under, a track renamed or recoloured).
    if (context == nullptr || context->getSongVersion() != shownSongVersion)
    {
        shownSongVersion = context != nullptr ? context->getSongVersion() : -1;
        showKey();
    }

    // The curve, lit up to the level heard, and the meter beside it, repainted when they move.
    curvePart->curve.setHeardLevel (shownLevel);
    auto numbers = values;
    numbers.insert (numbers.end(), { shownLevel, shownReduction, shownBoost });

    if (drawnCurve.changed (std::move (numbers)))
        curvePart->repaint();
}
} // namespace phazite::ui
