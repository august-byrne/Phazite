// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MasterStrip.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/MixerModel.h"
#include "model/presets/PresetModel.h"
#include "player/mixer/PlayedLevels.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;
namespace units = ::phazite::text::units;

using namespace strip;

//==============================================================================
LoudnessReadout::LoudnessReadout (ProjectContext& projectContext)
    : juce::Button (words::masterStrip::loudness),
      context (projectContext)
{
    setTitle (words::masterStrip::loudness);
    setButtonIntent (*this, ButtonIntent::act);
    setTooltip (words::masterStrip::loudnessTooltip);
    readings.fill ("-");
}

void LoudnessReadout::clicked()
{
    resetLoudness (context);
}

void LoudnessReadout::update()
{
    // Each to one decimal, or a dash until enough has been measured; its text made again only when a reading moved (in
    // silence, or stopped, none does).
    const auto now = getLoudness (context);
    std::array<std::optional<float>, 4> measured;

    if (now.has_value())
        measured = { now->integrated, now->shortTerm, now->momentary, now->truePeak };

    std::vector<float> numbers;

    for (const auto& each : measured)
        numbers.push_back (each.value_or (std::numeric_limits<float>::lowest()));

    if (! drawn.changed (std::move (numbers)))
        return;

    for (size_t i = 0; i < readings.size(); ++i)
        readings[i] = measured[i].has_value() ? juce::String (*measured[i], 1) : juce::String ("-");

    namespace readout = words::masterStrip::readout;
    setDescription (juce::String (readout::integrated (units::loudness (readings[0]))) + ", "
                    + juce::String (readout::shortTerm (units::loudness (readings[1]))) + ", "
                    + juce::String (readout::momentary (units::loudness (readings[2]))) + ", "
                    + juce::String (readout::truePeak (units::decibels (readings[3]))));
    repaint();
}

void LoudnessReadout::paintButton (juce::Graphics& g, bool isHighlighted, bool)
{
    const auto& p = getPalette (*this);
    auto area = getLocalBounds();

    if (hasKeyboardFocus (false))
    {
        g.setColour (p.focus);
        g.drawRoundedRectangle (area.toFloat().reduced (0.5f), cornerRadius, 1.0f);
    }

    area = area.withTrimmedLeft (2).withTrimmedRight (2);
    const auto muted = isHighlighted ? p.text : p.textMuted;
    namespace names = words::masterStrip::names;

    g.setColour (muted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (names::unit, area.removeFromTop (14), juce::Justification::centredLeft, false);

    g.setColour (p.textBright);
    g.setFont (LookAndFeel::getNumberFont (TextSize::title).boldened());
    g.drawText (readings[0], area.removeFromTop (21), juce::Justification::centredLeft, false);

    const std::pair<juce::String, const juce::String&> lines[] { { names::shortTerm, readings[1] },
                                                                 { names::momentary, readings[2] },
                                                                 { names::truePeak, readings[3] } };

    for (const auto& [name, reading] : lines)
    {
        const auto line = area.removeFromTop (14);
        g.setColour (muted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (name, line, juce::Justification::centredLeft, false);
        g.setColour (p.text);
        g.setFont (LookAndFeel::getNumberFont (TextSize::small));
        g.drawText (reading, line, juce::Justification::centredRight, false);
    }
}

//==============================================================================
MasterStrip::MasterStrip (CommandBridge& bridge, ProjectContext& projectContext)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 5.0),
      context (projectContext),
      effects (projectContext, bridge),
      volume (words::masterStrip::masterVolume, words::masterStrip::masterLevel, decibelsToFaderPosition (0.0f),
              FaderScale::Marks::numbered),
      loudness (projectContext)
{
    setTitle (words::masterStrip::master);
    nameLabel.setText (words::masterStrip::master, juce::dontSendNotification);
    nameLabel.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    nameLabel.setBorderSize ({});
    nameLabel.setInterceptsMouseClicks (false, false);

    showAsDecibels (volume.fader);
    volume.fader.setTooltip (words::masterStrip::volumeTooltip);
    volume.onMoved = [this] { volumeNumber.update(); };

    deviceView.setTitle (words::masterStrip::devices); // what a screen reader says as the keys go to it, to scroll it
    deviceView.setViewedComponent (&effects, false);
    deviceView.setScrollBarsShown (true, false);
    deviceView.setScrollBarThickness (Space::xs);

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &peakNumber, &deviceView, &volume, &volumeNumber, &loudness })
        addAndMakeVisible (c);

    context.addListener (this);
    showProject();
}

MasterStrip::~MasterStrip()
{
    removeAllChildren(); // while it is whole (InUse.h)
    context.removeListener (this);
    setLookAndFeel (nullptr);
}

void MasterStrip::showProject()
{
    effects.setMaster();
    volumeAttachment.setParameter (getMasterVolume (context));
    volume.meter.setSource (getMasterLevel (context));
    peakNumber.update();
    showEffects();

    if (isShowing()) // else at its first tick once it shows (docs/archive/performance-audit.md, U5)
        tick();
}

void MasterStrip::showEffects()
{
    const auto height = effects.getPreferredHeight();
    const auto scrolls = height > deviceView.getHeight();
    effects.setSize (std::max (1, deviceView.getWidth() - (scrolls ? deviceView.getScrollBarThickness() : 0)), height);
}

void MasterStrip::songChanged (const SongChanges& changes)
{
    if (changes.devices)
    {
        effects.refresh();
        showEffects();
    }
}

void MasterStrip::updateInUse()
{
    const auto used = use.isInUse();

    if (const auto now = context.hasProject() && (selected || used); inUse != now)
    {
        inUse = now;
        effects.setAddShown (inUse);
        showEffects();
    }
}

void MasterStrip::focusOfChildComponentChanged (FocusChangeType cause)
{
    use.focusChanged (cause);
    updateInUse();
}

std::optional<Lift> MasterStrip::getLift() const
{
    return selected ? std::optional (Lift::selected) : shownBelow ? std::optional (Lift::shown) : std::nullopt;
}

void MasterStrip::updateLift()
{
    setLookAndFeel (findLiftedLook (*this, getLift()));
}

void MasterStrip::mouseDown (const juce::MouseEvent&)
{
    if (context.hasProject())
        context.getSongSelection().selectOnly (getMasterTrack (context));
}

void MasterStrip::tick()
{
    volumeAttachment.update();
    volumeNumber.update();
    loudness.update();
    effects.updateCurves();
    updateInUse(); // a menu closed, the pointer elsewhere
    peakNumber.update();
}

void MasterStrip::paint (juce::Graphics& g)
{
    // A plate as a channel's, its mark in a neutral colour, as the master has none of its own.
    drawStripPlate (g, *this, getLift());
    drawStripMark (g, *this, getPalette (*this).textMuted, selected);

    if (dropping) // while an effect from the browser is dragged over it
        drawStripOutline (g, *this, true);
}

bool MasterStrip::isInterestedInDragSource (const SourceDetails& details)
{
    if (! context.hasProject())
        return false;

    // An effect, or a preset of one or of a container, whose file says so: read once a drag, whose description is an object of
    // its own (juce::var would compare what two hold), as this is asked at each move of the mouse and, at an edge of the
    // mixer, at each frame (input/DropScroll.h).
    if (const auto preset = getDraggedPreset (details.description))
    {
        if (presetAsked.getObject() != details.description.getObject())
        {
            const auto info = readPresetInfo (*preset);
            presetAsked = details.description;
            presetTaken = info.has_value() && info->kind != PresetKind::track && ! info->isInstrument;
        }

        return presetTaken;
    }

    const auto device = getDraggedDevice (details.description);
    return device.has_value() && ! device->isInstrument;
}

void MasterStrip::setSelected (bool isSelected)
{
    if (selected != isSelected)
    {
        selected = isSelected;
        updateLift();
        updateInUse();
        repaint();
    }
}

void MasterStrip::setShownBelow (bool isShown)
{
    if (shownBelow != isShown)
    {
        shownBelow = isShown;
        updateLift();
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
    // As a channel's, its fader level with theirs; the loudness from the foot, where a channel has its output and its pan, and
    // the effects over it.
    const StripLayout layout (getLocalBounds(), MeterFader::getWidthFor (FaderScale::Marks::numbered));
    nameLabel.setBounds (layout.title);
    peakNumber.setBounds (layout.peak);
    volume.setBounds (layout.fader);
    volumeNumber.setBounds (layout.volume);

    auto rows = layout.rows.withBottom (layout.pan.getBottom());
    loudness.setBounds (rows.removeFromBottom (LoudnessReadout::height));
    rows.removeFromBottom (Space::xs);
    deviceView.setBounds (rows);
    showEffects();
}

} // namespace phazite::ui
