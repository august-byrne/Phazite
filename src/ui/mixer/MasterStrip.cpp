// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MasterStrip.h"
#include "model/mixer/MixerModel.h"
#include "model/presets/PresetModel.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/units.h>

#include <limits>
#include <optional>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;
namespace units = ::phazite::text::units;

using namespace strip;

MasterStrip::MasterStrip (CommandBridge& bridge, ProjectContext& projectContext)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 5.0),
      context (projectContext),
      effectsHeading (words::masterStrip::effects),
      effects (DeviceSlots::Kind::effects, projectContext, bridge),
      volume (Fader::Direction::vertical, words::masterStrip::masterVolume, decibelsToFaderPosition (0.0f)),
      meter (words::masterStrip::masterLevel, volume),
      resetButton (words::masterStrip::reset)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::masterStrip::master);
    showAsDecibels (volume);
    volume.setTooltip (words::masterStrip::volumeTooltip);

    loudness.setFont (LookAndFeel::getNumberFont (TextSize::small));
    loudness.setJustificationType (juce::Justification::topLeft);
    loudness.setTitle (words::masterStrip::loudness);
    loudness.setTooltip (words::masterStrip::loudnessTooltip);

    setButtonIntent (resetButton, ButtonIntent::act);
    resetButton.setTooltip (words::masterStrip::resetTooltip);
    resetButton.onClick = [this] { resetLoudness (context); };

    deviceView.setTitle (words::masterStrip::devices); // what a screen reader says as the keys go to it, to scroll it
    deviceView.setViewedComponent (&effects, false);
    deviceView.setScrollBarsShown (true, false);
    deviceView.setScrollBarThickness (6);

    for (auto* c :
         std::initializer_list<juce::Component*> { &effectsHeading, &deviceView, &meter, &volume, &volumeScale, &loudness, &resetButton })
        addAndMakeVisible (c);

    context.addListener (this);
    showProject();
}

MasterStrip::~MasterStrip()
{
    context.removeListener (this);
}

void MasterStrip::showProject()
{
    effects.setMaster();
    volumeAttachment.setParameter (getMasterVolume (context));
    meter.setSource (getMasterLevel (context));
    showEffects();

    if (isShowing()) // else at its first tick once it shows (docs/archive/performance-audit.md, U5)
        tick();
}

void MasterStrip::showEffects()
{
    effects.setSize (effects.getWidth(), effects.getPreferredHeight());
}

void MasterStrip::songChanged (const SongChanges& changes)
{
    if (changes.devices)
    {
        effects.refresh();
        showEffects();
    }
}

void MasterStrip::tick()
{
    volumeAttachment.update();

    // LUFS to one decimal, or a dash until enough has been measured; its text made again only when a reading moved (in
    // silence, or stopped, none does).
    const auto readings = getLoudness (context);
    std::vector<float> numbers;

    if (readings.has_value())
    {
        const auto number = [] (std::optional<float> value) { return value.has_value() ? *value : std::numeric_limits<float>::lowest(); };
        numbers = { number (readings->momentary), number (readings->shortTerm), number (readings->integrated),
                    number (readings->truePeak) };
    }

    if (! drawnLoudness.changed (std::move (numbers)))
        return;

    juce::String text;

    if (readings.has_value())
    {
        const auto format = [] (std::optional<float> value) { return value.has_value() ? juce::String (*value, 1) : juce::String ("-"); };
        namespace readout = words::masterStrip::readout;
        text << juce::String (readout::momentary (units::loudness (format (readings->momentary)))) << "\n"
             << juce::String (readout::shortTerm (units::loudness (format (readings->shortTerm)))) << "\n"
             << juce::String (readout::integrated (units::loudness (format (readings->integrated)))) << "\n"
             << juce::String (readout::truePeak (units::decibels (format (readings->truePeak))));
    }

    loudness.setText (text, juce::dontSendNotification);
}

void MasterStrip::paint (juce::Graphics& g)
{
    // Classic: across its area, parted from the tracks' strips by a line. Porcelain and Slate: a plate within the mixer's card
    // on the mixer's ground, as a channel's strip is, in the raised surface theirs are in, so that it reads as strongly against
    // the ground, its corners nested in the card's (getNestedCorner()), and so in the card's corner at its foot; the outline
    // on its edge rounds with it.
    const auto& p = getPalette (*this);
    const auto look = getLook (*this);
    const auto plate = getLocalBounds().reduced (plateInset, 0).withTrimmedBottom (plateInset).toFloat();
    const auto corner = getNestedCorner (look, (float) plateInset);

    if (look == Look::classic)
    {
        g.fillAll (p.surface);
        g.setColour (p.border);
        g.fillRect (0, 0, 1, getHeight()); // between the tracks' strips and this
    }
    else
    {
        g.fillAll (p.background); // the mixer's (MixerView::paint())
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (plate, corner);
    }

    // Its name; while the lower panel shows its devices, on the wash a channel's name has then, toward the text colour, as the
    // master has no colour of its own.
    const auto name = getLocalBounds().reduced (Space::s).removeFromTop (controlHeight);
    const auto ground = look == Look::classic ? p.surface : p.surfaceRaised;
    const auto washed = shownBelow ? getTrackWashOver (ground, p.text, *this, TrackTint::shownWash) : ground;

    if (shownBelow)
        drawRowWash (g, look, name.toFloat(), washed);

    g.setColour (getInkFor (washed, p.text));
    g.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    g.drawText (words::masterStrip::master, name, juce::Justification::centred);

    // While an effect from the browser is dragged over it.
    if (dropping)
    {
        g.setColour (p.accent);

        if (look == Look::classic)
            g.drawRect (getLocalBounds(), 2);
        else
            g.drawRoundedRectangle (plate.reduced (0.5f), corner, 2.0f);
    }
}

bool MasterStrip::isInterestedInDragSource (const SourceDetails& details)
{
    if (! context.hasProject())
        return false;

    // An effect, or a preset of one or of a container.
    if (const auto preset = getDraggedPreset (details.description))
    {
        const auto info = readPresetInfo (*preset);
        return info.has_value() && info->kind != PresetKind::track && ! info->isInstrument;
    }

    const auto device = getDraggedDevice (details.description);
    return device.has_value() && ! device->isInstrument;
}

void MasterStrip::setShownBelow (bool isShown)
{
    if (shownBelow != isShown)
    {
        shownBelow = isShown;
        repaint();
    }
}

void MasterStrip::setDropping (bool isDropping)
{
    dropping = isDropping;
    repaint();
}

void MasterStrip::itemDropped (const SourceDetails& details)
{
    setDropping (false);
    auto placed = false;

    if (const auto device = getDraggedDevice (details.description))
        placed = addDeviceTo (context, {}, *device);
    else if (const auto preset = getDraggedPreset (details.description))
        placed = dropPreset (context, details.description, *preset, {});

    if (placed)
        markPlaced (details.description);
}

void MasterStrip::resized()
{
    auto area = getLocalBounds().reduced (Space::s);
    area.removeFromTop (controlHeight);

    auto readout = area.removeFromBottom (loudnessHeight);
    resetButton.setBounds (readout.removeFromBottom (buttonHeight).removeFromLeft (64));
    loudness.setBounds (readout);
    area.removeFromBottom (Space::s);

    // The fader with its scale, as tall as the channels', and above it the effects, which scroll. (The mixer keeps the strip at
    // least getMinimumHeight() tall.)
    auto faderArea = area.removeFromBottom (faderHeight)
                         .withSizeKeepingCentre (std::min (area.getWidth(), faderWidth + FaderScaleTint::width), faderHeight);
    volumeScale.setBounds (faderArea.removeFromLeft (FaderScaleTint::width));
    meter.setBounds (faderArea.removeFromRight (meterWidth));
    volume.setBounds (faderArea);
    area.removeFromBottom (Space::xs);

    effectsHeading.setBounds (area.removeFromTop (headingHeight));
    deviceView.setBounds (area);
    effects.setSize (std::max (1, area.getWidth() - deviceView.getScrollBarThickness()), effects.getPreferredHeight());
}

int MasterStrip::getMinimumHeight()
{
    // As resized() lays it out: the name, a heading and a button, the fader and the loudness readout.
    return 2 * Space::s + controlHeight + minSlotsHeight + Space::xs + faderHeight + Space::s + loudnessHeight;
}

} // namespace phazite::ui
