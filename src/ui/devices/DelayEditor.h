// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay's editor (devices/delay/Delay.h), as FabFilter's Timeless shows its echoes: the sound coming in as a bar, then
// each echo a bar at its time after it, on a scale where the left's first echo is a step along (on the song's beats, or in
// milliseconds), fading as the feedback takes it down. While the sides differ (Link off) or bounce (Ping-Pong), the left's
// echoes stand above the middle line and the right's hang below it, each side's at its own time. Frozen, every echo is as
// tall as the first; ducked, they are as much lower as the duck takes them down now. What plays
// lights the bar coming in, then each echo in its turn. A drag puts the first echo under the pointer, sideways for the time
// (a note value while it follows the tempo) and up or down for the feedback, as one undo step: the left's, or with Link off
// the right's where the press is under the middle line. Under them, the band its echoes keep, between the low and the high
// cut, whose ends drag, with the Low Cut's and the High Cut's knobs at its ends, which say them. A corner says only what no
// control says: while synced, the time in milliseconds (each side's while unlinked), and which side is which while they are
// drawn apart. Over the echoes the pointer is the grabbing hand and the first echo a press takes lights up; over the band it
// points sideways and the end a press takes, the nearer, lights up (GraphDot.h).
//
// Its header: the Character's two buttons, then Ping-Pong and Freeze, Freeze as wide as a large knob, to be hit while the
// song plays. Its Main: the echoes, untitled, taking the width; beside them the Time (or the Note, while synced) and the
// Feedback, large, then Sync, Link and the right's Time (or Note), faint and still while Link is on, and the Mod Rate, the
// Mod Depth and the Duck. Its More: the Transition, how a change of time sounds.
#pragma once

#include "DeviceEditorBase.h"

namespace phazite::ui
{
class DelayEditor : public DeviceEditorBase
{
public:
    explicit DelayEditor (const DeviceHandle&);
    ~DelayEditor() override;

    juce::Component& getEchoes() const noexcept;

    // Where the echoes' display draws a side's echo number n (0 for the sound coming in), in its own coordinates, its bar's
    // foot; how tall it draws it, as a share of the sound coming in's; and the band its echoes keep.
    juce::Point<float> getEchoPosition (int n, int side = 0) const;
    float getEchoLevel (int n, int side = 0) const;
    juce::Rectangle<int> getBandArea() const;

    // How lit it draws the sound coming in now (0 to 1), and an echo of what came in a time ago, as if at full level: the peak
    // of what came in over the time that covers that moment, each peak taken with its moment. Afresh when it shows again.
    float getInputLight() const;
    float getLightAgo (double seconds) const;

    // What its readout says: while synced, the time in milliseconds ("363 ms"; "L 363 ms  R 250 ms" while unlinked); else
    // nothing.
    juce::String getReadout() const;

private:
    class Echoes;
    Echoes* echoes = nullptr;
};
} // namespace phazite::ui
