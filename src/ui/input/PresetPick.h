// SPDX-License-Identifier: AGPL-3.0-or-later
// A preset picked, by any way a preset is picked: Enter or a double-click in the browser, a drag onto the playlist, a track,
// a channel or the master, or Swap. A preset whose sampler plays an instrument from a sound pack this computer hasn't (the
// Grand Piano needs Phazite Grand Piano: model/presets/PresetModel.h, findPackMissingFor()) isn't put at once: the window
// offers the pack (the offer the shell sets: one card with Download and Cancel, ui/shell/PackCard.h), and the preset goes
// where it was asked once the pack is installed, as one undo step, exactly as if the pack had been there; nothing if the
// project changed meanwhile, or if where it was asked to go has gone. Every way of picking a preset goes through
// pickPreset(), so that none of them puts one whose pack is missing. Message thread.
#pragma once

#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

#include <functional>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
// What the window does for a preset (or an instrument) whose pack is missing: offers the pack (by its name) for it (by the
// name it shows, "Grand Piano"), and calls whenInstalled once the pack is installed; never, if the offer is cancelled.
// Whether it offered it: not a pack it doesn't know (one a later Phazite offers).
using PackOffer = std::function<bool (const juce::String& pack, const juce::String& forName, std::function<void()> whenInstalled)>;

// Whether the window would offer a pack now (it knows the pack, and the pack isn't installed), without offering it.
using PackKnown = std::function<bool (const juce::String& pack)>;

// The packs whose presets, asked for before, the window hasn't put yet: its card shows, waits behind another's, or its pack
// is in and their turn hasn't come (the next turn of the message loop). A preset of one of them is put after those.
using PacksWaiting = std::function<juce::StringArray()>;

// The window's offer from now on, with what tells whether it would offer a pack, and which packs' presets wait; none takes
// it away (and a preset whose pack is missing is then put as it is, its instrument missing, which its load says). One at a
// time: the shell's.
void setPackOffer (PackOffer, PackKnown = {}, PacksWaiting = {});

// Whether the window would offer a pack now: what a missing instrument's row in the Project view shows (Download, rather
// than Locate...).
bool canOfferPack (const juce::String& pack);

// What became of a preset picked: put now; offered its pack, and put once that is in (or never, if the offer is cancelled);
// or refused (put() put nothing). What notes a preset as used (Recent, the guide's first sound, a drop's markPlaced()) does
// so only once it is put, now or later.
enum class PresetPick
{
    put,
    offered,
    refused
};

// A preset put where it was picked: put() now, where it needs no pack, its pack is here (and none of its presets asked for
// before waits: PacksWaiting) or the offer doesn't know it; else the pack offered, and put() called once it is installed
// (after those asked before it) if the same project is still open, then whenPutLater if put() put it.
PresetPick pickPreset (const ProjectContext&, const juce::File& preset, std::function<bool()> put, std::function<void()> whenPutLater = {});

// A preset put for a track (or below the tracks, for none) as PresetModel.h's loadPreset() puts it, through pickPreset():
// how the browser's Enter, a double-click and every drop put one.
PresetPick placePreset (ProjectContext&, const juce::File& preset, TrackID, std::function<void()> whenPutLater = {});

// A preset dragged from the browser and dropped (its drag's description), put as placePreset() puts it. Whether it was put
// now, for the drop to mark it placed (markPlaced()); one put once its pack is in tells the browser then (notePlacedLater()).
bool dropPreset (ProjectContext&, const juce::var& description, const juce::File& preset, TrackID);

// The window's offer of a pack for something that needs it (a missing instrument's row in the Project view): whenInstalled
// called once it is installed, if the same project is still open. Whether it was offered (an offer is set, and knows the
// pack).
bool offerPack (const ProjectContext&, const juce::String& pack, const juce::String& forName, std::function<void()> whenInstalled);

// Whether a preset would be offered its pack now, rather than put, while an offer is set: its pack is missing
// (findPackMissingFor()), or presets asked for before wait for it to go in, which this one would wait behind. What Swap
// leaves untried as the browser moves over it.
bool needsPackOffer (const juce::File& preset);
} // namespace phazite::ui
