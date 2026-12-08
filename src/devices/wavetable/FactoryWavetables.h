// SPDX-License-Identifier: AGPL-3.0-or-later
// The tables that come with Phazite's synth (roadmap step 2.13), made from formulas the first time each is
// needed, so that Phazite ships no sound files (docs/design.md, section 9): basic shapes, pulse widths, harmonics built up
// one by one, vowels, hard sync, FM, wavefolding, bit steps, a comb sweep, a talking bass and random spectra. Projects
// keep an oscillator's factory table by its name.
#pragma once

#include "Wavetable.h"

#include <memory>
#include <span>
#include <string_view>

namespace phazite::devices
{
// Each table's name as menus show it (from the strings table), in the order menus list them; the first is what a new
// oscillator plays. And the names projects keep them by, in the same order, which a translation of the table doesn't change.
std::span<const std::string_view> getFactoryWavetableNames();
std::span<const std::string_view> getFactoryWavetableIDs();

// The index of the factory table kept by that name (an ID), or -1.
int findFactoryWavetable (std::string_view id);

// A factory table, made once and then shared while anything holds it; for an index that isn't one, the first. Not on
// the audio thread: making one takes a few milliseconds.
std::shared_ptr<const Wavetable> getFactoryWavetable (int index);
} // namespace phazite::devices
