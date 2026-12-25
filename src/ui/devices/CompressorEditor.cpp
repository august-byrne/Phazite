// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CompressorEditor.h"
#include "DeviceTint.h"
#include "SidechainMenus.h"
#include "devices/dsp/Math.h"
#include "devices/dynamics/Compressor.h"
#include "model/base/Utf8.h"
#include "model/project/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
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

    // Its pictures' sizes: the curve's column, and the history's, which takes the width there is; and the narrowest each goes.
    constexpr int curveWidth = 320, curveHeight = 320, narrowestCurve = 140, lowestCurve = 150;
    constexpr int historyWidth = 240, historyHeight = 140, lowestHistory = 96;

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
// The curve over its tools, with the meter beside it of how far the sound goes down (from its middle down, in the warning
// colour) or up (from its middle up), and that as a number by the tools; where it is too narrow for the tools and the number,
// the tools are the menu alone, with Freeze and Snap in it (as the multiband's are where its column is narrow).
class CompressorEditor::CurvePart : public juce::Component
{
public:
    explicit CurvePart (CompressorEditor& e)
        : editor (e),
          curve (e.device, e.values),
          tools (curve)
    {
        curve.setCurve (Compressor::points);
        curve.onEdit = [this] { editor.refresh(); };
        addAndMakeVisible (curve);
        addAndMakeVisible (tools);
    }

    void resized() override
    {
        // The curve square, the meter right beside it, and the tools right under both, the number at their right, with room
        // for it.
        tools.setCompact (false);
        tools.setCompact (getWidth() < getNarrowestWidth());
        auto area = getLocalBounds();
        const auto side =
            std::max (0, std::min (area.getWidth() - GraphTint::meterWidth - Space::s, area.getHeight() - controlHeight - Space::xs));
        auto top = area.removeFromTop (side);
        curve.setBounds (top.removeFromLeft (side));
        top.removeFromLeft (Space::s);
        meter = top.removeFromLeft (GraphTint::meterWidth).toFloat();
        area.removeFromTop (Space::xs);
        auto toolbar = area.removeFromTop (controlHeight);
        tools.setBounds (toolbar.removeFromLeft (tools.getPreferredWidth()));
        readout = toolbar.toFloat();
    }

    // The least width its toolbar takes, with the tools as they are now.
    int getNarrowestWidth() const { return tools.getPreferredWidth() + readoutWidth; }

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

private:
    juce::Rectangle<float> meter, readout;
    static constexpr int readoutWidth = 56;
};

//==============================================================================
// What the compressor listens to while it compresses or ducks, under its part's title, Sidechain: in Compress's More, the
// track picked (given the project), as the multiband's Sidechain part shows its own (Duck picks it in the header); and under
// it the sidechain's cuts, and Listen beside them: while it is on and shows, the compressor plays what its detector hears,
// through its cuts, instead of the sound (Compressor::listenToKey(), which the refresh asks for again and again), to hear
// what makes it duck or compress. Hidden, or with the editor gone, the sound comes back within half a second.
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

    // With its picker (Compress's), or without (Duck's).
    int getPreferredHeight (bool withPicker) const
    {
        return (withPicker && picker != nullptr ? controlHeight + Space::xs : 0) + controls.getPreferredHeight();
    }

    void showPicker (bool shown)
    {
        if (picker != nullptr)
            picker->setVisible (shown);

        showsPicker = shown;
        resized();
    }

    bool isPickerShown() const noexcept { return showsPicker && picker != nullptr; }

    void resized() override
    {
        // The track picked along the top, then the cuts and Listen.
        auto area = getLocalBounds();

        if (isPickerShown())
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
    bool showsPicker = true;
};

//==============================================================================
// Duck's picker, in the header: the track it listens to, named as the Devices view names a plug-in's (getSidechainLabel()).
class CompressorEditor::HeaderKey : public juce::Component
{
public:
    HeaderKey (ProjectContext& context, DeviceID id)
        : picker (context, id)
    {
        addAndMakeVisible (picker);
    }

    // Its label beside a picker with room for a track's name; the picker alone at its least.
    int getPreferredWidth() const { return getSidechainLabelWidth() + SidechainButton::minimumWidth + Space::xl; }
    static constexpr int leastWidth = SidechainButton::minimumWidth;

    // Its label where the header has room for it beside the picker; the picker alone, as wide as it is given, where not.
    void resized() override { picker.setBounds (getLocalBounds().withTrimmedLeft (showsLabel() ? getSidechainLabelWidth() : 0)); }

    void paint (juce::Graphics& g) override
    {
        if (! showsLabel())
            return;

        g.setColour (getPalette (*this).textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (getSidechainLabel(), getLocalBounds().withWidth (getSidechainLabelWidth()), juce::Justification::centredLeft);
    }

    SidechainButton picker;

private:
    bool showsLabel() const { return getWidth() >= getSidechainLabelWidth() + leastWidth; }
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

    using Mode = Compressor::Mode;
    const auto inMode = [] (Mode mode)
    { return [mode] (const std::vector<float>& shown) { return Compressor::getMode (shown[(size_t) Compressor::mode]) == mode; }; };
    const auto notInMode = [] (Mode mode)
    { return [mode] (const std::vector<float>& shown) { return Compressor::getMode (shown[(size_t) Compressor::mode]) != mode; }; };

    // The header: Compress's characters, and Duck's picker (given the project).
    addHeaderChoice (Compressor::character, characterTips, (int) Mode::compress);
    characters = dynamic_cast<ChoiceButtons*> (findControl (Compressor::character));
    jassert (characters != nullptr);

    if (context != nullptr)
    {
        auto& made = keep (std::make_unique<HeaderKey> (*context, id));
        headerKey = &made;
        addToHeader (made, made.getPreferredWidth(), HeaderKey::leastWidth, (int) Mode::duck);
    }

    // What every mode shows: its history, scrolling, first and taking the width there is; each mode shows it its own way
    // (modeShown()).
    auto& shownHistory =
        keep (std::make_unique<LevelHistoryView> (words::compressorEditor::texts::compressorHistory, historyLowest, meterRange));
    history = &shownHistory;
    const DeviceLayout::Part historyPart { .name = words::compressorEditor::parts::history,
                                           .content = &shownHistory,
                                           .width = historyWidth,
                                           .height = historyHeight,
                                           .minimumHeight = lowestHistory,
                                           .grows = true,
                                           .minimumWidth = GraphTint::minimumWidth,
                                           .takesWidth = true };

    // The corner, every mode's: the Output where the makeup acts (Compress's and Transient's), over Auto Makeup's switch,
    // which acts in Compress alone.
    const auto corner = makeControlsPart (
        {},
        { ParameterEntry (Compressor::makeup, words::compressorEditor::texts::output).doingSomethingWhile (notInMode (Mode::duck)),
          ParameterEntry (Compressor::autoMakeup, words::compressorEditor::texts::autoText,
                          juce::String (words::compressorEditor::texts::turnsTheSoundUp))
              .doingSomethingWhile (inMode (Mode::compress)) },
        1);
    setCorner ({ corner });

    // Compress: the curve, beside the history over its knobs in the order the sound meets them. Its More: the Drive, and the
    // key it hears with its cuts and Listen. Where a part shows alone (a third of the dock), the Curve, the History, the
    // Controls, the Saturation, and Transient's Shape and Detector name the untitled ones; the Timing names the page that
    // shows Compress's History and Controls under tabs (a word short enough to share the pages' bar with the Curve there),
    // and the Dynamics the one that shows Transient's Shape and Detector.
    auto& shownCurve = keep (std::make_unique<CurvePart> (*this));
    curvePart = &shownCurve;
    const DeviceLayout::Part curveGraph { .name = words::compressorEditor::parts::curve,
                                          .content = &shownCurve,
                                          .width = std::max (curveWidth, shownCurve.getNarrowestWidth()),
                                          .height = curveHeight,
                                          .minimumHeight = lowestCurve,
                                          .grows = true,
                                          .minimumWidth = narrowestCurve };
    const auto compressKnobs = makeControlsPart ({},
                                                 { { Compressor::inputGain, words::compressorEditor::texts::input },
                                                   { Compressor::attack, words::compressorEditor::texts::attack },
                                                   { Compressor::release, words::compressorEditor::texts::release },
                                                   { Compressor::levelHold, words::compressorEditor::texts::hold },
                                                   { Compressor::lookahead, words::compressorEditor::texts::lookAhead } },
                                                 0)
                                   .withName (words::compressorEditor::parts::controls);
    const auto drive = makeControlsPart ({}, { { Compressor::drive, words::compressorEditor::texts::drive } }, 1)
                           .withName (words::compressorEditor::parts::saturation);

    auto& cuts = makeControls ({ { Compressor::keyLowCut, words::compressorEditor::texts::lowCut },
                                 { Compressor::keyHighCut, words::compressorEditor::texts::highCut } },
                               2, ParameterControls::Size::compact, getSidechainLabel());
    auto& shownKey =
        keep (std::make_unique<KeyPart> (cuts, context != nullptr ? std::make_unique<SidechainButton> (*context, id) : nullptr));
    keyPart = &shownKey;
    const auto keyPartOf = [&shownKey] (bool withPicker)
    {
        const auto height = shownKey.getPreferredHeight (withPicker);
        return DeviceLayout::Part { .title = words::compressorEditor::texts::sidechain,
                                    .content = &shownKey,
                                    .width = shownKey.getPreferredWidth(),
                                    .height = height,
                                    .minimumHeight = height };
    };

    // Duck: the history over its knobs; its picker in the header. What the Attack and the Release say of a gate (their help)
    // is Compress's curve's; Duck takes a millisecond at least to come back, under the Release's floor, which is the gates':
    // its Release says that instead. Its More: the key's cuts and Listen.
    const auto duckKnobs = makeControlsPart ({},
                                             { { Compressor::threshold, words::compressorEditor::texts::threshold },
                                               { Compressor::depth, words::compressorEditor::texts::depth },
                                               { Compressor::attack, words::compressorEditor::texts::attack, juce::String() },
                                               { Compressor::hold, words::compressorEditor::texts::hold },
                                               { Compressor::release, words::compressorEditor::texts::release,
                                                 words::compressorEditor::texts::theTimeTheSound },
                                               { Compressor::releaseCurve } },
                                             0)
                               .withName (words::compressorEditor::parts::controls);

    // Transient: the history, beside its punch and sustain, large, over its speed and its detector's low cut.
    const auto punchAndSustain = makeControlsPart ({}, { Compressor::punch, Compressor::sustain }, 0, ParameterControls::Size::large)
                                     .withName (words::compressorEditor::parts::shape);
    const auto detector = makeControlsPart ({},
                                            { { Compressor::speed, words::compressorEditor::texts::speed },
                                              { Compressor::keyLowCut, words::compressorEditor::texts::lowCut } },
                                            0)
                              .withName (words::compressorEditor::parts::detector);

    setModes (Compressor::mode,
              std::vector<ModeParts> {
                  { .main = { { curveGraph }, { historyPart, compressKnobs } }, .more = { { drive }, { keyPartOf (true) } } },
                  { .main = { { historyPart, duckKnobs } }, .more = { { keyPartOf (false) } } },
                  { .main = { { historyPart }, { punchAndSustain, detector } } } },
              modeTips);
    nameColumnOf (*compressKnobs.content, words::compressorEditor::parts::timing);
    nameColumnOf (*punchAndSustain.content, words::compressorEditor::parts::dynamics);

    // The meters' first readings would show what played before the editor opened.
    shownAgain();
    refresh();
}

CompressorEditor::~CompressorEditor()
{
    history->setLine (nullptr, {}); // the threshold's handle goes before it

    if (auto* compressor = findProcessor<Compressor> (device))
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

SidechainButton* CompressorEditor::getKeyPicker() const noexcept
{
    if (isDucking())
        return getHeaderKeyPicker();

    return keyPart->picker.get();
}

SidechainButton* CompressorEditor::getHeaderKeyPicker() const noexcept
{
    return headerKey != nullptr ? &headerKey->picker : nullptr;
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
    keyPart->showPicker (! ducking); // Duck's is in the header
    showKey();
}

void CompressorEditor::showKey()
{
    const auto key = device.getSidechainSource();
    history->setKey (isShapingTransients() ? juce::String() : key.name, key.colour);

    if (auto* picker = keyPart->picker.get())
        picker->show (key);

    if (auto* picker = getHeaderKeyPicker())
        picker->show (key);
}

void CompressorEditor::shownAgain()
{
    // What played while nobody looked (or before the editor opened) isn't shown: the meters and the peaks start from now, and
    // the history from its next reading.
    if (auto* compressor = findProcessor<Compressor> (device))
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
    refreshControls (values);

    // The meters jump up and fall back smoothly; the history takes the trail's readings since the last refresh, a reading
    // every half millisecond.
    auto level = silence, reduction = 0.0f, boost = 0.0f;
    auto* compressor = findProcessor<Compressor> (device);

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
