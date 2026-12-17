// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's keys, velocity lane and transform bar.
#include "DrumRows.h"
#include "PianoRollParts.h"
#include "ui/components/WheelLatch.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <map>
#include <unordered_map>
#include <unordered_set>

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-pianoroll.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::pianoroll;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int velocityHitDistance = 4; // pixels from a note's start that the velocity lane counts as on it
    constexpr int velocityPerNotch = 4;    // the wheel over the velocity lane
} // namespace

//==============================================================================
// The velocity lane's drags, each from the press, one undo step ("Change Velocity"). Across the lane: the velocities of the
// notes under the mouse follow it, of the selected ones if any are there.
struct PianoRoll::VelocityLane::DrawVelocities : public TimelineDrag
{
    explicit DrawVelocities (VelocityLane& l)
        : lane (l)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        const auto velocity = lane.velocityAt (e.position.y);
        setNoteVelocities (lane.roll.context, lane.getNotesAt (e.position.x), velocity);
        lane.roll.setNextNote (lane.roll.lastLength, velocity); // new notes get the velocity set last
        lane.repaint();
        return true;
    }

    VelocityLane& lane;
};

// From a selected note's bar: every selected note's velocity moves by as much as the pointer, as Logic Pro's Velocity tool
// moves them, as far as every one can go, so that their differences stay; notes with the same velocity change together.
struct PianoRoll::VelocityLane::ShiftVelocities : public TimelineDrag
{
    ShiftVelocities (VelocityLane& l, float pressedAtY)
        : lane (l),
          before (l.roll.getAllNotes()),
          pressY (pressedAtY)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        const auto selected = lane.roll.getSelectedNoteRefs();
        auto change = lane.velocityAt (e.position.y) - lane.velocityAt (pressY);
        std::map<int, std::vector<NoteRef>> byVelocity;

        for (const auto& note : before)
        {
            if (selected.contains (note.getRef()))
            {
                change = juce::jlimit (1 - note.velocity, 127 - note.velocity, change);
                byVelocity[note.velocity].push_back (note.getRef());
            }
        }

        for (const auto& [velocity, notes] : byVelocity)
            setNoteVelocities (lane.roll.context, notes, velocity + change);

        lane.repaint();
        return true;
    }

    VelocityLane& lane;
    const std::vector<NoteData> before; // the notes as they were when it began
    const float pressY;
};

// The right button: a straight ramp from where it went down to the pointer, as in FL Studio: the velocities of the notes
// between (of the selected ones, if any is selected). The others are as they were when it began.
struct PianoRoll::VelocityLane::RampVelocities : public TimelineDrag
{
    RampVelocities (VelocityLane& l, juce::Point<float> pressedAt)
        : lane (l),
          before (l.roll.getAllNotes()),
          rampStart (pressedAt),
          rampEnd (pressedAt)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        rampEnd = e.position;
        const auto& timeline = lane.roll.getView();
        const auto selected = lane.roll.getSelectedNoteRefs();
        const auto left = std::min (rampStart.x, rampEnd.x) - (float) velocityHitDistance;
        const auto right = std::max (rampStart.x, rampEnd.x) + (float) velocityHitDistance;
        const auto width = rampEnd.x - rampStart.x;
        std::unordered_map<NoteRef, int> now;

        for (const auto& note : lane.roll.getAllNotes())
            now[note.getRef()] = note.velocity;

        std::map<int, std::vector<NoteRef>> byVelocity;

        for (const auto& note : before)
        {
            const auto x = (float) timeline.beatToX (note.start);
            auto velocity = note.velocity;

            if (x >= left && x <= right && (selected.empty() || selected.contains (note.getRef())))
            {
                const auto along = std::abs (width) < 1.0f ? 1.0f : juce::jlimit (0.0f, 1.0f, (x - rampStart.x) / width);
                velocity = lane.velocityAt (rampStart.y + (rampEnd.y - rampStart.y) * along);
            }

            if (const auto found = now.find (note.getRef()); found != now.end() && found->second != velocity)
                byVelocity[velocity].push_back (note.getRef());
        }

        for (const auto& [velocity, notes] : byVelocity)
            setNoteVelocities (lane.roll.context, notes, velocity);

        lane.repaint();
        return true;
    }

    VelocityLane& lane;
    const std::vector<NoteData> before; // the notes as they were when it began
    const juce::Point<float> rampStart;
    juce::Point<float> rampEnd; // the pointer: the lane draws the line between
};

//==============================================================================
PianoRoll::Keys::Keys (PianoRoll& r)
    : roll (r)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::keyboard::title);
    setDescription (words::keyboard::description);
}

void PianoRoll::Keys::selectPitches (int from, int to)
{
    // As in Live and Logic Pro: the shown notes of these pitches, with those selected before when Ctrl or Shift was held.
    const auto low = std::min (from, to), high = std::max (from, to);
    auto notes = selectionBefore;
    std::unordered_set<NoteRef> chosen (notes.begin(), notes.end());

    for (const auto& note : roll.getDrawnNotes().notes) // as painted, the song's as it is now
        if (note.pitch >= low && note.pitch <= high && chosen.insert (note.getRef()).second)
            notes.push_back (note.getRef());

    roll.selectNotes (notes, false);
}

void PianoRoll::Keys::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surfaceRaised);

    const auto height = roll.getRowHeight();
    const auto first = std::max (0, roll.getRowAt (0));
    const auto last = roll.getRowAt (getHeight() - 1) >= 0 ? roll.getRowAt (getHeight() - 1) : roll.getNumRows() - 1;

    // Keys that look like a piano's in every theme.
    const auto white = getWhiteKeyColour (p);
    const auto black = getBlackKeyColour (p);

    for (auto row = first; row <= last && row < roll.getNumRows(); ++row)
    {
        const auto pitch = roll.getPitchForRow (row);
        auto area = juce::Rectangle<int> (0, roll.getRowTop (row), getWidth(), height);
        const auto playing = pitch == playingPitch;

        if (roll.drumMode)
        {
            g.setColour (playing ? p.accent.withAlpha (0.4f) : (row % 2 == 0 ? p.surface : p.surfaceRaised));
            g.fillRect (area);
            g.setColour (row == draggedRow ? p.accent : p.text);
            g.setFont (juce::FontOptions (TextSize::small));
            g.drawText (roll.drumRows[(size_t) row].name, area.reduced (Space::xs, 0), juce::Justification::centredLeft, true);
            g.setColour (p.border);
            g.fillRect (area.removeFromBottom (1));
            continue;
        }

        // A black key covers the left of its row. On its right, the white keys beside it meet, each reaching halfway
        // into its row, as on a piano; where two white keys meet without one between (E and F, B and C), a line parts
        // them right across.
        const auto whiteColour = [this, &p, white] (int key) { return key == playingPitch ? p.accent : white; };
        const auto blackWidth = getWidth() * 2 / 3;

        if (juce::MidiMessage::isMidiNoteBlack (pitch))
        {
            const auto right = area.withTrimmedLeft (blackWidth);
            g.setColour (playing ? p.accent : black);
            g.fillRect (area.withWidth (blackWidth));
            g.setColour (whiteColour (pitch + 1));
            g.fillRect (right.withHeight (height / 2));
            g.setColour (whiteColour (pitch - 1));
            g.fillRect (right.withTrimmedTop (height / 2));
            g.setColour (p.border);
            g.fillRect (right.withTrimmedTop (height / 2).withHeight (1));
        }
        else
        {
            g.setColour (whiteColour (pitch));
            g.fillRect (area);

            if (pitch == 0 || ! juce::MidiMessage::isMidiNoteBlack (pitch - 1))
            {
                g.setColour (p.border);
                g.fillRect (area.removeFromBottom (1));
            }
        }

        // C4 is middle C, as on the top bar's keyboard button.
        if (pitch % 12 == 0 && height >= 9)
        {
            g.setColour (getInkFor (white).withAlpha (0.8f));
            g.setFont (juce::FontOptions (TextSize::small)); // never smaller (LookAndFeel::getTextSizeFor())
            g.drawText (juce::MidiMessage::getMidiNoteName (pitch, true, true, 4), area.reduced (Space::xs, 0),
                        juce::Justification::centredRight, false);
        }
    }

    // Where a dragged drum would go.
    if (dropRow >= 0)
    {
        g.setColour (p.accent);
        g.fillRect (0, roll.getRowTop (dropRow) - 1, getWidth(), 3);
    }

    g.setColour (p.border);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
}

void PianoRoll::Keys::mouseDown (const juce::MouseEvent& e)
{
    const auto row = roll.getRowAt (e.y);
    const auto pitch = roll.getPitchForRow (row);
    const auto shown = roll.getClips();

    if (pitch < 0 || shown.empty() || e.mods.isMiddleButtonDown())
        return;

    if (e.mods.isPopupMenu())
    {
        // Drum mode: hide this drum's row, or show them all again.
        if (const auto track = roll.getTrack(); track.isValid() && roll.drumMode)
        {
            juce::PopupMenu menu;
            const juce::Component::SafePointer<Keys> safeThis (this);

            menu.addItem (words::keyboard::drumMenu::hide (roll.drumRows[(size_t) row].name),
                          [safeThis, track, pitch]
                          {
                              if (safeThis != nullptr)
                              {
                                  hideDrumRow (safeThis->roll.context, track, pitch);
                                  safeThis->roll.clipsChanged();
                              }
                          });

            menu.addItem (words::keyboard::drumMenu::showAll,
                          [safeThis, track]
                          {
                              if (safeThis != nullptr)
                              {
                                  showAllDrumRows (safeThis->roll.context, track);
                                  safeThis->roll.clipsChanged();
                              }
                          });

            menu.showMenuAsync (juce::PopupMenu::Options());
        }

        return;
    }

    playingPitch = pitch;
    roll.audition (shown.front(), pitch, roll.lastVelocity);
    addsToSelection = e.mods.isCommandDown() || e.mods.isShiftDown();
    selectionBefore = addsToSelection ? roll.getSelectedRefsHere() : std::vector<NoteRef>();

    // A drum's hits are selected when the mouse goes up without moving its row; a key's notes at once.
    if (roll.drumMode)
    {
        draggedRow = row;
    }
    else
    {
        pressedPitch = pitch;
        selectPitches (pitch, pitch);
    }

    repaint();
}

void PianoRoll::Keys::mouseDrag (const juce::MouseEvent& e)
{
    const auto row = roll.getRowAt (e.y);

    // Drum mode: dragging a row moves it; the line shows where.
    if (roll.drumMode && draggedRow >= 0)
    {
        const auto target = juce::jlimit (0, roll.getNumRows(), (e.y + roll.scrollY + roll.getRowHeight() / 2) / roll.getRowHeight());
        dropRow = target != draggedRow && target != draggedRow + 1 ? target : -1;
        repaint();
        return;
    }

    // Piano: sliding along the keys plays each one, and selects the notes of the keys from the one pressed to it.
    if (const auto pitch = roll.getPitchForRow (row); pitch >= 0 && pitch != playingPitch)
    {
        if (const auto shown = roll.getClips(); ! shown.empty())
        {
            playingPitch = pitch;
            roll.audition (shown.front(), pitch, roll.lastVelocity);

            if (pressedPitch >= 0)
                selectPitches (pressedPitch, pitch);

            repaint();
        }
    }
}

void PianoRoll::Keys::mouseUp (const juce::MouseEvent&)
{
    roll.stopAudition();

    if (const auto track = roll.getTrack(); track.isValid() && roll.drumMode && draggedRow >= 0)
    {
        const auto note = roll.drumRows[(size_t) draggedRow].note;

        if (dropRow >= 0)
        {
            setDrumRowOrder (roll.context, track,
                             getDrumOrderAfterMove (roll.drumRows, note, dropRow > draggedRow ? dropRow - 1 : dropRow));
            roll.clipsChanged();
        }
        else
        {
            selectPitches (note, note);
        }
    }

    playingPitch = pressedPitch = draggedRow = dropRow = -1;
    selectionBefore.clear();
    repaint();
}

//==============================================================================
PianoRoll::VelocityLane::VelocityLane (PianoRoll& r)
    : roll (r)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::shared::velocity);
    setDescription (words::velocityLane::description);
    setWantsKeyboardFocus (true); // a press here gives the piano roll the keys: Escape takes the drag back
}

int PianoRoll::VelocityLane::velocityAt (float y) const
{
    const auto usable = std::max (1.0f, (float) getHeight() - 4.0f);
    return juce::jlimit (1, 127, juce::roundToInt (127.0f * (1.0f - (y - 2.0f) / usable)));
}

void PianoRoll::VelocityLane::paint (juce::Graphics& g)
{
    // On the editor's canvas, the ground of the note grid's rows out of the key, with its clips' places and its grid's lines, as
    // part of its time line rather than the panel's plate round it: what the piano roll keeps of the song (PianoRoll::ShownSong).
    const auto& p = getPalette (*this);
    g.fillAll (getRowGround (p, false));
    const auto& timeline = roll.getView();

    if (roll.hasProject())
    {
        const auto area = g.getClipBounds();

        for (const auto& clip : roll.shownSong.clips)
            paintClipPlace (g, *this, timeline, clip.range, clip.colour, area);

        paintGridLines (g, roll, area);
    }

    // Lines at a quarter, half and three quarters of the full velocity.
    g.setColour (p.border.withMultipliedAlpha (0.5f));

    for (const auto fraction : { 0.25f, 0.5f, 0.75f })
        g.fillRect (0.0f, 2.0f + ((float) getHeight() - 4.0f) * (1.0f - fraction), (float) getWidth(), 1.0f);

    const auto usable = (float) getHeight() - 4.0f;
    const auto& [notes, colours, selected] = roll.getDrawnNotes();
    auto inks = getTrackHues (*this); // once a paint, not once a note: each colour's ink on its clips' wash (getLaneMarkInk())

    for (auto& ink : inks)
        ink = getLaneMarkInk (p, ink);

    for (const auto& note : notes)
    {
        const auto x = (float) timeline.beatToX (note.start);

        if (x < -4.0f || x > (float) getWidth() + 4.0f)
            continue;

        const auto height = usable * (float) note.velocity / 127.0f;
        const auto top = 2.0f + usable - height;
        const auto found = colours.find (note.clip);
        auto colour = selected.contains (note.getRef()) ? p.accent : (found != colours.end() ? inks[(size_t) found->second] : p.textMuted);

        if (note.muted)
            colour = colour.withAlpha (0.4f);

        // The stem on the screen's pixels, rounded where the note is in the song (TimelineView::beatToEdge()) so that it moves
        // with the song as it scrolls, and the ball centred on it.
        const auto left = (float) timeline.beatToEdge (note.start, g.getInternalContext().getPhysicalPixelScaleFactor())
                          - snapToPixels (g, VelocityTint::stem / 2.0f);
        const auto centre = left + VelocityTint::stem / 2.0f;
        g.setColour (colour);
        g.fillRect (left, snapToPixels (g, top), VelocityTint::stem, height);
        g.fillEllipse (juce::Rectangle<float> (VelocityTint::ball, VelocityTint::ball).withCentre ({ centre, top }));
    }

    // The ramp being drawn.
    if (const auto* ramp = gesture != nullptr ? dynamic_cast<const RampVelocities*> (gesture->getDrag()) : nullptr)
    {
        g.setColour (p.accent);
        g.drawLine ({ ramp->rampStart, ramp->rampEnd }, VelocityTint::stem);
    }
}

std::vector<NoteRef> PianoRoll::VelocityLane::getNotesAt (float x) const
{
    const auto& timeline = roll.getView();
    const auto selected = roll.getSelectedNoteRefs();
    std::vector<NoteRef> atMouse, selectedAtMouse;

    for (const auto& note : roll.getDrawnNotes().notes) // as painted, the song's as it is now
    {
        if (std::abs ((float) timeline.beatToX (note.start) - x) <= (float) velocityHitDistance)
        {
            atMouse.push_back (note.getRef());

            if (selected.contains (note.getRef()))
                selectedAtMouse.push_back (note.getRef());
        }
    }

    return selectedAtMouse.empty() ? atMouse : selectedAtMouse;
}

void PianoRoll::VelocityLane::mouseDown (const juce::MouseEvent& e)
{
    endBurst();

    if (! roll.hasProject() || roll.getClips().empty() || e.mods.isMiddleButtonDown())
        return;

    const auto selected = roll.getSelectedNoteRefs();
    const auto atMouse = getNotesAt (e.position.x);
    gesture = std::make_unique<TimelineGesture>();
    gesture->beginStep (roll.context, words::noteGrid::steps::changeVelocity);

    // The right button draws a straight ramp across the notes, as in FL Studio.
    if (e.mods.isPopupMenu())
    {
        gesture->begin (std::make_unique<RampVelocities> (*this, e.position));
        gesture->move (e);
        return;
    }

    // From a selected note's bar, every selected note's velocity moves by as much, as Logic Pro's Velocity tool moves them;
    // elsewhere, the velocities under the mouse follow it.
    if (std::any_of (atMouse.begin(), atMouse.end(), [&selected] (NoteRef note) { return selected.contains (note); }))
    {
        gesture->begin (std::make_unique<ShiftVelocities> (*this, e.position.y));
        return;
    }

    gesture->begin (std::make_unique<DrawVelocities> (*this));
    gesture->move (e);
}

void PianoRoll::VelocityLane::mouseDrag (const juce::MouseEvent& e)
{
    if (gesture != nullptr && gesture->startIfFarEnough (e))
        gesture->move (e);
}

void PianoRoll::VelocityLane::mouseUp (const juce::MouseEvent& e)
{
    if (gesture != nullptr)
        gesture->finish (e);

    gesture = nullptr;       // the drag's undo step is done
    roll.updateLaneButton(); // which waited for the drag's end
    repaint();
}

void PianoRoll::VelocityLane::cancelDrag()
{
    if (gesture == nullptr)
        return;

    gesture->cancel (roll.context);
    gesture = nullptr;
    roll.updateLaneButton(); // which waited for the drag's end
    repaint();
}

void PianoRoll::VelocityLane::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& details)
{
    // The wheel raises or lowers the velocities of the notes under the pointer (the selected ones, if it is on any), a burst
    // of it one undo step. Elsewhere in the lane, sideways, or with a modifier, it scrolls and zooms, as over the notes: a
    // scroll that passed over the lane changed every selected note's velocity, unseen (known bug 55 until 2026-11-14).
    const auto notes = roll.hasProject() ? getNotesAt (e.position.x) : std::vector<NoteRef>();

    if (e.mods.isCommandDown() || e.mods.isShiftDown() || e.mods.isAltDown() || notes.empty()
        || std::abs (details.deltaX) > std::abs (details.deltaY))
    {
        endBurst();
        juce::Component::mouseWheelMove (e, details); // the piano roll's
        return;
    }

    // A turn of the wheel begun elsewhere, scrolling the piano roll, goes on past the stems that slid under the pointer.
    if (! WheelLatch::mayTake (*this, e, details))
    {
        endBurst();
        juce::Component::mouseWheelMove (e, details); // NOLINT(bugprone-parent-virtual-call)
        return;
    }

    // A trackpad's momentum after the fingers lift changes nothing: only what the hand turned does.
    if (details.isInertial)
        return;

    // By whole notches: a trackpad's parts of one are added up, rather than each moving the velocities a whole step, which ran
    // them to 127 or 1 in a short scroll.
    if (const auto notches = takeWheelSteps (details.deltaY, 1.0, wheelRest); notches != 0)
        wheel.change (notes, notches * velocityPerNotch);

    startTimer (wheelRestMilliseconds);
}

void PianoRoll::VelocityLane::endBurst()
{
    stopTimer();
    wheel.end();
}

void PianoRoll::VelocityLane::timerCallback()
{
    endBurst();
}

void PianoRoll::VelocityLane::mouseExit (const juce::MouseEvent&)
{
    endBurst();
}

void PianoRoll::VelocityLane::endDrag()
{
    endBurst();
    gesture = nullptr;
}

//==============================================================================
PianoRoll::TransformBar::TransformBar (PianoRoll& r)
    : roll (r),
      first (juce::Slider::LinearHorizontal, words::transformBar::amountTitle, 0.0),
      second (juce::Slider::LinearHorizontal, words::transformBar::amountTitle, 0.0),
      applyButton (words::transformBar::apply),
      cancelButton (::phazite::text::ui::components::buttons::cancel)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::transformBar::title);
    title.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    info.setFont (juce::FontOptions (TextSize::small));

    for (auto* slider : { &first, &second })
    {
        slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, controlHeight - Space::xs);
        slider->onValueChange = [this] { controlsChanged(); };
        slider->onDragCancelled = [this] { controlsChanged(); }; // Escape: the preview with the value from before the drag
    }

    setButtonIntent (option, ButtonIntent::toggle);
    option.onClick = [this] { controlsChanged(); };
    setButtonIntent (applyButton, ButtonIntent::act);
    applyButton.onClick = [this] { roll.applyTransform(); };
    setButtonIntent (cancelButton, ButtonIntent::act);
    cancelButton.onClick = [this] { roll.closeTransform(); };

    for (auto* c : std::initializer_list<juce::Component*> { &title, &info, &first, &second, &option, &applyButton, &cancelButton })
        addAndMakeVisible (c);
}

void PianoRoll::TransformBar::show (const Transform& shown)
{
    namespace names = words::transformBar::names;
    namespace infos = words::transformBar::infos;
    namespace settings = words::transformBar::settings;

    const auto gridName = roll.hasProject() ? describeGridStep (roll.getGridStep()) : juce::String();

    // Each kind uses the controls it needs; the values come from the settings used last.
    const auto setUp = [] (ValueSlider& slider, const juce::String& name, double min, double max, double step, double value,
                           std::function<juce::String (double)> toText)
    {
        slider.setTitle (name);
        slider.setRange (min, max, step);
        slider.textFromValueFunction = std::move (toText);
        slider.setValue (value, juce::dontSendNotification);
        slider.updateText();
        slider.setVisible (true);
    };

    const auto percent = [] (double value) { return juce::String (units::percent (juce::roundToInt (value))); };
    const auto length = [] (double beats) { return describeNoteLength (BeatDuration::fromBeats (beats)); };
    first.setVisible (false);
    second.setVisible (false);
    option.setVisible (false);
    option.setEnabled (true);

    switch (shown.kind)
    {
        case Transform::Kind::quantize:
            title.setText (names::quantize, juce::dontSendNotification);
            info.setText (infos::quantize (gridName), juce::dontSendNotification);
            setUp (first, settings::strength, 0.0, 100.0, 1.0, shown.quantize.strength * 100.0, percent);
            setUp (second, settings::swing, 0.0, 100.0, 1.0, shown.quantize.swing * 100.0, percent);
            option.setButtonText (settings::endsToo);
            option.setToggleState (shown.quantize.ends, juce::dontSendNotification);
            option.setVisible (true);
            break;

        case Transform::Kind::legato:
            title.setText (names::legato, juce::dontSendNotification);
            info.setText (infos::legato, juce::dontSendNotification);
            setUp (first, settings::gap, 0.0, 0.5, 1.0 / 64.0, shown.legatoGapBeats,
                   [] (double beats) { return juce::String (units::beats::partOfOne (juce::String (beats, 3))); });
            break;

        case Transform::Kind::chop:
            title.setText (names::chop, juce::dontSendNotification);
            info.setText (infos::chop (gridName), juce::dontSendNotification);
            break;

        case Transform::Kind::strum:
            title.setText (names::strum, juce::dontSendNotification);
            info.setText (infos::strum, juce::dontSendNotification);
            setUp (first, settings::step, 0.0, 0.25, 1.0 / 128.0, shown.strum.stepBeats, length);
            option.setButtonText (settings::fromTop);
            option.setToggleState (shown.strum.down, juce::dontSendNotification);
            option.setVisible (true);
            break;

        case Transform::Kind::humanize:
            title.setText (names::humanize, juce::dontSendNotification);
            info.setText (infos::humanize, juce::dontSendNotification);
            setUp (first, settings::timing, 0.0, 0.125, 1.0 / 256.0, shown.humanize.timingBeats,
                   [length] (double beats) { return juce::String (settings::upTo (length (beats))); });
            setUp (second, words::shared::velocity, 0.0, 40.0, 1.0, shown.humanize.velocity,
                   [] (double velocity) { return juce::String (settings::upTo (juce::roundToInt (velocity))); });
            break;

        case Transform::Kind::arpeggiate:
            title.setText (names::arpeggiate, juce::dontSendNotification);
            info.setText (infos::arpeggiate (gridName), juce::dontSendNotification);
            setUp (first, settings::gate, 10.0, 100.0, 1.0, shown.arpeggio.gate * 100.0, percent);
            setUp (second, settings::order, 0.0, 2.0, 1.0, (double) static_cast<int> (shown.arpeggio.order),
                   [] (double order)
                   {
                       const auto index = juce::roundToInt (order);
                       return index == 0   ? juce::String (settings::up)
                              : index == 1 ? juce::String (settings::down)
                                           : juce::String (settings::upAndDown);
                   });
            break;

        case Transform::Kind::transpose:
        default:
            title.setText (names::transpose, juce::dontSendNotification);
            info.setText ({}, juce::dontSendNotification);
            setUp (first, shown.transposeInKey ? settings::steps : settings::semitones, -24.0, 24.0, 1.0, shown.transposeSteps,
                   [] (double steps)
                   {
                       const auto whole = juce::roundToInt (steps);
                       return steps > 0.0 ? juce::String (units::raised (whole)) : juce::String (whole);
                   });
            // In steps of the track's key, if it has one.
            {
                const auto key = roll.getKey();
                option.setButtonText (key.has_value() ? juce::String (settings::inKey (describeKey (*key)))
                                                      : juce::String (settings::noKey));
                option.setEnabled (key.has_value());
                option.setToggleState (shown.transposeInKey && key.has_value(), juce::dontSendNotification);
            }

            option.setVisible (true);
            break;
    }

    applyButton.setTooltip (words::transformBar::applyTooltip);
    cancelButton.setTooltip (words::transformBar::cancelTooltip);
    resized();
}

void PianoRoll::TransformBar::controlsChanged()
{
    // A change a control sends after the bar closed (a slider's asynchronous one) would change the settings it put back.
    if (! roll.transformOpen)
        return;

    auto& settings = roll.transform;

    switch (settings.kind)
    {
        case Transform::Kind::quantize:
            settings.quantize.strength = (float) (first.getValue() / 100.0);
            settings.quantize.swing = (float) (second.getValue() / 100.0);
            settings.quantize.ends = option.getToggleState();
            break;

        case Transform::Kind::legato:
            settings.legatoGapBeats = first.getValue();
            break;

        case Transform::Kind::transpose:
            settings.transposeSteps = juce::roundToInt (first.getValue());

            if (settings.transposeInKey != option.getToggleState())
            {
                settings.transposeInKey = option.getToggleState();
                first.setTitle (settings.transposeInKey ? words::transformBar::settings::steps : words::transformBar::settings::semitones);
            }

            break;

        case Transform::Kind::strum:
            settings.strum.stepBeats = first.getValue();
            settings.strum.down = option.getToggleState();
            break;

        case Transform::Kind::humanize:
            settings.humanize.timingBeats = first.getValue();
            settings.humanize.velocity = juce::roundToInt (second.getValue());
            break;

        case Transform::Kind::arpeggiate:
            settings.arpeggio.gate = (float) (first.getValue() / 100.0);
            settings.arpeggio.order = static_cast<ArpeggioOrder> (juce::jlimit (0, 2, juce::roundToInt (second.getValue())));
            break;

        case Transform::Kind::chop:
        default:
            break;
    }

    roll.grid->repaint();
}

void PianoRoll::TransformBar::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surfaceRaised);
    g.setColour (p.accent);
    g.fillRect (0, 0, getWidth(), 2);
}

void PianoRoll::TransformBar::resized()
{
    auto area = getLocalBounds().reduced (Space::s, Space::xs).withTrimmedTop (2);
    applyButton.setBounds (area.removeFromRight (80));
    area.removeFromRight (Space::xs);
    cancelButton.setBounds (area.removeFromRight (80));
    area.removeFromRight (Space::s);
    title.setBounds (area.removeFromLeft (96));

    for (auto* c : std::initializer_list<juce::Component*> { &first, &second })
    {
        if (c->isVisible())
        {
            c->setBounds (area.removeFromLeft (200));
            area.removeFromLeft (Space::s);
        }
    }

    if (option.isVisible())
    {
        option.setBounds (area.removeFromLeft (180));
        area.removeFromLeft (Space::s);
    }

    info.setBounds (area);
}
} // namespace phazite::ui
