// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceHandle.h"
#include "internal/AmpSound.h"
#include "internal/DeviceHandle.h"
#include "internal/DrumKit.h"
#include "internal/InstrumentPaths.h"
#include "internal/ParameterHandle.h"
#include "internal/Parameters.h"
#include "internal/ReverbSound.h"
#include "internal/SamplerSound.h"
#include "internal/Swap.h"
#include "internal/Wavetables.h"
#include "song/arrangement/internal/Import.h"
#include "song/base/Utf8.h"
#include "song/base/internal/Devices.h"
#include "song/base/internal/DevicesValue.h"
#include "song/base/internal/Schema.h"
#include "song/commands/internal/Undo.h"
#include "song/mixer/internal/Mixer.h"
#include "song/mixer/internal/Sidechain.h"
#include "song/transport/internal/Playhead.h"
#include "song/transport/internal/Tempo.h"

#include <PhaziteText/song-devices.h>
#include <algorithm>

namespace phazite
{
namespace words = ::phazite::text::song::devices;

struct DeviceHandle::Impl
{
    juce::WeakReference<Song> song;
    DeviceID id;
};

namespace
{
    // The song, while it holds the device.
    Song* songOf (const std::shared_ptr<const DeviceHandle::Impl>& impl)
    {
        auto* song = impl != nullptr ? impl->song.get() : nullptr;
        const auto* device = song != nullptr ? findDevice (*song, impl->id) : nullptr;
        return device != nullptr && device->form != DeviceValue::Form::chain ? song : nullptr;
    }

    // The description of one of Phazite's own devices the song holds by an ID: one look for the device in the devices' area;
    // nullptr for any other, and for one the song hasn't.
    const devices::DeviceInfo* findOwnInfo (const Song& song, DeviceID id)
    {
        return getOwnDeviceInfo (song, id);
    }
} // namespace

DeviceHandle makeDeviceHandle (Song& song, DeviceID id)
{
    if (findOwnInfo (song, id) == nullptr)
        return {};

    auto impl = std::make_shared<DeviceHandle::Impl>();
    impl->song = &song;
    impl->id = id;
    return DeviceHandle (std::move (impl));
}

Song* findSong (const DeviceHandle& handle)
{
    return songOf (handle.getImpl());
}

DeviceID findDeviceID (const DeviceHandle& handle)
{
    return handle.getImpl() != nullptr ? handle.getImpl()->id : DeviceID();
}

DeviceHandle::DeviceHandle (std::shared_ptr<const Impl> i)
    : impl (std::move (i))
{
}

bool DeviceHandle::isValid() const
{
    return songOf (impl) != nullptr;
}

const devices::DeviceInfo* DeviceHandle::getInfo() const
{
    // One look for the device: none for one the song no longer holds, as songOf() would find.
    auto* song = impl != nullptr ? impl->song.get() : nullptr;
    return song != nullptr ? findOwnInfo (*song, impl->id) : nullptr;
}

ParameterHandle DeviceHandle::getParameter (std::string_view id, const juce::String& undoName) const
{
    if (auto* song = songOf (impl))
        return makeParameterHandle (*song, { impl->id, phazite::toString (id) }, undoName);

    return {};
}

void DeviceHandle::switchOnAlone (std::string_view id, const std::vector<std::string_view>& among) const
{
    auto* song = songOf (impl);

    if (song == nullptr)
        return;

    const auto refOf = [this] (std::string_view each) { return ParameterRef { impl->id, phazite::toString (each) }; };
    const auto isOnNow = [song, &refOf] (std::string_view each) { return getValueSetByHand (*song, refOf (each)) >= 0.5f; };
    const auto alone =
        isOnNow (id) && std::none_of (among.begin(), among.end(), [&] (std::string_view other) { return other != id && isOnNow (other); });

    const UndoStep step (*song, getChangeName (*song, refOf (id)));

    for (const auto each : among)
        if (const auto value = ! alone && each == id ? 1.0f : 0.0f; isOnNow (each) != (value > 0.5f))
            setValueSetByHand (*song, refOf (each), value);
}

SidechainChoice DeviceHandle::getSidechainSource() const
{
    auto* song = songOf (impl);
    return song != nullptr ? describeSidechainSource (*song, impl->id) : SidechainChoice();
}

DeviceHandle::SongTime DeviceHandle::getSongTime() const
{
    auto* song = songOf (impl);

    if (song == nullptr)
        return {};

    const auto playhead = getPlayheadBeat (*song);
    const auto bars = getBars (*song);
    return { .beat = playhead.inBeats(),
             .playing = isSongPlaying (*song),
             .bpm = getTempoAt (*song, playhead),
             .barStart = bars.getBarStart (bars.getBarAt (playhead)).inBeats(),
             .barLength = bars.getBarLength (playhead).inBeats(),
             .beatLength = bars.getBeatLength (playhead).inBeats() };
}

juce::String DeviceHandle::getPadName (int pad, int layer) const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getPadName (*song, impl->id, pad, layer) : juce::String();
}

int DeviceHandle::getPadFactorySound (int pad, int layer) const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getPadFactorySound (*song, impl->id, pad, layer) : -1;
}

int DeviceHandle::getPadKit() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getPadKit (*song, impl->id) : -1;
}

juce::String DeviceHandle::getShownPadName (int pad, int layer, int kit) const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getShownPadName (*song, impl->id, pad, layer, kit) : juce::String();
}

std::uint64_t DeviceHandle::countSongMoves() const
{
    auto* song = songOf (impl);
    return song != nullptr ? countHistoryMoves (*song) : 0;
}

bool DeviceHandle::hasPadSound (int pad, int layer) const
{
    auto* song = songOf (impl);
    return song != nullptr && phazite::hasPadSound (*song, impl->id, pad, layer);
}

bool DeviceHandle::isPadEmpty (int pad) const
{
    auto* song = songOf (impl);
    return song == nullptr || phazite::isPadEmpty (*song, impl->id, pad);
}

bool DeviceHandle::setPadSound (int pad, const juce::File& file, int layer) const
{
    auto* song = songOf (impl);

    if (song == nullptr || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    // Copied into the project in the background, the pad given it once it is (known bug 123).
    return bringFilesIntoProject (*song, { .files = { file },
                                           .title = words::copies::copying (file.getFileName()),
                                           .problem = words::copies::notOnPad (file.getFileName()),
                                           .apply = [weak = impl->song, id = impl->id, pad, file, layer]
                                           {
                                               auto* s = weak.get();
                                               return s != nullptr && phazite::setPadSound (*s, id, pad, file, layer);
                                           } });
}

void DeviceHandle::clearPadSound (int pad, int layer) const
{
    if (auto* song = songOf (impl))
        phazite::clearPadSound (*song, impl->id, pad, layer);
}

TrackID DeviceHandle::getPadTrack (int pad) const
{
    auto* song = songOf (impl);
    return song != nullptr ? findPadTrack (*song, impl->id, pad) : TrackID();
}

void DeviceHandle::setPadOnOwnTrack (int pad, bool onOwnTrack) const
{
    if (auto* song = songOf (impl))
    {
        if (onOwnTrack)
            givePadItsOwnTrack (*song, impl->id, pad);
        else
            bringPadBack (*song, impl->id, pad);
    }
}

std::optional<int> DeviceHandle::getSwap() const
{
    auto* song = songOf (impl);
    return song != nullptr ? findOpenSwap (*song, impl->id) : std::nullopt;
}

juce::String DeviceHandle::getWavetableName (int osc) const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getWavetableName (*song, impl->id, osc) : juce::String();
}

bool DeviceHandle::hasWavetableFile (int osc) const
{
    auto* song = songOf (impl);
    return song != nullptr && phazite::hasWavetableFile (*song, impl->id, osc);
}

std::shared_ptr<const devices::Wavetable> DeviceHandle::getWavetable (int osc) const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getWavetable (*song, impl->id, osc) : nullptr;
}

void DeviceHandle::setFactoryWavetable (int osc, int index) const
{
    if (auto* song = songOf (impl))
        phazite::setFactoryWavetable (*song, impl->id, osc, index);
}

bool DeviceHandle::setWavetableFile (int osc, const juce::File& file) const
{
    auto* song = songOf (impl);

    if (song == nullptr || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    // Copied into the project in the background, the oscillator given it once it is (known bug 123).
    return bringFilesIntoProject (*song, { .files = { file },
                                           .title = words::copies::copying (file.getFileName()),
                                           .problem = words::copies::notWavetable (file.getFileName()),
                                           .apply = [weak = impl->song, id = impl->id, osc, file]
                                           {
                                               auto* s = weak.get();
                                               return s != nullptr && phazite::setWavetableFile (*s, id, osc, file);
                                           } });
}

juce::String DeviceHandle::getSampleName() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getSampleName (*song, impl->id) : juce::String();
}

bool DeviceHandle::hasSampleFile() const
{
    auto* song = songOf (impl);
    return song != nullptr && phazite::hasSampleFile (*song, impl->id);
}

int DeviceHandle::getFactorySample() const
{
    auto* song = songOf (impl);
    return song != nullptr ? getFactorySampleIndex (*song, impl->id) : -1;
}

bool DeviceHandle::setSampleFile (const juce::File& file, std::optional<devices::Sampler::Mode> leaveInstrumentFor) const
{
    auto* song = songOf (impl);

    if (song == nullptr || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    // Copied into the project, and its root key found, in the background; the sampler given it once they are (known bug 123).
    auto settings = std::make_shared<std::optional<SampleSettings>>();
    return bringFilesIntoProject (*song, { .files = { file },
                                           .title = words::copies::copying (file.getFileName()),
                                           .problem = words::copies::notOnSampler (file.getFileName()),
                                           .prepare = [file, settings] (const auto&) { *settings = readSampleSettings (file); },
                                           .apply =
                                               [weak = impl->song, id = impl->id, file, settings, leaveInstrumentFor]
                                           {
                                               auto* s = weak.get();
                                               return s != nullptr && settings->has_value()
                                                      && phazite::setSampleFile (*s, id, file, **settings, leaveInstrumentFor);
                                           } });
}

void DeviceHandle::setFactorySample (int index) const
{
    if (auto* song = songOf (impl))
        phazite::setFactorySample (*song, impl->id, index);
}

void DeviceHandle::findRootKey() const
{
    if (auto* song = songOf (impl))
        phazite::findRootKey (*song, impl->id);
}

std::shared_ptr<const devices::Sampler::Sound> DeviceHandle::getSampleSound() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getSampleSound (*song, impl->id) : nullptr;
}

devices::Sampler::ManualSlices DeviceHandle::getManualSlices() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getManualSlices (*song, impl->id) : devices::Sampler::ManualSlices();
}

std::vector<float> DeviceHandle::getSlicePositions() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getSlicePositions (*song, impl->id) : std::vector<float>();
}

void DeviceHandle::moveSlice (int slice, float position) const
{
    if (auto* song = songOf (impl))
        phazite::moveSlice (*song, impl->id, slice, position);
}

void DeviceHandle::addSlice (float position) const
{
    if (auto* song = songOf (impl))
        phazite::addSlice (*song, impl->id, position);
}

void DeviceHandle::removeSlice (int slice) const
{
    if (auto* song = songOf (impl))
        phazite::removeSlice (*song, impl->id, slice);
}

void DeviceHandle::writeSliceNotes() const
{
    if (auto* song = songOf (impl))
        phazite::writeSliceNotes (*song, impl->id, nullptr);
}

juce::String DeviceHandle::getImpulseName() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getImpulseName (*song, impl->id) : juce::String();
}

std::shared_ptr<const devices::impulse::Sound> DeviceHandle::getImpulseSound() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getImpulseSound (*song, impl->id) : nullptr;
}

bool DeviceHandle::canTakeImpulseFile (const juce::File& file) const
{
    auto* song = songOf (impl);
    return song != nullptr && isReverb (*song, impl->id) && getFileKind (file) == FileKind::audio;
}

bool DeviceHandle::setImpulseFile (const juce::File& file) const
{
    auto* song = songOf (impl);

    if (song == nullptr || ! file.existsAsFile() || ! canTakeImpulseFile (file))
        return false;

    // Read and copied into the project in the background, the reverb given it once both are done, as the sampler's sound
    // is; what was read, of the copy, is kept as its sound, which the engine then plays without reading it again.
    auto sound = std::make_shared<std::shared_ptr<const devices::impulse::Sound>>();
    return bringFilesIntoProject (*song, { .files = { file },
                                           .title = words::copies::copying (file.getFileName()),
                                           .problem = words::copies::notOnReverb (file.getFileName()),
                                           .prepare = [sound] (const auto& files) { *sound = decodeImpulseSound (files[0]); },
                                           .apply =
                                               [weak = impl->song, id = impl->id, file, sound]
                                           {
                                               auto* s = weak.get();
                                               return s != nullptr && phazite::setImpulseFile (*s, id, file, *sound);
                                           } });
}

juce::String DeviceHandle::getCaptureName() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getCaptureName (*song, impl->id) : juce::String();
}

juce::String DeviceHandle::getCabinetName() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getCabinetName (*song, impl->id) : juce::String();
}

std::shared_ptr<const devices::amp::Capture> DeviceHandle::getCapture() const
{
    auto* song = songOf (impl);
    return song != nullptr ? phazite::getCapture (*song, impl->id) : nullptr;
}

bool DeviceHandle::canTakeAmpFile (const juce::File& file) const
{
    auto* song = songOf (impl);
    const auto kind = getFileKind (file);
    return song != nullptr && isAmp (*song, impl->id) && (kind == FileKind::capture || kind == FileKind::audio);
}

bool DeviceHandle::isCaptureFile (const juce::File& file)
{
    return getFileKind (file) == FileKind::capture;
}

bool DeviceHandle::setAmpFile (const juce::File& file) const
{
    auto* song = songOf (impl);

    if (song == nullptr || ! file.existsAsFile() || ! canTakeAmpFile (file))
        return false;

    // Read and copied into the project in the background, the amp given it once both are done, as the reverb's sound is.
    if (getFileKind (file) == FileKind::capture)
    {
        auto read = std::make_shared<devices::amp::ReadCapture>();
        return bringFilesIntoProject (*song, { .files = { file },
                                               .title = words::copies::copying (file.getFileName()),
                                               .problem = words::copies::captureNotOnAmp (file.getFileName()),
                                               .prepare = [read] (const auto& files) { *read = decodeCapture (files[0]); },
                                               .apply =
                                                   [weak = impl->song, id = impl->id, file, read]
                                               {
                                                   auto* s = weak.get();
                                                   return s != nullptr && setCaptureFile (*s, id, file, read->capture);
                                               } });
    }

    auto sound = std::make_shared<std::shared_ptr<const devices::impulse::Sound>>();
    return bringFilesIntoProject (*song, { .files = { file },
                                           .title = words::copies::copying (file.getFileName()),
                                           .problem = words::copies::cabinetNotOnAmp (file.getFileName()),
                                           .prepare = [sound] (const auto& files) { *sound = decodeImpulseSound (files[0]); },
                                           .apply =
                                               [weak = impl->song, id = impl->id, file, sound]
                                           {
                                               auto* s = weak.get();
                                               return s != nullptr && setCabinetFile (*s, id, file, *sound);
                                           } });
}

void DeviceHandle::removeCapture() const
{
    if (auto* song = songOf (impl))
        phazite::removeCapture (*song, impl->id);
}

void DeviceHandle::removeCabinet() const
{
    if (auto* song = songOf (impl))
        phazite::removeCabinet (*song, impl->id);
}

juce::File DeviceHandle::getInstrumentFile() const
{
    auto* song = songOf (impl);
    return song != nullptr ? findSamplerInstrument (*song, impl->id) : juce::File();
}

juce::String DeviceHandle::getInstrumentPath() const
{
    // The song's own text, shared (a juce::String's copy allocates nothing).
    auto* song = songOf (impl);
    const auto* device = song != nullptr ? findDevice (*song, impl->id) : nullptr;
    return device != nullptr && isSampler (*device) ? getDeviceSound (*device, schema::samplerInstrument) : juce::String();
}

bool DeviceHandle::setInstrument (const juce::File& file) const
{
    auto* song = songOf (impl);
    return song != nullptr && setSamplerInstrument (*song, impl->id, file);
}

bool DeviceHandle::canTakeDroppedFile (const juce::File& file) const
{
    auto* song = songOf (impl);
    const auto kind = getFileKind (file);
    return song != nullptr && isSampler (*song, impl->id) && (kind == FileKind::instrument || kind == FileKind::audio);
}

void DeviceHandle::clearInstrument() const
{
    if (auto* song = songOf (impl))
        clearSamplerInstrument (*song, impl->id);
}
} // namespace phazite
