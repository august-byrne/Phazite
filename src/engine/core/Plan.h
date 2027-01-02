// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite's engine plays: built on the message thread from the song (player/playback/), at the engine's sample
// rate, never changed once built, and handed to the audio thread whole (core/Handover.h). What sounds on from one plan
// to the next (a device's voices, a reverb's tail, a channel's fader) isn't in it: a plan points at it, kept by the
// song's IDs, so that a new plan doesn't reset the sound. Pieces that don't change (a track's notes) are shared between
// plans; each is freed with the last plan that points at it, on the message thread.
#pragma once

#include "TempoMap.h"
#include "engine/audio/AudioRegion.h"
#include "engine/nodes/Comparison.h"
#include "engine/nodes/Container.h"
#include "engine/nodes/DeviceNode.h"
#include "engine/nodes/NoteSequence.h"
#include "engine/nodes/PartOutput.h"
#include "engine/nodes/Strip.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace phazite::engine
{
struct Plan
{
    TempoMap tempo;

    // The longest block its buffers take, as it was made for (its strips', devices', chains' and containers'); 0 for a plan
    // with no buffers of its own, which takes blocks of any length. While the device's blocks grow, the engine plays them in
    // parts this long until it is handed the plan made for them.
    int maximumBlockSize = 0;

    // Its delay compensation, numbered by whoever builds the plans: a plan whose number isn't that of the plan before lines
    // its paths up otherwise (a delay that lines up two paths changed its length, as a device's latency did): while the song
    // plays, the engine fades what goes out down and up again across it (PlanSwitch.h), as it does around a jump.
    std::uint64_t alignment = 0;

    // Its paths' departures, numbered the same way: a plan whose number isn't that of the plan before has paths of that
    // one no more (a track deleted, a send taken away, a track moved to another bus), each marked by its delay with the
    // number of the plan it went with (nodes/Strip.h: Delay::getDeparture()), which the engine fades out alone across
    // it, everything else playing on as it was (PlanSwitch.h).
    std::uint64_t departures = 0;

    // Its song, numbered the same way: a plan whose number isn't that of the plan a strip played last is of another song in
    // that one's place (a version of it opened), or the strip is new. Where it plays on, each such strip's controllers and
    // programs are chased, as where playback jumps, and its notes as in any new plan (Engine::addNotes()).
    std::uint64_t song = 0;

    // What plays over and over while the loop is on, in beats; none while it is off.
    struct BeatRange
    {
        double start = 0.0, end = 0.0;
    };

    std::optional<BeatRange> loop;

    // Whether the metronome clicks on each of the time signature's beats while the song plays.
    bool metronome = false;

    // A modulator moving a fader's volume or pan (a channel's, or a container's chain's), a chain's crossover or a send's
    // level, by its place among its strip's (for a send, the sending strip's), by an amount from -1 to 1.
    struct Route
    {
        int source = 0;
        float amount = 0.0f;
    };

    // A strip whose sound another adds up: after its fader, or before it (a send before the fader); at a send's level (or
    // as it is); lined up with the others there by a delay (none when it needs none). Or one of its devices' parts, which
    // that device plays into an output of its own (a drum sampler's pad on a track of its own), from where the device is.
    // A send after the fader takes the strip's sound before its mute (beforeMute), so that its level's cut alone says
    // whether it sends (SendLevel): a strip that isn't heard can still send to one that is (one that is soloed). A send's
    // level may follow its automation (in the fader's positions), as late as the sound it sends comes into the sum (latency,
    // the delay compensation's there), and its track's modulators (by their places among the sending strip's).
    struct Input
    {
        int strip = 0;
        std::shared_ptr<Delay> delay {};
        bool beforeFader = false;
        std::shared_ptr<SendLevel> level {};
        std::shared_ptr<PartOutput> part {};
        bool beforeMute = false;
        std::shared_ptr<const Curve> levelCurve {}; // or none
        std::vector<Route> levelModulation {};
        int latency = 0;
    };

    // A device, with the parameters its automation moves, which follow the song as late as the sound comes into it (from
    // the devices before it, and for the master's, from the tracks it adds up), so that they line up with its sound; and
    // what modulates it, its sources its strip's modulators in their order (or none), whose values on a block's control
    // points the audio thread gives it for each block.
    struct Device
    {
        std::shared_ptr<DeviceNode> node {};
        std::vector<ParameterCurve> automation {};
        int latency = 0;
        std::shared_ptr<Modulation> modulation {};

        // The strip its sidechain listens to (after that strip's fader and before its mute), lined up with its sound by a
        // delay (none when it needs none); or none.
        int sidechain = -1;
        std::shared_ptr<Delay> sidechainDelay {};

        // What comes into it, held back so that it meets a sidechain that comes later than its own sound (a kick through a
        // linear-phase EQ keying a compressor on a bass): its strip's sound waits for the key, and comes out as much later
        // (its latency counts the wait); none when it needs none. An instrument's isn't held back (it takes notes): its
        // sidechain is lined up with its sound where it can be.
        std::shared_ptr<Delay> inputDelay {};

        // Its parts that play into outputs of their own, which other strips add up (Input::part): each one's buffer, and the
        // same as the device takes them; none for most devices.
        std::vector<std::shared_ptr<PartOutput>> partOutputs {};
        std::vector<devices::PartOutput> parts {};
    };

    // A container among a strip's devices (nodes/Container.h): all its chains' devices, in their order, so many from its
    // first among the strip's; each chain a run of them, which plays its part of the sound coming in (an instrument
    // container's, the strip's notes in its ranges, from silence) through its fader, whose volume and pan, and its
    // crossover, follow their automation (as late as its sound comes out of it) and its strip's modulators; each lined up
    // with the latest chain by a delay (none when it needs none). What came in, kept and delayed as much, mixes with what
    // they put out by the container's mix (an instrument container's has none).
    struct Container
    {
        int first = 0, count = 0;
        Split split = Split::layers;
        bool instrument = false;
        std::shared_ptr<ContainerState> state;

        struct Chain
        {
            std::int64_t id = 0; // the chain's
            int first = 0, count = 0;
            int latency = 0; // how late its sound comes out of it, in samples, from the strip's start
            std::shared_ptr<ChainState> state;
            std::shared_ptr<Delay> delay {};
            std::shared_ptr<const Curve> volume {}, pan {}, crossover {}; // or none
            std::vector<Route> volumeModulation {}, panModulation {}, crossoverModulation {};
        };

        std::vector<Chain> chains;
    };

    // A track, or the master: what it plays (its notes into its instrument, or the strips it adds up), through its devices
    // and its channel, whose volume (in the fader's positions) and pan may follow their automation.
    struct Strip
    {
        std::int64_t id = 0; // the track's ID, 0 for the master
        std::shared_ptr<StripState> state;
        std::shared_ptr<const NoteSequence> notes; // or none
        std::vector<AudioRegion> audio;            // its audio clips, which play beside its instrument
        std::vector<Device> devices;               // in the order the sound goes through them, an instrument first
        bool hasInstrument = false;

        // What tells the instrument it plays its notes into (or an instrument container's) from another, the same from plan
        // to plan for one loaded instrument: another instrument in its place, or a plug-in loaded again after a crash, has
        // another, and is sent the programs the chase finds as new (StripState::programsSent). 0 for none.
        std::uint64_t instrument = 0;

        // What it adds up, in the order it adds them: the player keeps that order whatever the order of the strips, so that
        // each sum is the same to the last bit however the strips are placed.
        std::vector<Input> inputs;

        // Where what it adds up comes in among its devices: before its device of this index, -1 before them all, as a bus's
        // sum does. A track others play into or send to adds them to its own sound (its
        // instrument's or its instrument container's, its clips', what it hears live) before its effects, so here after its
        // instrument (1, or so many as its container is) or before its first effect (0); its own sound held back to meet the
        // latest of them (delay compensation), the same on one thread or many (none when it needs none).
        int inputsAt = -1;
        std::shared_ptr<Delay> ownSoundDelay {};

        // The audio device's inputs it hears (a track without an instrument): one, on both sides, or a pair, by their
        // channels; or none.
        std::vector<int> inputChannels;
        int latency = 0; // how late its sound comes out, in samples, from its devices and what it adds up, as its fader's
                         // automation follows the song
        std::shared_ptr<const Curve> volume, pan;               // or none
        std::vector<std::shared_ptr<ModulatorNode>> modulators; // its modulators and macros, kept by their IDs
        // Each modulator's automation (a macro's value), or none; none at all where no macro of it is automated, as most
        // strips have none (so that a plan makes no list for them).
        std::shared_ptr<const std::vector<std::shared_ptr<const Curve>>> modulatorCurves;
        std::vector<Route> volumeModulation, panModulation;
        std::vector<Container> containers; // in their order among its devices

        // Whether another strip takes its sound before its fader (a send), or after its fader and before its mute (a
        // sidechain, or a send after the fader, Input::beforeMute), which it keeps for them. A muted strip plays on, its
        // channel silencing what comes out, so these hear it, as do the tracks that add up its devices' parts (Input::part),
        // each by its own mute.
        bool feedsBeforeFader = false, feedsSidechain = false, feedsBeforeMute = false;

        // Its taps: rings it writes what comes out of it at a point into, once a stretch, which the paths from it read
        // through their delays (Input::delay, Device::sidechainDelay, tapped: nodes/Strip.h; a Device::inputDelay and a
        // chain's delay have rings of their own): its output after its mute, its sound before its fader, its sound after its
        // fader and before its mute, or a device's part.
        enum class TapPoint
        {
            output,
            beforeFader,
            beforeMute,
            part
        };

        struct Tap
        {
            std::shared_ptr<DelayLine> ring;
            TapPoint point = TapPoint::output;
            std::shared_ptr<PartOutput> part {};
        };

        std::vector<Tap> taps;

        // Whether its instrument is handed its blocks early (devices::DeviceTraits::startsEarly, without a sidechain), its
        // notes and modulators taken first: the engine's, as it is given the plan.
        bool startsEarly = false;

        // Whether it is a track that holds clips (not a bus or the master); and whether it is armed to
        // record, when it plays live (never ahead), as what is played into it is heard at once.
        bool holdsClips = false;
        bool armed = false;

        // Whether its devices may play ahead of the audio device (render-ahead, Engine.h): the engine's, as it is given the
        // plan (Engine::findWhatPlaysAhead()). A track that holds clips whose own sound needs nothing played in the audio
        // device's block: it takes nothing in from another strip (no inputs, no device with a sidechain or held back for one),
        // hears none of the audio device's inputs, plays no device's part into an output of its own (a drum sampler's pads on
        // tracks of their own), has no modulator that listens to its sound (an envelope follower), and its modulators move
        // neither its fader, its pan nor its sends' levels (which its channel and the strips it sends to read as played); and it
        // isn't armed.
        bool mayPlayAhead = false;

        // The engine's too: whether its own sound is its alone, a track that holds clips and takes nothing in (as for
        // mayPlayAhead), so that what was made of it ahead under a plan before is still what it plays in this one, where it
        // may not play ahead (a modulator on its fader added); and the places among its modulators of those that its fader,
        // its pan or its sends' levels read as they are played (which a stretch whose sound was made plays here), from so far
        // among the plan's (getModulatorsHeard()).
        bool playsAlone = false;
        int heardFrom = 0, heardCount = 0;

        // What hears it, and what comes into it (with its own sound, where it has one), in a render that asks for it
        // (OfflineRender::Job::hearChannels, hearInputs), kept by who asked for as long as the plan plays; none live.
        StripListener* listener = nullptr;
        StripListener* inputListener = nullptr;
    };

    // In the order they play, by depth: first those that take nothing in, then those that take in only those (the strips
    // they add up, those that send to them and those their devices' sidechains listen to), and so on, so that each comes
    // after all it takes in, and the engine's threads take every track before a bus that waits for it. The master last,
    // whose sound goes out; none in a plan of the transport alone.
    std::vector<Strip> strips;

    // The strips whose instruments are handed their blocks early, in their order: the engine's, as it is given the plan.
    std::vector<int> earlyStrips;

    // The places among their strips' modulators of those that the strips' faders, pans and sends' levels read, one strip
    // after another (Strip::heardFrom): the engine's, as it is given the plan, and none where none is read. Kept here, not in
    // each strip, so that a plan's strips cost nothing more to make or move.
    std::shared_ptr<const std::vector<int>> modulatorsHeard;

    std::span<const int> getModulatorsHeard (const Strip& strip) const noexcept
    {
        if (modulatorsHeard == nullptr || strip.heardCount == 0)
            return {};

        return std::span (*modulatorsHeard).subspan ((size_t) strip.heardFrom, (size_t) strip.heardCount);
    }

    // A version's bounce heard against the song, after the master (Comparison.h): its whole file from the version's start,
    // where each of the song's beats is in it (the version's tempo map, at the plan's rate), and which of the two is heard.
    // None while nothing is compared.
    struct Comparison
    {
        AudioRegion bounce;
        TempoMap tempo;
        std::shared_ptr<ComparisonState> state;
    };

    std::optional<Comparison> comparison;
};
} // namespace phazite::engine
