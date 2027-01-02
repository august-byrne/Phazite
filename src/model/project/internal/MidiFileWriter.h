// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's notes as a Standard MIDI file (.mid), for other programs and for Phazite's own import, which reads the same notes
// back (model/arrangement/internal/Import.h): its tracks', or some clips', over the song's time or a part of it, which the file
// starts with.
//
// What goes in: a first track with the file's name, the tempo and the time signature there and their changes (a tempo's ramp in
// small steps, each of which starts on time) and the sections that start there, as markers; then a track for each of the
// song's, with its name and its notes as they play (cut to their clips, and none that is muted), on their MIDI channels, and
// the changes of controllers, bend, pressure and program that their clips hold. In a part of the song, the controllers start
// as they were left before it, a note that sounds on into it starts with it, and at its end every note and pedal is let go.
//
// What MIDI has nothing for: a slide note, which is left out, and a portamento note, which goes in as a plain one. What was
// made says how many they are (describeDifferences()).
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace phazite
{
class Selection;

// A track of the file: its name, and the MIDI clips it has the notes of, whether they are muted or not.
struct MidiFileTrack
{
    juce::String name {};
    std::vector<ClipID> clips {};
};

// What was made: the file's bytes, how many notes are in it, and those a MIDI file has nothing for.
struct MidiFileMade
{
    juce::MemoryBlock bytes {};
    int numNotes = 0;
    int numSlides = 0;     // left out
    int numPortamento = 0; // in it as plain notes
};

// The song's tracks as a file of them has them over a part of the song: each that is heard (not muted, nor silent while others
// are soloed) and has a note that plays there, in the song's order, with its clips that aren't muted. None: no notes there.
std::vector<MidiFileTrack> getMidiFileTracks (const Song&, BeatRange);

// A file of these tracks over a part of the song, which isn't empty, under a name. Message thread.
MidiFileMade makeMidiFile (const Song&, const juce::String& name, const std::vector<MidiFileTrack>&, BeatRange);

// How the file differs from the song, a sentence each: in the slide and portamento notes. None where it has every note.
juce::StringArray describeDifferences (const MidiFileMade&);

//==============================================================================
// The notes of the selected MIDI clips as a file of their own (the clip.exportMidi command): from the first clip's start to the
// last one's end, with a track for each of theirs, whatever of them is muted or soloed, but for the notes muted in them. Named
// after the clip, where it is one alone; after their track, where they share it; or after the project.
struct MidiFileOfClips
{
    juce::String name {};
    MidiFileMade made {};
};

// Whether there are any: a selected MIDI clip with a note that plays.
bool canExportSelectedNotes (const Selection&);

// The file of them, while there are any. Message thread.
MidiFileOfClips makeFileOfSelectedNotes (const Selection&);

// Writes it into a folder, which is made where it isn't there, under its name, or that and a number where the name is taken:
// into no file that is there. Says which one it wrote, or meant to. Any thread, one at a time for a folder.
juce::Result writeNewMidiFile (const MidiFileOfClips&, const juce::File& folder, juce::File& written);
} // namespace phazite
