// SPDX-License-Identifier: AGPL-3.0-or-later
// Pitch's editor (devices/pitch/Pitch.h): its Mode, Voice, Bass or Chords, as buttons in its header, as the whole device plays by it;
// first an untitled picture of the notes of the last four seconds, scrolling from right to left, higher as they are higher, over
// a line at each C: what came in, faint, and what goes out in the device's colour, as far from it as it is moved, a glide and
// all. In Voice and Bass that is the one voice the device follows; in Chords, the loudest partials of all that sounds, each the fainter
// the quieter it is. A drag up or down anywhere on it moves the Pitch, as far as the notes move with it, as one undo step; and
// in its corner, while a single note sounds, what comes in and what goes out ("A3 to E4"). Beside it what moves the pitch (the
// Pitch, large, with Fine and Glide) over what moves the formants (the Formant, large, with Keep Formants); and last what makes
// two voices of one, Spread and Delay.
#pragma once

#include "DeviceEditorBase.h"

namespace phazite::ui
{
class PitchEditor : public DeviceEditorBase
{
public:
    explicit PitchEditor (const DeviceHandle&);
    ~PitchEditor() override;

    // The picture; and where it draws a note, a MIDI note's number with any part of a semitone, up it, in its own coordinates.
    juce::Component& getNotes() const noexcept;
    float getYForNote (double note) const;

    // What it shows (for tests): how many of its last readings have a note, the newest reading's, lowest first, as they came in
    // and as they go out, and what its corner says of a single one.
    int getNumReadingsWithNotes() const;
    std::vector<double> getNotesIn() const;
    std::vector<double> getNotesOut() const;
    juce::String getReadout() const;

    static constexpr double secondsShown = 4.0;

private:
    class Notes;
    Notes* notes = nullptr;
};
} // namespace phazite::ui
