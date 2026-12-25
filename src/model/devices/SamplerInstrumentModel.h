// SPDX-License-Identifier: AGPL-3.0-or-later
// An instrument on the sampler (devices/sampler/SamplerInstrument.h; docs/design/devices/sampler.md, "Instruments"), an SFZ
// file's or one of Phazite's own (MeasuredInstrumentFile.h), as the window picks one: whether a file is one, how a song names
// one in a sound pack or one of Phazite's own, and one put on a track. The song names an instrument's file where it is
// (internal/InstrumentPaths.h), and what plays the song loads it (InstrumentLoads.h). Plain values, no sentences: the words
// are the window's. Message thread, but where a function says otherwise.
#pragma once

#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

namespace phazite
{
class ProjectContext;

// Whether a file is an instrument's, by its name; and whether a path ends as one's does: ".sfz" or ".phaziteinstrument", in
// any case.
bool isInstrumentFile (const juce::File&);
bool endsAsInstrument (const juce::String& path);

// Where the sound packs are (Documents/Phazite/Packs: services/SoundPack.h). An instrument inside it is named by its
// pack's form: "pack:", then its path from the packs' folder, its pack's folder first ("pack:Phazite Grand Piano/Grand
// Piano.sfz"), so that a project or a preset that plays it finds it in another computer's packs, wherever they are. The
// app sets it as it starts (AppServices), and back to none as it ends; tests set their own. Until then the pack's form
// names nothing (readInstrumentPath(): InstrumentPaths.h). Any thread.
void setPacksFolder (const juce::File&);
juce::File getPacksFolder();

// Where Phazite's own instruments are (the app's "instruments" folder, next to its program; resources/instruments in the
// source tree). A song names one as a pack's, its pack "Phazite" ("pack:Phazite/Nylon Guitar.phaziteinstrument"), which is
// always this folder, never one in the packs' folder. Each program that plays songs sets it once as it starts. Any thread.
inline constexpr const char* ownInstrumentsPack = "Phazite"; // not user text: a name in a saved path
void setOwnInstrumentsFolder (const juce::File&);
juce::File getOwnInstrumentsFolder();

// Whether a saved name is one of Phazite's own instruments', in the pack's form as the judge takes it.
bool isOwnInstrumentPath (const juce::String& path);

// Whether a saved name is in the pack's form and stays within its pack, by its text alone: "pack:", then pieces joined by
// '/' (the pack's folder, any folders, the file), at least two, none empty, "." or "..", of dots and spaces alone, from a
// '~', or with a '\', a ':' or a control character in it; so never a full path, a network path or one that climbs out.
bool isPackInstrumentPath (const juce::String& path);

// Whether a saved name is written as the pack's form is, judged or not: it starts with "pack:" in any case. Such a name is
// the judge's alone (the loader's and readInstrumentPath()), never read as a file of the project's folder: the form is
// "pack:" itself, so "PACK:..." is refused, rather than read as a file "PACK" (with a hidden stream on Windows).
bool isInPackForm (const juce::String& path);

// The pack a saved name in the pack's form names ("Phazite Grand Piano"), which a computer may be without; none for one of
// Phazite's own instruments, which every Phazite has, for any other name, and for one the judge refuses
// (isPackInstrumentPath()).
juce::String findInstrumentPack (const juce::String& path);

// The file a saved name in the pack's form names within its pack, as a user reads it ("Grand Piano.sfz", "Keys/Soft
// Piano.sfz"), or none for any other name (and one the judge refuses).
juce::String findInstrumentInPack (const juce::String& path);

// A sampler in Instrument mode playing an instrument, as one undo step named after it ("Add Grand Piano"), for a track or
// with an empty ID below the tracks, as an instrument's preset goes there (PresetModel.h: loadPreset()): in place of the
// track's instrument, or on a new track named after the instrument (its name as sfz::makeShowable() shows it); selected. A
// track that holds no instrument (an audio track, a folder) gets a new track for it (placeDevice()). Its sample is the
// sampler's own. Returns the sampler, or none for a file that isn't an instrument's or that the song couldn't name back
// (a network path).
DeviceID addInstrumentTrack (ProjectContext&, const juce::File&, TrackID);
} // namespace phazite
