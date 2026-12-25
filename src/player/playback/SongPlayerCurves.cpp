// SPDX-License-Identifier: AGPL-3.0-or-later
// The song player's automation (SongPlayer.h): each curve of the song as the plans play it, along the travel of its
// parameter's control, and kept from the plan before where neither its points nor what decides that travel changed.
#include "engine/automation/Curve.h"
#include "internal/SongPlayer.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/internal/Parameters.h"
#include "player/plugins/internal/PluginInstances.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    std::atomic<std::uint64_t> curvesRead { 0 };

    std::atomic<std::uint64_t> travelsWorkedOut { 0 };
} // namespace

std::uint64_t SongPlayer::countCurvesRead() noexcept
{
    return curvesRead;
}

std::uint64_t SongPlayer::countTravelsWorkedOut() noexcept
{
    return travelsWorkedOut;
}

bool SongPlayer::CurveOwner::isSameAs (const CurveOwner& other) const noexcept
{
    return kind == other.kind && form == other.form && type == other.type && instance == other.instance && modulator == other.modulator
           && fader == other.fader && send == other.send;
}

void SongPlayer::readFaderKinds()
{
    // Each track's fader and VCA, and the master's, as findChannelOfFader() finds a channel by one: walked once for a value of
    // the tracks (the song gives no ID twice among them: TracksValue.h).
    const auto& tracks = getTracksValue (song);

    if (fadersRead && tracks.isSameAs (fadersOf))
        return;

    using Fader = CurveOwner::Fader;
    faderKinds.clear();

    for (const auto& [id, track] : tracks.tracks)
    {
        if (track.fader.isValid())
            faderKinds.emplace_back (track.fader.getRaw(), Fader::track);

        if (track.vca.isValid())
            faderKinds.emplace_back (track.vca.getRaw(), Fader::vca);
    }

    if (tracks.master.fader.isValid())
        faderKinds.emplace_back (tracks.master.fader.getRaw(), Fader::master);

    if (tracks.master.vca.isValid())
        faderKinds.emplace_back (tracks.master.vca.getRaw(), Fader::masterVCA);

    std::sort (faderKinds.begin(), faderKinds.end()); // for a binary search by ID (findCurveOwner())
    fadersOf = tracks;
    fadersRead = true;
}

SongPlayer::CurveOwner SongPlayer::findCurveOwner (const ParameterRef& parameter) const
{
    // A look in the devices' area and in modulation's by the ID (getControlTravel() looks the same up, a modulator first, and
    // the song's IDs are each one item's); else in the sends' area and among the faders.
    CurveOwner owner;
    const auto* values = song.getValues();

    if (const auto* device = values->devices.get().find (parameter.device))
    {
        owner.kind = CurveOwner::Kind::device;
        owner.form = device->form;
        owner.type = device->type;

        if (device->isPlugin())
            owner.instance = getPluginSerial (song, parameter.device);

        return owner;
    }

    if (const auto* modulator = values->modulation.get().find (ModulatorID::fromRaw (parameter.device.getRaw())))
    {
        owner.kind = CurveOwner::Kind::modulator;
        owner.modulator = modulator->kind;
        return owner;
    }

    owner.send = values->sends.get().find (parameter.device) != nullptr;

    const auto id = parameter.device.getRaw();

    if (const auto found = std::lower_bound (faderKinds.begin(), faderKinds.end(), id,
                                             [] (const auto& entry, std::uint64_t key) { return entry.first < key; });
        found != faderKinds.end() && found->first == id)
        owner.fader = found->second;

    return owner;
}

void SongPlayer::readCurves()
{
    // Each parameter's curve kept from the plan before while the song holds the same points for it, along the same travel
    // (known bug 124: every plan read all the song's automation again); the others read from the song's curves as values, in
    // place (Automation.h: getCurvesValue(), which holds one curve for a parameter).
    using Points = std::vector<engine::CurvePoint>;

    const auto toPoints = [] (const CurveValue& curve)
    {
        Points points;
        points.reserve (curve.points.size());

        for (const auto& point : curve.points)
            points.push_back ({ point.beat.inBeats(), point.position, point.curve });

        return points;
    };

    const auto sameTravel = [] (const std::optional<devices::Travel>& a, const std::optional<devices::Travel>& b)
    {
        return a.has_value() == b.has_value()
               && (! a.has_value()
                   || (juce::exactlyEqual (a->minimum, b->minimum) && juce::exactlyEqual (a->maximum, b->maximum)
                       && juce::exactlyEqual (a->skew, b->skew) && juce::exactlyEqual (a->step, b->step)
                       && a->logarithmic == b->logarithmic));
    };

    const auto& songCurves = getCurvesValue (song); // nothing sets it while the plan is compiled
    auto before = std::exchange (curves, {});
    auto fromBefore = std::exchange (curvesFrom, {});
    faders.clear();
    readFaderKinds();

    for (const auto& parameter : songCurves.order)
    {
        const CurveKey key { parameter.device.getRaw(), parameter.parameter };
        const auto* held = songCurves.find (parameter);

        CurveFrom from;
        from.points = held != nullptr ? *held : CurveValue();
        from.owner = findCurveOwner (parameter);

        const auto keptFrom = fromBefore.find (key);
        const auto samePoints = keptFrom != fromBefore.end() && keptFrom->second.points.isSameAs (from.points);

        // Its points are positions along its parameter's control's travel, which the engine turns into the parameter's
        // units (engine/automation/Curve.h). One of a parameter the song hasn't (one its device doesn't have) plays from 0 to
        // 1 until it has. Worked out again only where what decides it differs.
        if (keptFrom != fromBefore.end() && keptFrom->second.owner.isSameAs (from.owner))
            from.travel = keptFrom->second.travel;
        else
        {
            from.travel = getControlTravel (song, parameter);
            ++travelsWorkedOut;
        }

        if (samePoints && sameTravel (keptFrom->second.travel, from.travel))
        {
            if (const auto kept = before.find (key); kept != before.end())
                curves[key] = kept->second;

            curvesFrom[key] = std::move (from);
            continue;
        }

        ++curvesRead;

        if (auto points = toPoints (from.points); ! points.empty())
            curves[key] = std::make_shared<const engine::Curve> (std::move (points), from.travel.value_or (devices::Travel()));

        curvesFrom[key] = std::move (from);
    }
}

std::shared_ptr<const engine::Curve> SongPlayer::findCurve (std::uint64_t device, const juce::String& parameter) const
{
    const auto found = curves.find ({ device, parameter });
    return found != curves.end() ? found->second : nullptr;
}

void SongPlayer::addFaderAutomation (engine::Plan::Strip& strip, const TrackValue& channelState, bool isMaster)
{
    // The fader's volume and pan, by its parameters' IDs (the master's are its own).
    const auto fader = channelState.fader.getRaw();
    faders[fader] = strip.id;
    strip.volume = findCurve (fader, isMaster ? "master volume" : "volume"); // not user text: the parameters' saved IDs
    strip.pan = findCurve (fader, isMaster ? "master pan" : "pan");          // not user text: the parameters' saved IDs
}

const engine::Curve* SongPlayer::findCurve (const ParameterRef& parameter) const
{
    return findCurve (parameter.device.getRaw(), parameter.parameter).get();
}
} // namespace phazite
