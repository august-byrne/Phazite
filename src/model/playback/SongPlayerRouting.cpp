// SPDX-License-Identifier: AGPL-3.0-or-later
// The song player's channels and the paths between them (SongPlayer.h): the order they play in, each after what it takes in;
// what plays into a strip, lined up with the latest of it (delay compensation); the delays, with the rings they read and the
// taps that write them; and what a render leaves out.
#include "engine/core/Engine.h"
#include "internal/SongPlayerParts.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Numbers.h"
#include "model/base/internal/TracksValue.h"
#include "model/mixer/internal/Mixer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
using namespace songPlayerInternal;

namespace
{
    // The room a path's ring has besides its delay: a third of a second at a rate, as a power of two (16,384 samples at 44.1
    // and 48 kHz, 65,536 at 192 kHz).
    int getRingRoom (double sampleRate)
    {
        auto room = 1;

        while (room < toWhole<int> (std::ceil (sampleRate / 3.0)))
            room *= 2;

        return room;
    }
} // namespace

std::vector<SongPlayer::ChannelInfo> SongPlayer::getChannels (const SongTracks& songTracks, const SongSends& songSends) const
{
    // Each track's and bus's: where it goes (the channel it plays into, a track or the bus it is in, or the master, or nowhere:
    // TracksValue.h, findOutput()), and what it takes in.
    std::vector<ChannelInfo> infos;
    const auto& all = getDevicesValue (song);

    for (const auto id : getTrackOrder (song).order)
    {
        const auto* value = songTracks.tracks.find (id.getRaw());

        if (value == nullptr || (value->isFolder() && ! value->fader.isValid()))
            continue; // a plain folder's VCA turns its tracks (setChannelFrom())

        ChannelInfo info;
        info.value = *value;
        info.id = getChannelKey (*value);

        if (const auto* output = songTracks.tracks.find (findOutput (songTracks, *value).getRaw()))
            info.output = getChannelKey (*output);

        if (const auto* list = songSends.tracks.find ((std::uint64_t) info.id))
            for (const auto sendID : *list)
                if (const auto* send = songSends.find (sendID))
                    info.sends.push_back (*send);

        // A pad track plays its drum sampler's pad, after the sampler's track.
        if (value->pad.has_value())
        {
            info.padDevice = (std::int64_t) value->padDevice.getRaw();
            info.pad = *value->pad;
            info.padSource = (std::int64_t) getDeviceChannel (song, DeviceID::fromRaw ((std::uint64_t) info.padDevice)).getRaw();
        }

        infos.push_back (std::move (info));
    }

    for (auto& info : infos)
    {
        for (const auto& other : infos)
        {
            if (other.output == info.id)
                info.needs.push_back (other.id);

            for (const auto& send : other.sends)
                if ((std::int64_t) send.to.getRaw() == info.id)
                    info.needs.push_back (other.id);
        }

        // A lambda handed itself, not a std::function that holds it, which would allocate on libstdc++ for its three
        // references.
        const auto addSidechains = [&info, &all] (const auto& self, const DeviceValue& device) -> void
        {
            if (isDeviceForm (device))
            {
                if (const auto source = (std::int64_t) device.sidechain.getRaw(); source != 0)
                    info.needs.push_back (source);
            }
            else
            {
                forEachInside (all, device, [&self] (const DeviceValue& inside) { self (self, inside); });
            }
        };

        forEachOnChannel (all, info.value, [&addSidechains] (const DeviceValue& device) { addSidechains (addSidechains, device); });

        if (info.padSource != 0)
            info.needs.push_back (info.padSource);
    }

    // In an order in which each comes after what it takes in; what would feed itself (a sidechain or a send round a loop)
    // is refused.
    std::vector<ChannelInfo> ordered;
    std::map<std::int64_t, int> marks; // 1 while visiting, 2 once placed
    std::map<std::int64_t, size_t> indices;

    for (size_t i = 0; i < infos.size(); ++i)
        indices[infos[i].id] = i;

    const auto visit = [&] (size_t index, auto& visitNext) -> void
    {
        auto& info = infos[index];
        marks[info.id] = 1;

        for (const auto need : info.needs)
        {
            if (! indices.contains (need))
                continue;

            if (marks[need] == 1)
                info.refused.insert (need);
            else if (marks[need] == 0)
                visitNext (indices[need], visitNext);
        }

        // Its depth, from what it takes in, each placed before it now.
        for (const auto need : info.needs)
            if (indices.contains (need) && ! info.refuses (need))
                info.depth = std::max (info.depth, infos[indices[need]].depth + 1);

        marks[info.id] = 2;
        ordered.push_back (info);
    };

    for (size_t i = 0; i < infos.size(); ++i)
        if (marks[infos[i].id] == 0)
            visit (i, visit);

    return ordered;
}

void SongPlayer::addInputs (Compiling& compiling, engine::Plan& plan, engine::Plan::Strip& strip, std::vector<engine::Plan::Input> inputs)
{
    // How late each comes: a strip's sound after its devices; a device's part as late as the device's sound comes out of it.
    const auto getLatency = [&compiling, &plan] (const engine::Plan::Input& input)
    {
        if (input.part != nullptr)
            if (const auto found = compiling.partSources.find (input.part.get()); found != compiling.partSources.end())
                return found->second.latency;

        return plan.strips[(size_t) input.strip].latency;
    };

    // Each lined up with the latest (delay compensation): the strip's own sound comes in as late as that, which a send's
    // automation follows the song as late as.
    for (const auto& input : inputs)
        strip.latency = std::max (strip.latency, getLatency (input));

    for (auto& input : inputs)
    {
        input.latency = strip.latency;
        const auto& from = plan.strips[(size_t) input.strip];
        using Point = engine::Plan::Strip::TapPoint;

        // Its output, a send before its fader and one after it, each a path of its own (a channel can play into another and
        // send to it too); or a pad of a sampler on it.
        TapKey tap { from.id, input.beforeFader ? Point::beforeFader : input.beforeMute ? Point::beforeMute : Point::output };

        if (input.part != nullptr)
        {
            const auto source = compiling.partSources.find (input.part.get());
            tap = { from.id, Point::part, source != compiling.partSources.end() ? source->second.sampler : 0, input.part->getPart() };
        }

        const PathKey path { strip.id, tap };
        input.delay = getDelay (compiling, path, strip.latency - getLatency (input), tap, input.part);
        pathDestinations[path] = strip.id;
        strip.inputs.push_back (std::move (input));
    }
}

std::shared_ptr<engine::Delay> SongPlayer::getDelay (Compiling& compiling, const PathKey& key, int length, std::optional<TapKey> tap,
                                                     std::shared_ptr<engine::PartOutput> part, bool comesAndGoes)
{
    // A path the last plan lined up otherwise (a device's latency changed, or one with latency came or went): the plans'
    // alignment moves on (compile()). A new path isn't one: its delay plays nothing until it holds as much of the past as it
    // reaches back, and fades in then. Nor is one that doesn't come and go with what the song routes (a device's own sound held back
    // for its sidechain): it never fades in as a path new to a song that plays does.
    const auto samples = std::max (0, length);

    const auto found = pathLengths.find (key);
    const auto isNew = comesAndGoes && found == pathLengths.end() && ! compiling.afresh;

    if (found != pathLengths.end() && found->second != samples)
        compiling.realigned = true;

    pathLengths[key] = samples;
    compiling.usedDelays.insert (key);
    auto& kept = delays[key];

    // A render plays the song once, as it is: a path with no delay needs none, and one with a delay a ring as long and no
    // longer (finishRings()), so that what a render keeps is what its delays reach back, however many paths it has.
    if (! compiling.isLive() && samples == 0)
    {
        kept = nullptr;
        return nullptr;
    }

    // Live, every path keeps a ring, delayed or not, and keeps it when its delay goes back to none, so that one that comes
    // to need a delay has its past (known bug 167: the first latency on a sum silenced every other path for as long): room
    // for a third of a second more than its delay at the device's rate (16,384 samples at 48 kHz), so that a change within
    // that never goes silent; past it, a longer ring that reads the past from this one. The paths from one point of a strip
    // (a track's sends, a sidechain listening to it) share one, its tap, which it writes once a stretch, as
    // long as the longest of them needs and the stretch it writes; the others' (a container's chains) have their own.
    // Made empty: a render's plan may leave out the path (finishRings() makes the room of those it plays).
    const auto room = compiling.isLive() ? getRingRoom (preparedRate) : 0;
    const auto fade = std::max (1, roundToWhole<int> (engine::Engine::fadeSeconds * preparedRate));

    if (tap.has_value())
    {
        compiling.tappedPaths[key] = { *tap, isNew };

        if (part != nullptr)
            compiling.tapParts[*tap] = std::move (part);

        auto& ring = taps[*tap];
        const auto needed = samples + preparedBlockSize;

        if (ring == nullptr || ring->getCapacity() < needed)
            ring = std::make_shared<engine::DelayLine> (needed + room, ring, false);

        if (kept == nullptr || ! kept->isTapped() || kept->getLength() != samples || kept->getLine() != ring)
            replace (kept, std::make_shared<engine::Delay> (ring, samples, fade, isNew, true), compiling.isLive());

        return kept;
    }

    if (kept == nullptr || kept->isTapped() || kept->getLength() != samples)
    {
        auto line = kept != nullptr && ! kept->isTapped() ? kept->getLine() : nullptr;

        if (line == nullptr || line->getCapacity() < samples || (! compiling.isLive() && line->getCapacity() != samples))
            line = std::make_shared<engine::DelayLine> (samples + room, std::move (line), false);

        replace (kept, std::make_shared<engine::Delay> (std::move (line), samples, fade, isNew), compiling.isLive());
    }

    return kept;
}

void SongPlayer::replace (std::shared_ptr<engine::Delay>& kept, std::shared_ptr<engine::Delay> by, bool isLive)
{
    // Live, the delay it takes the place of is held for the engine to see how much further back it reads, while that one
    // hasn't played (engine/core/PlanSwitch.h: the hold across a leave); a render's plans don't fade.
    if (isLive)
        by->takePlaceOf (std::move (kept));

    kept = std::move (by);
}

void SongPlayer::finishRings (const Compiling& compiling, engine::Plan& plan)
{
    // The delays the plan plays (a render's, those of what it doesn't leave out).
    std::set<const engine::Delay*> played;

    const auto forEachDelay = [&plan] (auto&& take)
    {
        for (auto& strip : plan.strips)
        {
            for (auto& input : strip.inputs)
                take (input.delay);

            take (strip.ownSoundDelay);

            for (auto& device : strip.devices)
            {
                take (device.sidechainDelay);
                take (device.inputDelay);
            }

            for (auto& container : strip.containers)
                for (auto& chain : container.chains)
                    take (chain.delay);
        }
    };

    forEachDelay (
        [&played] (const std::shared_ptr<engine::Delay>& delay)
        {
            if (delay != nullptr)
                played.insert (delay.get());
        });

    // Each tap as long as the longest path it plays needs and the stretch its strip writes (a render's no longer: one that
    // was made longer for a path the render left out is made again, holding nothing yet); one nothing the plan plays reads
    // let go of.
    std::map<TapKey, int> needed;

    for (const auto& [key, path] : compiling.tappedPaths)
        if (const auto& delay = delays[key]; delay != nullptr && played.contains (delay.get()))
            needed[path.tap] = std::max (needed[path.tap], delay->getLength() + preparedBlockSize);

    std::erase_if (taps, [&needed] (const auto& tap) { return ! needed.contains (tap.first); });

    for (auto& [tap, ring] : taps)
        if (! compiling.isLive() && ring->getCapacity() != needed[tap])
            ring = std::make_shared<engine::DelayLine> (needed[tap], ring, false);

    // The paths that read a tap made again since their delays were (a longer path from the same point came after them):
    // each a delay of the same length reading the new one.
    std::map<const engine::Delay*, std::shared_ptr<engine::Delay>> repointed;
    const auto fade = std::max (1, roundToWhole<int> (engine::Engine::fadeSeconds * preparedRate));

    for (const auto& [key, path] : compiling.tappedPaths)
    {
        auto& delay = delays[key];

        if (delay != nullptr && played.contains (delay.get()) && delay->getLine() != taps.at (path.tap))
        {
            const auto* was = delay.get();
            replace (delay, std::make_shared<engine::Delay> (taps.at (path.tap), delay->getLength(), fade, path.isNew, true),
                     compiling.isLive());
            repointed[was] = delay;
        }
    }

    forEachDelay (
        [&repointed] (std::shared_ptr<engine::Delay>& delay)
        {
            if (delay != nullptr)
            {
                if (const auto found = repointed.find (delay.get()); found != repointed.end())
                    delay = found->second;

                delay->getLine()->allocate();
            }
        });

    // Each tap on the strip that writes it, its room made.
    std::map<std::int64_t, engine::Plan::Strip*> byID;

    for (auto& strip : plan.strips)
        byID[strip.id] = &strip;

    for (const auto& [tap, ring] : taps)
    {
        const auto strip = byID.find (tap.strip);

        if (strip == byID.end())
        {
            jassertfalse; // a path the plan plays comes from a strip it plays
            continue;
        }

        ring->allocate();
        const auto part = compiling.tapParts.find (tap);
        strip->second->taps.push_back ({ ring, tap.point, part != compiling.tapParts.end() ? part->second : nullptr });
    }

    // The rings the rings took the place of, and the delays the delays did, let go of once they are done with them.
    for (const auto& [tap, ring] : taps)
        ring->letGoOfTheOld();

    for (const auto& [key, delay] : delays)
    {
        if (delay != nullptr)
        {
            delay->letGoOfThePrevious();

            if (delay->getLine() != nullptr)
                delay->getLine()->letGoOfTheOld();
        }
    }
}

void SongPlayer::markWhatReadsLeaving (engine::Plan& plan)
{
    // The strips a path that left went into (a channel a send went to, a bus, a strip a container's chain was in) hold what
    // it added as it faded, and so does what they go into: a path that reads one of them, its delay grown, would play
    // that again after the engine's dip, which it holds the mix silent across for as long (engine/core/PlanSwitch.h:
    // the hold across a leave). The others' growth plays again only what is there now, as any change of the compensation does, under
    // the dip. A second after such a path left, the engine has taken its plan long since: what it went into is no longer
    // counted (whose rings hold a third of a second more than their delays).
    const auto now = juce::Time::getMillisecondCounter();
    std::erase_if (leftInto, [now] (const auto& into) { return now - into.second > 1000; });

    if (leftInto.empty())
        return;

    std::set<std::int64_t> holding;

    for (const auto& [id, when] : leftInto)
        holding.insert (id);

    // In the plan's order, each after what it takes in.
    for (auto& strip : plan.strips)
    {
        for (auto& input : strip.inputs)
        {
            if (holding.contains (plan.strips[(size_t) input.strip].id))
            {
                if (input.delay != nullptr)
                    input.delay->markReadsLeaving();

                holding.insert (strip.id);
            }
        }

        for (auto& device : strip.devices)
        {
            if (device.sidechain >= 0 && device.sidechainDelay != nullptr && holding.contains (plan.strips[(size_t) device.sidechain].id))
                device.sidechainDelay->markReadsLeaving();

            // What a device holds back for its sidechain is its strip's own sound.
            if (device.inputDelay != nullptr && holding.contains (strip.id))
                device.inputDelay->markReadsLeaving();
        }

        // So is what a track others play into holds back for them (a chain of its instrument container that left).
        if (strip.ownSoundDelay != nullptr && holding.contains (strip.id))
            strip.ownSoundDelay->markReadsLeaving();

        if (holding.contains (strip.id))
            for (auto& container : strip.containers)
                for (auto& chain : container.chains)
                    if (chain.delay != nullptr)
                        chain.delay->markReadsLeaving();
    }
}

void SongPlayer::leaveOutWhatIsNotHeard (engine::Plan& plan)
{
    // A render plays the song as it is, once, nothing unmuted meanwhile: what it can't hear is left out, so that it costs
    // nothing (a muted track's instrument plays on live, for when it is heard again). From the master back, in the plan's
    // order reversed (each strip after what it takes in), a strip is heard if one heard takes it in: after its fader while
    // its channel is heard, through a send that sends (a muted track's sends before its fader go on), as a sidechain one
    // listens to, or as the sampler a pad's track adds a part of.
    if (plan.strips.empty())
        return;

    std::vector<bool> heard (plan.strips.size(), false);
    heard.back() = true;

    for (auto i = plan.strips.size(); i-- > 0;)
    {
        if (! heard[i])
            continue;

        const auto& strip = plan.strips[i];

        for (const auto& input : strip.inputs)
        {
            auto& from = *plan.strips[(size_t) input.strip].state;
            const auto sends = input.level != nullptr ? ! input.level->isCut()
                                                      : input.part != nullptr || input.beforeFader || from.getChannel().isAudible();
            if (sends)
                heard[(size_t) input.strip] = true;
        }

        for (const auto& device : strip.devices)
            if (device.sidechain >= 0)
                heard[(size_t) device.sidechain] = true;
    }

    // The others left out, what they fed with them, and what points at a strip by its place moved with it.
    std::vector<int> places (plan.strips.size(), -1);
    std::vector<engine::Plan::Strip> kept;

    for (size_t i = 0; i < plan.strips.size(); ++i)
    {
        if (heard[i])
        {
            places[i] = (int) kept.size();
            kept.push_back (std::move (plan.strips[i]));
        }
    }

    for (auto& strip : kept)
    {
        std::erase_if (strip.inputs, [&places] (const auto& input) { return places[(size_t) input.strip] < 0; });

        for (auto& input : strip.inputs)
            input.strip = places[(size_t) input.strip];

        for (auto& device : strip.devices)
            if (device.sidechain >= 0)
                device.sidechain = places[(size_t) device.sidechain];
    }

    plan.strips = std::move (kept);
}

std::shared_ptr<engine::SendLevel> SongPlayer::getSendLevel (Compiling& compiling, const SendValue& send)
{
    const auto id = (std::int64_t) send.id.getRaw();
    auto& kept = sendLevels[id];

    if (kept == nullptr)
        kept = std::make_shared<engine::SendLevel>();

    kept->setDecibels (send.level);
    compiling.usedSends.insert (id);
    return kept;
}
} // namespace phazite
