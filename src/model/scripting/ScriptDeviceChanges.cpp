// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptArguments.h"
#include "internal/ScriptChanges.h"
#include "internal/ScriptReads.h"
#include "model/devices/ParameterHandle.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <vector>

namespace phazite::script
{
namespace words = ::phazite::text::model::scripting;

namespace
{
    bool isChain (const Song& song, DeviceID device)
    {
        const auto* value = findDevice (song, device);
        return value != nullptr && value->form == DeviceValue::Form::chain;
    }

    // The devices beside one, in the order the sound passes through them: its channel's, its chain's, or, for a chain, its
    // container's chains.
    std::vector<DeviceID> getSiblings (const Song& song, DeviceID device)
    {
        if (isChain (song, device))
            return getChains (song, getChainContainer (song, device));

        if (const auto chain = findChainOf (song, device); chain.isValid())
            return getChainDevices (song, chain);

        return getDevices (song, getDeviceChannel (song, device));
    }

    CommandValue describeDevice (DeviceID device)
    {
        auto out = CommandValue::makeRecord();
        out.set ("device", toValue (device));
        return out;
    }

    // The value an entry of device.setParameters asks for, or why it can't be set: a number within the parameter's range, or
    // a text its control reads.
    std::optional<float> readValue (Song& song, const ParameterRef& ref, const ParameterDescription& description, const CommandValue& entry,
                                    std::optional<CommandResult>& failed)
    {
        const auto value = getNumber (entry, "value");
        const auto text = getText (entry, "text");

        if (value.has_value() == text.has_value())
        {
            failed = CommandResult::failure (words::errors::valueOrText (ref.parameter));
            return std::nullopt;
        }

        if (value.has_value())
        {
            // Compared as the float the parameter holds, with its limits written as getParameters gives them.
            const auto& range = description.range;
            const auto toSet = (float) *value;

            if (toSet >= range.start && toSet <= range.end)
                return toSet;

            failed = CommandResult::failure (words::errors::outOfRange (describeNumber (*value), description.name,
                                                                        describeNumber (*toValue (range.start).asNumber()),
                                                                        describeNumber (*toValue (range.end).asNumber())));
            return std::nullopt;
        }

        if (description.source == ParameterSource::plugin)
        {
            failed = CommandResult::failure (words::errors::pluginText);
            return std::nullopt;
        }

        const auto read = makeParameterHandle (song, ref).readText (*text);

        if (! read.has_value())
            failed = CommandResult::failure (words::errors::unreadable (*text, description.name));

        return read;
    }
} // namespace

CommandResult insertDevice (Song& song, const PluginHost& host, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "track").value_or (0);
    const auto track = findTrackID (song, raw);

    if (! track.isValid())
        return noTrack (raw);

    const auto typeID = getText (arguments, "type").value_or (juce::String());
    const auto types = getDeviceTypes (host);
    const auto type = std::find_if (types.begin(), types.end(), [&typeID] (const DeviceType& t) { return getDeviceTypeID (t) == typeID; });

    if (type == types.end())
        return CommandResult::failure (words::errors::noDeviceType (typeID));

    const auto device = addDeviceTo (song, track, *type, nullptr);

    if (! device.isValid())
        return CommandResult::failure (words::errors::notAdded);

    auto out = describeDevice (device);
    out.set ("track", toValue (getDeviceChannel (song, device)));
    return CommandResult::success (std::move (out));
}

CommandResult setParameters (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return noDevice (raw);

    const auto list = getList (arguments, "parameters");

    if (list.size() == 0)
        return CommandResult::failure (words::errors::noneGiven);

    // Each worked out before any is set, so that a call sets all it names or nothing.
    struct Change
    {
        ParameterRef ref;
        float value = 0.0f;
    };

    std::vector<Change> changes;

    for (int i = 0; i < list.size(); ++i)
    {
        const ParameterRef ref { device, getText (list[i], "parameter").value_or (juce::String()) };
        const auto description = describeParameter (song, ref);

        if (! description.has_value())
            return CommandResult::failure (words::errors::noParameter (raw, ref.parameter));

        std::optional<CommandResult> failed;
        const auto value = readValue (song, ref, *description, list[i], failed);

        if (failed.has_value() || ! value.has_value())
            return failed.value_or (CommandResult::failure (words::errors::valueOrText (ref.parameter)));

        changes.push_back ({ ref, *value });
    }

    {
        // As a preset sets its device's: no track in Latch or Write takes them for a move of the user's to write as automation.
        const ManyValuesSetByHand many (song);

        for (const auto& change : changes)
            setValueSetByHand (song, change.ref, change.value);
    }

    auto set = CommandValue::makeList();

    for (const auto& change : changes)
    {
        const auto value = getValueSetByHand (song, change.ref);
        auto entry = CommandValue::makeRecord();
        entry.set ("parameter", change.ref.parameter);
        entry.set ("value", toValue (value));
        entry.set ("text", getParameterText (song, change.ref, value));
        set.add (std::move (entry));
    }

    auto out = describeDevice (device);
    out.set ("parameters", std::move (set));
    return CommandResult::success (std::move (out));
}

CommandResult removeDevice (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return noDevice (raw);

    if (! isChain (song, device))
        phazite::removeDevice (song, device);
    else if (canRemoveChain (song, device))
        removeChain (song, device);
    else
        return CommandResult::failure (words::errors::lastChain (raw));

    return CommandResult::success (describeDevice (device));
}

CommandResult switchDevice (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return noDevice (raw);

    if (isChain (song, device))
        return CommandResult::failure (words::errors::chainNoSwitch (raw));

    setDeviceOn (song, device, getSwitch (arguments, "on").value_or (true));

    auto out = describeDevice (device);
    out.set ("on", isDeviceOn (song, device));
    return CommandResult::success (std::move (out));
}

CommandResult moveDevice (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return noDevice (raw);

    const auto last = (std::int64_t) getSiblings (song, device).size() - 1;
    const auto index =
        (int) juce::jlimit ((std::int64_t) 0, juce::jmax ((std::int64_t) 0, last), getWhole (arguments, "index").value_or (0));

    if (isChain (song, device))
        moveChain (song, device, index);
    else if (findChainOf (song, device).isValid())
        moveInChain (song, device, index);
    else
        phazite::moveDevice (song, device, index);

    // Where it is then: an instrument stays first, and a band's chain in its band's order.
    const auto siblings = getSiblings (song, device);
    auto out = describeDevice (device);
    out.set ("index", (int) (std::find (siblings.begin(), siblings.end(), device) - siblings.begin()));
    return CommandResult::success (std::move (out));
}

CommandResult makeContainer (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto devices = findDevices (song, getList (arguments, "devices"), failed);

    if (failed.has_value())
        return *failed;

    const auto name = getText (arguments, "name").value_or (juce::String()).trim();

    if (auto refused = refuseLongName (name))
        return *refused;

    const auto container = groupIntoContainer (song, devices);

    if (! container.isValid())
        return CommandResult::failure (words::errors::cantGroup);

    if (name.isNotEmpty())
        setContainerName (song, container, name);

    return CommandResult::success (describeDevice (container));
}

CommandResult dissolveContainer (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "container").value_or (0);
    const auto container = findDeviceID (song, raw);

    if (! container.isValid())
        return noDevice (raw);

    if (! isContainer (song, container) || ! canUngroupContainer (song, container))
        return CommandResult::failure (words::errors::cantDissolve (raw));

    const auto devices = getContainerDevices (song, container);
    ungroupContainer (song, container);

    auto out = CommandValue::makeRecord();
    out.set ("devices", toList (devices));
    return CommandResult::success (std::move (out));
}

CommandResult loadPreset (ProjectContext& context, const PresetFolders& folders, const CommandValue& arguments)
{
    const auto* song = findSong (context);
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = song != nullptr ? findDeviceID (*song, raw) : DeviceID();

    if (! device.isValid())
        return noDevice (raw);

    const auto name = getText (arguments, "preset").value_or (juce::String()).trim();
    const auto file = findPreset (context, folders, device, name);

    if (file == juce::File())
        return CommandResult::failure (words::errors::noPreset (raw, name));

    if (const auto pack = findPackMissingFor (file); pack.isNotEmpty())
        return CommandResult::failure (words::errors::packMissing (name, pack));

    if (! loadPresetInto (context, device, file))
        return CommandResult::failure (words::errors::presetNotLoaded (name));

    auto out = describeDevice (device);
    out.set ("preset", name);
    return CommandResult::success (std::move (out));
}
} // namespace phazite::script
