// SPDX-License-Identifier: AGPL-3.0-or-later
// A parameter's value as its automation lane, the inspector and the field typed in over an automation point show it, and a
// value typed for it read back: a fader's volume in decibels ("-6.0 dB"), a pan ("L20"), one of Phazite's devices' parameters
// in its units ("2.50 kHz", "40%"), and a plug-in's as the plug-in writes and reads it, which its helper is asked without
// waiting (known bug 166).
#pragma once

#include "model/automation/AutomationModel.h"
#include "model/devices/ParameterHandle.h"
#include "model/project/ProjectContext.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>

namespace phazite::ui
{
// The description a parameter's values are written and read by in Phazite's own words ("1.20 kHz", "On"), as
// ParameterHandle::getInfo() gives it: one of Phazite's devices' and the modulators', and a chain's crossover's; none for
// a plug-in's, a switch's too, whose texts are the plug-in's own ("Mono", "Stereo"), nor for any without one.
std::optional<devices::ParameterInfo> getInfoForText (const ParameterHandle&);

// A plug-in's as its helper wrote it last, whenKnown called (once) as the text asked for now comes (ParameterHandle::getText()).
juce::String formatParameterText (const ParameterHandle&, ParameterKind, float value, std::function<void()> whenKnown = {});

// The value a text typed for the parameter means, in the parameter's own terms (a fader's position, a pan from -1 to 1);
// nothing for text that names none. The first reads no plug-in's (the plug-in reads its own); the second reads a plug-in's
// as the plug-in reads it, calling back once it has (at once for any other: ParameterHandle::readText()).
std::optional<float> parseParameterText (const ParameterHandle&, ParameterKind, const juce::String&);
void parseParameterText (const juce::Component& typedInto, const ParameterHandle&, ParameterKind, const juce::String&,
                         std::function<void (std::optional<float>)> then);

// A value typed for a parameter into a component (a field), read as its device reads it (ParameterHandle::readText()): a
// plug-in's, which its helper reads without the message thread waiting, for as long as that takes while the helper lives,
// with the window's one hold held meanwhile, so that nothing is changed under the value typed before it is set: the hold
// the window the component is in offers (WindowServices.h: holdForTypedValue), whose progress window shows "Waiting for
// the plug-in to read the value" after a second, and whose Escape (before that window, or its Cancel) gives the wait up,
// the value dropped and an answer after that too; in a window that offers none (most tests), nothing holds. Dropped (none)
// as well if the song's history moved meanwhile, the parameter went, or the plug-in or its helper went (the reviews of
// known bug 166). Any other at once.
void readTypedValue (const juce::Component& typedInto, const ParameterHandle&, const juce::String&,
                     std::function<void (std::optional<float>)> then);
} // namespace phazite::ui
