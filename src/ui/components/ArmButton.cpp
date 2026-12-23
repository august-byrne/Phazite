// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ArmButton.h"
#include "PowerSwitch.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/transport/RecordingModel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-components.h>

#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

ArmButton::ArmButton (ProjectContext& projectContext)
    : juce::Button (words::armButton::arm),
      DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      context (projectContext)
{
    setButtonIntent (*this, ButtonIntent::toggle);
    setTitle (words::armButton::arm);
    setComponentID ("track.arm"); // what lessons point at (Lessons::Step::target)
    setMouseClickGrabsKeyboardFocus (false);
}

void ArmButton::setTrack (TrackID id)
{
    track = id;
    update();
}

void ArmButton::update()
{
    const auto wasShown = shown, wasMidi = midi, wasRecording = recording;
    const auto audio = track.isValid() && hasAudioArm (context, track); // armed and then given notes too, to disarm
    midi = ! audio && track.isValid() && canRecordMidi (context, track);
    const auto armed = audio ? isArmed (context, track) : midi && isMidiArmed (context, track);
    shown = (audio || midi) && (armed || ! takesInOnly (context, track)); // an input makes one of those a track like any other
    const auto input = audio ? getTrackInput (context, track) : juce::String();
    recording = shown && isRecordingOnto (context, track);
    const auto changed =
        armed != getToggleState() || input != shownInput || shown != wasShown || midi != wasMidi || recording != wasRecording;
    shownInput = input;
    setToggleState (armed, juce::dontSendNotification);

    // Lessons about recording audio point at the switches of tracks that record an input.
    setComponentID (midi ? "track.armMidi" : "track.arm");

    if (midi)
        setTooltip (armed ? words::armButton::tooltips::midiArmed : words::armButton::tooltips::midiNotArmed);
    else
        setTooltip (input.isEmpty() ? juce::String (words::armButton::tooltips::chooseInput)
                                    : juce::String (words::armButton::tooltips::recordsInput (describeInput (input))));

    if (changed)
    {
        repaint();

        if (onChange != nullptr)
            onChange();
    }
}

void ArmButton::tick()
{
    // Cheap, and only while it shows: arming elsewhere, or another track taking live MIDI, shows here.
    if (! shown)
        return;

    const auto armed = midi ? isMidiArmed (context, track) : isArmed (context, track);

    if (armed != getToggleState() || (! midi && getTrackInput (context, track) != shownInput)
        || isRecordingOnto (context, track) != recording)
        update();
}

void ArmButton::clicked (const juce::ModifierKeys& mods)
{
    if (! shown)
        return;

    // A track with an instrument: live MIDI plays it, armed; or, armed, it stops recording onto it.
    if (midi)
    {
        setMidiArmed (context, track, ! isMidiArmed (context, track));
        update();
        return;
    }

    if (mods.isPopupMenu() || getTrackInput (context, track).isEmpty())
    {
        showMenu (mods.isPopupMenu());
        return;
    }

    setArmed (context, track, ! isArmed (context, track));
    update();
}

void ArmButton::showMenu (bool atPointer)
{
    if (! shown || midi)
        return;

    // Its items act on the track by ID (a menu that outlives the button still works), and show it after if it is still there.
    auto& projectContext = context;
    const auto id = track;
    const auto done = [safe = juce::Component::SafePointer<ArmButton> (this)]
    {
        if (safe != nullptr)
            safe->update();
    };

    juce::PopupMenu menu;
    menu.addSectionHeader (words::armButton::menu::input);
    addInputItems (menu, context, track, done);
    menu.addSectionHeader (words::armButton::menu::hearTheInput);
    const auto monitoring = getInputMonitoring (context, track);

    for (const auto& [name, choice] : { std::pair { words::armButton::menu::whileArmed, InputMonitoring::whileArmed },
                                        std::pair { words::armButton::menu::always, InputMonitoring::always },
                                        std::pair { words::armButton::menu::never, InputMonitoring::never } })
        menu.addItem (juce::String (name), true, monitoring == choice,
                      [&projectContext, id, done, choice]
                      {
                          setInputMonitoring (projectContext, id, choice);
                          done();
                      });

    menu.addSeparator();
    menu.addItem (words::armButton::menu::armOnlyThisTrack, getTrackInput (context, track).isNotEmpty(), false,
                  [&projectContext, id, done]
                  {
                      armOnly (projectContext, id);
                      done();
                  });

    menu.showMenuAsync (atPointer ? getContextMenuOptions (*this) : juce::PopupMenu::Options().withTargetComponent (this));
}

void addInputItems (juce::PopupMenu& menu, ProjectContext& context, TrackID track, std::function<void()> done)
{
    const auto current = getTrackInput (context, track);
    const auto last = getLastInput (context);
    auto inputs = getAudioInputs (context);
    std::stable_partition (inputs.begin(), inputs.end(), [&last] (const AudioInput& input) { return input.id == last; });

    if (inputs.empty())
        menu.addItem (words::armButton::menu::noAudioInputs, false, false, nullptr);

    const auto choose = [&context, track, then = std::move (done)] (const juce::String& input)
    {
        setTrackInput (context, track, input);

        if (input.isNotEmpty())
            setArmed (context, track, true);

        if (then != nullptr)
            then();
    };

    for (const auto& input : inputs)
        menu.addItem (input.name, true, input.id == current, [choose, id = input.id] { choose (id); });

    menu.addItem (words::armButton::menu::noInput, true, current.isEmpty(), [choose] { choose ({}); });
}

void ArmButton::setMarkInk (std::optional<juce::Colour> ink)
{
    if (ink != markInk)
    {
        markInk = ink;
        repaint();
    }
}

void ArmButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    paintArmLamp (g, *this, getToggleState(), isHighlighted, isDown, markInk);
}

void paintArmLamp (juce::Graphics& g, const juce::Component& component, bool armed, bool isHighlighted, bool isDown,
                   std::optional<juce::Colour> markInk)
{
    const auto& p = getPalette (component);
    const auto bounds = component.getLocalBounds().toFloat();

    // A lamp (ui/theme/Materials.h), a pair with the track's switch beside it in bounds as large, its light as large as the
    // switch's key (PowerSwitch.h: getSwitchKey()). Lit: a red disc, as record buttons are; off: its ring with a dot inside, the
    // record sign, in the ink of the surface it sits on, muted (Materials.h), as the switch's symbol out is. Outlined in the
    // focus colour while it has the keyboard, as a key is.
    drawLamp (g, getLook (component), p,
              { .holder = { .enabled = component.isEnabled(),
                            .over = isHighlighted,
                            .down = isDown,
                            .on = armed,
                            .focused = isDrawnFocused (component) },
                .holderShape = MaterialShape::rounded (bounds, cornerRadius),
                .light = getSwitchKey (component.getLocalBounds()).toFloat(),
                .bounds = bounds,
                .colour = p.danger,
                .lit = armed,
                .hot = isHighlighted,
                .markInk = markInk });
}

juce::String describeArmedInput (const ProjectContext& context, TrackID id)
{
    juce::String source;

    if (isArmed (context, id))
        source = describeInput (getTrackInput (context, id));
    else if (isMidiArmed (context, id))
        source = words::armButton::armedInput::midi;
    else
        return {};

    return isRecordingOnto (context, id) ? juce::String (words::armButton::armedInput::recording (source)) : source;
}
} // namespace phazite::ui
