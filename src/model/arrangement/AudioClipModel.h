// SPDX-License-Identifier: AGPL-3.0-or-later
// An audio clip as the audio clip editor shows it (docs/design.md, section 7; roadmap step 2.6), by IDs and plain
// values: its audio file, where the whole file plays in the song, and how the clip plays it: its gain, its pitch,
// backwards or not, and whether it follows the song's tempo. Each function takes the open project's context, and gives
// nothing, or does nothing, for an ID that isn't an audio clip's. Each change is an undo step of its own, named as its
// comment says; while a gesture is open (SongGesture.h), as while a field is dragged, it joins the gesture's step.
// Trims, fades and slips are the playlist's edits (PlaylistModel.h), which the editor makes too.
#pragma once

#include "PlaylistModel.h"
#include "model/base/GridSettings.h"

#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace phazite
{
// What the editor offers.
inline constexpr float minClipGain = -60.0f, maxClipGain = 24.0f;  // decibels
inline constexpr float normalizedPeak = -1.0f;                     // decibels: where Normalize puts a clip's loudest peak
inline constexpr float maxClipPitch = 48.0f;                       // semitones, up or down
inline constexpr double minClipTempo = 20.0, maxClipTempo = 300.0; // beats per minute, as the song's tempo

enum class AudioState
{
    ready,     // it plays
    preparing, // Phazite is rendering it stretched, pitched or reversed in the background: the clip is silent until then
    failed,    // that render failed: the clip is silent until its file changes, or it is stretched otherwise
    missing    // its audio file can't be found
};

struct AudioClipInfo
{
    ClipInfo clip {};         // what the playlist shows of it: its track, name, place and fades
    juce::String fileName {}; // its audio file's, with the extension
    double sampleRate = 0.0;  // the file's, in hertz
    int channels = 0;
    double seconds = 0.0; // how long the file lasts at its own speed

    // Where the whole file plays in the song, as the clip plays it: from before the clip where its start was trimmed to
    // after it where its end was.
    BeatRange content {};

    float gain = 0.0f;  // in decibels
    float pitch = 0.0f; // in semitones, up or down, with cents as hundredths; the clip keeps its length
    bool reversed = false;

    // Whether it stretches to follow the song's tempo (its pitch staying the same), and then the tempo its audio was
    // played at, in beats per minute, which plays at the song's tempo; 0 while it doesn't follow.
    bool followsTempo = false;
    double tempo = 0.0;

    AudioState state = AudioState::ready;
};

std::optional<AudioClipInfo> getAudioClip (const ProjectContext&, ClipID);

// The audio clip on a track at a beat, or else the one nearest to it; nothing on a track without audio clips.
std::optional<ClipID> getAudioClipNearest (const ProjectContext&, TrackID, BeatPosition);

// Which editor the clip editor's tab shows (docs/design/window.md): with MIDI clips selected, the piano roll; else, with
// audio clips, the audio clip editor; with notes selected (those still there), the piano roll; else, for the lower panel's
// track (model/mixer/MixerModel.h: getShownChannel(): a selected track, a selected device's track, the track the panel kept, or
// as a project opens the one it shows), the audio clip editor if the track holds audio, or else the piano roll. Nothing while
// that is a folder or the master: what shows stays.
std::optional<ClipType> getClipTypeToEdit (const ProjectContext&);

// Whether the selection asks for this editor by what it names, as getClipTypeToEdit() reads it: MIDI clips, or with no clips
// notes still there, for the piano roll; audio clips and no MIDI clip for the audio clip editor. Not a track, a device or
// nothing: then the editor that shows shows the lower panel's track (ui/shell/Panels.h: ClipEditorView::show()).
bool isClipEditorAskedFor (const ProjectContext&, ClipType);

// Whether the clip editor applies to the lower panel's track (model/mixer/MixerModel.h: getShownChannel()), which its tab shows
// by (ui/shell/Panels.h): not while that is a channel that holds no clips (a folder or the master), whether the
// selection named it, the panel kept it, or it shows for want of one (the first of a song of folders); but the master that
// shows, unchosen, in a song without tracks, where the clip editor's tab waits, empty, for the first. (Every channel holds
// devices, a plain folder once it has an effect, so the Devices view always applies.)
bool clipEditorApplies (const ProjectContext&);

// The audio clip the selection asks the audio clip editor to show: the first audio clip selected (nothing while MIDI clips
// are); else, with a track or a device of one selected, that track's audio clip at a beat (the playhead's), or else the one
// nearest to it. Nothing else: what shows stays, or follows the lower panel's track (ui/audioclip/AudioClipEditor.h).
std::optional<ClipID> getAudioClipToEdit (const ProjectContext&, BeatPosition);

//==============================================================================
// The inspector's edits of clips, audio and MIDI, as its edits of notes (model/notes/NotesModel.h: changeNotes()): steps
// of their own ("Move Clips", "Change Clip Length", "Change Clip Gain", "Change Clip Pitch", "Change Fade In", "Change Fade
// Out"), unless a gesture is open, whose one step they join. Changed by an amount, every clip changes by it: clips moved
// together as far as the earliest can go (not before the song's start), each length at least what a trim leaves (a 64th of a
// beat), and an audio clip's gain and pitch kept within the editor's range and its fades, in seconds, within the clip; MIDI
// clips have none of those. Set to a value, each length, gain, pitch and fade becomes it, and the earliest start moves to it,
// the others with it.
enum class ClipProperty
{
    start,
    length,
    gain,
    pitch,
    fadeIn, // how long it is as it plays, in seconds
    fadeOut
};

void changeClips (ProjectContext&, const std::vector<ClipID>&, ClipProperty, double amount);
void setClipsTo (ProjectContext&, const std::vector<ClipID>&, ClipProperty, double value);

//==============================================================================
// "Change Clip Gain": in decibels, kept within the editor's range.
void setClipGain (ProjectContext&, ClipID, float decibels);

// "Normalize Clip": its gain set so that the loudest peak of the part of its file it plays plays at normalizedPeak, a
// little under full scale, as Apple and Avid advise leaving room (docs/design.md, section 7); within the editor's range.
// It reads the part as recorded (pitch and stretch barely move a peak, and fades only lower one); its file doesn't change.
// A clip whose part is silent, or whose file can't be read, keeps its gain.
void normalizeClip (ProjectContext&, ClipID);

// "Normalize": the same for each audio clip among these, from its own peak, as one undo step. Both read the parts in the
// background (model/arrangement/internal/AudioWork.h), and make their step once the peaks are in; nothing changes if a
// clip went or was trimmed meanwhile, and the user is told.
void normalizeClips (ProjectContext&, const std::vector<ClipID>&);

// Whether the work of an import, Normalize or Quantize Audio waits, reads or is still to make its change.
bool isReadingAudio (const ProjectContext&);

// "Change Clip Pitch": in semitones, with cents as hundredths, kept within the editor's range. The clip keeps its length.
void setClipPitch (ProjectContext&, ClipID, float semitones);

// "Reverse Clip", or "Play Clip Forwards": the same part of its audio plays, backwards, where the clip is.
void setClipReversed (ProjectContext&, ClipID, bool);

// "Follow Tempo", or "Stop Following Tempo". Following, the clip stretches with the song's tempo, from the tempo its file
// gives, or else the song's tempo where the clip starts, so that it sounds as it did until either tempo changes. Either
// way the clip keeps its start and the part of its audio it plays, so its length changes with its speed.
void setClipFollowsTempo (ProjectContext&, ClipID, bool);

// "Change Clip Tempo": the tempo its audio was played at, while it follows the song's, kept within the editor's range. The
// clip keeps its start and the part of its audio it plays, so it gets shorter or longer.
void setClipTempo (ProjectContext&, ClipID, double bpm);

//==============================================================================
// Warping (docs/design.md, section 7; docs/archive/recording-audit.md), as Ableton Live's: warp markers (PlaylistValues.h:
// WarpMarker) pin times of a clip's audio to beats of the song, the audio between two of them stretched to fit, and a clip
// with any follows the song's tempo; stopping following it takes them away. They are a clip's alias group's, which plays
// the same audio. Each change is an undo step of its own, named as its comment says, or joins an open gesture's (a drag's).

// Its markers, in its file's time order; none while it doesn't follow the song's tempo.
std::vector<WarpMarker> getWarpMarkers (const ProjectContext&, ClipID);

// The time in its audio file that plays at a beat as the clip plays it now (outside the file before and after it).
double getAudioTimeAt (const ProjectContext&, ClipID, BeatPosition);

// What a waveform of an audio clip draws of it (ui/playlist/ClipWaveform.h), as the clip is now: its audio file, the file as
// it was recorded, not the render that plays it stretched, pitched or reversed (the waveform shows the file unstretched, as
// Ableton Live shows a sample); where it is; backwards or not, and its gain; and where along the song its file plays: the
// time in the file at any beat, and the beats where that time stops going evenly along the beats. Those are its warp
// markers; and for a clip that plays the song's seconds rather than its beats (one that doesn't follow the tempo's changes),
// where the song's tempo changes, and the stretches where it ramps or bends to the next tempo, along which the seconds go
// evenly along no beats at all. None of it refers to the song.
struct ClipWaveformInfo
{
    juce::File file {};
    BeatRange beats {}; // the clip's
    bool reversed = false;
    float gain = 0.0f; // in decibels

    std::vector<BeatPosition> warpBeats {};          // where its warp markers play, in its file's time order
    std::vector<BeatPosition> tempoChanges {};       // where the song's tempo changes, from its start; none for a clip that follows
    std::vector<BeatRange> tempoRamps {};            // from a tempo that ramps or bends to the next, to the next
    std::function<double (BeatPosition)> fileTimeAt; // the time in the file that plays at a beat, as getAudioTimeAt() gives it
};

std::optional<ClipWaveformInfo> getClipWaveformInfo (const ProjectContext&, ClipID); // nothing for what isn't an audio clip

// How many of its file's samples play in a beat of the song where it plays them fastest, across all of its file (from before
// its start to after its end, as AudioClipInfo::content): between its warp markers, and where the song's tempo changes or
// ramps for a clip that plays the song's seconds. What the audio clip editor zooms in to, a sample at a time. 0 for what
// isn't an audio clip, or a file that can't be read.
double getMostSamplesPerBeat (const ProjectContext&, ClipID);

// "Add Warp Marker": one at a time of the file, where that plays now, so that nothing moves, the clip following the tempo from
// then on. False, and no step, for a time outside the file or within 10 ms of a marker.
bool addWarpMarker (ProjectContext&, ClipID, double time);

// "Move Warp Marker": the marker at a time of the file to another beat, the audio between it and the markers either side
// stretched to fit (with none before it there, a marker is added where the clip starts, which holds the audio there).
void moveWarpMarker (ProjectContext&, ClipID, double time, BeatPosition);

// "Delete Warp Marker"; "Delete Warp Markers": the clip plays straight at its tempo again.
void removeWarpMarker (ProjectContext&, ClipID, double time);
void removeWarpMarkers (ProjectContext&, ClipID);

// The hits in its audio (transients), each a time of the file with the beat it plays at now, as the editor shows them; found
// in the background the first time a file is asked for (nothing until then, an empty list for a clip that is gone).
std::optional<std::vector<WarpMarker>> getTransients (const ProjectContext&, ClipID);

// "Quantize Audio": in each audio clip among these (MIDI clips are left as they are), each hit it plays moves towards the
// nearest of a grid's lines (an editor's: GridSettings.h) by a share of the way (1 for all of it), through warp markers, the
// clip following the tempo, as Ableton Live quantizes audio. One undo step, made once the hits are found, in the background
// where they aren't yet (model/arrangement/internal/AudioWork.h): nothing changes if a clip went or plays another file
// meanwhile, and the user is told. Whether any is an audio clip.
void quantizeAudio (ProjectContext&, const std::vector<ClipID>&, const GridLines&, double strength = 1.0);
bool canQuantizeAudio (const ProjectContext&, const std::vector<ClipID>&);

//==============================================================================
// The renders Phazite makes in the background for the clips that follow the tempo, or are pitched or reversed (each clip
// silent until its own is ready; roadmap step 2.18), as the status bar shows them: how many are being made or wait their
// turn (clips that play the same render count once), and how much of all of them is done, from 0 to 1, since none was.
// None while nothing is being made, or no project is open.
struct ClipRenderProgress
{
    int renders = 0;
    double done = 0.0;
};

ClipRenderProgress getClipRenderProgress (const ProjectContext&);

// The clips whose renders are being made or wait their turn, each with how far its render has come (0 to 1), as the
// playlist shows them: silent until it is ready. None while nothing is being made.
std::map<ClipID, double> getClipsBeingRendered (const ProjectContext&);

// The clips whose renders failed (AudioState::failed), as the playlist shows them in place of a render's progress.
std::vector<ClipID> getClipsWhoseRenderFailed (const ProjectContext&);
} // namespace phazite
