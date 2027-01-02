// SPDX-License-Identifier: AGPL-3.0-or-later
// Check Mix, for the window and for an AI: likely problems of the song's mix, found by rendering it and measuring what
// comes out, each said in plain words with the tracks and the bars it is at. It never changes the song: no undo step, and
// nothing of it is saved. The latest check lives with what plays the open project and goes as another opens; views
// hear of it through ProjectContext::Listener::mixCheckChanged(). The rules and their thresholds are in
// internal/MixCheck.h. Message thread.
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

namespace phazite
{
class CommandRegistry;
class ProgressHost;
class ProjectContext;

// What a mix can have wrong, in the order the results list them: what damages the sound first, then what listeners elsewhere
// hear, then the balance.
enum class MixProblemKind
{
    clipping, // over full scale
    truePeak, // under full scale, but over -1 dBTP between the samples
    tooLoud,  // against the target chosen (MixTarget)
    tooQuiet,
    wideRange, // the loudness range
    narrowRange,
    mono,        // what goes when the two sides are added up
    lowsCancel,  // two tracks' lows out of phase, a kick's and a bass's
    crowdedLows, // two tracks as loud as each other in the same lows
    crowdedMids,
    harsh,     // too much between 2 and 5 kHz
    wideBass,  // lows at the sides
    silent,    // a track whose clips play and which nobody hears, or a whole mix
    farQuieter // a track far under the rest
};

// Bars running, from the first to the last, counted from 0 as Bars does (TempoValues.h).
struct BarRun
{
    int first = 0, last = 0;

    bool operator== (const BarRun&) const noexcept = default;
};

// The loudness a mix is held against. Broadcast is EBU R 128's -23 LUFS within 1 LU; streaming is -14 within 2, what
// Spotify says it turns songs to; loud is -9 within 2, for a club or a loud release, which no standard sets.
enum class MixTarget
{
    streaming,
    broadcast,
    loud,
    none
};

struct MixTargetLevel
{
    float loudness = 0.0f, tolerance = 0.0f; // in LUFS, and LU either way
};

std::optional<MixTargetLevel> getTargetLevel (MixTarget); // none for none

// One problem, as the results show it. Its words are made as it is read, so that a track renamed since is called by its name.
struct MixFinding
{
    MixProblemKind kind = MixProblemKind::clipping;
    std::vector<TrackID> tracks {}; // those it is about, still there; none for the whole mix
    std::vector<BarRun> bars {};    // where it is; none for the whole song
    BeatRange range {};             // from the first of them to the end of the last, as the song's bars were when checked
    bool dismissed = false;

    juce::String problem {}, trackNames {}, barNames {}, why {}; // "Clips, 1.2 dB over full scale", "Bass", "Bars 5 to 8", ...
};

struct MixCheckStatus
{
    enum class Stage
    {
        unchecked,
        running,
        checked,
        failed
    };

    Stage stage = Stage::unchecked;
    float progress = 0.0f;     // while it runs, from 0 to 1
    juce::String whyFailed {}; // where it failed
    bool isCurrent = false;    // whether the song still sounds as it was checked, whatever its tracks are called now
    std::optional<float> loudness {}, loudnessRange {}, truePeak {}; // of the whole mix: LUFS, LU and dBTP
    std::vector<MixFinding> findings {};                             // those dismissed among them
};

MixCheckStatus getMixCheckStatus (const ProjectContext&); // unchecked in a context that nobody plays

// Only whether the song still sounds as it was checked: a few comparisons, whatever the song's size, for a view to ask often.
bool isMixCheckCurrent (const ProjectContext&);

// Why the mix can't be checked now, or empty: no song, nobody to play it, nothing in it to play, or it records.
juce::String getWhyNotCheckMix (const ProjectContext&);

// Checks the mix: stops the song, renders it once off the audio thread, measuring the mix and each track as they play, with
// its progress and Cancel in the host, and then tells the listeners. A check cancelled leaves the results of the one before.
// Listeners are told as it begins too, so that the window can show where the results will be.
void checkMix (ProjectContext&, ProgressHost&);

MixTarget getMixTarget (const ProjectContext&);
void setMixTarget (ProjectContext&, MixTarget); // holds the results against it at once, without another check

// Shows where a problem is: selects its tracks and the time range across them (a range over every track for the whole mix),
// and puts the playhead at its start, as clicks would. No change of the song. Nothing while it records.
void showMixFinding (ProjectContext&, const MixFinding&);

// Hides a problem until Phazite closes or another project opens, a later check's of the same kind on the same tracks too; and
// brings back all that were.
void dismissMixFinding (ProjectContext&, const MixFinding&);
void restoreMixFindings (ProjectContext&);

// Registers mix.check (Check Mix), for people; and for an AI mix.startCheck, which starts one and returns at once, and
// mix.getCheck, which reads the latest: its stage, its progress, whether it is current, its figures and its problems.
void addMixCheckCommands (CommandRegistry&, ProjectContext&, ProgressHost&);
} // namespace phazite
