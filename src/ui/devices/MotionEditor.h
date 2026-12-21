// SPDX-License-Identifier: AGPL-3.0-or-later
// Motion's editor (devices/motion/Motion.h): its three modes, Chorus, Flanger and Phaser, as tabs along its top, each with a
// Main and a More of its own (DeviceEditorBase::setModes()). Each mode's Main starts with its picture (SweepPicture), which
// reads Motion's values through the mapping to its engine's own, the LFO's shape, Sine or Triangle, picked on its strip of
// the LFO, and has beside it, large, the Rate (the Note in its place while in time with the song), the Depth, the Delay or the
// Frequency, and Sync, then under them the mode's own, each under one of theirs (the Feedback under the Rate in every mode):
// - Chorus: the comb its copies make with the sound now, over the spectrum of what it plays, the left side's lit and the
//   right side's fainter, sliding as the copies sweep; under it, a strip of the delay in milliseconds, as a tape's heads:
//   how far the sweep reaches, and where each copy lags now (one a side, or as many as it has voices, each on a line of its
//   own with the part of the sweep it has to itself once Spread gives it one), the left's lag at its right end; then the
//   LFO, with a dot for each copy where Voice Phase puts it in the cycle, and Shimmer's fast sine on its curve. A dot sits at
//   the delay's frequency (1 / the delay, the middle of the sweep), as high as the depth: a drag moves both, and the wheel
//   turns the rate (in time with the song, the note value). Its own: Feedback, Voices, Shimmer and High Cut; its More,
//   Voice Phase and Spread (faint while it has one voice a side, which has nothing to keep apart), Width and Safe Bass.
// - Flanger: its comb, a tooth at each of its notches, as strong as the notches are deep as heard at the Mix (whole at 50 %,
//   none at 100 %, where the copy plays alone), sliding as the LFO sweeps the copy's delay; under it the strip of the
//   delay, how far the sweep reaches and where each side's copy lags now. A dot sits at the delay's frequency (the comb's
//   first peak, or with the feedback below 0 its first notch), as high as the feedback (0 in the middle): a drag moves both,
//   and the wheel turns the depth. Its own: Feedback; its More, Width and Safe Bass.
// - Phaser: its notches, moving as the LFO sweeps them, the left side's response glowing down to the bottom; along the
//   bottom, over the frequencies' numbers, how far the sweep reaches. A dot sits at the frequency, as high as the feedback
//   (0 in the middle): a drag moves both, and the wheel turns the depth. Its own: Feedback, Notches and Spacing; its More,
//   Width and Safe Bass.
// Each drag of a dot is one undo step; while the pointer is over a picture or drags its dot, its corner names what the dot
// moves.
#pragma once

#include "DeviceEditorBase.h"

namespace phazite::ui
{
class MotionEditor : public DeviceEditorBase
{
public:
    explicit MotionEditor (const DeviceHandle&);
    ~MotionEditor() override;

    // The picture of the mode whose page shows (each mode has its own); and where it draws its dot, in its own coordinates.
    juce::Component& getPicture() const noexcept;
    juce::Point<float> getDotPosition() const;

    // A button of the LFO's shape, on the shown mode's picture's strip of the LFO, where its buttons show.
    juce::Button& getShapeButton (int shape) const;

    // The chorus's picture: how many copies it shows each side; how far it shows a side's copy lagging now, in milliseconds
    // (the flanger's picture's copy, while the Flanger's page shows); and where on its strip of the delay it draws that
    // copy, in its own coordinates.
    int getShownVoices() const;
    double getShownDelay (int channel, int voice = 0) const;
    juce::Point<float> getHeadPosition (int channel, int voice) const;

    // The phaser's picture: where it shows a side's notches swept to now, their centre, in hertz; and where it draws the bar
    // of how far the sweep reaches, in its own coordinates.
    double getShownCentre (int channel) const;
    juce::Rectangle<float> getShownReach() const;

    // The flanger's picture: how strong it draws its comb's teeth, from 0 to 1, as deep as the notches are heard at the Mix.
    float getShownTeeth() const;

private:
    class ChorusPicture;
    class FlangerPicture;
    class PhaserPicture;
    ChorusPicture* chorus = nullptr;
    FlangerPicture* flanger = nullptr;
    PhaserPicture* phaser = nullptr;
};
} // namespace phazite::ui
