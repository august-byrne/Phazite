// SPDX-License-Identifier: AGPL-3.0-or-later
// Age's editor (devices/age/Age.h): two tabs along its top, Record and Tape, its Medium, each a page of its parts. Its picture,
// untitled, which takes the width a wider editor has to spare: on the record's page, the record turning at its speed, as far
// off its centre as its wow swings it, the stylus on it, and a speck where each crackle comes, which turns away with the
// record and fades; on the tape's, two reels turning at the Wow Rate, the tape running between them over the head, its line
// breaking for a moment where a dropout comes. Under either, a strip of the pitch it played over the last three seconds
// (beside it where the picture is wide). A drag up or down anywhere on the picture is the wow, as one undo step, and the
// wheel turns its rate; the pointer moves up and down over it, and the record or the reels light up (GraphDot.h). Then its
// parts in the order the sound goes through them, each with its switch at the right end of its title, faint while off:
// Wobble (Wow, Wow Rate, Flutter) over Drive (its amount, and Head Bump on the tape), Noise (Hiss, and Crackle and Density on
// the record, Dropouts on the tape) over Stereo (Width, Bass Mono), and Tone (Low Cut over High Cut, the band the medium
// keeps).
#pragma once

#include "DeviceEditorBase.h"

namespace phazite::ui
{
class AgeEditor : public DeviceEditorBase
{
public:
    explicit AgeEditor (const DeviceHandle&);
    ~AgeEditor() override;

    // The picture: the record, or the tape's reels, with the pitch under them.
    juce::Component& getRecord() const noexcept;

    // In the picture's own coordinates: the record's middle (or the middle between the reels), as it is drawn now, and the
    // strip of its pitch under them (beside them where the picture is wide).
    juce::Point<float> getRecordCentre() const;
    juce::Rectangle<int> getPitchArea() const;

    // What it shows now: how far through its turn the record or the reels are (0 to 1), the pitch it plays (in cents), the
    // readings of it that its history holds, the crackles' specks on the record, and whether the tape's line is broken by a
    // dropout.
    float getShownTurn() const;
    float getShownPitch() const;
    int getNumReadings() const;
    int getNumSpecks() const;
    bool isTapeBroken() const;

    // The medium the picture draws.
    bool showsTape() const;

private:
    class Picture;
    Picture* picture = nullptr;
};
} // namespace phazite::ui
