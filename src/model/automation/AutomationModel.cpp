// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AutomationModel.h"
#include "internal/Automation.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/DevicesValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-automation.h>
#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-devices.h>
#include <cmath>
#include <numeric>

namespace phazite
{
namespace words = ::phazite::text::model::automation;
namespace categories = ::phazite::text::model::commands::categories;
namespace pads = ::phazite::text::model::devices::pads;

namespace
{
    // How a lane shows a parameter's values: a pan as a pan (a container's chain's too); a fader's volume, a folder's VCA,
    // a send's level and a chain's volume as decibels from a fader's positions.
    ParameterKind getKind (const Song& song, const ParameterRef& parameter)
    {
        if (const auto found = locateParameter (song, parameter))
        {
            if (found->source == ParameterSource::pan || found->source == ParameterSource::chainPan)
                return ParameterKind::pan;

            if (found->source == ParameterSource::volume || found->source == ParameterSource::send
                || found->source == ParameterSource::chainVolume)
                return ParameterKind::volume;
        }

        return ParameterKind::other;
    }

    // The pad a drum sampler's parameter is a pad's, or -1 (its output, or another device's).
    int getDrumPad (const Song& song, const ParameterRef& parameter)
    {
        using devices::DrumSampler;

        if (! isDrumSampler (song, parameter.device))
            return -1;

        const auto index = devices::findParameter (DrumSampler::info, parameter.parameter.toStdString());
        return index >= 0 && index < DrumSampler::outputParameter ? index / DrumSampler::fieldsPerPad : -1;
    }

    // A drum pad's parameter in its pad's group, "Pad 36: Kick", named without its pad where its name starts with it:
    // "Level". A name that doesn't is shown whole.
    void addDrumPadGroup (const Song& song, AutomationTarget& target)
    {
        const auto pad = getDrumPad (song, target.parameter);

        if (pad < 0)
            return;

        const auto padName = juce::String (pads::ofPad (pad));
        const auto sound = getPadName (song, target.parameter.device, pad);
        target.group = sound.isNotEmpty() ? juce::String (words::padGroup (padName, sound)) : padName;

        if (const auto prefix = padName + " "; target.name.startsWith (prefix) && target.name.length() > prefix.length())
            target.name = target.name.substring (prefix.length());
    }

    AutomationTarget makeTarget (const Song& song, const ParameterRef& parameter, TrackID track)
    {
        AutomationTarget target;
        target.parameter = parameter;
        target.track = track;
        target.deviceName = getParameterDeviceName (song, parameter);
        target.name = getParameterName (song, parameter);
        target.kind = getKind (song, parameter);
        target.automated = hasPoints (song, parameter);
        target.mixerControl = isMixerControl (song, parameter);
        addDrumPadGroup (song, target);
        return target;
    }

    // Menus list every parameter but a drum sampler's empty pads', unless one has automation.
    bool isListed (const Song& song, const ParameterRef& parameter)
    {
        const auto pad = getDrumPad (song, parameter);
        return pad < 0 || ! isPadEmpty (song, parameter.device, pad) || hasPoints (song, parameter);
    }

    // A lane that shows needs its track, and the folders it is in, open (view state, without undo steps).
    void openToShow (Song& song, TrackID track)
    {
        for (auto t = track; t.isValid(); t = getParentFolder (song, t))
            if (isCollapsed (song, t))
                setCollapsed (song, t, false);
    }

    void showLaneOf (Song& song, const ParameterRef& parameter)
    {
        if (const auto track = getParameterTrack (song, parameter); track.isValid())
        {
            showLane (song, track, parameter);
            openToShow (song, track);
        }
    }

    // A parameter's automation, all its points as one step, and its lane, which is view state: an undo brings back the
    // automation, and the lane with it.
    void deleteAutomationOf (Song& song, const ParameterRef& parameter)
    {
        if (const auto points = getPoints (song, parameter); ! points.empty())
        {
            std::vector<int> indices (points.size());
            std::iota (indices.begin(), indices.end(), 0);
            const UndoStep step (song, words::steps::deleteAutomation);
            deletePoints (song, parameter, indices);
        }

        if (const auto track = getParameterTrack (song, parameter); track.isValid())
            removeLane (song, track, parameter);
    }

    std::vector<TrackID> getSelectedTracksOf (const ProjectContext& context)
    {
        std::vector<TrackID> tracks;
        auto* song = findSong (context);

        if (song != nullptr)
            for (const auto id : context.getSongSelection().getTracks())
                if (hasTrack (*song, id))
                    tracks.push_back (id);

        return tracks;
    }

    // The track whose channel a device, a fader or a send is on (a container's devices' too).
    TrackID findChannel (const Song& song, DeviceID device)
    {
        if (holdsDevice (song, device))
            return getDeviceChannel (song, device);

        if (const auto channel = findChannelOfFader (song, device); channel.isValid())
            return channel.onMaster ? getMasterID (song) : channel.track;

        return getSendTrack (song, device); // none for none
    }
} // namespace

//==============================================================================
std::vector<AutomationTarget> getAutomationTargets (const ProjectContext& context, TrackID id)
{
    std::vector<AutomationTarget> targets;

    if (auto* song = findSong (context))
        for (const auto& parameter : getAutomatableParameters (*song, id))
            if (isListed (*song, parameter))
                targets.push_back (makeTarget (*song, parameter, id));

    return targets;
}

std::vector<AutomationTarget> getAutomationTargets (const ProjectContext& context, DeviceID device)
{
    std::vector<AutomationTarget> targets;
    auto* song = findSong (context);
    const auto track = song != nullptr ? findChannel (*song, device) : TrackID();

    // A container's are its macros' values and its chains' volumes, pans and crossovers.
    const auto isOf = [song, device] (const ParameterRef& parameter)
    {
        return parameter.device == device || getChainContainer (*song, parameter.device) == device
               || getModulatorContainer (*song, ModulatorID::fromRaw (parameter.device.getRaw())) == device;
    };

    if (track.isValid())
        for (const auto& parameter : getAutomatableParameters (*song, track))
            if (isOf (parameter) && isListed (*song, parameter))
                targets.push_back (makeTarget (*song, parameter, track));

    return targets;
}

std::optional<AutomationTarget> getAutomationTarget (const ProjectContext& context, const ParameterRef& parameter)
{
    auto* song = findSong (context);
    const auto track = song != nullptr ? getParameterTrack (*song, parameter) : TrackID();

    if (! track.isValid())
        return {};

    return makeTarget (*song, parameter, track);
}

ParameterHandle getParameter (ProjectContext& context, const ParameterRef& parameter)
{
    auto* song = findSong (context);

    if (song == nullptr || ! locateParameter (*song, parameter).has_value())
        return {};

    return makeParameterHandle (*song, parameter, words::steps::changeParameter (getParameterName (*song, parameter)));
}

TrackID getMasterTrack (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getMasterID (*song) : TrackID();
}

//==============================================================================
std::vector<AutomationLane> getAutomationLanes (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && hasTrack (*song, id) ? getLanes (*song, id) : std::vector<AutomationLane>();
}

TrackID showAutomationLane (ProjectContext& context, const ParameterRef& parameter)
{
    auto* song = findSong (context);
    const auto track = song != nullptr ? getParameterTrack (*song, parameter) : TrackID();

    if (! track.isValid())
        return {};

    showLane (*song, track, parameter);
    openToShow (*song, track);
    return track;
}

void removeAutomationLane (ProjectContext& context, const ParameterRef& parameter)
{
    if (auto* song = findSong (context); song != nullptr && locateParameter (*song, parameter).has_value())
        deleteAutomationOf (*song, parameter);
}

void setAutomationLaneParameter (ProjectContext& context, const ParameterRef& lane, const ParameterRef& replacement)
{
    if (auto* song = findSong (context))
        if (const auto track = getParameterTrack (*song, lane); track.isValid())
            replaceLane (*song, track, lane, replacement);
}

void setAutomationLaneHeight (ProjectContext& context, const ParameterRef& parameter, int height)
{
    if (auto* song = findSong (context))
        if (const auto track = getParameterTrack (*song, parameter); track.isValid())
            setLaneHeight (*song, track, parameter, height);
}

void setAutomationLaneCollapsed (ProjectContext& context, const ParameterRef& parameter, bool collapsed)
{
    if (auto* song = findSong (context))
        if (const auto track = getParameterTrack (*song, parameter); track.isValid())
            setLaneCollapsed (*song, track, parameter, collapsed);
}

void setAutomationLanesCollapsed (ProjectContext& context, TrackID id, bool collapsed)
{
    if (auto* song = findSong (context); song != nullptr && hasTrack (*song, id))
        for (const auto& lane : getLanes (*song, id))
            setLaneCollapsed (*song, id, lane.parameter, collapsed);
}

//==============================================================================
std::vector<AutomationPoint> getAutomationPoints (const ProjectContext& context, const ParameterRef& parameter)
{
    auto* song = findSong (context);
    return song != nullptr ? getPoints (*song, parameter) : std::vector<AutomationPoint>();
}

std::vector<float> getAutomationPositions (const ProjectContext& context, const ParameterRef& parameter, BeatRange range, int numValues)
{
    auto* song = findSong (context);
    return song != nullptr ? getPositions (*song, parameter, range, numValues) : std::vector<float>();
}

std::vector<float> getAutomationPositions (const ProjectContext& context, const ParameterRef& parameter,
                                           const std::vector<BeatPosition>& beats)
{
    auto* song = findSong (context);
    return song != nullptr ? getPositions (*song, parameter, beats) : std::vector<float>();
}

std::vector<float> getAutomationPositions (const std::vector<AutomationPoint>& points, const std::vector<BeatPosition>& beats)
{
    return getPositions (points, beats);
}

int addAutomationPoint (ProjectContext& context, const ParameterRef& parameter, AutomationPoint point)
{
    auto* song = findSong (context);

    if (song == nullptr || ! locateParameter (*song, parameter).has_value())
        return -1;

    const UndoStep step (*song, words::steps::addAutomationPoint);
    return addPoint (*song, parameter, point);
}

BeatDuration moveAutomationPoints (ProjectContext& context, const ParameterRef& parameter, const std::vector<int>& indices,
                                   BeatDuration distance, float positionChange)
{
    // Typed: what is no finite number moves nothing (known bug 148).
    if (! std::isfinite (distance.inBeats()) || ! std::isfinite (positionChange))
        return {};

    auto* song = findSong (context);

    if (song == nullptr || ! locateParameter (*song, parameter).has_value())
        return {};

    const UndoStep step (*song, words::steps::moveAutomationPoints);
    return movePoints (*song, parameter, indices, distance, positionChange);
}

void setAutomationCurve (ProjectContext& context, const ParameterRef& parameter, int index, float bend)
{
    if (! std::isfinite (bend))
        return;

    if (auto* song = findSong (context); song != nullptr && locateParameter (*song, parameter).has_value())
    {
        const UndoStep step (*song, words::steps::bendAutomation);
        setCurve (*song, parameter, index, bend);
    }
}

void setAutomationPointPositions (ProjectContext& context, const ParameterRef& parameter, const std::vector<int>& indices, float position)
{
    if (! std::isfinite (position)) // typed: what is no finite number changes nothing (known bug 148)
        return;

    auto* song = findSong (context);

    if (song == nullptr || ! locateParameter (*song, parameter).has_value())
        return;

    const UndoStep step (*song, words::steps::setAutomationValue);
    setPointPositions (*song, parameter, indices, position); // the curve read once, however many points
}

void setAutomationCurves (ProjectContext& context, const ParameterRef& parameter, const std::vector<int>& indices, float bend)
{
    if (! std::isfinite (bend)) // typed: what is no finite number changes nothing (known bug 148)
        return;

    if (auto* song = findSong (context); song != nullptr && locateParameter (*song, parameter).has_value())
    {
        const UndoStep step (*song, words::steps::bendAutomation);
        setCurves (*song, parameter, indices, bend); // the curve read once, however many points
    }
}

void deleteAutomationPoints (ProjectContext& context, const ParameterRef& parameter, const std::vector<int>& indices)
{
    if (auto* song = findSong (context); song != nullptr && locateParameter (*song, parameter).has_value())
    {
        const UndoStep step (*song, words::steps::deleteAutomationPoints);
        deletePoints (*song, parameter, indices);
    }
}

void replaceAutomationPoints (ProjectContext& context, const ParameterRef& parameter, BeatRange range,
                              const std::vector<AutomationPoint>& points)
{
    if (auto* song = findSong (context); song != nullptr && locateParameter (*song, parameter).has_value())
    {
        const UndoStep step (*song, words::steps::drawAutomation);
        replacePoints (*song, parameter, range, points);
    }
}

bool isAutomated (const ParameterHandle& handle)
{
    auto* song = findSong (handle);
    return song != nullptr && hasPoints (*song, handle.getRef());
}

void showAutomationLane (const ParameterHandle& handle)
{
    if (auto* song = findSong (handle); song != nullptr && handle.getRef().isValid())
        showLaneOf (*song, handle.getRef());
}

void deleteAutomation (const ParameterHandle& handle)
{
    if (auto* song = findSong (handle); song != nullptr && handle.getRef().isValid())
        deleteAutomationOf (*song, handle.getRef());
}

//==============================================================================
AutomationMode getAutomationMode (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr ? getAutomationMode (*song, id) : AutomationMode::read;
}

void setAutomationMode (ProjectContext& context, TrackID id, AutomationMode mode)
{
    if (auto* song = findSong (context))
        setAutomationMode (*song, id, mode);
}

juce::String getAutomationModeName (AutomationMode mode)
{
    switch (mode)
    {
        case AutomationMode::touch:
            return words::modes::touch;
        case AutomationMode::latch:
            return words::modes::latch;
        case AutomationMode::write:
            return words::modes::write;
        case AutomationMode::read:
            break;
    }

    return words::modes::read;
}

std::optional<ParameterRef> getLastTouchedParameter (const ProjectContext& context)
{
    auto* watcher = getAutomationWatcher (context);
    auto* song = findSong (context);

    if (watcher == nullptr || song == nullptr)
        return {};

    if (const auto parameter = watcher->getLastTouched(); getParameterTrack (*song, parameter).isValid())
        return parameter;

    return {};
}

//==============================================================================
bool canAutomateLastTouched (const ProjectContext& context)
{
    return getLastTouchedParameter (context).has_value();
}

void automateLastTouched (ProjectContext& context)
{
    if (const auto parameter = getLastTouchedParameter (context))
        showAutomationLane (context, *parameter);
}

juce::String describeAutomateLastTouched (const ProjectContext& context)
{
    if (const auto parameter = getLastTouchedParameter (context))
        if (const auto target = getAutomationTarget (context, *parameter))
            return words::commands::automation::automateLastTouched::forParameter (target->name);

    return words::commands::automation::automateLastTouched::name;
}

bool areTracksSelected (const ProjectContext& context)
{
    return ! getSelectedTracksOf (context).empty();
}

bool areAutomationLanesExpanded (const ProjectContext& context)
{
    return areAutomationLanesExpanded (context, getSelectedTracksOf (context));
}

bool areAutomationLanesExpanded (const ProjectContext& context, const std::vector<TrackID>& tracks)
{
    const auto* song = findSong (context);

    return song != nullptr
           && std::any_of (tracks.begin(), tracks.end(),
                           [song] (TrackID track)
                           {
                               const auto lanes = getLanes (*song, track);
                               return std::any_of (lanes.begin(), lanes.end(),
                                                   [] (const AutomationLane& lane) { return ! lane.collapsed; });
                           });
}

void toggleAutomationLanes (ProjectContext& context)
{
    toggleAutomationLanes (context, getSelectedTracksOf (context));
}

void toggleAutomationLanes (ProjectContext& context, const std::vector<TrackID>& tracks)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return;

    const auto collapse = areAutomationLanesExpanded (context, tracks);

    for (const auto track : tracks)
    {
        // A track without lanes gets its volume's, as Ableton Live shows a new lane; expanded lanes need their track open.
        if (! collapse)
        {
            if (const auto parameters = getAutomatableParameters (*song, track); getLanes (*song, track).empty() && ! parameters.empty())
                showLane (*song, track, parameters.front());

            openToShow (*song, track);
        }

        setAutomationLanesCollapsed (context, track, collapse);
    }
}

bool hasSelectedAutomationPoints (const ProjectContext& context)
{
    return getSelectedPoints (getSelection (context)).has_value();
}

void moveSelectedAutomationPoints (ProjectContext& context, BeatDuration distance, float partOfTravel)
{
    auto* song = findSong (context);
    const auto selected = getSelectedPoints (getSelection (context));

    if (song != nullptr && selected.has_value() && locateParameter (*song, selected->parameter).has_value())
    {
        const UndoStep step (*song, words::steps::moveAutomationPoints);
        movePoints (*song, selected->parameter, selected->indices, distance, partOfTravel);
    }
}

bool isAutomationModeOfSelection (const ProjectContext& context, AutomationMode mode)
{
    const auto tracks = getSelectedTracksOf (context);
    const auto* song = findSong (context);
    return ! tracks.empty()
           && std::all_of (tracks.begin(), tracks.end(), [song, mode] (TrackID track) { return getAutomationMode (*song, track) == mode; });
}

void setAutomationModeOfSelection (ProjectContext& context, AutomationMode mode)
{
    for (const auto track : getSelectedTracksOf (context))
        setAutomationMode (context, track, mode);
}

//==============================================================================
void addAutomationCommands (CommandRegistry& registry, ProjectContext& context)
{
    const auto undoTarget = [&context] { return context.getSongHistory(); };

    registry.add ({ .id = "automation.automateLastTouched",
                    .name = words::commands::automation::automateLastTouched::name,
                    .category = categories::automation,
                    .description = words::commands::automation::automateLastTouched::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::automateLastTouched::synonyms),
                    .perform = [&context] { automateLastTouched (context); },
                    .isEnabled = [&context] { return canAutomateLastTouched (context); },
                    .currentName = [&context] { return describeAutomateLastTouched (context); },
                    .overPlugins = true });

    registry.add ({ .id = "automation.showLanes",
                    .name = words::commands::automation::showLanes::name,
                    .category = categories::automation,
                    .description = words::commands::automation::showLanes::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::showLanes::synonyms),
                    .perform = [&context] { toggleAutomationLanes (context); },
                    .isEnabled = [&context] { return areTracksSelected (context); },
                    .isTicked = [&context] { return areAutomationLanesExpanded (context); } });

    registry.add ({ .id = "automation.raisePoints",
                    .name = words::commands::automation::raisePoints::name,
                    .category = categories::automation,
                    .description = words::commands::automation::raisePoints::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::raisePoints::synonyms),
                    .perform = [&context] { moveSelectedAutomationPoints (context, {}, 0.01f); },
                    .isEnabled = [&context] { return hasSelectedAutomationPoints (context); },
                    .undoTarget = undoTarget,
                    .keyPriority = Command::notePriority,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "automation.lowerPoints",
                    .name = words::commands::automation::lowerPoints::name,
                    .category = categories::automation,
                    .description = words::commands::automation::lowerPoints::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::lowerPoints::synonyms),
                    .perform = [&context] { moveSelectedAutomationPoints (context, {}, -0.01f); },
                    .isEnabled = [&context] { return hasSelectedAutomationPoints (context); },
                    .undoTarget = undoTarget,
                    .keyPriority = Command::notePriority,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "automation.raisePointsMore",
                    .name = words::commands::automation::raisePointsMore::name,
                    .category = categories::automation,
                    .description = words::commands::automation::raisePointsMore::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::raisePointsMore::synonyms),
                    .perform = [&context] { moveSelectedAutomationPoints (context, {}, 0.1f); },
                    .isEnabled = [&context] { return hasSelectedAutomationPoints (context); },
                    .undoTarget = undoTarget,
                    .keyPriority = Command::notePriority,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "automation.lowerPointsMore",
                    .name = words::commands::automation::lowerPointsMore::name,
                    .category = categories::automation,
                    .description = words::commands::automation::lowerPointsMore::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::lowerPointsMore::synonyms),
                    .perform = [&context] { moveSelectedAutomationPoints (context, {}, -0.1f); },
                    .isEnabled = [&context] { return hasSelectedAutomationPoints (context); },
                    .undoTarget = undoTarget,
                    .keyPriority = Command::notePriority,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "automation.read",
                    .name = words::commands::automation::read::name,
                    .category = categories::automation,
                    .description = words::commands::automation::read::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::read::synonyms),
                    .perform = [&context] { setAutomationModeOfSelection (context, AutomationMode::read); },
                    .isEnabled = [&context] { return areTracksSelected (context); },
                    .isTicked = [&context] { return isAutomationModeOfSelection (context, AutomationMode::read); } });

    registry.add ({ .id = "automation.touch",
                    .name = words::commands::automation::touch::name,
                    .category = categories::automation,
                    .description = words::commands::automation::touch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::touch::synonyms),
                    .perform = [&context] { setAutomationModeOfSelection (context, AutomationMode::touch); },
                    .isEnabled = [&context] { return areTracksSelected (context); },
                    .isTicked = [&context] { return isAutomationModeOfSelection (context, AutomationMode::touch); } });

    registry.add ({ .id = "automation.latch",
                    .name = words::commands::automation::latch::name,
                    .category = categories::automation,
                    .description = words::commands::automation::latch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::latch::synonyms),
                    .perform = [&context] { setAutomationModeOfSelection (context, AutomationMode::latch); },
                    .isEnabled = [&context] { return areTracksSelected (context); },
                    .isTicked = [&context] { return isAutomationModeOfSelection (context, AutomationMode::latch); } });

    registry.add ({ .id = "automation.write",
                    .name = words::commands::automation::write::name,
                    .category = categories::automation,
                    .description = words::commands::automation::write::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::write::synonyms),
                    .perform = [&context] { setAutomationModeOfSelection (context, AutomationMode::write); },
                    .isEnabled = [&context] { return areTracksSelected (context); },
                    .isTicked = [&context] { return isAutomationModeOfSelection (context, AutomationMode::write); } });
}
} // namespace phazite
