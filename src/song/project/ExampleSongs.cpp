// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ExampleSongs.h"
#include "devices/age/Age.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/drums/DrumSynthesis.h"
#include "devices/drums/FactoryDrums.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "internal/ExampleSongs.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/Outlines.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/TimelineModel.h"
#include "song/arrangement/internal/Outlines.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/automation/AutomationModel.h"
#include "song/base/TrackColours.h"
#include "song/chords/ChordModel.h"
#include "song/mixer/ContainerModel.h"
#include "song/mixer/MixerModel.h"
#include "song/modulation/ModulationModel.h"
#include "song/notes/NotesModel.h"
#include "song/presets/PresetModel.h"
#include "song/project/ProjectContents.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/TransportModel.h"
#include "song/transport/internal/Tempo.h"

#include <PhaziteData.h>
#include <PhaziteText/song-examples.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace phazite
{
namespace words = ::phazite::text::song::examples;
using colours = TrackColourKey;

namespace
{
    BeatPosition at (double beat)
    {
        return BeatPosition::fromBeats (beat);
    }

    // Bars of 4/4 from the song's start, in beats: bar 0 is the first.
    double bar (double bars)
    {
        return bars * 4.0;
    }

    // General MIDI's drums, which are the drum sampler's pads.
    constexpr int kick = 36, rim = 37, snare = 38, clap = 39, openHat = 46;

    //==============================================================================
    // Sounds the songs play as samples, made as they are made, the same every time.
    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio, double sampleRate)
    {
        auto output = std::make_unique<juce::FileOutputStream> (file);

        if (! output->openedOk())
            return false;

        std::unique_ptr<juce::OutputStream> stream = std::move (output);
        const auto options =
            juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (audio.getNumChannels()).withBitsPerSample (24);

        if (auto writer = juce::WavAudioFormat().createWriterFor (stream, options))
            return writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());

        return false;
    }

    // One of the drum sampler's factory sounds (devices/drums/FactoryDrums.h), in stereo.
    devices::DrumSampler::Sound getStereoFactoryDrum (std::string_view name)
    {
        auto sound = *devices::getFactoryDrum (devices::findFactoryDrum (name));

        if (sound.audio.getNumChannels() == 1)
            sound.audio = devices::drums::makeStereo (sound.audio, sound.audio);

        return sound;
    }

    // A record's crackle and hiss, quiet, for bars at a tempo: clicks about eight a second, the louder ones rarer.
    devices::DrumSampler::Sound makeVinylCrackle (double bpm, int bars)
    {
        constexpr double sampleRate = 48000.0;
        const auto seconds = 60.0 / bpm * 4.0 * bars;
        const auto frames = (int) std::lround (seconds * sampleRate);
        devices::DrumSampler::Sound crackle { juce::AudioBuffer<float> (2, frames), sampleRate };
        juce::Random random (82);

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* out = crackle.audio.getWritePointer (channel);
            auto hiss = 0.0f;

            for (int i = 0; i < frames; ++i)
            {
                hiss += 0.15f * (devices::drums::noise (random) - hiss); // a gentle low-pass
                out[i] = hiss * 0.02f;
            }

            for (int click = 0; click < (int) (seconds * 8.0); ++click)
            {
                const auto start = random.nextInt (frames);
                const auto level = 0.05f + 0.25f * std::pow (random.nextFloat(), 3.0f);
                const auto length = (int) (sampleRate * (0.0005 + 0.0015 * random.nextDouble()));

                for (int k = 0; k < length && start + k < frames; ++k)
                    out[start + k] += level * devices::drums::noise (random) * std::exp (-5.0f * (float) k / (float) length);
            }
        }

        return crackle;
    }

    // Rain on a window, quiet, for bars at a tempo: a band of noise (no rumble under it, no hiss over it) and drops, each a
    // short high ring that dies away, about a dozen a second, the louder ones rarer.
    devices::DrumSampler::Sound makeRain (double bpm, int bars)
    {
        constexpr double sampleRate = 48000.0;
        const auto seconds = 60.0 / bpm * 4.0 * bars;
        const auto frames = (int) std::lround (seconds * sampleRate);
        devices::DrumSampler::Sound rain { juce::AudioBuffer<float> (2, frames), sampleRate };
        juce::Random random (217);

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* out = rain.audio.getWritePointer (channel);
            auto low = 0.0f, lower = 0.0f;

            for (int i = 0; i < frames; ++i)
            {
                low += 0.5f * (devices::drums::noise (random) - low); // under about 4 kHz
                lower += 0.05f * (low - lower);                       // under about 400 Hz, taken away
                out[i] = (low - lower) * 0.05f;
            }

            for (int drop = 0; drop < (int) (seconds * 12.0); ++drop)
            {
                const auto start = random.nextInt (frames);
                const auto level = 0.01f + 0.04f * std::pow (random.nextFloat(), 4.0f);
                const auto frequency = 2000.0 + 3000.0 * random.nextDouble();
                const auto length = (int) (sampleRate * 0.012);

                for (int k = 0; k < length && start + k < frames; ++k)
                    out[start + k] += level * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * k / sampleRate)
                                      * std::exp (-6.0f * (float) k / (float) length);
            }
        }

        return rain;
    }

    //==============================================================================
    // A song's notes, which ship as a MIDI file (resources/songs/*.mid, among Phazite's data), each of its parts by its
    // track's name: its notes in the file's ticks, so that two clips' notes compare exactly.
    struct SongNotes
    {
        struct Note
        {
            int start = 0, length = 0; // in ticks
            int pitch = 0, velocity = 0;

            bool operator== (const Note&) const = default;
        };

        int ticksPerBeat = 1;
        std::map<juce::String, std::vector<Note>> parts; // each in time order

        double toBeats (int ticks) const { return ticks / (double) ticksPerBeat; }

        const std::vector<Note>& getPart (const juce::String& name) const
        {
            static const std::vector<Note> none;
            const auto found = parts.find (name);
            return found != parts.end() ? found->second : none;
        }
    };

    // A song's notes from its MIDI file among Phazite's data by the data's name ("Exodus_mid" for resources/songs/Exodus.mid);
    // none if it isn't there.
    SongNotes readSongNotes (const char* resourceName)
    {
        SongNotes song;
        int size = 0;
        const auto* data = PhaziteData::getNamedResource (resourceName, size);
        juce::MidiFile file;

        if (data == nullptr)
            return song;

        if (juce::MemoryInputStream stream (data, (size_t) size, false); ! file.readFrom (stream) || file.getTimeFormat() <= 0)
            return song;

        song.ticksPerBeat = file.getTimeFormat();

        for (int index = 0; index < file.getNumTracks(); ++index)
        {
            juce::MidiMessageSequence sequence (*file.getTrack (index));
            sequence.updateMatchedPairs();
            juce::String name;
            std::vector<SongNotes::Note> notes;

            for (const auto* event : sequence)
            {
                const auto& message = event->message;

                if (message.isTrackNameEvent() && name.isEmpty())
                    name = message.getTextFromTextMetaEvent();
                else if (message.isNoteOn() && event->noteOffObject != nullptr)
                {
                    const auto start = juce::roundToInt (message.getTimeStamp());
                    notes.push_back ({ start, juce::roundToInt (event->noteOffObject->message.getTimeStamp()) - start,
                                       message.getNoteNumber(), message.getVelocity() });
                }
            }

            if (name.isNotEmpty())
                song.parts[name] = std::move (notes);
        }

        return song;
    }

    //==============================================================================
    // Makes a song through the model's functions by ID, as the UI makes one, and keeps going past what isn't there (a preset
    // missing from an install), so that a song always opens.
    class Builder
    {
    public:
        Builder (ProjectContext& c, juce::File factoryPresets)
            : context (c),
              presets (std::move (factoryPresets))
        {
            sounds.createDirectory();
        }

        ~Builder() { sounds.deleteRecursively(); }

        ProjectContext& context;

        void setTempo (double bpm)
        {
            if (auto tempo = getTempoHandle (context); tempo.isValid())
                tempo.setValue (bpm);
        }

        // Tempos along the song, each from its beat, the first at its start.
        void setTempoChanges (const std::vector<TempoChange>& tempos)
        {
            if (auto* song = findSong (context))
                takeTempoChanges (*song, tempos, BeatPosition());
        }

        TrackID addTrack (const juce::String& name, TrackColourKey colour)
        {
            const auto track = addTrackAtEnd (context, false);
            nameTrack (track, name, colour);
            return track;
        }

        // A bus: a folder whose tracks, these moved into it in their order, mix through its own effects and fader.
        TrackID addBus (const juce::String& name, TrackColourKey colour, const std::vector<TrackID>& tracks)
        {
            const auto bus = addTrackAtEnd (context, true);
            nameTrack (bus, name, colour);

            for (const auto track : tracks)
                setOutput (context, track, bus);

            setMixedAsBus (context, bus, true);
            return bus;
        }

        // A device's type (devices' typeID), and a preset that comes with Phazite by its path in their folder ("Synth/Pluck/
        // House Stab"); a device stays as it is when its preset isn't there.
        DeviceID setInstrument (TrackID track, const char* typeID, const char* preset = nullptr)
        {
            if (const auto type = findType (typeID))
                chooseInstrument (context, track, *type);

            const auto instrument = getInstrument (context, track);

            if (! instrument.has_value())
                return {};

            loadPreset (instrument->id, preset);
            return instrument->id;
        }

        // An effect after a track's effects, or the master's for an empty ID (whose loudness meter stays last).
        DeviceID addEffect (TrackID track, const char* typeID, const char* preset = nullptr)
        {
            const auto before = getEffects (context, track);

            if (const auto type = findType (typeID))
                phazite::addEffect (context, track, *type);

            for (const auto& effect : getEffects (context, track))
            {
                if (std::none_of (before.begin(), before.end(), [&effect] (const DeviceSlot& old) { return old.id == effect.id; }))
                {
                    loadPreset (effect.id, preset);
                    return effect.id;
                }
            }

            return {};
        }

        // Phazite's own presets name no sound files (only sounds Phazite makes), so this copies nothing and loads at once
        // (Presets.cpp: findFilesToBring()).
        void loadPreset (DeviceID device, const char* preset)
        {
            if (const auto file = presets.getChildFile (juce::String (preset) + presetExtension); preset != nullptr && file.existsAsFile())
                loadPresetInto (context, device, file);
        }

        void set (DeviceID device, const char* parameterID, float value)
        {
            if (auto parameter = getParameter (context, { device, parameterID }); parameter.exists())
                parameter.setValue (value);
        }

        void set (DeviceID device, std::initializer_list<std::pair<const char*, float>> values)
        {
            for (const auto& [parameterID, value] : values)
                set (device, parameterID, value);
        }

        void setVolume (TrackID track, float decibels)
        {
            if (auto volume = getVolume (context, track); volume.exists())
                volume.setValue (decibelsToFaderPosition (decibels));
        }

        void setPan (TrackID track, float position)
        {
            if (auto pan = getPan (context, track); pan.exists())
                pan.setValue (position);
        }

        // A track's send to another, made where it has none, at a level.
        void send (TrackID from, TrackID to, float decibels)
        {
            addSendTo (context, from, to);

            for (const auto& each : getSends (context, from))
                if (each.to == to)
                    getSendLevel (context, each.id).setValue (decibelsToFaderPosition (decibels));
        }

        // A track named after its effect, which plays only the effect, and a send to it from a track.
        TrackID addEffectTrack (TrackID sender, const char* typeID, const char* preset, float sendDecibels)
        {
            const auto type = findType (typeID);

            if (! type.has_value())
                return {};

            const auto added = addSendToNewTrackWith (context, sender, *type);

            if (const auto effects = getEffects (context, added); ! effects.empty())
            {
                loadPreset (effects.front().id, preset);
                set (effects.front().id, "mix", 1.0f);
            }

            send (sender, added, sendDecibels);
            return added;
        }

        DeviceID getFirstEffect (TrackID track) const
        {
            const auto effects = getEffects (context, track);
            return effects.empty() ? DeviceID() : effects.front().id;
        }

        // A compressor at the end of a track's effects that turns it down as another plays, on a preset.
        DeviceID duck (TrackID ducked, TrackID under, const char* preset)
        {
            const auto compressor = duckUnder (context, ducked, under);
            loadPreset (compressor, preset);
            return compressor;
        }

        //==============================================================================
        // A MIDI clip in song beats, and its notes, at song beats.
        ClipID addClip (TrackID track, double start, double length)
        {
            const auto clip = addMidiClipAt (context, track, at (start));

            if (clip.isValid())
                trimClipEnd (context, clip, at (start + length));

            return clip;
        }

        void note (ClipID clip, int pitch, double start, double length, int velocity)
        {
            addNote (context, clip, pitch, at (start), BeatDuration::fromBeats (length), velocity);
        }

        // A part of a song's notes (SongNotes) on a track, in clips of so many bars: a clip ends where a bar
        // ends with no note held over it and holds only the bars with notes, and one that plays what an earlier one plays is
        // an alias of it (repeat()), as a pattern is played again. The notes come in any order.
        void addNotes (TrackID track, const SongNotes& song, std::vector<SongNotes::Note> notes, int barsPerClip)
        {
            // In time order, so that a clip starts with the bar of its earliest note, whichever was given first.
            std::stable_sort (notes.begin(), notes.end(), [] (const SongNotes::Note& a, const SongNotes::Note& b)
                              { return std::tie (a.start, a.pitch) < std::tie (b.start, b.pitch); });

            const auto ticksPerBar = song.ticksPerBeat * 4;
            auto end = 0;

            for (const auto& each : notes)
                end = std::max (end, each.start + each.length);

            std::vector<int> ends;

            for (auto at = ticksPerBar * barsPerClip; at < end; at += ticksPerBar * barsPerClip)
                if (std::none_of (notes.begin(), notes.end(),
                                  [at] (const SongNotes::Note& held) { return held.start < at && held.start + held.length > at; }))
                    ends.push_back (at);

            ends.push_back (end);

            struct Made
            {
                int length;
                std::vector<SongNotes::Note> notes; // from the clip's start
                ClipID clip;
            };

            std::vector<Made> made;
            auto from = 0;

            for (const auto to : ends)
            {
                std::vector<SongNotes::Note> inside;

                for (const auto& each : notes)
                    if (each.start >= from && each.start < to)
                        inside.push_back (each);

                from = to;

                if (inside.empty())
                    continue;

                const auto first = inside.front().start / ticksPerBar * ticksPerBar;
                auto last = 0;

                for (auto& each : inside)
                {
                    last = std::max (last, each.start + each.length);
                    each.start -= first;
                }

                const auto length = (last + ticksPerBar - 1) / ticksPerBar * ticksPerBar - first;
                const auto same = std::find_if (made.begin(), made.end(), [length, &inside] (const Made& earlier)
                                                { return earlier.length == length && earlier.notes == inside; });

                if (same != made.end())
                {
                    repeat (same->clip, { song.toBeats (first) });
                    continue;
                }

                const auto clip = addClip (track, song.toBeats (first), song.toBeats (length));

                for (const auto& each : inside)
                    note (clip, each.pitch, song.toBeats (first + each.start), song.toBeats (each.length), each.velocity);

                made.push_back ({ length, std::move (inside), clip });
            }
        }

        // Aliases of a clip, which play what it plays, starting at these song beats on its track.
        void repeat (ClipID clip, const std::vector<double>& starts)
        {
            const auto info = getClip (context, clip);

            if (! info.has_value())
                return;

            for (const auto start : starts)
                if (const auto copies = copyClips (context, { clip }, true); ! copies.empty())
                    moveClip (context, copies.front(), at (start), info->track);
        }

        // A sound made here, as a sample in the project's Audio folder (Import.h copies it there), on a track at a beat.
        ClipID addSample (TrackID track, const juce::String& name, const devices::DrumSampler::Sound& sound, double start)
        {
            const auto file = sounds.getChildFile (name + ".wav");

            if (! writeWav (file, sound.audio, sound.sampleRate))
                return {};

            const auto added = importFiles (context, juce::StringArray (file.getFullPathName()), track, at (start));
            return added.empty() ? ClipID() : added.front();
        }

        // Automation written in the parameter's own units (hertz, a fader's position), each value put where its control would be
        // (AutomationValues.h: toControlPosition()), so that a straight line is an even turn of the knob.
        struct ValuePoint
        {
            BeatPosition beat;
            float value;
            float curve = 0.0f; // of the line to the next point
        };

        void automate (const ParameterRef& parameter, std::initializer_list<ValuePoint> points)
        {
            const auto range = getParameter (context, parameter).getRange();

            for (const auto& point : points)
                addAutomationPoint (context, parameter, { point.beat, toControlPosition (range, point.value), point.curve });
        }

        ModulatorID addLfo (TrackID track, float rateHertz)
        {
            const auto lfo = addModulator (context, track, ModulatorType::lfo);

            if (auto rate = getModulatorParameter (context, lfo, "rate"); rate.exists())
                rate.setValue (rateHertz);

            return lfo;
        }

        //==============================================================================
        // The chord lane in a key: the numerals ("ii", "V"), a bar each or two in one ("ii V"), from a bar on, over and over
        // until another bar.
        void layChords (const Key& key, const std::vector<const char*>& numerals, int fromBar, int toBar)
        {
            if (fromBar == 0)
                setLaneKey (context, BeatPosition(), key);

            for (int each = fromBar; each < toBar; ++each)
            {
                const auto chords = juce::StringArray::fromTokens (numerals[(size_t) (each - fromBar) % numerals.size()], " ", {});

                for (int i = 0; i < chords.size(); ++i)
                    if (const auto numeral = parseNumeral (chords[i]))
                        addLaneChord (context,
                                      { at (bar (each + i / (double) chords.size())), at (bar (each + (i + 1) / (double) chords.size())) },
                                      *numeral);
            }
        }

        // The song's sections, from its start.
        void layOutSections (std::vector<Outline::Section> sections)
        {
            Outline outline;
            outline.id = "example";
            outline.name = "Example"; // not user text: an outline applied here, never listed
            outline.sections = std::move (sections);

            if (auto* song = findSong (context))
                applyOutline (*song, outline);
        }

    private:
        const juce::File presets;
        const juce::File sounds = juce::File::createTempFile ("phazite-example");

        std::optional<DeviceType> findType (const char* typeID) const
        {
            for (const auto& type : getDeviceTypes (context))
                if (type.identity.identifier == juce::String (typeID))
                    return type;

            return {};
        }

        void nameTrack (TrackID track, const juce::String& trackName, TrackColourKey colour)
        {
            renameTrack (context, track, trackName);
            setTrackColours (context, { track }, colour);
        }
    };

    //==============================================================================
    // Exodus, a synthwave song by XCALIBUR (https://soundcloud.com/xc4libur/exodus), which its author shared with its LMMS
    // project under CC BY 4.0 (resources/licenses/notices.json): its notes (resources/songs/Exodus.mid, written from the
    // project by tools/lmms-to-midi.ps1), played on Phazite's instruments as its recording plays them: in F major, 112 bars,
    // with its tempo (the tempo lane): a tape speeding up from 50 BPM over the intro, 114 BPM through the first two themes,
    // spinning up to 260 BPM over each breakdown before it drops to 50 and speeds up again over the build-up, and 111 BPM in
    // the last theme.
    //
    // Its parts are the original's, each on the preset made after its sound, as it comes (docs/presets.md): five drums,
    // each on a track of its own with its own hits, in a folder; a bass in two parts, sixteenth notes rolling over a sub
    // that sinks from bright to dark through each held chord; and an arpeggio of seventh chords in sixteenths in four
    // layers, a square, a wide saw beside it, a stack of saws an octave under them and a sparkle two octaves over them. Its
    // mix is the original's too: two buses, the bass's with a dark plate and the arpeggio's through a warped record, each
    // ducked deep under the kick (the pump), its compressor listening to the Kick track; every layer's own plate before its
    // bus, so that the tails pump with it; and the master's warm, dark EQ, its high-pass and low-pass in automation lanes,
    // each sweep a few points with bent lines between them (the intro opens from a narrow band, the breakdowns and the
    // build-ups thin and sweep into the themes, the low-pass closes over the outro) and its limiter. The chord lane follows
    // the sub. Its credit is in the project's notes, so that it stays with what is made from it.
    void makeExodus (Builder& song)
    {
        namespace exodus = words::exodus;
        const Key key { 5, Scale::major };
        const auto notes = readSongNotes ("Exodus_mid"); // not user text: a resource's name
        const auto ticksPerBeat = notes.ticksPerBeat, ticksPerBar = 4 * ticksPerBeat, sixteenth = ticksPerBeat / 4;

        // Its recording differs from the project XCALIBUR shared, and is what the song follows (measured against the
        // project as LMMS renders it): it leaves the project's bars 24 to 32 out, plays every pitched part a fourth higher
        // (the drums and every effect stay where they are), holds 114 BPM through its first two themes, and has the drums
        // and the pump in its first intro. Bars here are the recording's: the project's from 32 on come 8 earlier.
        constexpr int cutFrom = 24, cutTo = 32;
        constexpr int up = 5; // the recording's fourth

        // The mix: each track's fader, in decibels, set so that the song's parts sit as the original's do (each of its
        // parts as LMMS renders it alone, and its recording).
        constexpr float kickLevel = 0.1f, snareLevel = -0.2f, clapLevel = -3.7f, percLevel = -2.8f, openHatLevel = 2.3f;
        constexpr float rollingBassLevel = -12.7f, subLevel = 0.6f, sparkleLevel = -11.0f, bassBusLevel = 0.8f;
        constexpr float squareLevel = -2.3f, wideSawLevel = 2.8f, supersawLevel = -17.0f, arpBusLevel = 0.8f;
        constexpr float masterLevel = 0.0f;

        const auto part = [&notes, ticksPerBar] (const juce::String& name, int transpose)
        {
            std::vector<SongNotes::Note> kept;

            for (auto note : notes.getPart (name))
            {
                if (note.start >= cutFrom * ticksPerBar && note.start < cutTo * ticksPerBar)
                    continue;

                if (note.start >= cutTo * ticksPerBar)
                    note.start -= (cutTo - cutFrom) * ticksPerBar;

                note.pitch += transpose;
                kept.push_back (note);
            }

            return kept;
        };

        // The recording's tempo, straight from point to point as LMMS's automation ramps it: up from 50 BPM to 98 by bar 4
        // and to 114 by bar 8, which the first two themes hold; each breakdown from 111 up to 260 BPM three sixty-fourths
        // of a bar before its end, where it drops to 51; and each build-up from 50 back up to 98 and to its theme's tempo,
        // 114 and then 111. Every kick then falls within 15 ms of the recording's.
        std::vector<TempoChange> tempos { { at (bar (0)), 50.0, tempoRamp }, { at (bar (4)), 98.0, tempoRamp }, { at (bar (8)), 114.0 } };

        for (const auto& [breakdown, theme] : { std::pair (32.0, 114.0), std::pair (72.0, 111.0) })
            for (const auto& [after, bpm, curve] : { std::tuple (0.0, 111.0, tempoRamp), std::tuple (7.0 + 141.0 / 192.0, 260.0, tempoRamp),
                                                     std::tuple (7.75, 51.0, tempoJump), std::tuple (8.0, 50.0, tempoRamp),
                                                     std::tuple (12.0, 98.0, tempoRamp), std::tuple (16.0, theme, tempoJump) })
                tempos.push_back ({ at (bar (breakdown + after)), bpm, curve });

        song.setTempoChanges (tempos);

        song.layOutSections (
            { { .name = exodus::sections::intro::name, .role = "intro", .tip = exodus::sections::intro::tip, .bars = 8, .energy = 0.3f },
              { .name = exodus::sections::theme::name, .role = "drop", .tip = exodus::sections::theme::tip, .bars = 24, .energy = 0.85f },
              { .name = exodus::sections::breakdown::name,
                .role = "breakdown",
                .tip = exodus::sections::breakdown::tip,
                .bars = 8,
                .energy = 0.4f },
              { .name = exodus::sections::buildUp::name,
                .role = "buildUp",
                .tip = exodus::sections::buildUp::tip,
                .bars = 8,
                .energy = 0.6f },
              { .name = exodus::sections::theme2::name, .role = "drop", .tip = exodus::sections::theme2::tip, .bars = 24, .energy = 0.9f },
              { .name = exodus::sections::breakdown2::name,
                .role = "breakdown",
                .tip = exodus::sections::breakdown2::tip,
                .bars = 8,
                .energy = 0.4f },
              { .name = exodus::sections::buildUp2::name,
                .role = "buildUp",
                .tip = exodus::sections::buildUp2::tip,
                .bars = 8,
                .energy = 0.6f },
              { .name = exodus::sections::theme3::name, .role = "drop", .tip = exodus::sections::theme3::tip, .bars = 16, .energy = 1.0f },
              { .name = exodus::sections::outro::name, .role = "outro", .tip = exodus::sections::outro::tip, .bars = 8, .energy = 0.5f } });

        setProjectNotes (song.context, juce::String (exodus::notes::credit) + "\n" + juce::String (exodus::notes::licence) + "\n"
                                           + juce::String (exodus::notes::howPlayed));

        // Every track plays one of Phazite's presets as it comes, and the song mixes them: their levels, their buses, the
        // pump and the master's chain.
        //
        // The drums: a kick on every beat and a snare on two and four, a fill of struck percs and claps with an open hat
        // closing every eighth bar, on the Dark Synthwave Kit; in the intro too, as the recording has them. Each drum is a
        // track of its own with its own hits, as the original has its five samples: the kit as it comes on each, playing
        // that drum alone (the perc is the kit's pad 37, where General MIDI has its rim shot), and its fader balancing it
        // as the original does. They are in a folder, Drums, which mixes them as they are.
        auto drumNotes = part ("Drums", 0); // not user text: the MIDI file's part
        const auto hit = [&drumNotes, sixteenth] (int tick, int pitch)
        { drumNotes.push_back ({ .start = tick, .length = sixteenth, .pitch = pitch, .velocity = 100 }); };

        for (int introBar = 0; introBar < 8; ++introBar)
        {
            const auto fill = introBar == 7; // the file has the fill's last beat: its snare, percs and claps

            for (int each = 0; each < (fill ? 3 : 4); ++each)
                hit (introBar * ticksPerBar + each * ticksPerBeat, kick);

            hit (introBar * ticksPerBar + ticksPerBeat, snare);

            if (fill)
                hit (introBar * ticksPerBar + 10 * sixteenth, openHat);
            else
                hit (introBar * ticksPerBar + 3 * ticksPerBeat, snare);
        }

        const auto addDrum = [&song, &notes, &drumNotes] (const juce::String& name, int pad, float decibels)
        {
            const auto track = song.addTrack (name, colours::vermilion);
            // not user text: a preset's path
            song.setInstrument (track, devices::DrumSampler::typeID, "Drum Sampler/Kits/Dark Synthwave Kit");
            std::vector<SongNotes::Note> hits;

            for (const auto& each : drumNotes)
                if (each.pitch == pad)
                    hits.push_back (each);

            song.addNotes (track, notes, hits, 8);
            song.setVolume (track, decibels);
            return track;
        };

        const auto kickTrack = addDrum (exodus::tracks::kick, kick, kickLevel);
        song.addBus (exodus::tracks::drums, colours::vermilion,
                     { kickTrack, addDrum (exodus::tracks::snare, snare, snareLevel), addDrum (exodus::tracks::clap, clap, clapLevel),
                       addDrum (exodus::tracks::openHat, openHat, openHatLevel), addDrum (exodus::tracks::perc, rim, percLevel) });

        // The bass, in two parts. The rolling bass: sixteenth notes on each chord's root (its sound's carrier rings an
        // octave and a fifth over the note played, where the file has its notes), each dying before the next, with its low
        // end lifted. The sub under it: one note held through each chord, bright as it starts and sinking as its filter
        // closes, through a slow, wide chorus and a lift of its deepest octave.
        const auto rollingBass = song.addTrack (exodus::tracks::rollingBass, colours::blue);
        // not user text: a preset's path
        song.setInstrument (rollingBass, devices::FmSynth::typeID, "FM/Bass/Darksynth Bass");
        // not user text: a preset's path
        song.addEffect (rollingBass, devices::Equalizer::typeID, "EQ/Mixing/Low-End Lift");
        song.addNotes (rollingBass, notes, part ("Bass", up - 19), 4); // not user text: the MIDI file's part
        song.setVolume (rollingBass, rollingBassLevel);

        const auto sub = song.addTrack (exodus::tracks::sub, colours::blue);
        // not user text: a preset's path
        song.setInstrument (sub, devices::Synth::typeID, "Synth/Bass/Slow Sweep Bass");
        song.addEffect (sub, devices::Motion::typeID, "Motion/Ensemble/Deep Swirl"); // not user text: a preset's path
        song.addEffect (sub, devices::Equalizer::typeID, "EQ/Mixing/Deep Sub Lift"); // not user text: a preset's path
        song.addNotes (sub, notes, part ("Sub", up), 4);                             // not user text: the MIDI file's part
        song.setVolume (sub, subLevel);

        // The arpeggio's top layer, two octaves over the others: a glassy pluck through an amplifier's scooped tone and a
        // bright plate, an LFO panning it slowly. It plays with the bass, so it pumps as deep as the bass does and stays
        // steady over the layers that warble.
        const auto sparkle = song.addTrack (exodus::tracks::sparkle, colours::skyBlue);
        // not user text: a preset's path
        song.setInstrument (sparkle, devices::FmSynth::typeID, "FM/Pluck/Sparkle Pluck");
        // not user text: a preset's path
        song.addEffect (sparkle, devices::Equalizer::typeID, "EQ/Creative/Amp Mid Scoop");
        song.addEffect (sparkle, devices::Reverb::typeID, "Reverb/Plates/Airy Plate"); // not user text: a preset's path
        song.addNotes (sparkle, notes, part ("Arp", up + 24), 4);                      // not user text: the MIDI file's part
        song.setVolume (sparkle, sparkleLevel);

        {
            const auto lfo = song.addLfo (sparkle, 0.2f);

            for (const auto& [id, value] : { std::pair ("bipolar", 1.0f), std::pair ("phase", 0.75f) }) // from the left
                if (auto parameter = getModulatorParameter (song.context, lfo, id); parameter.exists())
                    parameter.setValue (value);

            modulate (song.context, lfo, getPan (song.context, sparkle).getRef(), 0.07f);
        }

        // The bass's bus: a dark plate over all three, then the pump, its compressor listening to the kick, so that the
        // plate's tail pumps too.
        const auto bassBus = song.addBus (exodus::tracks::bassAndSparkle, colours::blue, { rollingBass, sub, sparkle });
        song.addEffect (bassBus, devices::Reverb::typeID, "Reverb/Plates/Dark Plate"); // not user text: a preset's path

        if (const auto ducker = duckUnder (song.context, bassBus, kickTrack); ducker.isValid())
            song.loadPreset (ducker, "Compressor/Sidechain/Sidechain Full Pump"); // not user text: a preset's path

        song.setVolume (bassBus, bassBusLevel);

        // The arpeggio's three other layers, the same line on each: a bare square pluck into a long, dark plate, which
        // fills the gaps between its notes; a wide saw beside it, each of its harmonics a band of its own, which gives the
        // arpeggio its width; and an octave under them a stack of drifting saws, squeezed, excited and squeezed again.
        const auto square = song.addTrack (exodus::tracks::square, colours::bluishGreen);
        // not user text: a preset's path
        song.setInstrument (square, devices::Synth::typeID, "Synth/Pluck/Square Pluck");
        // not user text: a preset's path
        song.addEffect (square, devices::Reverb::typeID, "Reverb/Plates/Long Dark Plate");
        song.addNotes (square, notes, part ("Arp", up), 4); // not user text: the MIDI file's part
        song.setVolume (square, squareLevel);

        const auto wideSaw = song.addTrack (exodus::tracks::wideSaw, colours::bluishGreen);
        // not user text: a preset's path
        song.setInstrument (wideSaw, devices::Sampler::typeID, "Sampler/Pluck/Wide Saw Pluck");
        song.addEffect (wideSaw, devices::Reverb::typeID, "Reverb/Plates/Dark Plate"); // not user text: a preset's path
        song.addNotes (wideSaw, notes, part ("Arp", up), 4);                           // not user text: the MIDI file's part
        song.setVolume (wideSaw, wideSawLevel);

        const auto supersaw = song.addTrack (exodus::tracks::supersaw, colours::bluishGreen);
        // not user text: a preset's path
        song.setInstrument (supersaw, devices::Synth::typeID, "Synth/Pluck/Octave Supersaw Pluck");
        // not user text: a preset's path
        song.addEffect (supersaw, devices::Limiter::typeID, "Limiter/Mixing/Dense Squeeze");
        // not user text: a preset's path
        song.addEffect (supersaw, devices::Saturator::typeID, "Saturator/Exciter/Saturated Highs");
        // not user text: a preset's path
        song.addEffect (supersaw, devices::Limiter::typeID, "Limiter/Mixing/Drum Bus Shaver");
        // not user text: a preset's path
        song.addEffect (supersaw, devices::Reverb::typeID, "Reverb/Plates/Dark Plate");
        song.addNotes (supersaw, notes, part ("Arp", up - 12), 4); // not user text: the MIDI file's part
        song.setVolume (supersaw, supersawLevel);

        // The arpeggio's bus: the pump, a little less deep than the bass's, then a warped record over the layers and their
        // plates: its quick, shallow wow, its dark top, its narrower sides and its hiss.
        const auto arpBus = song.addBus (exodus::tracks::arp, colours::bluishGreen, { square, wideSaw, supersaw });

        if (const auto ducker = duckUnder (song.context, arpBus, kickTrack); ducker.isValid())
        {
            song.loadPreset (ducker, "Compressor/Sidechain/Sidechain Full Pump"); // not user text: a preset's path
            song.set (ducker, { { "depth", 28.1f }, { "hold", 46.0f }, { "release", 180.0f } });
        }

        song.addEffect (arpBus, devices::Age::typeID, "Age/Records/Warped Record"); // not user text: a preset's path
        song.setVolume (arpBus, arpBusLevel);

        // The chord lane: each of the sub's notes is its chord's root, in F major.
        setLaneKey (song.context, BeatPosition(), key);
        // not user text: the numerals the chord lane reads
        constexpr std::array<const char*, 12> numerals { "I", "", "ii", "", "iii", "IV", "", "V", "", "vi", "bVII", "" };

        for (const auto& root : part ("Sub", up)) // not user text: the MIDI file's part
            if (const auto* name = numerals[(size_t) ((root.pitch - key.root + 12) % 12)]; *name != 0)
                if (const auto numeral = parseNumeral (name))
                    addLaneChord (song.context, { at (notes.toBeats (root.start)), at (notes.toBeats (root.start + root.length)) },
                                  *numeral);

        // The master, each device a preset as it comes: the original's warm, dark EQ (its lows up, its mids and its top
        // down); its high-pass, with a little peak over its cutoff, and its low-pass, both at 12 dB an octave; and a
        // limiter that takes most of each kick's peak away, which the faders feed. Its fader at 0 dB, as the original's
        // master: what the limiter lets through is what the song plays, its ceiling the song's peak.
        // not user text: a preset's path
        song.addEffect ({}, devices::Equalizer::typeID, "EQ/Mastering/Warm Dark Master");
        // not user text: a preset's path
        const auto highPass = song.addEffect ({}, devices::FilterEffect::typeID, "Filter/Classic/Peaked High-Pass");
        // not user text: a preset's path
        const auto lowPass = song.addEffect ({}, devices::FilterEffect::typeID, "Filter/Classic/Gentle Low-Pass");
        // not user text: a preset's path
        song.addEffect ({}, devices::Limiter::typeID, "Limiter/Mastering/Loud Master");

        if (auto volume = getMasterVolume (song.context); volume.exists())
            volume.setValue (decibelsToFaderPosition (masterLevel));

        // The filters' sweeps, in hertz, as the original's automation moves them. LMMS draws each with three to six points
        // and a smooth curve through them in its knob's own scale; here each is a few points from its bar with the line
        // between two, along the knob's logarithmic travel, bent (AutomationPoint::curve) to follow the original's: fitted
        // within an eighth of an octave as lines in hertz, then fitted again along the travel within a fifth of an octave of
        // those, where a filter can be heard (a high-pass over 30 Hz, a low-pass under 18 kHz). A last point marked held stays
        // until the next sweep's first.
        struct SweepPoint
        {
            double bars;
            float hertz;
            float bend = 0.0f; // of the line to the next point
        };

        const auto sweep = [&song] (DeviceID filter, double fromBar, std::initializer_list<SweepPoint> points, bool thenJumps = true)
        {
            const auto range = getParameter (song.context, { filter, "cutoff" }).getRange();

            for (const auto* point = points.begin(); point != points.end(); ++point)
                addAutomationPoint (song.context, { filter, "cutoff" },
                                    { at (bar (fromBar + point->bars)), toControlPosition (range, point->hertz),
                                      thenJumps && point + 1 == points.end() ? 1.0f : point->bend });
        };

        // The high-pass thins the intro, each breakdown and each build-up, dipping at first so that the lows come in, then
        // sweeping up to 1 kHz near the end; at the end of the intro and of each build-up it drops away into the theme.
        // Through the themes it is switched out by its mix: its cutoff can't go under 20 Hz, where its peak would lift the
        // deepest lows.
        sweep (highPass, 0.0,
               { { 0.0, 342.0f, 0.142f },
                 { 4.25, 97.0f, -0.478f },
                 { 5.96875, 85.0f, 0.143f },
                 { 6.875, 443.0f, -0.308f },
                 { 7.625, 998.0f, 0.27f },
                 { 7.90625, 104.0f, -0.242f },
                 { 8.0, 20.0f } });

        for (const auto breakdown : { 32.0, 72.0 })
        {
            sweep (highPass, breakdown,
                   { { 0.0, 342.0f, 0.142f },
                     { 4.25, 97.0f, -0.478f },
                     { 5.96875, 85.0f, 0.148f },
                     { 6.84375, 440.0f, -0.217f },
                     { 7.5625, 1056.0f } });
            sweep (highPass, breakdown + 8.0,
                   { { 0.0, 342.0f, 0.131f },
                     { 5.09375, 101.0f, -0.488f },
                     { 6.375, 94.0f, 0.214f },
                     { 7.3125, 353.0f, -0.164f },
                     { 7.5625, 1056.0f, 0.343f },
                     { 7.90625, 104.0f, -0.242f },
                     { 8.0, 20.0f } });
        }

        for (const auto& [atBar, mix] : { std::pair (0.0, 1.0f), std::pair (8.0, 0.0f), std::pair (32.0, 1.0f), std::pair (48.0, 0.0f),
                                          std::pair (72.0, 1.0f), std::pair (88.0, 0.0f) })
            addAutomationPoint (song.context, { highPass, "mix" }, { at (bar (atBar)), mix, 1.0f });

        // The low-pass opens the intro from a narrow band, darkens each breakdown, shuts for four bars and opens again
        // before the second breakdown, as the recording does, and closes over the outro.
        constexpr double lastTick = 8.0 - 1.0 / 192.0;
        sweep (lowPass, 0.0, { { 0.0, 495.0f, 0.191f }, { 7.3125, 5387.0f, -0.137f }, { 8.0, 20000.0f } });

        for (const auto breakdown : { 32.0, 72.0 })
            sweep (lowPass, breakdown, { { 0.0, 5423.0f, 0.426f }, { 7.46875, 8550.0f, -0.113f }, { 8.0, 20000.0f } });

        sweep (lowPass, 64.0, { { 0.0, 607.0f }, { 4.0, 607.0f, -0.147f }, { lastTick, 20000.0f } });
        sweep (lowPass, 104.0, { { 0.0, 20000.0f, 0.156f }, { 6.0, 512.0f }, { 8.0, 499.0f } }, false);

        useKeyOnEveryTrack (song.context, key);
    }

    //==============================================================================
    // Soulful house at 122 BPM in G minor, 80 bars: an intro for a DJ to mix in, a groove, a break, a drop, a breakdown and a
    // second drop. Its notes (resources/songs/House Groove.mid) are shuffled and a little loose in time and force: minor ninths
    // and an altered dominant, each pushed into its bar by a sixteenth, on an organ whose filter opens and closes in an
    // automation lane; a bass that locks around the kick; a riff on another organ, and an octave over it in the second drop;
    // strings, and an e-piano's slow tune in the breakdown. The drums in a bus, the 909's with hand percussion, and crashes as
    // samples in the playlist, some reversed, rising into the parts; what sustains ducks under the kick through sidechains (the
    // pump); a snare roll and noise risers, whose volume rises, lead into the drops, and the master's high-pass thins the last
    // bars before them; a reverb and a delay on tracks of their own; and the master's multiband and limiter.
    void makeHouseGroove (Builder& song)
    {
        namespace house = words::houseGroove;
        constexpr double bpm = 122.0;
        song.setTempo (bpm);
        const Key key { 7, Scale::minor };
        const auto notes = readSongNotes ("House_Groove_mid"); // not user text: a resource's name

        song.layOutSections (
            { { .name = house::sections::intro::name, .role = "intro", .tip = house::sections::intro::tip, .bars = 8, .energy = 0.3f },
              { .name = house::sections::groove::name, .role = "verse", .tip = house::sections::groove::tip, .bars = 16, .energy = 0.7f },
              { .name = house::sections::firstBreak::name,
                .role = "buildUp",
                .tip = house::sections::firstBreak::tip,
                .bars = 8,
                .energy = 0.5f },
              { .name = house::sections::drop::name, .role = "drop", .tip = house::sections::drop::tip, .bars = 16, .energy = 1.0f },
              { .name = house::sections::breakdown::name,
                .role = "breakdown",
                .tip = house::sections::breakdown::tip,
                .bars = 8,
                .energy = 0.4f },
              { .name = house::sections::drop2::name, .role = "drop", .tip = house::sections::drop2::tip, .bars = 16, .energy = 1.0f },
              { .name = house::sections::outro::name, .role = "outro", .tip = house::sections::outro::tip, .bars = 8, .energy = 0.3f } });
        // not user text: the numerals the chord lane reads
        song.layChords (key, { "i9", "VImaj9", "iv9", "V7", "i9", "VImaj9", "iv9", "VII9" }, 0, 80);

        // The drums: the 909's, its hats a little to the right and its ride under them, and congas, a shaker and a tambourine
        // around it.
        const auto beat = song.addTrack (house::tracks::beat, colours::vermilion);
        // not user text: a preset's path
        const auto beatKit = song.setInstrument (beat, devices::DrumSampler::typeID, "Drum Sampler/Kits/909 Kit");
        song.set (beatKit, { { "pad42Level", -3.0f },
                             { "pad46Level", -3.0f },
                             { "pad51Level", -10.0f },
                             { "pad42Pan", 0.22f },
                             { "pad46Pan", -0.12f },
                             { "pad51Pan", -0.35f },
                             { "pad37Pan", 0.4f },
                             { "pad48Pan", 0.3f },
                             { "pad41Pan", -0.3f } });
        song.addNotes (beat, notes, notes.getPart ("Beat"), 4); // not user text: a part's name in the song's file
        song.setVolume (beat, -1.4f);

        const auto percussion = song.addTrack (house::tracks::percussion, colours::yellow);
        // not user text: a preset's path
        const auto percussionKit = song.setInstrument (percussion, devices::DrumSampler::typeID, "Drum Sampler/Kits/Percussion Kit");
        song.set (percussionKit,
                  { { "pad36Pan", -0.35f }, { "pad37Pan", -0.2f }, { "pad38Pan", -0.45f }, { "pad42Pan", 0.55f }, { "pad46Pan", 0.35f } });
        song.addNotes (percussion, notes, notes.getPart ("Percussion"), 4); // not user text: as above
        // not user text: a preset's path
        song.set (song.addEffect (percussion, devices::Motion::typeID, "Motion/Chorus/Steady Widener"), "mix", 0.4f);
        song.setVolume (percussion, -8.7f);

        // A crash where the groove, each drop, its second half and the outro start, and the same crash reversed, faded in, rising
        // into the groove and into each drop.
        const auto crashes = song.addTrack (house::tracks::crash, colours::reddishPurple);
        const auto crash = getStereoFactoryDrum ("909 Crash"); // not user text: a factory drum's ID
        const auto crashBeats = crash.audio.getNumSamples() / crash.sampleRate * bpm / 60.0;
        const auto struck = song.addSample (crashes, house::samples::crash, crash, bar (8));

        if (const auto copies = copyClips (song.context, { struck }, false); ! copies.empty())
        {
            const auto rising = copies.front();
            setClipReversed (song.context, rising, true);
            moveClip (song.context, rising, at (bar (8) - crashBeats), crashes);
            fadeClipTo (song.context, rising, true, at (bar (8) - crashBeats / 2.0));
            song.repeat (rising, { bar (32) - crashBeats, bar (56) - crashBeats });
        }

        song.repeat (struck, { bar (32), bar (40), bar (56), bar (64), bar (72) });
        song.setVolume (crashes, -15.1f);

        const auto drums = song.addBus (house::tracks::drums, colours::vermilion, { beat, percussion, crashes });
        // not user text: a preset's path
        song.addEffect (drums, devices::Compressor::typeID, "Compressor/Drums/Drum Bus Glue");
        // not user text: a preset's path
        song.set (song.addEffect (drums, devices::Reverb::typeID, "Reverb/Rooms/Drum Ambience"), "mix", 0.1f);

        // The instruments, each on its preset.
        const auto bass = song.addTrack (house::tracks::bass, colours::blue);
        song.setInstrument (bass, devices::FmSynth::typeID, "FM/Bass/Lately Bass");        // not user text: a preset's path
        song.addNotes (bass, notes, notes.getPart ("Bass"), 4);                            // not user text: as above
        song.addEffect (bass, devices::Saturator::typeID, "Saturator/Warmth/Bass Warmth"); // not user text: a preset's path
        song.setVolume (bass, 2.0f);

        const auto organ = song.addTrack (house::tracks::organ, colours::bluishGreen);
        song.setInstrument (organ, devices::FmSynth::typeID, "FM/Keys/House Organ"); // not user text: a preset's path
        song.addNotes (organ, notes, notes.getPart ("Organ"), 4);                    // not user text: as above
        const auto organFilter = song.addEffect (organ, devices::FilterEffect::typeID);
        song.set (organFilter, { { "cutoff", 6000.0f }, { "resonance", 0.2f } });
        song.addEffect (organ, devices::Motion::typeID, "Motion/Chorus/Chorus I"); // not user text: a preset's path
        song.setVolume (organ, 0.0f);

        // Its filter opens over the intro and the groove, closes in the break, is open from the drop on and shuts at the end.
        song.automate ({ organFilter, "cutoff" }, { { at (bar (4)), 500.0f },
                                                    { at (bar (8)), 1400.0f },
                                                    { at (bar (24)), 5000.0f },
                                                    { at (bar (26)), 900.0f },
                                                    { at (bar (28)), 900.0f },
                                                    { at (bar (32)), 7000.0f },
                                                    { at (bar (56)), 9000.0f },
                                                    { at (bar (72)), 6000.0f },
                                                    { at (bar (76)), 700.0f } });

        const auto lead = song.addTrack (house::tracks::lead, colours::skyBlue);
        song.setInstrument (lead, devices::Synth::typeID, "Synth/Keys/Drawbar Organ"); // not user text: a preset's path
        song.addNotes (lead, notes, notes.getPart ("Lead"), 4);                        // not user text: as above
        // not user text: a preset's path
        song.set (song.addEffect (lead, devices::Motion::typeID, "Motion/Ensemble/Lush Ensemble"), "mix", 0.4f);
        song.setVolume (lead, -5.3f);
        song.setPan (lead, 0.1f);

        const auto strings = song.addTrack (house::tracks::strings, colours::orange);
        song.setInstrument (strings, devices::Synth::typeID, "Synth/Strings/String Machine"); // not user text: a preset's path
        song.addNotes (strings, notes, notes.getPart ("Strings"), 4);                         // not user text: as above
        song.setVolume (strings, -12.4f);

        const auto keys = song.addTrack (house::tracks::keys, colours::orange);
        song.setInstrument (keys, devices::FmSynth::typeID, "FM/Keys/Tine E-Piano"); // not user text: a preset's path
        song.addNotes (keys, notes, notes.getPart ("Keys"), 4);                      // not user text: as above
        song.addEffect (keys, devices::Motion::typeID, "Motion/Chorus/Chorus I");    // not user text: a preset's path
        song.setVolume (keys, -9.0f);

        // A noise riser held through each break's last four bars, its volume rising (an automation lane).
        const auto riser = song.addTrack (house::tracks::riser, colours::gray);
        song.setInstrument (riser, devices::Synth::typeID, "Synth/FX/Noise Riser"); // not user text: a preset's path
        song.addNotes (riser, notes, notes.getPart ("Riser"), 4);                   // not user text: as above
        const auto quiet = decibelsToFaderPosition (-34.0f), full = decibelsToFaderPosition (-12.0f);
        song.automate (
            getVolume (song.context, riser).getRef(),
            { { at (bar (28)), quiet }, { at (bar (32)), full, 1.0f }, { at (bar (52)), quiet }, { at (bar (56)), full, 1.0f } });

        // A reverb and a delay that several tracks send to.
        // not user text: a preset's path
        const auto reverb = song.addEffectTrack (organ, devices::Reverb::typeID, "Reverb/Halls/Large Hall", -16.0f);
        song.send (lead, reverb, -13.0f);
        song.send (strings, reverb, -12.0f);
        song.send (keys, reverb, -10.0f);
        // not user text: a preset's path
        const auto delay = song.addEffectTrack (lead, devices::Delay::typeID, "Delay/Rhythmic/Dotted Eighth", -12.0f);
        song.set (song.getFirstEffect (delay), { { "pingPong", 1.0f }, { "highCut", 4500.0f } });
        song.send (organ, delay, -20.0f);
        song.send (keys, delay, -14.0f);

        // The bass, the organ and the strings make way for the kick.
        song.duck (bass, beat, "Compressor/Sidechain/Sidechain Duck");    // not user text: a preset's path
        song.duck (organ, beat, "Compressor/Sidechain/Sidechain Duck");   // not user text: a preset's path
        song.duck (strings, beat, "Compressor/Sidechain/Sidechain Pump"); // not user text: a preset's path

        // The master: a high-pass that takes the low end away over each break's last bars and gives it back with the kick, a
        // multiband and a limiter, which make the mix loud.
        const auto lowCut = song.addEffect ({}, devices::FilterEffect::typeID);
        song.set (lowCut, { { "filterType", (float) devices::dsp::FilterMode::highPass }, { "cutoff", 20.0f }, { "filterSlope", 0.0f } });
        song.automate ({ lowCut, "cutoff" }, { { at (0.0), 20.0f },
                                               { at (bar (28)), 20.0f },
                                               { at (bar (31.75)), 320.0f, 1.0f },
                                               { at (bar (32)), 20.0f },
                                               { at (bar (52)), 20.0f },
                                               { at (bar (55.75)), 400.0f, 1.0f },
                                               { at (bar (56)), 20.0f } });
        // not user text: a preset's path
        song.addEffect ({}, devices::Multiband::typeID, "Multiband/Mastering/Gentle Master");
        // not user text: a preset's path
        song.set (song.addEffect ({}, devices::Limiter::typeID, "Limiter/Mastering/Loud Master"), "gain", 6.0f);

        useKeyOnEveryTrack (song.context, key);
    }

    //==============================================================================
    // A lo-fi beat at 78 BPM in A flat major, in the lo-fi outline's 48 bars. Its notes (resources/songs/Lo-fi Beat.mid) are
    // swung and loose in time and force: a boom-bap beat, its snare behind the beat with ghost notes around it, with fills; a
    // round bass that steps into each chord; ninth chords and an altered dominant on a tine e-piano; a tune plucked on a nylon
    // guitar, its chords under it, as six strings and a hand allow; and a vibraphone that sings another and answers it. The
    // keys go through an ensemble, a worn cassette and a filter, a container with two macros; vinyl and rain are samples in the
    // playlist; the pad and the keys make way for the kick; and the master comes in through a filter, which opens over the
    // intro and closes for the break and at the end, where a tape stop ends the song (lanes).
    void makeLoFiBeat (Builder& song)
    {
        namespace loFi = words::loFiBeat;
        constexpr double bpm = 78.0;
        song.setTempo (bpm);
        const Key key { 8, Scale::major };
        const auto notes = readSongNotes ("Lofi_Beat_mid"); // not user text: a resource's name

        // Intro 4, Loop A 8, Loop B 8, Loop A 8, Break 4, Loop B 8, Outro 8, each part's chords four bars that come round.
        if (auto* played = findSong (song.context))
            applyOutline (*played, juce::String ("lofi"));

        // not user text: the numerals the chord lane reads, as below
        const std::vector<const char*> loopA { "IVmaj9", "III7", "vi9", "v9 I9" };
        // not user text: as above
        const std::vector<const char*> loopB { "ii9", "V9", "Imaj9", "vi9", "ii9", "V9", "Imaj9", "III7" };
        // not user text: as above
        const std::vector<const char*> breakChords { "IVmaj9", "iii7", "ii9", "V9" };
        song.layChords (key, loopA, 0, 12);
        song.layChords (key, loopB, 12, 20);
        song.layChords (key, loopA, 20, 28);
        song.layChords (key, breakChords, 28, 32);
        song.layChords (key, loopB, 32, 40);
        song.layChords (key, loopA, 40, 48);

        // The drums, through a bus that crunches them a little, dulls them and makes them punch, in a small room.
        const auto beat = song.addTrack (loFi::tracks::beat, colours::vermilion);
        // not user text: a preset's path
        const auto beatKit = song.setInstrument (beat, devices::DrumSampler::typeID, "Drum Sampler/Kits/Lo-Fi Kit");
        song.set (beatKit, { { "output", 5.0f },
                             { "pad42Pan", 0.25f },
                             { "pad46Pan", 0.25f },
                             { "pad37Pan", -0.35f },
                             { "pad48Pan", 0.3f },
                             { "pad45Pan", 0.0f },
                             { "pad41Pan", -0.3f } });
        song.addNotes (beat, notes, notes.getPart ("Beat"), 2); // not user text: a part's name in the song's file
        song.setVolume (beat, 2.3f);
        const auto drums = song.addBus (loFi::tracks::drums, colours::vermilion, { beat });
        // not user text: a preset's path
        song.addEffect (drums, devices::FilterEffect::typeID, "Filter/Creative/Lo-Fi Downsample");
        song.set (song.addEffect (drums, devices::FilterEffect::typeID), { { "cutoff", 8500.0f }, { "filterSlope", 0.0f } });
        // not user text: a preset's path
        song.addEffect (drums, devices::Multiband::typeID, "Multiband/Mixing/Drum Punch");
        // not user text: a preset's path
        song.set (song.addEffect (drums, devices::Reverb::typeID, "Reverb/Rooms/Drum Ambience"), "mix", 0.12f);
        song.setVolume (drums, -5.0f);

        const auto bass = song.addTrack (loFi::tracks::bass, colours::blue);
        song.setInstrument (bass, devices::FmSynth::typeID, "FM/Bass/Sub Pluck"); // not user text: a preset's path
        song.addNotes (bass, notes, notes.getPart ("Bass"), 4);                   // not user text: as above
        song.setVolume (bass, -7.9f);

        const auto keys = song.addTrack (loFi::tracks::keys, colours::orange);
        song.setInstrument (keys, devices::FmSynth::typeID, "FM/Keys/Tine E-Piano"); // not user text: a preset's path
        song.addNotes (keys, notes, notes.getPart ("Keys"), 4);                      // not user text: as above
        // not user text: a preset's path
        const auto ensemble = song.addEffect (keys, devices::Motion::typeID, "Motion/Ensemble/Lush Ensemble");
        song.set (ensemble, "mix", 0.45f);
        // not user text: a preset's path
        const auto cassette = song.addEffect (keys, devices::Age::typeID, "Age/Tapes/Worn Cassette");
        const auto muffler = song.addEffect (keys, devices::FilterEffect::typeID);
        song.set (muffler, { { "cutoff", 4000.0f }, { "filterSlope", 0.0f }, { "resonance", 0.12f } });
        song.setVolume (keys, -3.0f);

        // The tape in a container, whose macros, down as the song opens, turn it older.
        if (const auto container = groupIntoContainer (song.context, { ensemble, cassette, muffler }); container.isValid())
        {
            renameContainer (song.context, container, loFi::container);
            const auto macros = getContainerMacros (song.context, container);

            if (macros.size() >= 2)
            {
                renameMacro (song.context, macros[0].id, loFi::macros::muffle);
                modulate (song.context, macros[0].id, { muffler, "cutoff" }, -0.4f); // all the way, from 4 kHz to 250 Hz
                renameMacro (song.context, macros[1].id, loFi::macros::wobble);
                modulate (song.context, macros[1].id, { cassette, "wow" }, 0.4f);
            }
        }

        const auto guitar = song.addTrack (loFi::tracks::guitar, colours::skyBlue);
        song.setInstrument (guitar, devices::Sampler::typeID, "Sampler/Guitar/Nylon Guitar"); // not user text: a preset's path
        song.addNotes (guitar, notes, notes.getPart ("Guitar"), 4);                           // not user text: as above
        song.set (song.addEffect (guitar, devices::FilterEffect::typeID),
                  { { "cutoff", 7500.0f }, { "filterSlope", 0.0f }, { "resonance", 0.05f } });
        song.setVolume (guitar, -1.4f);
        song.setPan (guitar, -0.22f);

        const auto vibes = song.addTrack (loFi::tracks::vibes, colours::bluishGreen);
        song.setInstrument (vibes, devices::Sampler::typeID, "Sampler/Mallets/Vibraphone"); // not user text: a preset's path
        song.addNotes (vibes, notes, notes.getPart ("Vibes"), 4);                           // not user text: as above
        song.addEffect (vibes, devices::Motion::typeID, "Motion/Chorus/Subtle Width");      // not user text: a preset's path
        song.setVolume (vibes, -0.5f);
        song.setPan (vibes, 0.35f);

        const auto pad = song.addTrack (loFi::tracks::pad, colours::reddishPurple);
        song.setInstrument (pad, devices::Synth::typeID, "Synth/Pad/Lo-Fi Pad");   // not user text: a preset's path
        song.addNotes (pad, notes, notes.getPart ("Pad"), 4);                      // not user text: as above
        song.addEffect (pad, devices::Stereo::typeID, "Stereo/Width/Wide Stereo"); // not user text: a preset's path
        song.setVolume (pad, -15.4f);

        // A record's crackle under it all, four bars at a time, and rain in the intro, the break and the outro.
        const auto vinyl = song.addTrack (loFi::tracks::vinyl, colours::gray);
        const auto crackle = song.addSample (vinyl, loFi::samples::vinyl, makeVinylCrackle (bpm, 4), bar (0));
        song.repeat (crackle,
                     { bar (4), bar (8), bar (12), bar (16), bar (20), bar (24), bar (28), bar (32), bar (36), bar (40), bar (44) });
        song.setVolume (vinyl, -3.4f);

        const auto weather = song.addTrack (loFi::tracks::rain, colours::gray);
        song.repeat (song.addSample (weather, loFi::samples::rain, makeRain (bpm, 4), bar (0)), { bar (28), bar (40), bar (44) });
        song.setVolume (weather, -8.2f);

        // A plate and a delay that several tracks send to.
        // not user text: a preset's path
        const auto reverb = song.addEffectTrack (keys, devices::Reverb::typeID, "Reverb/Plates/Dark Plate", -15.0f);
        song.send (guitar, reverb, -11.0f);
        song.send (vibes, reverb, -9.0f);
        song.send (pad, reverb, -14.0f);
        // not user text: a preset's path
        const auto delay = song.addEffectTrack (guitar, devices::Delay::typeID, "Delay/Rhythmic/Ping-Pong Eighths", -15.0f);
        song.set (song.getFirstEffect (delay), { { "highCut", 2600.0f }, { "feedback", 0.42f }, { "noteRight", 6.0f } });
        song.send (vibes, delay, -13.0f);

        // The pad and, less, the keys make way for the kick.
        song.duck (pad, beat, "Compressor/Sidechain/Sidechain Duck"); // not user text: a preset's path
        // not user text: a preset's path
        song.set (song.duck (keys, beat, "Compressor/Sidechain/Sidechain Duck"), "depth", 3.5f);

        // The master: a filter that opens over the intro, closes for the break and as the song ends; a record's sound; a tape
        // stop over the last two beats; and a limiter, which makes the mix as loud as a record's.
        const auto master = song.addEffect ({}, devices::FilterEffect::typeID);
        song.set (master, { { "cutoff", 12000.0f }, { "filterSlope", 0.0f }, { "resonance", 0.05f } });
        song.automate ({ master, "cutoff" }, { { at (0.0), 700.0f },
                                               { at (bar (3)), 1500.0f },
                                               { at (bar (4)), 12000.0f },
                                               { at (bar (28)), 12000.0f },
                                               { at (bar (28.5)), 3500.0f },
                                               { at (bar (31)), 3500.0f },
                                               { at (bar (32)), 12000.0f },
                                               { at (bar (43)), 12000.0f },
                                               { at (bar (48)), 1800.0f } });
        song.addEffect ({}, devices::Age::typeID, "Age/Records/Clean Pressing"); // not user text: a preset's path
        // not user text: a preset's path
        const auto stop = song.addEffect ({}, devices::Time::typeID, "Time/Tape Stop/Slow Power Down");
        song.set (stop, "engage", 0.0f);
        song.automate ({ stop, "engage" }, { { at (0.0), 0.0f, 1.0f }, { at (bar (47.5)), 1.0f, 1.0f } });
        // not user text: a preset's path
        song.set (song.addEffect ({}, devices::Limiter::typeID, "Limiter/Mastering/Transparent Master"), "gain", 9.0f);

        useKeyOnEveryTrack (song.context, key);
    }
} // namespace

const std::vector<ExampleSong>& getExampleSongs()
{
    static const std::vector<ExampleSong> songs {
        { "exodus", words::exodus::name, words::exodus::description, words::exodus::tracks::square },
        { "loFiBeat", words::loFiBeat::name, words::loFiBeat::description, words::loFiBeat::tracks::guitar },
        { "houseGroove", words::houseGroove::name, words::houseGroove::description, words::houseGroove::tracks::lead },
    };

    return songs;
}

const ExampleSong* findExampleSong (const juce::String& id)
{
    for (const auto& song : getExampleSongs())
        if (id == song.id)
            return &song;

    return nullptr;
}

bool addExampleSong (ProjectContext& context, const juce::String& id, const juce::File& factoryPresets)
{
    Builder song (context, factoryPresets);

    if (id == "loFiBeat")
        makeLoFiBeat (song);
    else if (id == "exodus")
        makeExodus (song);
    else if (id == "houseGroove")
        makeHouseGroove (song);
    else
        return false;

    context.getSongSelection().clear();
    return true;
}

TrackID findExampleTrackToPlay (const ProjectContext& context, const ExampleSong& song)
{
    for (const auto& row : getPlaylistRows (context))
        if (row.name == juce::String (song.playedTrack))
            return row.id;

    return {};
}

std::function<void (Song&)> getExampleSongContent (const juce::String& id, const juce::File& factoryPresets)
{
    return [id, factoryPresets] (Song& song)
    {
        // Not undo steps that matter: the project starts from its first save, without them.
        deleteTracks (song, getTrackIDs (song), nullptr);
        ProjectContext building;
        setSong (building, &song);
        addExampleSong (building, id, factoryPresets);
        setSong (building, nullptr);
    };
}
} // namespace phazite
