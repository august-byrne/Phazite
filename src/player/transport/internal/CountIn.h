// SPDX-License-Identifier: AGPL-3.0-or-later
// The count-in (docs/design.md, section 17; roadmap step 1.7): a bar of clicks on the metronome's beats (Metronome.h) before
// recording starts from a stop, heard with the metronome off too. It is the app's setting, for every project
// (player/engine/internal/AudioIO.h). And the commands of both.
#pragma once

#include "model/base/internal/Selection.h"

namespace phazite
{
class AudioIO;
class CommandRegistry;

bool isCountInOn (const AudioIO&);
void setCountInOn (AudioIO&, bool);
void toggleCountIn (AudioIO&);

// The commands, for the selection's song and the app's audio: Metronome and Count-In, each on or off.
void addMetronomeCommands (CommandRegistry&, Selection&, AudioIO&);
} // namespace phazite
