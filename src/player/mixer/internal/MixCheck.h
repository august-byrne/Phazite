// SPDX-License-Identifier: AGPL-3.0-or-later
// Check Mix's insides (player/mixer/MixCheckModel.h), for the player and the tests: what the rules read, plain values worked
// out of the song on the message thread and of its render as it streams (engine/analysis/MixMeter.h); the rules, which any
// thread may run; and what the open project keeps of the latest check.
#pragma once

#include "engine/analysis/MixMeter.h"
#include "player/mixer/MixCheckModel.h"
#include "song/base/IDs.h"
#include "song/base/Progress.h"
#include "song/base/internal/SongState.h"
#include "song/commands/CommandRegistry.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
// The thresholds, each with why it is where it is. Tuned on the example songs, whose mixes were approved by ear: as they come
// they have no problem, and each that one is spoiled with is found (tests/ExampleSongTests.cpp). A check that cries wolf is
// dismissed and never run again, so where in doubt each lets a mix pass.
namespace mixLimits
{
    // The bars running that two tracks crowd each other's lows in, or a bass is wide, or the mix is harsh, before it is a
    // problem: one or two are a fill, a single boom or the top of a riser. In the mids six, as two layers of a break meet for
    // three or four while their chords change. All of a song shorter than that.
    inline constexpr int barsRunning = 3, barsCrowdingMids = 6;

    // 0 dBFS, and a twentieth of a decibel: the least that its words, to a tenth, don't call 0.0 dB over.
    inline constexpr float clipping = 1.0058f;

    // EBU R 128 (2023): at most -1 dBTP. A tenth of a decibel for a limiter set to exactly that.
    inline constexpr float truePeak = -1.0f, truePeakTolerance = 0.1f;

    // LU. EBU R 128 leaves the range to the programme; 20 is a film's, too wide for a car or a phone. Under 1 a song of a
    // minute or more has no quieter part at all: the example songs have 2.4 and more, and a loud part of one by itself 0.3 to
    // 1. A loop shorter than that has no parts to tell.
    inline constexpr float widestRange = 20.0f, narrowestRange = 1.0f;
    inline constexpr double shortestSongForRange = 60.0; // seconds

    // The mix is held against what it loses in mono, in decibels: two sides that have nothing in common lose 3, as wide pads
    // and doubled guitars do, so only what loses clearly more has sides that cancel. A track alone loses 6 before it is
    // named, as it is only a part of what is heard, and only while within 12 dB of the mix, where its loss is heard. From
    // 120 Hz up, as the lows have a rule of their own (monoLossOfLows), which is the one that names a bass: a track, or a mix,
    // whose sound from 120 Hz up is over 12 dB under its own lows has nothing there but what of them reaches so far.
    inline constexpr float monoLossOfMix = 4.5f, monoLossOfTrack = 6.0f, monoAudible = 12.0f, monoUnderLows = 12.0f;
    inline constexpr int monoBars = 8; // the parts a song without sections is judged by

    // Lows that count: in a bar whose lows are within 10 dB of those of the song's loudest, so that a break without a bass is
    // not judged by what is left there, and at least a tenth (-10 dB) of everything in the bar, so that a song without a bass
    // is not judged by the lowest notes of its guitars; a track's within 10 dB of the loudest track's, and of its own in the
    // bars beside, so that a note that rings on past the bar line isn't one of the next; and over -50 dBFS, under which a small
    // speaker plays nothing of them.
    inline constexpr float loudLows = 10.0f, lowsOfAll = 10.0f, faintestLows = -50.0f;

    // Two tracks' lows cancel where their sum has lost 3 dB, half its power, of what the two have apart. Read only where
    // both sound (within 20 dB of their own loudest in the bar), in at least 4 windows (two kicks), so that one meeting of two
    // waves in passing isn't it.
    inline constexpr float lowsLost = 3.0f, sounding = 20.0f;
    inline constexpr int fewestWindows = 4;

    // Two tracks crowd each other where most (60 %) of what one of them holds sounds while the other is as loud as it, no more
    // than 3 dB apart: window by window, as a kick and the bass between its hits are as loud as each other over a bar and yet
    // hardly meet. And where at least 60 % of the two is in the same place: two guitars panned hard apart are not. At most 5
    // pairs, those over the most bars, as a list of twenty helps nobody.
    //
    // In the lows the other may be louder by more than that, as a kick's hits drown in a bass that is turned up. Both are as
    // loud there, while they sound, as the loudest track, or no more than 6 dB under it; or the one that is covered has little
    // else: nothing is left of a kick turned far down, while a guitar is still heard where a bass covers its thump. That is
    // 70 % of what leaves its fader while its lows sound: of the example songs' kicks it is 72 to 94 %, and of a bass with a
    // growl over it 48 to 58. At its fader, as past a dark EQ on the master every bass is nothing but lows. And so over the bars
    // running together, not only in each: two basses that take turns meet in every bar, the one's last note ringing on under
    // the other's first.
    //
    // In the mids a sound has other octaves to be heard by where one of them is covered, so only two that are as loud as each
    // other count, in a band of an octave or so: each at least a quarter (-6 dB) of everything in it, and the band a tenth
    // (-10 dB) of the whole, as an octave of pink noise is. There one that is wide and one in the middle are parted too.
    inline constexpr float crowdedAlike = 3.0f, crowdedLowsUnder = 6.0f, crowdedShare = 6.0f, crowdedBand = 10.0f;
    inline constexpr double crowdedTogether = 0.6, crowdedPlace = 0.6, mostlyLows = 0.7;
    inline constexpr int mostPairs = 5;

    // 2 to 5 kHz as strong as everything from 120 Hz up to it: about 5 dB over pink noise, which mixes follow or fall below.
    // Only in bars within 10 dB of the song's mean, so that a hi-hat alone in a break isn't it.
    inline constexpr float harsh = 0.0f, harshBarUnderMean = 10.0f;

    // Lows that lose in mono what a track may not lose over them, the mix's as much as a track's, as one bass is most of what
    // is there. Sides that have nothing in common lose 3. The sub of Exodus, through a wide, slow chorus on purpose, loses 2 over
    // the song, 4.5 for three bars and 7 for one, as the chorus's waves come and go.
    inline constexpr float monoLossOfLows = 6.0f;

    // A track whose clips play, or a whole mix, whose peak never passes -70 dBFS, EBU R 128's own floor for what counts as
    // sound; and a track 30 LU under the tracks together where it is loudest (within 10 LU of its loudest, as R 128's gate
    // counts, so that the rests between its notes don't count), which the others cover whole. Not one that is heard at pitches
    // of its own, as a record's crackle over the highs is: within 20 dB of everything in some band, where a sound begins to be
    // heard under another, and that band within 30 dB of the whole, so that it is heard itself.
    inline constexpr float silent = -70.0f, farQuieter = 30.0f, trackGate = 10.0f, heardInBand = 20.0f, heardBand = 30.0f;
} // namespace mixLimits

// A problem as the rules find it.
struct MixProblem
{
    MixProblemKind kind = MixProblemKind::clipping;
    std::vector<TrackID> tracks {};
    std::vector<BarRun> bars {};
    float amount = 0.0f; // the kind's own: dB over, dBTP, LUFS, LU, dB lost, LU under; 0 where it has none
};

// What the rules read.
struct MixInput
{
    struct Track
    {
        TrackID id {};

        // Whether silent and far quieter say something of it: not where it may be so on purpose, or is heard elsewhere (a
        // sidechain's source, a pad's track, a drum sampler's whose pads have tracks, one that sends before its fader).
        bool isBalanced = true;
        std::vector<char> plays {};    // for each window, whether a clip of it plays
        engine::MixMeasure own {};     // as it leaves its fader
        engine::MixMeasure measure {}; // as it is heard in the mix: past the buses it goes through, and the master's effects
    };

    std::shared_ptr<const engine::MixWindows> windows {};
    std::vector<BarRun> parts {}; // the song's sections, or runs of bars, which mono is judged by
    std::vector<Track> tracks {};
    std::vector<std::pair<TrackID, TrackID>> linked {}; // pairs of which one plays through the other
    engine::MixMeasure master {};
};

// Every problem but those of loudness against a target, in the order of their kinds and then of their bars. Any thread.
std::vector<MixProblem> findMixProblems (const MixInput&);

// The loudness against a target, or none. Any thread.
std::optional<MixProblem> checkLoudness (std::optional<float> integrated, MixTarget);

// What the open project keeps of its latest check, which its context's player holds (player/project/internal/ContextPlayer.h)
// and forgets as another project opens. Shared, as a render on its way asks whether it is still there.
class MixCheck final : public std::enable_shared_from_this<MixCheck>
{
public:
    explicit MixCheck (const ProjectContext&);

    void start (ProgressHost&);
    MixCheckStatus getStatus() const;
    bool isCurrent() const;
    bool isRunning() const noexcept { return running != nullptr; }

    MixTarget getTarget() const noexcept { return target; }
    void setTarget (MixTarget);

    void dismiss (const MixFinding&);
    void restoreDismissed();

    void forget(); // another project: the results, what was dismissed, and what a render on its way would bring

private:
    class Render;
    struct Found;
    using Dismissed = std::pair<MixProblemKind, std::vector<TrackID>>; // its tracks sorted, whatever their order in the song

    const ProjectContext& context;
    MixTarget target = MixTarget::streaming;
    const ProgressItem* running = nullptr; // the host's, which says so as it goes
    std::shared_ptr<const Found> found;    // the latest check's results: none before one, or where it failed
    juce::String whyFailed;
    std::set<Dismissed> dismissed;

    static Dismissed toDismissed (MixProblemKind, std::vector<TrackID>);
    void ended (const Render&, std::shared_ptr<const Found>, const juce::Result&);
    void cancelled (const Render&);
};

// The latest check of the mix of the song a context holds; none in a context that nobody plays, which has nothing to render
// it with.
MixCheck* findMixCheck (const ProjectContext&);

// mix.startCheck and mix.getCheck (MixCheckModel.h: addMixCheckCommands()), as the registry runs them for an assistant.
namespace script
{
    // Starts a check and gives { stage: "running" } at once; refused while the song plays or records, or another check runs,
    // and as busy while the window shows other work or the user is in the middle of an edit.
    CommandResult startMixCheck (ProjectContext&, ProgressHost&);

    // The latest check: { stage: unchecked, running, checked or failed, progress, current, error, loudness, target,
    // loudnessRange, truePeak, problems: [ { kind, problem, tracks, bars: [ { first, last } ], start, length, why, dismissed }
    // ] }, its bars from 1 and its places in beats; the figures none where nothing was measured.
    CommandResult readMixCheck (const ProjectContext&);
} // namespace script
} // namespace phazite
