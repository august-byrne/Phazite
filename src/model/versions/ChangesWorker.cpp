// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ChangesWorker.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/TracksValue.h"

#include <algorithm>
#include <atomic>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    std::atomic<juce::int64> tracksCompared { 0 };

    // The plug-ins' devices in a list of the song's devices (a channel's, a container's chains, a chain's devices), those in its
    // containers' chains too, by their IDs, read from the devices' value.
    void findPluginDevices (const SongDevices& devices, const immer::flex_vector<DeviceID>* list, std::set<std::uint64_t>& found)
    {
        if (list == nullptr)
            return;

        for (const auto id : *list)
        {
            const auto* value = devices.find (id);

            if (value == nullptr)
                continue;

            if (value->form == DeviceValue::Form::plugin)
                found.insert (id.getRaw());
            else if (value->form == DeviceValue::Form::container)
                findPluginDevices (devices, devices.chains.find (id.getRaw()), found);
            else if (value->form == DeviceValue::Form::chain)
                findPluginDevices (devices, devices.chainDevices.find (id.getRaw()), found);
        }
    }

    // Whether a state holds a track by its ID, or the master by its key (where it has one).
    bool holdsChannel (const SongState& state, std::uint64_t id)
    {
        return id == ChangesWorker::masterKey ? state.tracks.master.id.isValid() : state.tracks.tracks.find (id) != nullptr;
    }

    // What automation names in a track or the master of a state (SongDiff.h: getAutomatableIDs()).
    std::set<std::uint64_t> getAutomatableIn (const SongState& state, std::uint64_t id)
    {
        return id == ChangesWorker::masterKey ? getMasterAutomatableIDs (state) : getAutomatableIDs (state, TrackID::fromRaw (id));
    }
} // namespace

struct ChangesWorker::State
{
    std::shared_ptr<const SongState> reference; // the version's song, never changed
    juce::ValueTree referenceTree;              // as it was given, where it was a tree: read into reference as it is indexed
    PluginParameterValues referenceParameters;
    bool knownTheSame = false; // the song was the reference as it was given
    bool indexed = false;
    std::atomic<bool> dropped { false }; // another reference (or none) since: what a round would find is dropped, so it stops

    // What automation names in each of the reference's tracks (and its master, by its key), and its tracks' order.
    std::map<std::uint64_t, std::set<std::uint64_t>> automatableBefore;
    TrackOrder referenceOrder;

    // What the rounds found: the lines of the tracks and the master that changed (named as they are assembled), the curves
    // that differ (by key, each its device), the song's own line; and what automation names in each of the song's tracks as
    // the last round knew them.
    std::map<std::uint64_t, SongChange> lines;
    std::map<juce::String, std::uint64_t> differingCurves;
    SongChange songLine;
    std::map<std::uint64_t, std::set<std::uint64_t>> automatableNow;

    void index()
    {
        if (std::exchange (indexed, true))
            return;

        if (reference == nullptr)
            reference = std::make_shared<const SongState> (referenceTree.isValid() ? readSongTree (referenceTree) : SongState {});

        referenceTree = {};

        for (const auto& entry : reference->tracks.tracks)
            automatableBefore[entry.first] = getAutomatableIDs (*reference, TrackID::fromRaw (entry.first));

        // The master's by its key, whatever its ID.
        if (reference->tracks.master.id.isValid())
            automatableBefore[ChangesWorker::masterKey] = getMasterAutomatableIDs (*reference);

        referenceOrder = makeTrackOrder (reference->tracks);
        songLine.name = "Song";

        // The song as it was given: what it is now, until a round says otherwise.
        if (knownTheSame)
            automatableNow = automatableBefore;
    }
};

void ChangesWorker::begin (std::shared_ptr<State> next, PluginParameterValues parameters, bool withReported, bool knownTheSame)
{
    if (state != nullptr)
        state->dropped = true;

    state = std::move (next);
    state->referenceParameters = std::move (parameters);
    state->knownTheSame = knownTheSame;
    ++epoch;
    working = false;
    tracks.clear();
    curves.clear();
    order = songOwn = false;
    reportedToo = withReported;

    // The song the same as it: no changes, known at once; else everything compared again.
    all = ! knownTheSame;
    hasResult = knownTheSame;
    changes.clear();
}

void ChangesWorker::setReference (std::shared_ptr<const SongState> song, PluginParameterValues parameters, bool withReported,
                                  bool knownTheSame)
{
    auto next = std::make_shared<State>();
    next->reference = song != nullptr ? std::move (song) : std::make_shared<const SongState>();
    begin (std::move (next), std::move (parameters), withReported, knownTheSame);
}

void ChangesWorker::setReference (const juce::ValueTree& song, PluginParameterValues parameters, bool withReported, bool knownTheSame)
{
    auto next = std::make_shared<State>();
    next->referenceTree = song;
    begin (std::move (next), std::move (parameters), withReported, knownTheSame);
}

void ChangesWorker::clear()
{
    if (state != nullptr)
        state->dropped = true;

    state = nullptr;
    ++epoch;
    working = all = order = songOwn = hasResult = false;
    tracks.clear();
    curves.clear();
    changes.clear();
}

void ChangesWorker::markTrack (std::uint64_t id)
{
    if (state != nullptr && ! all)
        tracks.insert (id);
}

void ChangesWorker::markCurve (const juce::String& key)
{
    if (state != nullptr && ! all)
        curves.insert (key);
}

void ChangesWorker::markSong()
{
    songOwn = state != nullptr;
}

void ChangesWorker::markOrder()
{
    order = state != nullptr;
}

void ChangesWorker::markAll()
{
    if (state == nullptr)
        return;

    all = true;
    tracks.clear();
    curves.clear();
}

std::shared_ptr<ChangesWorker::Request> ChangesWorker::take (const Song& song, const KnobReader& readKnobs, const KnobReader& readOpened,
                                                             std::set<std::uint64_t> reported)
{
    if (state == nullptr || working || ! isDirty())
        return {};

    auto request = std::make_shared<Request>();
    request->state = state;
    request->epoch = epoch;
    request->number = ++number;
    request->withReported = reportedToo;

    // The song as it is now, a state (SongState.h: getSongState(), a cheap copy of each area's value), which the history's
    // thread compares what changed of (work()): nothing copied here.
    request->songNow = getSongState (song);
    const auto& now = request->songNow;
    std::set<std::uint64_t> devices;

    if (all)
    {
        // Everything: the whole song, once, and every plug-in in it.
        request->all = true;

        for (const auto& entry : now.devices.devices)
            if (entry.second.form == DeviceValue::Form::plugin)
                devices.insert (entry.first);
    }
    else
    {
        // The song's own line where its own parts or its tracks' order and names changed; each track that changed, the
        // master's by its key, with the plug-ins in it; each curve that changed, by its key.
        request->songLine = order || songOwn;
        request->tracks = tracks;
        request->curves = curves;

        for (const auto id : tracks)
            findPluginDevices (now.devices, now.devices.findList (makeChannelPlace (TrackID::fromRaw (id), id == masterKey)), devices);
    }

    request->parameters = readKnobs (devices);
    request->opened = readOpened (devices);
    request->reported = std::move (reported);
    all = order = songOwn = false;
    tracks.clear();
    curves.clear();
    working = true;
    return request;
}

bool ChangesWorker::takeResult (const Result& result)
{
    if (state == nullptr || result.epoch != epoch)
        return false;

    working = false;
    hasResult = true;
    changes = result.changes;
    return true;
}

ChangesWorker::Result ChangesWorker::work (const Request& request)
{
    auto& s = *request.state;

    // Of a reference that was let go of since it was taken: nothing to work out, as its list is dropped.
    if (s.dropped.load())
        return { request.epoch, request.number, {} };

    s.index();

    // The reference's knobs of plug-ins that loaded after it was read, as they opened (the state it opened from is the one
    // the reference holds), so that a knob turned after shows as a change.
    for (const auto& [device, knobs] : request.opened)
        if (s.referenceParameters.count (device) == 0)
            s.referenceParameters[device] = knobs;

    const PluginValues values { &s.referenceParameters, &request.parameters, request.withReported ? &request.reported : nullptr };
    const auto& reference = *s.reference;
    const auto& taken = request.songNow;

    // A track's line, or the master's by its key: what changed of it (SongDiff.h: findTrackChange(), findMasterChange()),
    // named as the lines are assembled.
    const auto compareTrack = [&s, &values, &reference, &taken] (std::uint64_t id)
    {
        const auto inBefore = holdsChannel (reference, id), inNow = holdsChannel (taken, id);

        if (inNow)
            s.automatableNow[id] = getAutomatableIn (taken, id);
        else
            s.automatableNow.erase (id);

        if (! inBefore && ! inNow)
        {
            s.lines.erase (id);
            return;
        }

        if (s.dropped.load()) // let go of meanwhile: the rest isn't worked out
            return;

        ++tracksCompared;

        if (auto change = id == masterKey ? findMasterChange (reference, taken, values)
                                          : findTrackChange (reference, taken, TrackID::fromRaw (id), values);
            change.kind != SongChange::Kind::changed || ! change.what.isEmpty())
            s.lines[id] = std::move (change);
        else
            s.lines.erase (id);
    };

    // A curve by its parameter: whether the two songs hold the same of it (none in both, or points alike as their files hold
    // them: SongDiff.h).
    const auto compareCurve = [&s, &reference, &taken] (const juce::String& key, const ParameterRef& parameter)
    {
        if (holdSameCurveAsWritten (reference, taken, parameter))
            s.differingCurves.erase (key);
        else
            s.differingCurves[key] = parameter.device.getRaw();
    };

    if (request.all)
    {
        // Every part again: every track either song has, the master, every curve, the song's own.
        s.lines.clear();
        s.differingCurves.clear();
        s.automatableNow.clear();
        std::set<std::uint64_t> ids;

        for (const auto& entry : reference.tracks.tracks)
            ids.insert (entry.first);

        for (const auto& entry : taken.tracks.tracks)
            ids.insert (entry.first);

        for (const auto id : ids)
            compareTrack (id);

        compareTrack (masterKey);

        for (const auto& parameter : findCurvesChanged (reference, taken))
            s.differingCurves[getCurveKeyText (parameter)] = parameter.device.getRaw();

        s.songLine = findSongChange (reference, taken);
    }
    else
    {
        for (const auto id : request.tracks)
            compareTrack (id);

        for (const auto& key : request.curves)
        {
            if (const auto parameter = readCurveKeyText (key))
                compareCurve (key, *parameter);
            else
                s.differingCurves.erase (key);
        }

        if (request.songLine)
            s.songLine = findSongChange (reference, taken);
    }

    // The lines in the song's order: its tracks as they are now, those it hasn't any more, the master, then the song's own;
    // a track's line names its automation where a curve of what it holds differs (on a track both songs have).
    std::set<std::uint64_t> automated;

    for (const auto& [key, device] : s.differingCurves)
        automated.insert (device);

    Result result { request.epoch, request.number, {} };

    const auto addLine = [&] (std::uint64_t id, const juce::String& name, bool isMaster)
    {
        const auto line = s.lines.find (id);
        const auto inBoth = holdsChannel (reference, id) && holdsChannel (taken, id);
        auto touches = false;

        if (inBoth && ! automated.empty())
        {
            for (const auto* kept : { &s.automatableBefore, &s.automatableNow })
                if (const auto found = kept->find (id); found != kept->end())
                    touches = touches
                              || std::any_of (found->second.begin(), found->second.end(),
                                              [&automated] (auto device) { return automated.count (device) > 0; });
        }

        if (line == s.lines.end() && ! touches)
            return;

        auto change = line != s.lines.end() ? line->second : SongChange {};

        if (line == s.lines.end())
        {
            change.where = isMaster ? SongChange::Where::master : SongChange::Where::track;
            change.trackID = id;
        }

        // The master's line named by its ID now (its key is none of its IDs).
        if (isMaster)
            change.trackID = taken.tracks.master.id.getRaw();

        change.name = name;

        if (touches)
            change.what.addIfNotAlreadyThere ("automation");

        result.changes.push_back (std::move (change));
    };

    const auto orderNow = makeTrackOrder (taken.tracks);

    for (const auto id : orderNow.order)
        if (holdsChannel (taken, id.getRaw()))
            addLine (id.getRaw(), getTrackNameIn (taken.tracks, orderNow, id), false);

    for (const auto id : s.referenceOrder.order)
        if (holdsChannel (reference, id.getRaw()) && ! holdsChannel (taken, id.getRaw()))
            addLine (id.getRaw(), getTrackNameIn (reference.tracks, s.referenceOrder, id), false);

    if (reference.tracks.master.id.isValid() && taken.tracks.master.id.isValid())
        addLine (masterKey, "Master", true);

    if (! s.songLine.what.isEmpty())
        result.changes.push_back (s.songLine);

    // Against a version numbered otherwise than the song (Schema.h: idNumbering), whose items matched by ID would be taken for
    // others (every track listed as removed and added): one line that says so, as a line's restore and a merge refuse it.
    if (reference.songOwn.idNumbering != taken.songOwn.idNumbering)
        result.changes = { makeNumberedOtherwiseLine() };

    return result;
}

juce::int64 ChangesWorker::countTracksCompared()
{
    return tracksCompared.load();
}
} // namespace phazite
