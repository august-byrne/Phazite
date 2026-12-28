// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceEditors.h"
#include "AgeEditor.h"
#include "CompressorEditor.h"
#include "DelayEditor.h"
#include "DeviceEditorBase.h"
#include "DrumSamplerEditor.h"
#include "EqEditor.h"
#include "FilterEditor.h"
#include "FmEditor.h"
#include "LimiterEditor.h"
#include "MotionEditor.h"
#include "MultibandEditor.h"
#include "PitchEditor.h"
#include "ReverbEditor.h"
#include "SamplerEditor.h"
#include "SaturatorEditor.h"
#include "StereoEditor.h"
#include "SynthEditor.h"
#include "TimeEditor.h"
#include "TunerEditor.h"
#include "VocoderEditor.h"
#include "devices/age/Age.h"
#include "devices/core/DeviceInfo.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/pitch/Pitch.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "devices/tuner/Tuner.h"
#include "devices/vocoder/Vocoder.h"
#include "model/base/Utf8.h"
#include "model/mixer/MixerModel.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <string_view>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    // The editor of a device without one of its own (createParameterEditor()).
    class ParameterEditor final : public DeviceEditorBase
    {
    public:
        explicit ParameterEditor (const DeviceHandle& handle)
            : DeviceEditorBase (handle)
        {
            std::vector<int> shown; // by the device's enum

            if (const auto* info = device.getInfo())
                for (int index = 0; index < (int) info->parameters.size(); ++index)
                    if (info->parameters[(size_t) index].id != devices::mixParameterID)
                        shown.push_back (index);

            std::vector<DeviceLayout::Column> columns;

            for (size_t first = 0; first < shown.size(); first += perPart)
            {
                const auto count = std::min (perPart, shown.size() - first);
                std::vector<ParameterEntry> entries;

                // Each named whole, as the part's title is no part of the names.
                for (size_t i = first; i < first + count; ++i)
                    entries.emplace_back (devices::DeviceParameter::atIndex (shown[i]),
                                          toString (device.getInfo()->parameters[(size_t) shown[i]].name));

                columns.push_back ({ makeControlsPart (getPartTitle (first, count, shown.size()), entries, (int) std::min (count, perRow),
                                                       ParameterControls::Size::compact) });
            }

            setParts (std::move (columns));
        }

    private:
        static constexpr size_t perRow = 4, perPart = 2 * perRow;

        // The device's name, where one part holds every parameter shown; otherwise, which of them a part holds.
        juce::String getPartTitle (size_t first, size_t count, size_t total) const
        {
            if (total <= perPart)
                return toString (device.getInfo()->name);

            if (count == 1)
                return words::deviceEditors::parameter (first + 1);

            return words::deviceEditors::parameters (first + 1, first + count);
        }
    };

    using MakeEditor = std::unique_ptr<juce::Component> (*) (const DeviceHandle&, ProjectContext*, DeviceID);

    template <typename Editor>
    std::unique_ptr<juce::Component> makeEditor (const DeviceHandle& device, ProjectContext*, DeviceID)
    {
        return std::make_unique<Editor> (device);
    }

    // An editor that picks what its device's sidechain listens to where it is given the project (SidechainMenus.h).
    template <typename Editor>
    std::unique_ptr<juce::Component> makeEditorWithProject (const DeviceHandle& device, ProjectContext* context, DeviceID id)
    {
        return std::make_unique<Editor> (device, context, id);
    }

    struct OwnEditor
    {
        std::string_view typeID;
        MakeEditor make;
    };

    // The editor of each of Phazite's devices, by the device's type, in the order menus list them. Given the project, the
    // compressor's and the multiband's pick their key, and the vocoder's its carrier's track.
    const OwnEditor ownEditors[] = {
        { devices::Synth::typeID, makeEditor<SynthEditor> },
        { devices::FmSynth::typeID, makeEditor<FmEditor> },
        { devices::Sampler::typeID, makeEditor<SamplerEditor> },
        { devices::DrumSampler::typeID, makeEditor<DrumSamplerEditor> },
        { devices::Equalizer::typeID, makeEditor<EqEditor> },
        { devices::FilterEffect::typeID, makeEditor<FilterEditor> },
        { devices::Compressor::typeID, makeEditorWithProject<CompressorEditor> },
        { devices::Multiband::typeID, makeEditorWithProject<MultibandEditor> },
        { devices::Limiter::typeID, makeEditor<LimiterEditor> },
        { devices::Saturator::typeID, makeEditor<SaturatorEditor> },
        { devices::Age::typeID, makeEditor<AgeEditor> },
        { devices::Delay::typeID, makeEditor<DelayEditor> },
        { devices::Reverb::typeID, makeEditor<ReverbEditor> },
        { devices::Motion::typeID, makeEditor<MotionEditor> },
        { devices::Vocoder::typeID, makeEditorWithProject<VocoderEditor> },
        { devices::Pitch::typeID, makeEditor<PitchEditor> },
        { devices::Time::typeID, makeEditor<TimeEditor> },
        { devices::Stereo::typeID, makeEditor<StereoEditor> },
        { devices::Tuner::typeID, makeEditor<TunerEditor> },
    };

    // The editor a device gets, given the project or not: its own, or for one without, the controls of its parameters.
    std::unique_ptr<juce::Component> makeEditorOf (const DeviceHandle& device, ProjectContext* context, DeviceID id)
    {
        const auto* info = device.getInfo();

        if (info == nullptr)
            return {};

        for (const auto& editor : ownEditors)
            if (editor.typeID == info->typeID)
                return editor.make (device, context, id);

        return std::make_unique<ParameterEditor> (device);
    }
} // namespace

std::unique_ptr<juce::Component> createDeviceEditor (const DeviceHandle& device)
{
    return makeEditorOf (device, nullptr, {});
}

std::unique_ptr<juce::Component> createDeviceEditor (ProjectContext& context, DeviceID id)
{
    return makeEditorOf (getDeviceHandle (context, id), &context, id);
}

std::unique_ptr<juce::Component> createParameterEditor (const DeviceHandle& device)
{
    if (device.getInfo() == nullptr)
        return {};

    return std::make_unique<ParameterEditor> (device);
}
} // namespace phazite::ui
