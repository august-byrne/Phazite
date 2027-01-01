// SPDX-License-Identifier: AGPL-3.0-or-later
// What an item dragged from the browser carries, in memory, to whatever it is dropped on: the playlist, a mixer
// channel or the browser itself; and a track dragged out of the playlist into the browser.
#pragma once

#include "services/Library.h"

#include <functional>

namespace phazite::ui
{
// An item dragged from the browser: its description says what it is, so that whatever it is dropped on can tell (a file,
// by its path, or a device, by which plug-in it is), without asking the library.
juce::var toDragDescription (const LibraryItem&);

// A file dragged from elsewhere in Phazite (the sound generator's, made for the drag), dropped as one of the browser's is, but
// no item of the library's: without a key (getDraggedKey()), so that the browser's Recent doesn't list it.
juce::var makeFileDrag (const juce::File&);
std::optional<juce::File> getDraggedFile (const juce::var& description);
std::optional<DeviceType> getDraggedDevice (const juce::var& description);
std::optional<juce::File> getDraggedPreset (const juce::var& description);     // a dragged file that is a preset
std::optional<juce::File> getDraggedInstrument (const juce::var& description); // a dragged file that is an SFZ instrument
juce::String getDraggedKey (const juce::var& description);                     // the item's key (LibraryItem::getKey()), or empty

// Whatever put a dropped item into the song marks its description, so that the browser can note the item as used: JUCE
// tells the browser that its drag ended, not whether it was dropped. JUCE workaround W24 (docs/juce-workarounds.md).
void markPlaced (const juce::var& description);
bool wasPlaced (const juce::var& description);

// An item dropped that went into the song only later, its drag long ended (a preset put once its sound pack is in:
// PresetPick.h): the listener (the window's, which tells its browser) is told its key (LibraryItem::getKey()). One
// listener at a time; none takes it away.
void setPlacedLaterListener (std::function<void (const juce::String& key)>);
void notePlacedLater (const juce::var& description);

// A track dragged out of the playlist by its handle, into the browser, which saves a preset of it.
juce::var makeTrackDrag (TrackID);
std::optional<TrackID> getDraggedTrack (const juce::var& description);

// A place an item from the browser is held over that says what a drop there would do, or why it does nothing, which the
// hint bar shows while the pointer is over it (ui/shell/HintBar.h), as it shows an editor's drag readout: empty for nothing
// to say.
class DropReadout
{
public:
    virtual ~DropReadout() = default;
    virtual juce::String getDropReadout() const = 0;
};

// Where an SFZ instrument is held, as plain values, and what the hint bar says a drop there does (the playlist's rows and the
// Devices view's lines both ask it): nothing where it goes as asked; on a frozen track or a frozen track's Sampler, that the
// track plays live again; on a track that takes none (the model's answer: takesInstrumentDropped()), the new track below it
// and why; on a device's line that takes none (takesInstrumentOn()), where it goes instead.
struct InstrumentDropPlace
{
    enum class Kind
    {
        track,
        folder,
        deviceLine
    };

    Kind kind = Kind::track;
    juce::String trackName {}; // the track's (none for a device's line)
    bool takes = true;         // the model's answer
    bool frozen = false;       // its track is frozen
};

juce::String describeInstrumentDrop (const InstrumentDropPlace&);
} // namespace phazite::ui
