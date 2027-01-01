// SPDX-License-Identifier: AGPL-3.0-or-later
// One of Phazite's own devices as its editor uses it: its description, a handle to each of its parameters, and what the song
// holds of it beside them (a drum sampler's pads, a synth's tables, a sampler's sound). What it does as the engine plays it
// is asked for by its handle (PlayedDevice.h). It finds its device each time, so it is safe to keep, and to copy, after the
// device is deleted: it then has none. The model hands handles out (internal/DeviceHandle.h, for the app's device windows).
#pragma once

#include "ParameterHandle.h"
#include "devices/amp/Capture.h"
#include "devices/core/DeviceInfo.h"
#include "devices/reverb/ImpulseResponse.h"
#include "devices/sampler/Sampler.h"
#include "devices/wavetable/Wavetable.h"
#include "model/base/IDs.h"
#include "model/mixer/SidechainChoice.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace phazite
{
class DeviceHandle
{
public:
    DeviceHandle() = default; // of nothing

    bool isValid() const;
    const devices::DeviceInfo* getInfo() const; // nullptr without a device

    // The parameter with that ID; its changes are undo steps named "Change" and its name, or undoName.
    ParameterHandle getParameter (std::string_view id, const juce::String& undoName = {}) const;

    // A toggle switched on alone among its kind (a drum pad's solo among the pads', a Multiband band's among the bands'), the
    // others off; or, where it was the one on, every one off: one undo step, named as a change of it is. The toggle is among
    // those named, by their IDs.
    void switchOnAlone (std::string_view id, const std::vector<std::string_view>& among) const;

    // The track its sidechain listens to, or none.
    SidechainChoice getSidechainSource() const;

    // Where the song it is in plays now, for a display that keeps time with it, as a compressor's history does
    // (ui/devices/LevelHistoryView.h): the playhead's beat, in quarter notes from the song's start, and whether the song
    // plays; and there, the tempo in quarter notes a minute, and the start and length of the bar the playhead is in and its
    // time signature's beat (an eighth in 6/8), in quarter notes (model/arrangement/TimelineModel.h). A new song's start, in
    // 4/4 at 120, stopped, once the device is gone.
    struct SongTime
    {
        double beat = 0.0;
        bool playing = false;
        double bpm = 120.0;
        double barStart = 0.0, barLength = 4.0, beatLength = 1.0;
    };

    SongTime getSongTime() const;

    // The drum sampler's pads by their notes, and their layers (model/devices/internal/DrumKit.h): what each plays, whether it
    // plays a file or the pad nothing, and putting a sound file on one, or taking it off, as undo steps. setPadSound() returns
    // false for a file that isn't a sound.
    juce::String getPadName (int pad, int layer = 0) const;
    bool hasPadSound (int pad, int layer = 0) const;
    bool isPadEmpty (int pad) const;
    bool setPadSound (int pad, const juce::File&, int layer = 0) const;
    void clearPadSound (int pad, int layer = 0) const;

    // The factory sound a pad's layer plays (its index in devices/drums/FactoryDrums.h), where it plays one and no file, else
    // -1; the factory kit the pads play most, or -1 (model/devices/internal/DrumKit.h: getPadKit()); and a layer's sound's name
    // as the pads show it where that kit is named already ("Kick", not "808 Kick": getShownPadName()).
    int getPadFactorySound (int pad, int layer = 0) const;
    int getPadKit() const;
    juce::String getShownPadName (int pad, int layer, int kit) const;

    // How many times the song's history has moved by hand (a step begun, an Undo, a Redo: model/commands/internal/Undo.h,
    // countHistoryMoves()); 0 without a song. Not every change moves it: a step that joins one open (a Swap's later tries),
    // a trial put back (a Swap's Escape), a write outside the history (a version switched in place) and recording's steps
    // don't. So a view that reads again only when it moves misses those: it compares what else shows them too (the drum
    // sampler's editor, the sounds its sampler plays).
    std::uint64_t countSongMoves() const;

    // The track that plays a drum sampler's pad on a mixer channel of its own, or none; and giving the pad one, or bringing it
    // back to the sampler's track, deleting its track, each as an undo step.
    TrackID getPadTrack (int pad) const;
    void setPadOnOwnTrack (int pad, bool) const;

    // The swap open on the device (model/devices/SwapModel.h): the pad it tries sounds on, or -1 while it tries the device's
    // presets; none while none is.
    std::optional<int> getSwap() const;

    // The synth's oscillators (model/devices/internal/Wavetables.h): what each plays, by its name and its table, and
    // putting one of the factory tables (devices/wavetable/FactoryWavetables.h) or a sound file on one, as undo steps.
    // setWavetableFile() returns false for a file that isn't a sound.
    juce::String getWavetableName (int osc) const;
    bool hasWavetableFile (int osc) const;
    std::shared_ptr<const devices::Wavetable> getWavetable (int osc) const;
    void setFactoryWavetable (int osc, int index) const;
    bool setWavetableFile (int osc, const juce::File&) const;

    // The sampler's sound (model/devices/internal/SamplerSound.h): what it plays, which factory sound (-1 while a file), and
    // putting a sound file or one of its factory sounds on it, and finding its root key again, as undo steps; where it is
    // sliced, as parts of the sound's length, and its slices moved, added and taken away by hand (counted from 1), each an
    // undo step; and its slices written as notes into a new clip on its track at the play start, as an undo step.
    // setSampleFile() returns false for a file that isn't a sound; with leaveInstrumentFor given, a sampler in Instrument mode
    // plays the sound in that mode instead, in the same step (internal/SamplerSound.h).
    juce::String getSampleName() const;
    bool hasSampleFile() const;
    int getFactorySample() const;
    bool setSampleFile (const juce::File&, std::optional<devices::Sampler::Mode> leaveInstrumentFor = std::nullopt) const;
    void setFactorySample (int index) const;
    void findRootKey() const;
    std::shared_ptr<const devices::Sampler::Sound> getSampleSound() const; // for drawing it; nullptr for another device
    devices::Sampler::ManualSlices getManualSlices() const;
    std::vector<float> getSlicePositions() const;
    void moveSlice (int slice, float position) const;
    void addSlice (float position) const;
    void removeSlice (int slice) const;
    void writeSliceNotes() const;

    // The reverb's Impulse space's sound (model/devices/internal/ReverbSound.h): its file's name (none without one), the
    // sound for drawing it (nullptr for none or another device), and putting a sound file on it, as an undo step that also
    // sets its Mode to Impulse and its Source to Sound. setImpulseFile() returns false for a file that isn't a sound, which
    // canTakeImpulseFile() tells by its name alone, reading nothing (for a drag over its editor). The file is read and copied
    // into the project in the background, the change made once both are done.
    juce::String getImpulseName() const;
    std::shared_ptr<const devices::impulse::Sound> getImpulseSound() const;
    bool canTakeImpulseFile (const juce::File&) const;
    bool setImpulseFile (const juce::File&) const;

    // The amp's capture and its cabinet (model/devices/internal/AmpSound.h): their files' names (none without one), the capture
    // for what the editor says of it (nullptr for none, one that can't be read, or another device), and putting a file on it or
    // taking it off, each an undo step. canTakeAmpFile() tells by a file's name alone, reading nothing, whether the amp takes it:
    // a capture (".nam") or a sound file, its cabinet's; setAmpFile() puts it where it goes, false for one it can't take, read
    // and copied into the project in the background, the change made once both are done.
    juce::String getCaptureName() const;
    juce::String getCabinetName() const;
    std::shared_ptr<const devices::amp::Capture> getCapture() const;
    bool canTakeAmpFile (const juce::File&) const;
    static bool isCaptureFile (const juce::File&); // by its name: which of the two a file it takes is
    bool setAmpFile (const juce::File&) const;
    void removeCapture() const;
    void removeCabinet() const;

    // The sampler's instrument (model/devices/SamplerInstrumentModel.h): the one it names, whose load is asked of what plays
    // it (player/devices/InstrumentLoads.h); putting one on it (which plays it in Instrument mode) or taking it off, each an
    // undo step.
    // setInstrument() returns false for a file that isn't an instrument's, or another device. getInstrumentFile(): the file
    // the sampler names, none for none (or another device, or one gone), without asking how far its load is.
    // getInstrumentPath(): the path it names as the song keeps it, none for none, read without making anything (no file, no
    // allocation): what the editor compares at each tick, asking for the rest only once it, or a load, moved.
    // canTakeDroppedFile(): whether a file dropped on its editor goes on it, by its name alone, reading nothing (for a drag over
    // the editor): an instrument (setInstrument()) or a sound file (its sound, setSampleFile()); not a MIDI file, a preset or
    // anything else, nor any file for another device.
    juce::File getInstrumentFile() const;
    juce::String getInstrumentPath() const;
    bool setInstrument (const juce::File&) const;
    bool canTakeDroppedFile (const juce::File&) const;
    void clearInstrument() const;

    struct Impl; // the device (internal/DeviceHandle.h makes handles, and says what one is of)
    explicit DeviceHandle (std::shared_ptr<const Impl>);
    const std::shared_ptr<const Impl>& getImpl() const noexcept { return impl; } // nullptr for a handle of nothing

private:
    std::shared_ptr<const Impl> impl;
};
} // namespace phazite
