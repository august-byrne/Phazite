// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Presets.h"
#include "PresetModel.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/plugins/internal/LoadedPlugins.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-modulation.h>
#include <PhaziteText/model-presets.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::presets;
namespace modulationWords = ::phazite::text::model::modulation;

namespace
{
    namespace keys = schema::preset;

    std::optional<PresetKind> findKind (const juce::String& name)
    {
        if (name == keys::deviceKind)
            return PresetKind::device;

        if (name == keys::containerKind)
            return PresetKind::container;

        if (name == keys::trackKind)
            return PresetKind::track;

        return {};
    }

    juce::var makeObject()
    {
        return juce::var (new juce::DynamicObject());
    }

    void set (const juce::var& object, const juce::Identifier& key, const juce::var& value)
    {
        if (auto* properties = object.getDynamicObject())
            properties->setProperty (key, value);
    }

    //==============================================================================
    // The description of one of Phazite's own devices a value is, or nullptr (a plug-in, a container, a chain).
    const devices::DeviceInfo* findOwnInfo (const DeviceValue& device)
    {
        return device.form == DeviceValue::Form::own ? findOwnDevice (std::string_view (device.type.toRawUTF8())) : nullptr;
    }

    // A value as a preset holds it: a choice by its name, as the song keeps it (model/devices/internal/Parameters.h:
    // toSavedValue()), a toggle as 0 or 1, and any other number in the fewest digits that read back as its float.
    juce::var toPresetValue (const devices::ParameterInfo& parameter, float value)
    {
        if (parameter.unit == devices::Unit::choice)
            return toSavedValue (parameter, value);

        if (parameter.unit == devices::Unit::toggle)
            return roundToNearestInt (value);

        std::array<char, 32> text {};
        const auto [end, error] = std::to_chars (text.data(), text.data() + text.size(), value);
        return error == std::errc() ? toString (std::string_view (text.data(), (size_t) (end - text.data()))).getDoubleValue()
                                    : (double) value;
    }

    // The plug-in a preset names (Schema.h: preset::plugin), which is found among those known as a song's plug-in's instance
    // finds it (findKnownPlugin()): by its format's ID with its maker, else by its identifier, else by its name, maker and
    // format.
    PluginIdentity readIdentity (const juce::var& identity)
    {
        PluginIdentity wanted;
        wanted.uid = toWhole<int> (identity[keys::uid]);
        wanted.identifier = identity[keys::identifier].toString();
        wanted.name = identity[keys::name].toString();
        wanted.maker = identity[keys::manufacturer].toString();
        wanted.format = identity[keys::format].toString();
        return wanted;
    }

    // Whether a plug-in is the one a preset names: by its name, maker and format.
    bool isSamePlugin (const PluginIdentity& plugin, const juce::var& identity)
    {
        return plugin.name == identity[keys::name].toString() && plugin.maker == identity[keys::manufacturer].toString()
               && plugin.format == identity[keys::format].toString();
    }

    // How many steps a step sequencer plays (its numSteps set by hand, else its default).
    int countSteps (const ModulatorValue& sequencer)
    {
        constexpr auto kind = devices::ModulatorKind::steps;
        const auto index = devices::findModulatorParameter (kind, "numSteps");
        const auto& info = devices::getModulatorParameters (kind)[(size_t) index];
        return juce::jlimit (1, devices::Modulator::maxSteps,
                             roundToNearestInt (sequencer.getParameterValue (index), juce::roundToInt (info.defaultValue)));
    }

    //==============================================================================
    // A device as a preset holds it, read from its value in the song's devices (DevicesValue.h) and what the store keeps of it
    // (DeviceStore.h): its values set by hand, not what automation or modulation played; its sound files by their full paths;
    // nothing that ties it to its project (its automation, what modulates it, its sidechain, whether it is on). Void for a
    // value that is neither one of Phazite's own devices nor a plug-in.
    juce::var describeDevice (const Song& song, const DeviceValue& device)
    {
        const auto* own = findOwnInfo (device);

        if (own == nullptr && ! device.isPlugin())
            return {};

        auto preset = makeObject();
        set (preset, keys::name, getDeviceName (song, device.id));
        set (preset, keys::instrument, device.isInstrument());

        if (own != nullptr)
        {
            set (preset, keys::type, toString (own->typeID));

            // Every parameter, so that the preset sets the whole device wherever it loads.
            const auto parameters = makeObject();

            for (size_t i = 0; i < own->parameters.size(); ++i)
                set (parameters, juce::Identifier (toString (own->parameters[i].id)),
                     toPresetValue (own->parameters[i], device.getParameterValue ((int) i)));

            set (preset, keys::parameters, parameters);

            // Its sounds, in its type's order, its files by their full paths.
            const auto& properties = getSoundProperties (*own);
            const auto saved = makeObject();

            for (size_t i = 0; i < properties.size(); ++i)
                if (const auto* sound = device.sounds.find ((std::uint16_t) i))
                    set (saved, properties[i], getPresetSoundPath (song, properties[i], *sound));

            if (! saved.getDynamicObject()->getProperties().isEmpty())
                set (preset, keys::sounds, saved);

            return preset;
        }

        // A plug-in: which one it is, and what it keeps of its own (its state and its program, which the caller stored into
        // the song's store first), and its mix.
        const auto identity = makeObject();
        set (identity, keys::format, device.plugin.format);
        set (identity, keys::name, device.plugin.name);
        set (identity, keys::manufacturer, device.plugin.maker);
        set (identity, keys::identifier, device.plugin.identifier);
        set (identity, keys::uid, device.plugin.uid);
        set (preset, keys::plugin, identity);
        const auto state = getPluginState (song, device.id);
        set (preset, keys::state, state.getSize() > 0 ? writeBytes (state) : juce::String());
        set (preset, keys::program, getPluginProgram (song, device.id).value_or (0));
        set (preset, keys::mix, getMix (song, device.id));
        return preset;
    }

    // Where a modulation's target is, as a preset names it (Schema.h: TARGET), written into the target; false for one the
    // preset doesn't hold (a send).
    using Locate = std::function<bool (const juce::var& target, const ParameterRef&)>;

    // What a modulator or a macro modulates (ModulationValue.h: its modulations), in the order it was made.
    juce::Array<juce::var> describeModulations (const ModulatorValue& modulator, const Locate& where)
    {
        juce::Array<juce::var> targets;

        for (const auto& modulation : modulator.modulations)
        {
            auto target = makeObject();

            if (! where (target, modulation.parameter))
                continue;

            set (target, keys::parameter, modulation.parameter.parameter);
            set (target, keys::amount, modulation.amount);
            targets.add (target);
        }

        return targets;
    }

    juce::var describeMacro (const ModulatorValue& macro, const Locate& where)
    {
        auto preset = makeObject();
        set (preset, keys::name, macro.name);
        set (preset, keys::value, macro.value);
        set (preset, keys::modulates, describeModulations (macro, where));
        return preset;
    }

    // A container's chains in their order, and a chain's devices (and a container in a chain, which no edit makes and the
    // loader takes away), each from the song's devices' lists (DevicesValue.h: SongDevices), as values; none for none.
    std::vector<const DeviceValue*> getListed (const SongDevices& devices, const immer::map<std::uint64_t, ValueList<DeviceID>>& lists,
                                               DeviceID owner)
    {
        std::vector<const DeviceValue*> listed;

        if (const auto* list = lists.find (owner.getRaw()))
            for (const auto id : *list)
                if (const auto* value = devices.find (id))
                    listed.push_back (value);

        return listed;
    }

    std::vector<const DeviceValue*> getChainsOf (const SongDevices& devices, DeviceID container)
    {
        return getListed (devices, devices.chains, container);
    }

    std::vector<const DeviceValue*> getDevicesOf (const SongDevices& devices, DeviceID chain)
    {
        return getListed (devices, devices.chainDevices, chain);
    }

    // Where a parameter is among a container's chains, as a preset names it, written into the target: "chain", its chain's
    // index, with its device's index among the chain's (under deviceKey), or none for the chain's own volume, pan or
    // crossover. False for one that is in none of them.
    bool locateInChains (const SongDevices& devices, DeviceID container, const juce::var& target, const ParameterRef& parameter,
                         const juce::Identifier& deviceKey)
    {
        const auto chains = getChainsOf (devices, container);

        for (size_t c = 0; c < chains.size(); ++c)
        {
            if (chains[c]->id == parameter.device)
            {
                set (target, keys::chain, (int) c);
                return true;
            }

            const auto inChain = getDevicesOf (devices, chains[c]->id);

            for (size_t d = 0; d < inChain.size(); ++d)
            {
                if (inChain[d]->id == parameter.device)
                {
                    set (target, keys::chain, (int) c);
                    set (target, deviceKey, (int) d);
                    return true;
                }
            }
        }

        return false;
    }

    // The word a preset names a container's split by (Schema.h: containerSplit's words), none for layers.
    juce::String getSplitName (ContainerSplit split)
    {
        switch (split)
        {
            case ContainerSplit::bands:
                return schema::splitBands;
            case ContainerSplit::midSide:
                return schema::splitMidSide;
            case ContainerSplit::leftRight:
                return schema::splitLeftRight;
            case ContainerSplit::layers:
                break;
        }

        return {};
    }

    // A container: its chains, each with its devices, its volume and pan, its mute and solo, its crossover and the notes it
    // plays; its kind, split and mix; and its macros with what they modulate in it. Read from the song's devices' values and
    // what the store keeps of its chains (DeviceStore.h).
    juce::var describeContainer (const Song& song, const SongDevices& devices, const DeviceValue& container)
    {
        const auto id = container.id;
        auto preset = makeObject();
        set (preset, keys::name, container.name);

        if (container.instrument)
            set (preset, keys::instrument, true);
        else
            set (preset, keys::mix, getMix (song, id));

        if (const auto split = getSplitName (container.split); split.isNotEmpty())
            set (preset, keys::split, split);

        juce::Array<juce::var> chainPresets, macroPresets;

        for (const auto* chain : getChainsOf (devices, id))
        {
            auto saved = makeObject();
            set (saved, keys::name, chain->name);
            set (saved, keys::volume, chain->volume);
            set (saved, keys::pan, chain->pan);

            if (isChainMuted (song, chain->id))
                set (saved, keys::mute, true);

            if (isChainSoloed (song, chain->id))
                set (saved, keys::solo, true);

            // Each where the song holds it otherwise than its default, as its file would.
            if (chain->crossover.has_value())
                set (saved, keys::crossover, *chain->crossover);

            for (const auto& [number, none, key] : { std::tuple { chain->keys.low, allKeys.low, &keys::lowKey },
                                                     std::tuple { chain->keys.high, allKeys.high, &keys::highKey },
                                                     std::tuple { chain->velocities.low, allVelocities.low, &keys::lowVelocity },
                                                     std::tuple { chain->velocities.high, allVelocities.high, &keys::highVelocity } })
                if (number != none)
                    set (saved, *key, number);

            juce::Array<juce::var> devicePresets;

            for (const auto* device : getDevicesOf (devices, chain->id))
                devicePresets.add (describeDevice (song, *device));

            set (saved, keys::devices, devicePresets);
            chainPresets.add (saved);
        }

        const auto inContainer = [&devices, id] (const juce::var& target, const ParameterRef& parameter)
        { return locateInChains (devices, id, target, parameter, keys::device); };

        for (const auto& macro : getOwnedModulators (song, { .container = id }))
            if (macro.isMacro())
                macroPresets.add (describeMacro (macro, inContainer));

        set (preset, keys::chains, chainPresets);
        set (preset, keys::macros, macroPresets);
        return preset;
    }

    //==============================================================================
    // One of Phazite's own devices made from a preset (Mixer.h: MadeDevices): the values it names, each as its parameter allows
    // it (the others at their defaults), and its sounds, their files copied into the project.
    MadeDevices makeOwnFromPreset (Song& song, const devices::DeviceInfo& info, const juce::var& saved)
    {
        std::vector<std::pair<juce::String, float>> values;
        const auto named = saved[keys::parameters];

        for (const auto& parameter : info.parameters)
            if (const juce::Identifier parameterID (toString (parameter.id)); named.hasProperty (parameterID))
                values.push_back (
                    { parameterID.toString(), devices::constrain (parameter, readSavedValue (parameter, named[parameterID])) });

        auto made = phazite::makeOwnDevice (song, info.typeID, values);
        auto& device = made.devices.front();
        const auto& properties = getSoundProperties (info);

        for (size_t i = 0; i < properties.size(); ++i)
            if (const auto sound = saved[keys::sounds][properties[i]].toString(); sound.isNotEmpty())
                device.sounds = device.sounds.set ((std::uint16_t) i, sound);

        copyDeviceFilesInto (song, device);
        return made;
    }

    // A plug-in made from a preset: which plug-in it is, as scanning found it, what it keeps of its own (its state and its
    // program, which its instance opens with, the store's entries of it) and an effect's mix. One that isn't among those
    // known (not installed here) is made as the preset names it, as a project keeps one: it stays in its place with its
    // settings, playing nothing until scanning finds it, and a preset saved from it again holds it whole. None for a preset
    // that names no plug-in.
    MadeDevices makePluginFromPreset (Song& song, const std::vector<PluginIdentity>& known, const juce::var& saved)
    {
        auto identity = readIdentity (saved[keys::plugin]);

        if (const auto place = findKnownPlugin (known, identity))
        {
            identity = known[*place];
        }
        else
        {
            identity.instrument = (bool) saved[keys::instrument];

            if (identity.name.isEmpty() && identity.identifier.isEmpty())
                return {};
        }

        DeviceType type;
        type.name = identity.name;
        type.identity = identity;
        type.isInstrument = identity.instrument;
        auto made = phazite::makeDevice (song, type);
        auto& plugin = made.devices.front();
        const auto id = plugin.id.getRaw();

        if (const auto settings = saved[keys::state].toString(); settings.isNotEmpty())
            if (auto bytes = readBytes (settings))
                made.store.states =
                    made.store.states.set (id, PluginBytes { .bytes = std::make_shared<const juce::MemoryBlock> (std::move (*bytes)) });

        if (saved.hasProperty (keys::program))
            made.store.programs = made.store.programs.set (id, toWhole<int> (saved[keys::program]));

        if (const auto mix = juce::jlimit (0.0f, 1.0f, toFloat (saved.getProperty (keys::mix, 1.0f), 1.0f));
            ! plugin.isInstrument() && mix < 1.0f)
            plugin.mix = mix;

        return made;
    }

    // A device preset's device (Schema.h: DEVICE), one of Phazite's own or a plug-in; none for neither.
    MadeDevices makeFromPreset (Song& song, const std::vector<PluginIdentity>& known, const juce::var& saved)
    {
        if (const auto* info = findOwnDevice (saved[keys::type].toString().toStdString()))
            return makeOwnFromPreset (song, *info, saved);

        if (saved[keys::plugin].isObject())
            return makePluginFromPreset (song, known, saved);

        return {};
    }

    // What a made device's store holds, added to another's (a container's, made with it).
    void addStore (DeviceStore& into, const DeviceStore& from)
    {
        const auto add = [] (auto& to, const auto& entries)
        {
            for (const auto& [key, entry] : entries)
                to = to.set (key, entry);
        };

        add (into.pluginValues, from.pluginValues);
        add (into.states, from.states);
        add (into.programs, from.programs);
        add (into.formatIDs, from.formatIDs);
        add (into.versions, from.versions);
        add (into.chainMutes, from.chainMutes);
        add (into.chainSolos, from.chainSolos);
    }

    // Whether a device made has a parameter a preset names: one of Phazite's own devices' by its description; any for a
    // plug-in, whose instance tells its parameters only once it plays (what names one it hasn't plays nothing).
    bool hasParameter (const DeviceValue& device, const juce::String& parameterID)
    {
        if (device.form == DeviceValue::Form::own)
            if (const auto* info = findOwnDevice (std::string_view (device.type.toRawUTF8())))
                return devices::findParameter (*info, parameterID.toStdString()) >= 0;

        return device.isPlugin() && parameterID.isNotEmpty();
    }

    // A container made from a preset (Schema.h: CONTAINER), with its chains and the devices they hold (Mixer.h: MadeDevices),
    // and the IDs of its chains and of their devices by their places in the preset (none for a device that couldn't be made,
    // so that the others keep their places: one that names nothing it knows, or an instrument where none can go: in a
    // container of effects, or after a chain's first device), what modulates them is found by.
    struct MadeContainer
    {
        MadeDevices made {};
        std::vector<DeviceID> chains {};
        std::vector<std::vector<DeviceID>> devices {}; // each chain's
        juce::StringArray leftOut {};                  // the plug-ins it couldn't put where the preset has them, by name
    };

    // What a target names among a made container's chains (locateInChains()): a chain's own parameter, or one of its devices'
    // by its index under deviceKey; invalid for nothing there.
    ParameterRef findInChains (const MadeContainer& made, const juce::var& target, const juce::Identifier& deviceKey)
    {
        const auto chain = toWhole<int> (target.getProperty (keys::chain, -1));
        const auto id = target[keys::parameter].toString();

        if (! juce::isPositiveAndBelow (chain, (int) made.chains.size()))
            return {};

        if (! target.hasProperty (deviceKey))
            return { made.chains[(size_t) chain], id };

        const auto& devices = made.devices[(size_t) chain];
        const auto device = toWhole<int> (target[deviceKey]);
        return juce::isPositiveAndBelow (device, (int) devices.size()) ? ParameterRef { devices[(size_t) device], id } : ParameterRef();
    }

    // A chain's whole number from a preset, kept in its range; its range's end for none.
    int readChainNumber (const juce::var& saved, NoteRange range, int none)
    {
        return saved.isVoid() ? none : juce::jlimit (range.low, range.high, toWhole<int> (saved));
    }

    MadeContainer makeContainerFromPreset (Song& song, const std::vector<PluginIdentity>& known, const juce::var& saved)
    {
        MadeContainer made;
        const auto instrument = (bool) saved[keys::instrument];
        DeviceValue container;
        container.id = DeviceID::fromRaw (song.makeID());
        container.form = DeviceValue::Form::container;
        const auto name = saved[keys::name].toString();
        container.name = name.isNotEmpty() ? name : makeContainerName (song);
        container.instrument = instrument;

        if (const auto mix = juce::jlimit (0.0f, 1.0f, toFloat (saved.getProperty (keys::mix, 1.0f), 1.0f)); ! instrument && mix < 1.0f)
            container.mix = mix;

        // Its split, one a container of effects can have: the middle and side, or the left and right, of two chains.
        const auto* chainPresets = saved[keys::chains].getArray();
        const auto numChains = juce::jlimit (1, maximumChains, chainPresets != nullptr ? chainPresets->size() : 0);

        if (const auto split = saved[keys::split].toString(); ! instrument)
        {
            if (split == schema::splitBands)
                container.split = ContainerSplit::bands;
            else if (split == schema::splitMidSide && numChains == 2)
                container.split = ContainerSplit::midSide;
            else if (split == schema::splitLeftRight && numChains == 2)
                container.split = ContainerSplit::leftRight;
        }

        made.made.devices.push_back (container);
        std::vector<size_t> chainPlaces; // each chain's place among the made devices

        // Its chains, one at least, as many as a container holds.
        for (int c = 0; c < numChains; ++c)
        {
            const auto chainPreset = chainPresets != nullptr && c < chainPresets->size() ? chainPresets->getReference (c) : juce::var();
            auto chain = makeChain (song, c + 1);
            chain.place.container = container.id;

            if (const auto chainName = chainPreset[keys::name].toString().trim(); chainName.isNotEmpty())
                chain.name = chainName;

            if (const auto volume = keepVolumeInRange (toFloat (chainPreset.getProperty (keys::volume, 0.0f)));
                std::abs (volume) >= 1.0e-4f)
                chain.volume = volume;

            if (const auto pan = toFloat (chainPreset.getProperty (keys::pan, 0.0f)); std::abs (pan) >= 1.0e-4f)
                chain.pan = juce::jlimit (-1.0f, 1.0f, pan);

            // Its mute and solo, the store's (DeviceStore.h).
            if ((bool) chainPreset[keys::mute])
                made.made.store.chainMutes = made.made.store.chainMutes.set (chain.id.getRaw(), true);

            if ((bool) chainPreset[keys::solo])
                made.made.store.chainSolos = made.made.store.chainSolos.set (chain.id.getRaw(), true);

            if (chainPreset.hasProperty (keys::crossover))
                chain.crossover = juce::jlimit (lowestCrossover, highestCrossover, toFloat (chainPreset[keys::crossover], lowestCrossover));

            chain.keys = { readChainNumber (chainPreset[keys::lowKey], allKeys, allKeys.low),
                           readChainNumber (chainPreset[keys::highKey], allKeys, allKeys.high) };
            chain.velocities = { readChainNumber (chainPreset[keys::lowVelocity], allVelocities, allVelocities.low),
                                 readChainNumber (chainPreset[keys::highVelocity], allVelocities, allVelocities.high) };

            const auto chainID = chain.id;
            chainPlaces.push_back (made.made.devices.size());
            made.made.devices.push_back (std::move (chain));
            std::vector<DeviceID> devices;
            auto held = 0;

            if (const auto* devicePresets = chainPreset[keys::devices].getArray())
            {
                for (const auto& device : *devicePresets)
                {
                    auto inside = makeFromPreset (song, known, device);
                    const auto fits = ! inside.devices.empty() && (! inside.devices.front().isInstrument() || (instrument && held == 0));
                    devices.push_back (fits ? inside.devices.front().id : DeviceID());

                    if (! fits)
                    {
                        if (! inside.devices.empty() && inside.devices.front().isPlugin())
                            made.leftOut.addIfNotAlreadyThere (inside.devices.front().plugin.name);

                        continue;
                    }

                    auto& value = inside.devices.front();
                    value.place.container = container.id;
                    value.place.chain = chainID;
                    made.made.devices.push_back (std::move (value));
                    ++held;

                    // What the store holds of it (a plug-in's state and program), beside the others'.
                    addStore (made.made.store, inside.store);
                }
            }

            made.chains.push_back (chainID);
            made.devices.push_back (std::move (devices));
        }

        // Its bands' crossovers in order (Containers.h).
        if (container.split == ContainerSplit::bands)
        {
            std::vector<std::optional<float>> crossovers;

            for (const auto place : chainPlaces)
                crossovers.push_back (made.made.devices[place].crossover);

            keepCrossoversInOrder (crossovers);

            for (size_t i = 0; i < chainPlaces.size(); ++i)
                made.made.devices[chainPlaces[i]].crossover = crossovers[i];
        }

        // Its eight macros, as a new container's (Containers.h: makeContainer()), named and set as the preset's, with what they
        // modulate in it, as modulation's values, which its inserter sets as it puts it in (Mixer.h: insertDevice()).
        const auto* macros = saved[keys::macros].getArray();

        for (int i = 0; i < macrosPerContainer; ++i)
        {
            const auto preset = macros != nullptr && i < macros->size() ? macros->getReference (i) : juce::var();
            const auto macroName = preset[keys::name].toString();
            ModulatorValue macro;
            macro.id = ModulatorID::fromRaw (song.makeID());
            macro.place.container = container.id;
            macro.name = macroName.isNotEmpty() ? macroName : juce::String (modulationWords::macroNumbered (i + 1));
            macro.value = juce::jlimit (0.0f, 1.0f, toFloat (preset[keys::value]));

            if (const auto* targets = preset[keys::modulates].getArray())
            {
                for (const auto& target : *targets)
                {
                    const auto parameter = findInChains (made, target, keys::device);

                    if (! parameter.isValid())
                        continue;

                    // A chain's own volume, pan or crossover, or a parameter of one of its devices: one modulation of each
                    // parameter, the first, as the song holds them (ModulationValue.h: withHeldModulator()).
                    const auto isChain = std::find (made.chains.begin(), made.chains.end(), parameter.device) != made.chains.end();
                    const auto device = std::find_if (made.made.devices.begin(), made.made.devices.end(),
                                                      [&parameter] (const DeviceValue& each) { return each.id == parameter.device; });

                    if (isChain ? (parameter.parameter == schema::chainVolumeParameter || parameter.parameter == schema::chainPanParameter
                                   || parameter.parameter == schema::crossoverParameter)
                                : (device != made.made.devices.end() && hasParameter (*device, parameter.parameter)))
                        macro.modulations = macro.modulations.push_back (
                            { .parameter = parameter,
                              .amount = (float) (std::round ((double) juce::jlimit (-1.0f, 1.0f, toFloat (target[keys::amount])) * 1.0e4)
                                                 / 1.0e4) });
                }
            }

            made.made.macros.push_back (std::move (macro));
        }

        return made;
    }

    // What a modulator or a macro on the song modulates, from a preset; find() names a target's parameter.
    void applyModulations (Song& song, ModulatorID modulator, const juce::var& preset,
                           const std::function<ParameterRef (const juce::var&)>& find)
    {
        if (const auto* targets = preset[keys::modulates].getArray())
            for (const auto& target : *targets)
                if (const auto parameter = find (target); canModulate (song, modulator, parameter))
                    setModulation (song, modulator, parameter, juce::jlimit (-1.0f, 1.0f, toFloat (target[keys::amount])));
    }

    //==============================================================================
    // A preset's values put into one of Phazite's own devices of its type, each as a value set by hand, and a parameter it
    // doesn't name at its default, so that a preset is the same starting point whatever the device was set to; its sounds
    // too, copied into the project (or, unless copyFiles, left where they are), and the device's own sound where it names
    // none.
    void loadInto (Song& song, DeviceID id, const devices::DeviceInfo& info, const juce::var& saved, const juce::String& name,
                   bool copyFiles = true)
    {
        const Song::ManyValuesSetByHand many (song); // no automation writes them
        setDeviceSoundName (song, id, name);
        const auto values = saved[keys::parameters];

        for (const auto& parameter : info.parameters)
        {
            const juce::Identifier parameterID (toString (parameter.id));
            const auto value = readSavedValue (parameter, values[parameterID]);
            setValueSetByHand (song, ParameterRef { id, parameterID.toString() }, devices::constrain (parameter, value));
        }

        // Its sounds as a device of its type off the song holds them, so that their files are copied in.
        DeviceValue device;
        device.form = DeviceValue::Form::own;
        device.type = toString (info.typeID);
        const auto& properties = getSoundProperties (info);

        for (size_t i = 0; i < properties.size(); ++i)
            if (const auto sound = saved[keys::sounds][properties[i]].toString(); sound.isNotEmpty())
                device.sounds = device.sounds.set ((std::uint16_t) i, sound);

        if (copyFiles)
        {
            copyDeviceFilesInto (song, device);
        }
        else
        {
            // Where they are, named as the song names a file (DeviceFiles.h: getProjectPath(), "~/" for one under the user's
            // home folder, where a preset's folder is), so that a save while the preset is tried holds no path that names
            // the user; but those that aren't there any more, as copying leaves them out.
            const auto sounds = device.sounds;

            for (const auto& [index, path] : sounds)
            {
                if (! schema::isSoundFileProperty (properties[index]))
                    continue;

                if (isSoundFileToTake (properties[index], path))
                    device.sounds = device.sounds.set (index, getProjectPath (song, findSoundFileToTake (properties[index], path)));
                else
                    device.sounds = device.sounds.erase (index);
            }

            nameInstrumentIn (song, device); // a sampler's instrument, never copied either way
        }

        for (size_t i = 0; i < properties.size(); ++i)
            if (const auto* sound = device.sounds.find ((std::uint16_t) i))
                setDeviceSound (song, id, properties[i], *sound);
            else if (! saved[keys::sounds].hasProperty (properties[i]))
                setDeviceSound (song, id, properties[i], {}); // its own sound again
    }

    //==============================================================================
    // A preset's sound files on the disk (known bug 107): beside it, in a folder named after it ("Kit Sounds"), each named by
    // its path from the preset's folder ("Kit Sounds/Boom.wav"). So a preset works wherever it is copied with that folder,
    // as a patch's samples go with it in a folder beside it, and it holds no path of this computer's (the user's name is in
    // most). Read, each is a full path again, which a project then copies in (copyDeviceFilesInto()).
    void forEachObject (const juce::var& value, const std::function<void (juce::DynamicObject&)>& visit)
    {
        if (auto* object = value.getDynamicObject())
        {
            visit (*object);

            for (const auto& property : object->getProperties())
                forEachObject (property.value, visit);
        }
        else if (const auto* array = value.getArray())
        {
            for (const auto& child : *array)
                forEachObject (child, visit);
        }
    }

    // What of a device's "sounds" names a file, by its names.
    std::vector<juce::Identifier> getSoundFileNames (const juce::DynamicObject& sounds)
    {
        std::vector<juce::Identifier> names;

        for (const auto& property : sounds.getProperties())
            if (schema::isSoundFileProperty (property.name))
                names.push_back (property.name);

        return names;
    }

    juce::File getSoundsFolder (const juce::File& presetFile)
    {
        return presetFile.getSiblingFile (presetFile.getFileNameWithoutExtension() + " Sounds");
    }

    // How a preset's file or folder is removed (Presets.h: setPresetFileRemoval()): to the system's recycle bin, unless a
    // test set another way. Message thread.
    std::function<bool (const juce::File&)>& getPresetFileRemoval()
    {
        static std::function<bool (const juce::File&)> removal;
        return removal;
    }

    bool removePresetFile (const juce::File& file)
    {
        const auto& removal = getPresetFileRemoval();
        return removal != nullptr ? removal (file) : file.moveToTrash();
    }

    // A preset's folder of sounds once the preset was saved over itself: the sounds at its top that the preset just written
    // doesn't name (named) removed, to the recycle bin, as each may be the only copy of a sound; then the folder, if that
    // left it empty. Sounds alone, where Phazite copies them: a file of another kind, or one in a folder within it, is the
    // user's. A user's own sound put there can't be told from a copy, and goes with them.
    void sweepSoundsFolder (const juce::File& folder, const juce::Array<juce::File>& named)
    {
        if (! folder.isDirectory())
            return;

        for (const auto& file : folder.findChildFiles (juce::File::findFiles, false))
            if (isKeptInAudioFolder (getFileKind (file)) && ! named.contains (file))
                removePresetFile (file);

        folder.deleteFile(); // only an empty folder goes
    }

    bool haveSameBytes (const juce::File& a, const juce::File& b)
    {
        if (a.getSize() != b.getSize())
            return false;

        juce::FileInputStream first (a), second (b);

        if (! first.openedOk() || ! second.openedOk())
            return false;

        juce::HeapBlock<char> one (1 << 16), other (1 << 16);

        for (;;)
        {
            const auto read = first.read (one, 1 << 16);

            if (read <= 0)
                return true;

            if (second.read (other, read) != read || std::memcmp (one, other, (size_t) read) != 0)
                return false;
        }
    }

    // A sound copied into the preset's folder of sounds, or the file there that is the same, or none if it couldn't be. Adds
    // the file it copied to made.
    juce::File copyBeside (const juce::File& source, const juce::File& folder, juce::Array<juce::File>& made)
    {
        if (source.isAChildOf (folder))
            return source;

        if (! folder.createDirectory())
            return {};

        auto target = folder.getChildFile (source.getFileName());

        if (target.existsAsFile())
        {
            if (haveSameBytes (source, target))
                return target;

            target = folder.getNonexistentChildFile (source.getFileNameWithoutExtension(), source.getFileExtension(), false);
        }

        if (! source.copyFileTo (target))
        {
            target.deleteFile(); // what it may have begun
            return {};
        }

        made.add (target);
        return target;
    }

    // The project's own sound a preset made from its song names whole (DeviceFiles.h: getPresetSoundPath()): the file of a
    // full path within the project's folder, walked from there as a path the song holds within it is (WholeFile.h:
    // readSongPath()), where it is audio and there; none for any other. A project on a network share names its sounds so
    // too, which a path from anyone else (getWhySoundNotTaken()) may not.
    juce::File findProjectSound (const juce::String& path, const juce::File& projectFolder)
    {
        const auto start = projectFolder.getFullPathName();

        if (projectFolder == juce::File() || start.isEmpty() || path.length() <= start.length() + 1 || ! path.startsWith (start)
            || (path[start.length()] != '\\' && path[start.length()] != '/'))
            return {};

        const auto file = readSongPath (path.substring (start.length() + 1), projectFolder);
        return file != juce::File() && isKeptInAudioFolder (getFileKind (file)) && file.existsAsFile() ? file : juce::File();
    }

    // A preset made by makeDevicePreset() or makeTrackPreset() as its file keeps it: its sounds copied beside it and named
    // from there, those that can't be taken left out; and a plug-in installed for the user alone (its file under their home
    // folder) named by its file's name, which finds it as its ID, maker and name do (findKnownPlugin()). Returns the names
    // of the sounds it should have taken and couldn't copy (a full disk, a file where the folder goes, a source that can't be
    // read), adds the files it copied to made, and every file of its folder of sounds it names, copied or there already, to
    // named; and the sounds it can't take, each by its file's name and why (getWhySoundNotTaken()), to notTaken. The song's
    // project's own sounds are taken wherever the project is (findProjectSound()).
    juce::StringArray prepareForFile (const juce::var& preset, const juce::File& presetFile, const juce::File& projectFolder,
                                      juce::Array<juce::File>& made, juce::Array<juce::File>& named, juce::StringArray& notTaken)
    {
        juce::StringArray notCopied;
        const auto folder = getSoundsFolder (presetFile);
        const auto home = getHomeFolder(); // as the song's paths are written from it (WholeFile.h)

        forEachObject (
            preset,
            [&] (juce::DynamicObject& object)
            {
                if (const auto identifier = object.getProperty (keys::identifier).toString();
                    home != juce::File() && juce::File::isAbsolutePath (identifier) && readSongPath (identifier).isAChildOf (home))
                    object.setProperty (keys::identifier, readSongPath (identifier).getFileName());

                auto* sounds = object.getProperty (keys::sounds).getDynamicObject();

                if (sounds == nullptr)
                    return;

                // A sampler's instrument, never copied (InstrumentPaths.h): named from the preset's folder where it is in
                // it, else whole ("~/" for one under the home folder), so that the preset finds it where it is.
                // One in a pack keeps its pack's form, which any computer reads from its own packs.
                if (const auto path = sounds->getProperty (schema::samplerInstrument).toString();
                    path.isNotEmpty() && ! (isPackInstrumentPath (path) && endsAsInstrument (path)))
                {
                    const auto instrument =
                        juce::File::isAbsolutePath (path) || isHomePath (path) ? readInstrumentPath (path, {}) : juce::File();

                    if (instrument == juce::File())
                        sounds->removeProperty (schema::samplerInstrument);
                    else
                        sounds->setProperty (schema::samplerInstrument, writeInstrumentPath (instrument, presetFile.getParentDirectory()));
                }

                for (const auto& name : getSoundFileNames (*sounds))
                {
                    const auto path = sounds->getProperty (name).toString();
                    const auto own = findProjectSound (path, projectFolder);

                    // One it can't take is left out, and told (notTaken); a file of its name in its folder of sounds, which may be
                    // the last copy of it (its project's gone), counts as named, so that a save over itself keeps it.
                    if (const auto why = own == juce::File() ? getWhySoundNotTaken (name, path) : juce::String(); why.isNotEmpty())
                    {
                        const auto fileName = path.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false);

                        if (const auto kept = folder.getChildFile (fileName); fileName.isNotEmpty() && kept.existsAsFile())
                            named.addIfNotAlreadyThere (kept);

                        if (path.isNotEmpty())
                            notTaken.addIfNotAlreadyThere (words::soundNotTaken (fileName, why));

                        sounds->removeProperty (name);
                        continue;
                    }

                    const auto sound = own != juce::File() ? own : findSoundFileToTake (name, path);

                    if (const auto copied = copyBeside (sound, folder, made); copied != juce::File())
                    {
                        named.addIfNotAlreadyThere (copied);
                        sounds->setProperty (name,
                                             copied.getRelativePathFrom (presetFile.getParentDirectory()).replaceCharacter ('\\', '/'));
                    }
                    else
                    {
                        notCopied.addIfNotAlreadyThere (sound.getFileName());
                    }
                }
            });

        return notCopied;
    }

    // A preset of the song's written to its file, its sounds copied beside it, whole or not at all: a sound it can't keep
    // fails the save, as a file it can't write does, and leaves nothing it made, its copies and the folder of sounds if it
    // made that. A failure is told as a problem with the song (internal/ProjectContext.h: reportProblem()), which the app
    // shows, naming what couldn't be kept. Saved over itself, once written, its folder of sounds keeps only the sounds it
    // names now (sweepSoundsFolder()).
    bool savePresetFile (const ProjectContext& context, const juce::var& preset, const juce::File& file)
    {
        const auto folder = getSoundsFolder (file);
        const auto folderWasThere = folder.exists();
        const auto savedOver = file.existsAsFile();
        juce::Array<juce::File> made, named;
        juce::StringArray notTaken;
        const auto* song = findSong (context);
        const auto projectFolder = song != nullptr && song->getFile() != juce::File() ? song->getFile().getParentDirectory() : juce::File();
        const auto notCopied = prepareForFile (preset, file, projectFolder, made, named, notTaken);

        if (notCopied.isEmpty() && writePreset (preset, file))
        {
            if (savedOver)
                sweepSoundsFolder (folder, named);

            // Saved without what it couldn't take, which a load tells too: said now, while the sound can still be found.
            if (! notTaken.isEmpty())
                reportProblem (context, words::saving::soundsNotSaved,
                               words::saving::savedWithout (file.getFileNameWithoutExtension(), text::joinList (notTaken)));

            return true;
        }

        for (const auto& copy : made)
            copy.deleteFile();

        if (! folderWasThere && folder.isDirectory())
            folder.deleteFile(); // empty again: only an empty folder goes

        const auto name = file.getFileNameWithoutExtension();
        reportProblem (context, words::saving::couldntSave,
                       notCopied.isEmpty() ? juce::String (words::saving::couldntWrite (name, file.getParentDirectory().getFullPathName()))
                                           : juce::String (words::saving::couldntCopy (notCopied.size(), text::joinList (notCopied),
                                                                                       folder.getFullPathName(), name)));
        return false;
    }

    // The instrument a preset's sampler plays from a pack, by its pack's form, or none: the first one a sampler in it names, but
    // for Phazite's own, which are in none.
    juce::String findPackInstrument (const juce::var& preset)
    {
        juce::String found;

        forEachObject (preset,
                       [&found] (juce::DynamicObject& object)
                       {
                           if (const auto* sounds = object.getProperty (keys::sounds).getDynamicObject();
                               sounds != nullptr && found.isEmpty())
                               if (const auto path = sounds->getProperty (schema::samplerInstrument).toString();
                                   findInstrumentPack (path).isNotEmpty() && endsAsInstrument (path))
                                   found = path;
                       });

        return found;
    }

    // A preset's sounds named from its folder as full paths, as the model takes them. A preset file is someone else's as often
    // as not, and Phazite writes only paths from its folder: one that would leave the folder (by "..") stays as it is, and one
    // written whole (a path of another computer's, "C:\Users\...", "/home/...", "~/...") is cut to its file's name, so
    // that neither is taken, and each is told as not beside the preset (getWhySoundNotTaken()).
    void findSoundsBeside (const juce::var& preset, const juce::File& presetFile)
    {
        const auto folder = presetFile.getParentDirectory();

        forEachObject (preset,
                       [&folder] (juce::DynamicObject& object)
                       {
                           if (auto* sounds = object.getProperty (keys::sounds).getDynamicObject())
                           {
                               // A sampler's instrument, from the preset's folder or whole as prepareForFile() named it; one in a
                               // pack keeps its pack's form, which the device reads from this computer's packs (DeviceFiles.h:
                               // nameInstrumentIn()), as a full path a packs' folder on a network share would make one no song takes.
                               if (const auto path = sounds->getProperty (schema::samplerInstrument).toString();
                                   path.isNotEmpty() && ! (isPackInstrumentPath (path) && endsAsInstrument (path)))
                               {
                                   if (const auto file = readInstrumentPath (path, folder); file != juce::File())
                                       sounds->setProperty (schema::samplerInstrument, file.getFullPathName());
                                   else
                                       sounds->removeProperty (schema::samplerInstrument);
                               }

                               for (const auto& name : getSoundFileNames (*sounds))
                               {
                                   const auto path = sounds->getProperty (name).toString();

                                   if (path.isEmpty())
                                       continue;

                                   if (juce::File::isAbsolutePath (path) || path.startsWithChar ('~') || path.startsWithChar ('/')
                                       || path.startsWithChar ('\\'))
                                       sounds->setProperty (
                                           name, path.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false));
                                   else if (const auto file = readSongPath (path, folder); file != juce::File())
                                       sounds->setProperty (name, file.getFullPathName());
                               }
                           }
                       });
    }

    // The sounds a preset names that a project won't take, each by its file's name and why.
    juce::StringArray findSoundsNotTaken (const juce::var& preset)
    {
        juce::StringArray notTaken;

        forEachObject (
            preset,
            [&notTaken] (juce::DynamicObject& object)
            {
                if (const auto* sounds = object.getProperty (keys::sounds).getDynamicObject())
                    for (const auto& name : getSoundFileNames (*sounds))
                        if (const auto path = sounds->getProperty (name).toString(); path.isNotEmpty())
                            if (const auto why = getWhySoundNotTaken (name, path); why.isNotEmpty())
                                notTaken.addIfNotAlreadyThere (words::soundNotTaken (
                                    path.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false), why));
            });

        return notTaken;
    }

    // The sound files a preset names that a project takes (isSoundFileToTake()), each once: what loading it brings into the
    // project first (bringFilesIntoProject(), Import.h), in the background for those outside it, as an import's are (known
    // bug 183), so that what makes its devices (copyDeviceFilesInto()) finds each copy made, reading nothing. The presets
    // that come with Phazite name none (their sounds are those Phazite makes: tests/PresetTests.cpp checks it), so loading
    // one copies nothing, as an example song's making does.
    juce::Array<juce::File> findFilesToBring (const juce::var& preset)
    {
        juce::Array<juce::File> files;

        forEachObject (preset,
                       [&files] (juce::DynamicObject& object)
                       {
                           if (const auto* sounds = object.getProperty (keys::sounds).getDynamicObject())
                               for (const auto& name : getSoundFileNames (*sounds))
                                   if (const auto path = sounds->getProperty (name).toString(); isSoundFileToTake (name, path))
                                       files.addIfNotAlreadyThere (findSoundFileToTake (name, path));
                       });

        return files;
    }

    // The plug-ins a preset names that aren't among those known (not installed here), each by its name once, which the
    // preset's devices keep as missing plug-ins (makePluginFromPreset()).
    juce::StringArray findPluginsNotInstalled (const juce::var& preset, const std::vector<PluginIdentity>& known)
    {
        juce::StringArray notInstalled;

        forEachObject (preset,
                       [&notInstalled, &known] (juce::DynamicObject& object)
                       {
                           if (const auto identity = object.getProperty (keys::plugin); identity.isObject())
                               if (const auto wanted = readIdentity (identity); ! findKnownPlugin (known, wanted).has_value())
                                   notInstalled.addIfNotAlreadyThere (wanted.name.isNotEmpty() ? wanted.name : wanted.identifier);
                       });

        notInstalled.removeEmptyStrings();
        return notInstalled;
    }

    // What a preset loaded without, told as a problem with the song (the app shows it: model/project/internal/
    // ProjectContext.h, reportProblem()): the sounds it couldn't take, which their devices play their own in place of, and the
    // plug-ins that aren't installed here, which stay in their places, playing nothing until they are.
    // Those of them left out where the preset has them (leftOut: an instrument where none can go) are said to be.
    void tellWhatIsMissing (const ProjectContext& context, const juce::File& file, const juce::StringArray& notTaken,
                            const juce::StringArray& notInstalled, const juce::StringArray& leftOut = {})
    {
        if (notTaken.isEmpty() && notInstalled.isEmpty())
            return;

        const auto name = file.getFileNameWithoutExtension();
        juce::StringArray said, staying, left;

        for (const auto& plugin : notInstalled)
            (leftOut.contains (plugin) ? left : staying).add (plugin);

        if (! notTaken.isEmpty())
            said.add (words::loading::playsOwnSounds (name, text::joinList (notTaken)));

        if (! staying.isEmpty())
            said.add (words::loading::staying (staying.size(), text::joinList (staying), name));

        if (! left.isEmpty())
            said.add (words::loading::leftOut (left.size(), text::joinList (left), name));

        reportProblem (context,
                       notInstalled.isEmpty() ? words::loading::soundsNotTaken
                       : notTaken.isEmpty()   ? words::loading::pluginsNotInstalled
                                              : words::loading::soundsAndPluginsMissing,
                       said.joinIntoString (" "));
    }
} // namespace

//==============================================================================
juce::var makeDevicePreset (Song& song, DeviceID id)
{
    if (! holdsDevice (song, id))
        return {};

    // What its channel's plug-ins keep of their own, in the song's store first; then the device as the song holds it.
    song.storeDeviceStates (getDeviceChannel (song, id).getRaw());
    const auto devices = getDevicesValue (song);
    const auto* device = devices.find (id);
    auto preset = makeObject();

    if (device == nullptr)
        return {};

    if (device->form == DeviceValue::Form::container)
    {
        set (preset, keys::kind, keys::containerKind);
        set (preset, keys::container, describeContainer (song, devices, *device));
        return preset;
    }

    const auto described = describeDevice (song, *device);

    if (! described.isObject())
        return {};

    set (preset, keys::kind, keys::deviceKind);
    set (preset, keys::device, described);
    return preset;
}

juce::var makeTrackPreset (Song& song, TrackID track)
{
    // A track or a folder (not the master), by its kind; its own colour (none for its row's) and its drum view read
    // by its ID (Tracks.h: findTrack(), getTrackView()).
    if (const auto kind = getTrackKind (song, track); ! kind.has_value() || *kind == TrackValue::Kind::master)
        return {};

    song.storeDeviceStates (track.getRaw());
    auto saved = makeObject();
    // Its own name, none for one called by what plays on it or by its number (addTrackFromPreset() gives it the preset's then).
    if (const auto value = findTrack (song, track))
    {
        if (const auto name = value->getOwnName(); name.isNotEmpty())
            set (saved, keys::name, name);

        if (value->colour.has_value())
            set (saved, keys::colour, juce::String (getTrackColourWord (*value->colour)));
    }

    const auto view = getTrackView (song, track);

    // The drum mode as the view holds it, a switch (true), for a song opened from a file too, where the element's property as
    // it was copied before wrote the text "1"; loading either gives the same track, so it is accepted as it is
    // (tests/TrackReadersTests.cpp holds the two the same).
    if (view.drumMode.has_value())
        set (saved, keys::drumMode, *view.drumMode);

    if (view.drumOrder.has_value())
        set (saved, keys::drumOrder, *view.drumOrder);

    if (view.drumHidden.has_value())
        set (saved, keys::drumHidden, *view.drumHidden);

    set (saved, keys::volume, getChannelVolume (song, track));
    set (saved, keys::pan, getChannelPan (song, track));

    // Its instrument, and its effects and containers, in their order, each as the song holds it.
    const auto devices = getDevicesValue (song);
    const auto instrument = getInstrument (song, track);
    const auto effects = getEffects (song, track);
    const auto isContainer = [&devices] (DeviceID id)
    {
        const auto* value = devices.find (id);
        return value != nullptr && value->form == DeviceValue::Form::container;
    };

    // A device's or a container's preset, as the track's preset holds it; void for one the song hasn't.
    const auto describe = [&song, &devices] (DeviceID id)
    {
        const auto* value = devices.find (id);

        if (value == nullptr)
            return juce::var();

        if (value->form != DeviceValue::Form::container)
            return describeDevice (song, *value);

        auto container = makeObject();
        set (container, keys::container, describeContainer (song, devices, *value));
        return container;
    };

    if (instrument.isValid())
        set (saved, keys::instrument, describe (instrument));

    juce::Array<juce::var> effectPresets;

    for (const auto effect : effects)
        effectPresets.add (describe (effect));

    set (saved, keys::effects, effectPresets);

    // Its modulators and macros, with what they modulate on it: its devices', those in its containers, its volume and pan.
    const auto fader = getFader (song, track);

    const auto onTrack = [fader, instrument, &effects, &devices, &isContainer] (const juce::var& target, const ParameterRef& parameter)
    {
        if (parameter.device == fader)
        {
            set (target, keys::mixer, true);
            return true;
        }

        if (instrument.isValid() && parameter.device == instrument)
        {
            set (target, keys::instrument, true);
            return true;
        }

        // In an instrument container's chains, or a container of effects': by the chain, and the device's place in it.
        if (isContainer (instrument) && locateInChains (devices, instrument, target, parameter, keys::inside))
        {
            set (target, keys::instrument, true);
            return true;
        }

        for (size_t i = 0; i < effects.size(); ++i)
        {
            if (effects[i] == parameter.device)
            {
                set (target, keys::effect, (int) i);
                return true;
            }

            if (isContainer (effects[i]) && locateInChains (devices, effects[i], target, parameter, keys::inside))
            {
                set (target, keys::effect, (int) i);
                return true;
            }
        }

        return false; // a send, which the preset doesn't hold
    };

    juce::Array<juce::var> modulators, macros;

    for (const auto id : getModulators (song, track))
    {
        const auto modulator = getModulatorValue (song, id);

        if (! modulator.has_value())
            continue;

        if (modulator->isMacro())
        {
            macros.add (describeMacro (*modulator, onTrack));
            continue;
        }

        const auto kind = *modulator->kind;
        auto preset = makeObject();
        set (preset, keys::type, keys::modulatorTypeNames[(size_t) getModulatorType (*modulator)]);

        // Its parameters' values set by hand (a preset loads it switched on).
        const auto parameters = makeObject();
        const auto infos = devices::getModulatorParameters (kind);

        for (size_t i = 0; i < infos.size(); ++i)
            set (parameters, juce::Identifier (toString (infos[i].id)), toPresetValue (infos[i], modulator->getParameterValue ((int) i)));

        set (preset, keys::parameters, parameters);

        if (kind == devices::ModulatorKind::steps)
        {
            std::vector<float> steps (modulator->steps.begin(), modulator->steps.end());
            steps.resize ((size_t) countSteps (*modulator), 0.0f);
            juce::Array<juce::var> savedSteps;

            for (const auto step : steps)
                savedSteps.add (step);

            set (preset, keys::steps, savedSteps);
        }

        set (preset, keys::modulates, describeModulations (*modulator, onTrack));
        modulators.add (preset);
    }

    set (saved, keys::modulators, modulators);
    set (saved, keys::macros, macros);

    auto preset = makeObject();
    set (preset, keys::kind, keys::trackKind);
    set (preset, keys::track, saved);
    return preset;
}

juce::var readPreset (const juce::File& file)
{
    if (! file.existsAsFile())
        return {};

    const auto preset = parseJson (file);

    if (! preset.isObject() || ! findKind (preset[keys::kind].toString()).has_value())
        return {};

    findSoundsBeside (preset, file);
    return preset;
}

bool writePreset (const juce::var& preset, const juce::File& file)
{
    if (! preset.isObject() || ! file.getParentDirectory().createDirectory())
        return false;

    // Whole or not at all, as the project file: a preset that couldn't be written isn't said to be saved.
    const auto text = (juce::JSON::toString (preset, false) + "\n").replace ("\r\n", "\n");
    return writeWholeFile (file, getBytes (text).data(), getBytes (text).size()).wasOk();
}

MadeDevices makeDeviceFromPreset (Song& song, const std::vector<PluginIdentity>& known, const juce::var& preset, juce::StringArray* leftOut)
{
    const auto kind = findKind (preset[keys::kind].toString());

    if (kind == PresetKind::container)
    {
        auto made = makeContainerFromPreset (song, known, preset[keys::container]);

        if (leftOut != nullptr)
            leftOut->mergeArray (made.leftOut);

        return std::move (made.made);
    }

    if (kind == PresetKind::device)
        return makeFromPreset (song, known, preset[keys::device]);

    return {};
}

DeviceID addDeviceFromPreset (Song& song, const std::vector<PluginIdentity>& known, TrackID channel, const juce::var& preset,
                              Selection* selection, juce::StringArray* leftOut, const juce::String& name)
{
    auto device = makeDeviceFromPreset (song, known, preset, leftOut);

    if (device.devices.empty())
        return {};

    // Named before it is placed, as a new track for it is coloured by what it is called.
    if (name.isNotEmpty())
        device.devices.front().name = name;

    return placeDevice (song, channel, std::move (device), selection);
}

TrackID addTrackFromPreset (Song& song, const std::vector<PluginIdentity>& known, TrackID after, const juce::var& preset,
                            Selection* selection, juce::StringArray* leftOut, const juce::String& presetName)
{
    // The plug-ins left out where the preset has them (an instrument among the effects, in a container of effects or after
    // a chain's first device), told by name.
    const auto tell = [leftOut] (const juce::StringArray& names)
    {
        if (leftOut != nullptr)
            leftOut->mergeArray (names);
    };

    const auto saved = preset[keys::track];

    if (! saved.isObject())
        return {};

    const auto track = insertTrack (song, after, selection);

    if (! track.isValid())
        return {};

    const auto savedName = saved[keys::name].toString();
    setTrackName (song, track, savedName.isNotEmpty() ? savedName : presetName);

    // Its own colour by its word; none (its row's) where the preset holds no word of the palette, as makeTrackPreset() writes
    // none for a track without a colour of its own.
    setTrackColour (song, track, findTrackColourKey (saved[keys::colour].toString()));

    // Its drum view, view state outside the history (Tracks.h: setTrackView()), each as the view's reader reads it from a
    // file (TracksOutside.h: a switch as a cast's bool, the rows as text); an empty order or hidden list as none, as the drum
    // rows' writers write none for an empty list (Notes.h: setDrumRowOrder()).
    if (saved.hasProperty (keys::drumMode) || saved.hasProperty (keys::drumOrder) || saved.hasProperty (keys::drumHidden))
    {
        auto view = getTrackView (song, track);

        if (saved.hasProperty (keys::drumMode))
            view.drumMode = (bool) saved[keys::drumMode];

        if (const auto order = saved[keys::drumOrder].toString(); order.isNotEmpty())
            view.drumOrder = order;

        if (const auto hidden = saved[keys::drumHidden].toString(); hidden.isNotEmpty())
            view.drumHidden = hidden;

        setTrackView (song, track, std::move (view));
    }

    // A volume or a pan that is no finite number leaves the track's as it is (as 0 it would be a guess: 0 dB, or the middle).
    constexpr auto noNumber = std::numeric_limits<float>::quiet_NaN();

    if (const auto volume = toFloat (saved[keys::volume], noNumber); saved.hasProperty (keys::volume) && std::isfinite (volume))
        setChannelVolume (song, track, volume);

    if (const auto pan = toFloat (saved[keys::pan], noNumber); saved.hasProperty (keys::pan) && std::isfinite (pan))
        setChannelPan (song, track, pan);

    // Its instrument, then its effects and containers in their order, each by its place in the preset (none for one that
    // couldn't be made, so that the others keep their places).
    DeviceID instrument;
    MadeContainer instrumentContainer; // the chains of an instrument container, for what modulates them

    if (const auto device = saved[keys::instrument]; device.isObject())
    {
        if (const auto container = device[keys::container]; container.isObject())
        {
            auto made = makeContainerFromPreset (song, known, container);
            instrumentContainer.chains = made.chains;
            instrumentContainer.devices = made.devices;
            tell (made.leftOut);

            if (instrument = setInstrument (song, track, std::move (made.made)); ! instrument.isValid())
                instrumentContainer = {};
        }
        else if (auto made = makeFromPreset (song, known, device); ! made.devices.empty())
        {
            instrument = setInstrument (song, track, std::move (made));
        }
    }

    std::vector<DeviceID> effects;
    std::vector<MadeContainer> containers; // each effect's chains and their devices, for what modulates them

    if (const auto* effectPresets = saved[keys::effects].getArray())
    {
        for (const auto& effect : *effectPresets)
        {
            DeviceID added;
            MadeContainer inside;

            if (const auto container = effect[keys::container]; container.isObject())
            {
                auto made = makeContainerFromPreset (song, known, container);
                inside.chains = made.chains;
                inside.devices = made.devices;
                tell (made.leftOut);

                // An instrument container among the effects goes whole, with every plug-in in it.
                if (made.made.devices.front().isInstrument())
                {
                    juce::StringArray plugins;

                    for (const auto& device : made.made.devices)
                        if (device.isPlugin())
                            plugins.addIfNotAlreadyThere (device.plugin.name);

                    tell (plugins);
                    inside = {};
                }
                else if (! (added = insertDevice (song, track, std::move (made.made))).isValid())
                {
                    inside = {};
                }
            }
            else if (auto made = makeFromPreset (song, known, effect); ! made.devices.empty())
            {
                if (! made.devices.front().isInstrument())
                    added = insertDevice (song, track, std::move (made));
                else if (made.devices.front().isPlugin())
                    tell (juce::StringArray (made.devices.front().plugin.name));
            }

            effects.push_back (added);
            containers.push_back (std::move (inside));
        }
    }

    // Its modulators and macros, then what they modulate.
    const auto find = [&song, track, instrument, &instrumentContainer, &effects, &containers] (const juce::var& target) -> ParameterRef
    {
        const auto id = target[keys::parameter].toString();

        if ((bool) target[keys::mixer])
        {
            if (id == "volume")
                return { getFader (song, track), getVolumeParameterID (song, track) };

            if (id == "pan")
                return { getFader (song, track), getPanParameterID (song, track) };

            return {};
        }

        if ((bool) target[keys::instrument])
            return target.hasProperty (keys::chain) ? findInChains (instrumentContainer, target, keys::inside)
                                                    : ParameterRef { instrument, id };

        const auto effect = toWhole<int> (target.getProperty (keys::effect, -1));

        if (! juce::isPositiveAndBelow (effect, (int) effects.size()))
            return {};

        if (target.hasProperty (keys::chain))
            return findInChains (containers[(size_t) effect], target, keys::inside);

        return { effects[(size_t) effect], id };
    };

    if (const auto* modulators = saved[keys::modulators].getArray())
    {
        for (const auto& modulator : *modulators)
        {
            const auto type = findModulatorType (modulator[keys::type].toString());
            const auto added = type.has_value() ? addModulator (song, track, *type) : ModulatorID();
            const auto made = getModulatorValue (song, added);
            const auto kind = made.has_value() ? made->kind : std::nullopt;

            if (! kind.has_value())
                continue;

            if (auto* values = modulator[keys::parameters].getDynamicObject())
                for (const auto& [id, value] : values->getProperties())
                    if (const auto index = devices::findModulatorParameter (*kind, id.toString().toStdString()); index >= 0)
                        setValueSetByHand (song, ParameterRef { DeviceID::fromRaw (added.getRaw()), id.toString() },
                                           readSavedValue (devices::getModulatorParameters (*kind)[(size_t) index], value));

            if (const auto* steps = modulator[keys::steps].getArray())
                for (int i = 0; i < steps->size(); ++i)
                    setModulatorStep (song, added, i, toFloat (steps->getReference (i)));

            applyModulations (song, added, modulator, find);
        }
    }

    if (const auto* macros = saved[keys::macros].getArray())
    {
        for (const auto& macro : *macros)
        {
            const auto name = macro[keys::name].toString().trim();
            const auto added = name.isNotEmpty() ? addMacro (song, track, name) : addModulator (song, track, ModulatorType::macro);

            if (! added.isValid())
                continue;

            // A macro's value is its one parameter, by its ID (model/devices/internal/Parameters.h).
            setValueSetByHand (song, ParameterRef { DeviceID::fromRaw (added.getRaw()), juce::String (added.getRaw()) },
                               juce::jlimit (0.0f, 1.0f, toFloat (macro[keys::value])));
            applyModulations (song, added, macro, find);
        }
    }

    return track;
}

void setPresetFileRemoval (std::function<bool (const juce::File&)> removal)
{
    getPresetFileRemoval() = std::move (removal);
}

//==============================================================================
bool isPresetFile (const juce::File& file)
{
    return file.hasFileExtension (presetExtension);
}

std::optional<PresetInfo> readPresetInfo (const juce::File& file)
{
    if (! isPresetFile (file))
        return {};

    // As written: a pack's instrument by its pack's form, as readPreset() keeps it too.
    const auto preset = parseJson (file);
    const auto kind = findKind (preset[keys::kind].toString());

    if (! kind.has_value())
        return {};

    // A device's, or a container's (an instrument container is a track's instrument).
    const auto device = preset[*kind == PresetKind::container ? keys::container : keys::device];
    return PresetInfo { *kind, device[keys::name].toString(), (bool) device[keys::instrument],
                        findInstrumentPack (findPackInstrument (preset)) };
}

juce::String findPackMissingFor (const juce::File& file)
{
    if (! isPresetFile (file))
        return {};

    const auto path = findPackInstrument (parseJson (file)); // as written, as readPresetInfo() reads it

    if (path.isEmpty())
        return {};

    const auto instrument = readInstrumentPath (path, {});
    return instrument.existsAsFile() ? juce::String() : findInstrumentPack (path);
}

juce::String getPluginPresetFolderName (const juce::String& pluginName)
{
    const auto name = makeUsableFileName (pluginName);
    return name.isNotEmpty() ? juce::String (pluginPresetsFolder) + "/" + name : juce::String();
}

juce::String getPresetFolderName (const DeviceType& type)
{
    if (! type.isBuiltIn)
        return getPluginPresetFolderName (type.name);

    // One of Phazite's own by its type (makeOwnType(): its identifier), never by the name a user reads, which the strings
    // table may change.
    const auto typeID = type.identity.identifier.toStdString();
    const auto* own = findOwnDevice (typeID);
    return own != nullptr ? toString (own->presetFolder) : juce::String();
}

juce::String getPresetFolderName (const ProjectContext& context, DeviceID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! holdsDevice (*song, id))
        return {};

    if (isContainer (*song, id))
        return "Containers"; // not user text: the folder a container's presets are kept in

    // As its type's in the device lists: one of Phazite's own by its type, a plug-in by its name.
    if (! isPlugin (*song, id))
    {
        const auto* device = findDevice (*song, id);
        const auto* own = device != nullptr ? findOwnInfo (*device) : nullptr;
        return own != nullptr ? toString (own->presetFolder) : juce::String();
    }

    return getPluginPresetFolderName (getDeviceName (*song, id));
}

bool saveDevicePreset (const ProjectContext& context, DeviceID id, const juce::File& file)
{
    auto* song = findSong (context);

    if (song == nullptr || ! id.isValid() || ! holdsDevice (*song, id))
        return false;

    return savePresetFile (context, makeDevicePreset (*song, id), file);
}

bool saveTrackPreset (const ProjectContext& context, TrackID id, const juce::File& file)
{
    // A track that holds clips: not a folder or the master.
    auto* song = findSong (context);
    if (song == nullptr || ! id.isValid() || getTrackKind (*song, id) != TrackValue::Kind::track)
        return false;

    return savePresetFile (context, makeTrackPreset (*song, id), file);
}

namespace
{
    // What loadPreset() puts in, once the sounds it names are in the project: nothing (false) if the track it was for went
    // meanwhile.
    bool addPresetNow (ProjectContext& context, const juce::File& file, TrackID target, const juce::var& preset)
    {
        auto* song = findSong (context);

        if (song == nullptr || (target.isValid() && ! hasTrack (*song, target)))
            return false;

        const auto name = file.getFileNameWithoutExtension();
        const auto notTaken = findSoundsNotTaken (preset);
        auto& selection = getSelection (context);
        const auto known = getKnownPlugins (context);
        const auto notInstalled = findPluginsNotInstalled (preset, known);
        juce::StringArray leftOut;
        auto added = false;

        {
            const UndoStep step (*song, words::steps::addPreset (name));

            if (findKind (preset[keys::kind].toString()) == PresetKind::track)
            {
                added = addTrackFromPreset (*song, known, target, preset, &selection, &leftOut, name).isValid();
            }
            else
            {
                added = addDeviceFromPreset (*song, known, target, preset, &selection, &leftOut, name).isValid();
            }
        }

        if (added)
            tellWhatIsMissing (context, file, notTaken, notInstalled, leftOut);

        return added;
    }

    // What loadPresetInto() puts into one of Phazite's own devices, once the sounds it names are in the project: nothing
    // (false) if the device went meanwhile, or isn't of the preset's type.
    bool loadOwnPresetNow (ProjectContext& context, DeviceID id, const juce::File& file, const juce::var& preset)
    {
        auto* song = findSong (context);
        const auto* own = song != nullptr && id.isValid() ? getOwnDeviceInfo (*song, id) : nullptr;
        const auto saved = preset[keys::device];

        if (own == nullptr || saved[keys::type].toString() != toString (own->typeID))
            return false;

        {
            const auto name = file.getFileNameWithoutExtension();
            const UndoStep step (*song, words::steps::loadPreset (name));
            loadInto (*song, id, *own, saved, name);
        }

        tellWhatIsMissing (context, file, findSoundsNotTaken (preset), {});
        return true;
    }
} // namespace

bool loadPreset (ProjectContext& context, const juce::File& file, TrackID target)
{
    auto* song = findSong (context);
    const auto preset = song != nullptr ? readPreset (file) : juce::var();

    if (! preset.isObject() || (target.isValid() && ! hasTrack (*song, target)))
        return false;

    // The sounds it names copied into the project first, in the background for those outside it (known bug 183): it goes in
    // once they are, the window held meanwhile, with Cancel after a second; at once when none is outside.
    const auto name = file.getFileNameWithoutExtension();
    return bringFilesIntoProject (*song,
                                  { .files = findFilesToBring (preset),
                                    .title = words::loading::loadingPreset (name),
                                    .problem = words::loading::notAdded (name),
                                    .apply = [&context, file, target, preset] { return addPresetNow (context, file, target, preset); } });
}

bool loadPresetInto (ProjectContext& context, DeviceID id, const juce::File& file)
{
    auto* song = findSong (context);
    const auto* device = song != nullptr ? findDevice (*song, id) : nullptr; // a look in the devices' area by its ID

    if (device == nullptr)
        return false;

    // What it is, taken before anything is written (a pointer into the area is good until its next write).
    const auto* own = getOwnDeviceInfo (*song, id);
    const auto isPlugin = device->isPlugin();
    const auto plugin = device->plugin;
    const auto preset = readPreset (file);

    if (! preset.isObject() || findKind (preset[keys::kind].toString()) != PresetKind::device)
        return false;

    const auto saved = preset[keys::device];
    const juce::String stepName = words::steps::loadPreset (file.getFileNameWithoutExtension());

    if (own != nullptr)
    {
        if (saved[keys::type].toString() != toString (own->typeID))
            return false;

        // As loadPreset() brings its sounds in first.
        const auto name = file.getFileNameWithoutExtension();
        return bringFilesIntoProject (*song,
                                      { .files = findFilesToBring (preset),
                                        .title = words::loading::loadingPreset (name),
                                        .problem = words::loading::notLoaded (name),
                                        .apply = [&context, id, file, preset] { return loadOwnPresetNow (context, id, file, preset); } });
    }

    if (! isPlugin || ! saved[keys::plugin].isObject() || ! isSamePlugin (plugin, saved[keys::plugin]))
        return false;

    // A plug-in keeps its settings in a block of its own, which the store holds once stored: stored first, outside the
    // undo history, so that an undo puts back the settings it has now. The plug-in takes the preset's program and settings
    // from the song, and the ones before them again on undo (player/plugins/internal/PluginInstances.h).
    if (auto* plugins = findLoadedPlugins (*song))
        plugins->store (id);

    const UndoStep step (*song, stepName);
    setDeviceSoundName (*song, id, file.getFileNameWithoutExtension());

    // Into the store, by its ID (model/plugins/internal/DeviceStore.h), its settings taken away where the preset has none: the
    // plug-in takes them as the store tells its change.
    const auto program = saved.hasProperty (keys::program) ? std::optional (toWhole<int> (saved[keys::program])) : std::nullopt;
    const auto isGiven = setPluginStateInStep (*song, id, saved[keys::state].toString(), program);

    if (saved.hasProperty (keys::mix))
        setMix (*song, id, toFloat (saved[keys::mix], 1.0f));

    // Given to the plug-in where the store held the same already: what was stored above is the state the plug-in gave last,
    // which needn't be its own (it doesn't wait for the plug-in: known bug 166).
    if (auto* plugins = findLoadedPlugins (*song); plugins != nullptr && ! isGiven)
        plugins->giveSongState (id);

    return true;
}

void loadPresetWithPluginStates (ProjectContext& context, DeviceID id, const juce::File& file, std::function<void (bool)> then)
{
    context.withPluginStates (
        [&context, id, file, then] (bool go)
        {
            if (! go)
                return;

            const auto loaded = loadPresetInto (context, id, file);

            if (then != nullptr)
                then (loaded);
        });
}

bool isPresetFor (const Song& song, DeviceID id, const juce::File& file)
{
    const auto* own = getOwnDeviceInfo (song, id);

    if (own == nullptr || ! isPresetFile (file))
        return false;

    const auto preset = readPreset (file);
    return findKind (preset[keys::kind].toString()) == PresetKind::device
           && preset[keys::device][keys::type].toString() == toString (own->typeID);
}

bool tryPresetIn (Song& song, DeviceID id, const juce::File& file)
{
    if (! isPresetFor (song, id, file))
        return false;

    loadInto (song, id, *getOwnDeviceInfo (song, id), readPreset (file)[keys::device], file.getFileNameWithoutExtension(), false);
    return true;
}
//==============================================================================
namespace
{
    // Whether a file is a preset of the user's: a preset file there in their presets' folder, never one of Phazite's own,
    // which live beside the app.
    bool isUserPreset (const juce::File& userPresets, const juce::File& file)
    {
        return userPresets != juce::File() && isPresetFile (file) && file.isAChildOf (userPresets) && file.existsAsFile();
    }

    // A file or a folder moved to another name. Where the two are one on this system (a name changed in its case alone, on
    // Windows), through a name of its own first, as a move onto a file takes that file's place, which is the one moved.
    bool moveTo (const juce::File& from, const juce::File& to)
    {
        if (from.getFullPathName() == to.getFullPathName())
            return true;

        if (from != to)
            return ! to.exists() && from.moveFileTo (to);

        const auto between = from.getNonexistentSibling (false);

        if (! from.moveFileTo (between))
            return false;

        if (between.moveFileTo (to))
            return true;

        between.moveFileTo (from);
        return false;
    }

    // The sounds a preset names from one folder of sounds beside it named from another, by the folder's name at the start of
    // each path, after either separator. Whether any was.
    bool renameSoundsFolderIn (const juce::var& preset, const juce::String& from, const juce::String& to)
    {
        auto renamed = false;

        forEachObject (preset,
                       [&] (juce::DynamicObject& object)
                       {
                           auto* sounds = object.getProperty (keys::sounds).getDynamicObject();

                           if (sounds == nullptr)
                               return;

                           for (const auto& name : getSoundFileNames (*sounds))
                           {
                               const auto path = sounds->getProperty (name).toString();

                               for (const auto* separator : { "/", "\\" })
                               {
                                   if (path.startsWith (from + separator))
                                   {
                                       sounds->setProperty (name, to + separator + path.substring (from.length() + 1));
                                       renamed = true;
                                       break;
                                   }
                               }
                           }
                       });

        return renamed;
    }
} // namespace

juce::Result renameUserPreset (const juce::File& userPresets, const juce::File& preset, const juce::String& newName)
{
    if (! isUserPreset (userPresets, preset))
        return juce::Result::fail (words::userPresets::onlyOwnRenamed);

    const auto name = newName.trim();

    if (name.isEmpty())
        return juce::Result::fail (words::userPresets::needsName);

    if (makeUsableFileName (name) != name)
        return juce::Result::fail (words::userPresets::notAFileName (name));

    const auto target = preset.getSiblingFile (name + presetExtension);

    if (target.getFullPathName() == preset.getFullPathName())
        return juce::Result::ok();

    const auto sounds = getSoundsFolder (preset), targetSounds = getSoundsFolder (target);
    const auto hasSounds = sounds.isDirectory();

    // Taken: another preset of the name, or a folder where its sounds' would go, whatever this one holds (a folder of sounds
    // left by a preset deleted would be this one's, which its next save would sweep). A name changed in its case alone is
    // its own.
    if (target != preset && target.exists())
        return juce::Result::fail (words::userPresets::presetThere (name));

    if (targetSounds != sounds && targetSounds.exists())
        return juce::Result::fail (words::userPresets::folderThere (targetSounds.getFileName(), name));

    // What it holds, its sounds named from the folder's new name, read before anything moves.
    const auto text = parseJson (preset);
    const auto rewrite = hasSounds && text.isObject() && renameSoundsFolderIn (text, sounds.getFileName(), targetSounds.getFileName());

    // Why it failed, and where each is then: as it was, where what was done was put back; else where each was left.
    const auto failed = [&] (bool putBack)
    {
        const auto renamed = preset.getFileNameWithoutExtension();

        if (putBack)
            return juce::Result::fail (words::userPresets::renameLeftAsItWas (renamed));

        const auto where = (preset.existsAsFile() ? preset : target).getFullPathName();

        if (hasSounds)
            return juce::Result::fail (words::userPresets::renameNotPutBackWithSounds (
                renamed, where, (sounds.isDirectory() ? sounds : targetSounds).getFullPathName()));

        return juce::Result::fail (words::userPresets::renameNotPutBack (renamed, where));
    };

    // Its folder of sounds, then its file, then what it holds, each put back if a later one fails.
    if (hasSounds && ! moveTo (sounds, targetSounds))
        return failed (true);

    if (! moveTo (preset, target))
        return failed (! hasSounds || moveTo (targetSounds, sounds));

    if (rewrite && ! writePreset (text, target))
    {
        const auto fileBack = moveTo (target, preset);
        const auto soundsBack = moveTo (targetSounds, sounds);
        return failed (fileBack && soundsBack);
    }

    return juce::Result::ok();
}

juce::Result deleteUserPreset (const juce::File& userPresets, const juce::File& preset)
{
    if (! isUserPreset (userPresets, preset))
        return juce::Result::fail (words::userPresets::onlyOwnDeleted);

    const auto name = preset.getFileNameWithoutExtension();

    if (! removePresetFile (preset))
        return juce::Result::fail (words::userPresets::couldntRecycle (name));

    if (const auto sounds = getSoundsFolder (preset); sounds.isDirectory() && ! removePresetFile (sounds))
        return juce::Result::fail (words::userPresets::soundsNotRecycled (name, sounds.getFullPathName()));

    return juce::Result::ok();
}
} // namespace phazite
