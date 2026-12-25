// SPDX-License-Identifier: AGPL-3.0-or-later
// The sounds that come with Phazite's drum sampler (docs/design.md, section 9), made the first time each is needed, so that
// Phazite ships no sound files: real drums of their measurements (MeasuredHits.h), and drum machines' by their circuits
// (DrumMachines.h, DrumSynthesis.h). The first sixteen are the default kit, in the pads' order: what a new sampler's sixteen
// pads from DrumSampler::kitFirstNote (General MIDI's kick, 36) play. Then come the kits of Phazite's drum presets
// (resources/presets/Drum Sampler/Kits), each sixteen sounds of its own in the same order: a real kit, the 808's sixteen
// voices, a house kit, a lo-fi kit as an old sampler plays it back, the 909's, a trap kit, a rhythm box's (the CR-78's),
// hand percussion, 80s synthwave drums, and dark synthwave's natural drums in rooms that aren't gated. Projects and presets
// keep a pad's factory sound by its ID, its English name.
#pragma once

#include "DrumSampler.h"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace phazite::devices
{
// Every factory sound's name as menus and pads show it ("808 Kick", from the strings table), in the order menus list them:
// the default kit's pads' sounds first. And the names projects and presets keep them by, in the same order, which a
// translation of the table doesn't change.
std::span<const std::string_view> getFactoryDrumNames();
std::span<const std::string_view> getFactoryDrumIDs();

// Each kit's name ("808 Kit", from the strings table), the default kit's first: the kits are the factory sounds sixteen at
// a time, in the order above.
std::span<const std::string_view> getFactoryKitNames();

// The index of the factory sound kept by that name (an ID), or -1.
int findFactoryDrum (std::string_view id);

// The kit a factory sound is of (its index among getFactoryKitNames()), or -1 for an index that is no factory sound; and
// the first of a kit's sounds (its index above), or -1 for no kit. Each kit's sounds are DrumSampler::kitPads in a row.
int getFactoryKitOf (int sound);
int getFirstSoundOfKit (int kit);

// The words every sound of a kit starts with ("808", "Dark Synthwave"; none for the default kit's "Kick" and "Snare", or for
// no kit), and a sound's name where its kit is named already: without those words and the space after them, or whole where
// they don't start it or would leave nothing.
std::string_view getFactoryKitWords (int kit);
std::string_view getNameWithinKit (std::string_view name, std::string_view kitWords);

// A factory sound, its peak at -6 dB so that hits add up (the default kit's at levels of their own, balanced as a kit), and
// its softer hits, where it has some, as loud as its hard one: made once, and then shared while anything holds it (the
// default kit's for good, since every new sampler plays it); for an index that isn't one, the first. Not on the audio
// thread: making one takes from a tenth of a millisecond to some tens.
std::shared_ptr<const DrumSampler::Sound> getFactoryDrum (int index);

// Several of them, in the order asked for, as a kit needs them: those to make are made on a few threads at once, which end
// before it returns.
std::vector<std::shared_ptr<const DrumSampler::Sound>> getFactoryDrums (std::span<const int> indices);
} // namespace phazite::devices
