// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/DawProject.h"
#include "Export.h"
#include "engine/automation/Curve.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/Numbers.h"
#include "model/base/Progress.h"
#include "model/base/RealPath.h"
#include "model/base/RgbColour.h"
#include "model/base/TrackColours.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/WholeState.h"
#include "model/devices/internal/SamplerInstruments.h"
#include "model/engine/AppInfo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/internal/Notes.h"
#include "model/playback/internal/OfflineRender.h"
#include "model/playback/internal/PlaybackHost.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/playback/internal/SongPlayer.h"
#include "model/plugins/internal/PluginInstances.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "sandbox/core/Vst3State.h"

#include <PhaziteText/model-playback.h>
#include <PhaziteText/model-project.h>
#include <PhaziteText/units.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::project;

namespace
{
    constexpr int minimumTempoPieces = 16; // straight pieces a bent tempo line is written as, at least

    // A number as DAWproject's files write them: as many decimals as it needs, up to nine.
    juce::String number (double value)
    {
        auto text = juce::String (value, 9);

        if (text.containsChar ('.'))
            text = text.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");

        return text == "-0" ? juce::String ("0") : text;
    }

    // A fader's volume (in its positions) as DAWproject's linear gain, from 0 to 2.
    double toLinear (float decibels)
    {
        return decibels <= -100.0f ? 0.0 : juce::jlimit (0.0, 2.0, std::pow (10.0, decibels / 20.0));
    }

    // How far another DAW's straight lines between the points written may be from the line Phazite plays: in decibels for a
    // linear gain (a fader's volume, a send's level), a level below automationFloorDb counting as that, where nothing is
    // heard; and as a part of the range for a normalized value (a pan, a plug-in's parameter). A line is halved at most so
    // many times: 4096 pieces.
    constexpr double automationToleranceDb = 0.1, automationFloorDb = -80.0, automationToleranceNormalized = 0.001;
    constexpr int maximumHalvings = 12;
    constexpr int probesPerPiece = 8; // the places in each piece its straight line is compared at

    juce::XmlElement* addParameter (juce::XmlElement& parent, const char* type, const juce::String& id, const juce::String& name)
    {
        auto* parameter = parent.createNewChildElement (type);
        parameter->setAttribute ("id", id);
        parameter->setAttribute ("name", name);
        return parameter;
    }

    void addVolume (juce::XmlElement& channel, const juce::String& id, double linear)
    {
        auto* volume = addParameter (channel, "Volume", id, "Volume"); // not user text: DAWproject's names
        volume->setAttribute ("unit", "linear");
        volume->setAttribute ("min", "0");
        volume->setAttribute ("max", "2");
        volume->setAttribute ("value", number (linear));
    }

    void addPan (juce::XmlElement& channel, const juce::String& id, double pan)
    {
        auto* element = addParameter (channel, "Pan", id, "Pan"); // not user text: DAWproject's names
        element->setAttribute ("unit", "normalized");
        element->setAttribute ("min", "0");
        element->setAttribute ("max", "1");
        element->setAttribute ("value", number ((pan + 1.0) / 2.0));
    }

    // Whether another DAW plays a device: a VST3 plug-in.
    bool isVst3 (const DeviceOutline& device)
    {
        return device.form == DeviceValue::Form::plugin && device.plugin.format == "VST3";
    }

    // What of a track another DAW can't play, which its bounce plays: why, or nothing. Its devices (a container, or a device
    // that is no VST3), its modulation (Modulation.h) and its clips read by their IDs (Mixer.h, Clips.h), after its other
    // parts.
    juce::String findWhyBounced (const Song& song, TrackID track)
    {
        if (isTrackFrozen (song, track))
            return "frozen";

        for (const auto& device : getDeviceOutline (song, track))
            if (! device.container.isValid() && (device.form == DeviceValue::Form::container || ! isVst3 (device)))
                return "devices";

        if (hasModulations (song, track))
            return "modulation";

        // An audio clip's gain, tempo (while it follows the song's), pitch, direction and takes, as only Phazite plays them.
        for (const auto& clip : getClipValues (song, track))
            if (clip.isAudio()
                && (! juce::approximatelyEqual (clip.gain, 0.0f) || clip.sound.tempo > 0.0
                    || ! juce::approximatelyEqual (clip.sound.pitch, 0.0f) || clip.sound.reversed || clip.takes != 0))
                return "audio clips"; // not user text: never shown, only whether there is one

        return {};
    }

    // A channel's pan as a number, as the song writes it (SongText.h: writeValue(), the fewest digits that read back as the
    // float the tracks' value holds): what the export read of a channel's element before the tracks' readers moved onto the
    // tracks' values, to the last digit it writes.
    double readAsWritten (float value)
    {
        return readValueNumber (juce::var (writeValue (juce::var ((double) value)))).value_or ((double) value);
    }

    //==============================================================================
    struct Writer
    {
        const Song& song;
        DawProjectContent& content;
        const SongTracks songTracks { getTracksValue (song) }; // every track and the master, read whole once
        engine::TempoMap tempo { getTempoMap (song) };         // in seconds
        juce::StringArray leftOut {};                          // what couldn't go in
        std::map<juce::String, juce::String> audioFiles {};    // each file's full path: its path in the zip
        juce::XmlElement* lanes = nullptr;                     // the arrangement's

        juce::String channelID (std::uint64_t track) const
        {
            return track == 0 ? juce::String ("cmaster") : "c" + juce::String ((juce::int64) track);
        }

        void write (const juce::String& title, const juce::String& comment)
        {
            auto& project = *(content.project = std::make_unique<juce::XmlElement> ("Project")); // not user text: DAWproject's names
            project.setAttribute ("version", "1.0");
            auto* application = project.createNewChildElement ("Application");
            application->setAttribute ("name", appName);
            application->setAttribute ("version", getVersionString());

            writeTransport (*project.createNewChildElement ("Transport"));
            auto& structure = *project.createNewChildElement ("Structure");
            auto& arrangement = *project.createNewChildElement ("Arrangement");
            arrangement.setAttribute ("id", "arrangement");
            lanes = arrangement.createNewChildElement ("Lanes");
            lanes->setAttribute ("timeUnit", "beats");
            lanes->setAttribute ("id", "lanes");

            writeTracks (structure, TrackID());
            writeMaster (structure);
            writeMarkers (arrangement);
            writeTempoChanges (arrangement);

            auto& metadata = *(content.metadata = std::make_unique<juce::XmlElement> ("MetaData")); // not user text: DAWproject's names
            metadata.createNewChildElement ("Title")->addTextElement (title);
            auto note = comment;

            if (! leftOut.isEmpty())
                note << (note.isNotEmpty() ? "\n" : "") << juce::String (words::dawProject::leftOut (leftOut.joinIntoString ("; ")));

            if (note.isNotEmpty())
                metadata.createNewChildElement ("Comment")->addTextElement (note);

            content.tempo = tempo;
        }

        //==============================================================================
        void writeTransport (juce::XmlElement& transport)
        {
            const auto tempos = getTempoChanges (song);
            const auto signatures = getTimeSignatureChanges (song);
            auto* bpm = addParameter (transport, "Tempo", "tempo", "Tempo"); // not user text: DAWproject's names
            bpm->setAttribute ("unit", "bpm");
            bpm->setAttribute ("min", "20");
            bpm->setAttribute ("max", "999");
            bpm->setAttribute ("value", number (tempos.front().bpm));
            auto* signature = transport.createNewChildElement ("TimeSignature");
            signature->setAttribute ("numerator", signatures.front().signature.numerator);
            signature->setAttribute ("denominator", signatures.front().signature.denominator);
            signature->setAttribute ("id", "timeSignature");
        }

        void writeTempoChanges (juce::XmlElement& arrangement)
        {
            const auto tempos = getTempoChanges (song);
            const auto signatures = getTimeSignatureChanges (song);

            if (tempos.size() > 1)
            {
                auto* points = arrangement.createNewChildElement ("TempoAutomation");
                points->setAttribute ("unit", "bpm");
                points->setAttribute ("id", "tempoAutomation");
                points->setAttribute ("timeUnit", "beats");
                points->createNewChildElement ("Target")->setAttribute ("parameter", "tempo");

                const auto addPoint = [points] (double beat, double bpm, bool linear)
                {
                    auto* point = points->createNewChildElement ("RealPoint");
                    point->setAttribute ("time", number (beat));
                    point->setAttribute ("value", number (bpm));
                    point->setAttribute ("interpolation", linear ? "linear" : "hold");
                };

                // A DAWproject's tempo holds or ramps straight from point to point: a bent line goes as straight pieces along
                // it, a beat long at most, and one that jumps at once holds the next tempo from its start.
                for (size_t i = 0; i < tempos.size(); ++i)
                {
                    const auto& change = tempos[i];
                    const auto from = change.beat.inBeats();
                    const auto curve = juce::jlimit (-1.0f, 1.0f, change.curve);

                    if (i + 1 >= tempos.size() || juce::exactlyEqual (curve, tempoJump))
                    {
                        addPoint (from, change.bpm, false);
                    }
                    else if (juce::exactlyEqual (curve, -1.0f))
                    {
                        addPoint (from, tempos[i + 1].bpm, false);
                    }
                    else if (juce::exactlyEqual (curve, tempoRamp))
                    {
                        addPoint (from, change.bpm, true);
                    }
                    else
                    {
                        const auto to = tempos[i + 1].beat.inBeats();
                        const auto pieces = std::max (minimumTempoPieces, (int) std::ceil (to - from));

                        for (int piece = 0; piece < pieces; ++piece)
                        {
                            const auto beat = from + (to - from) * piece / pieces;
                            addPoint (beat, piece == 0 ? change.bpm : tempo.getTempoAt (beat), true);
                        }
                    }
                }
            }

            if (signatures.size() > 1)
            {
                auto* points = arrangement.createNewChildElement ("TimeSignatureAutomation");
                points->setAttribute ("id", "timeSignatureAutomation");
                points->createNewChildElement ("Target")->setAttribute ("parameter", "timeSignature");

                for (const auto& change : signatures)
                {
                    auto* point = points->createNewChildElement ("TimeSignaturePoint");
                    point->setAttribute ("time", number (change.beat.inBeats()));
                    point->setAttribute ("numerator", change.signature.numerator);
                    point->setAttribute ("denominator", change.signature.denominator);
                }
            }
        }

        void writeMarkers (juce::XmlElement& arrangement)
        {
            // The song's sections as their value holds them (SectionsValue.h), by their starts; a colour of their own alone.
            const auto value = getSectionsValue (song);
            std::vector<SectionValue> sections (value.sections.begin(), value.sections.end());

            if (sections.empty())
                return;

            std::stable_sort (sections.begin(), sections.end(),
                              [] (const SectionValue& a, const SectionValue& b) { return a.start < b.start; });
            auto* markers = arrangement.createNewChildElement ("Markers");
            markers->setAttribute ("id", "markers");

            for (const auto& section : sections)
            {
                auto* marker = markers->createNewChildElement ("Marker");
                marker->setAttribute ("time", number (section.start.inBeats()));
                marker->setAttribute ("name", section.name);

                if (section.colour.has_value())
                    marker->setAttribute ("color", toColourText (getExchangeColour (*section.colour)));
            }
        }

        //==============================================================================
        // A folder's tracks (the top list's for none), in their order, each written with its tracks.
        void writeTracks (juce::XmlElement& parent, TrackID folder)
        {
            if (const auto* list = songTracks.findList (folder))
                for (const auto id : *list)
                    if (const auto* track = songTracks.find (id))
                        writeTrack (parent, *track);
        }

        void writeTrack (juce::XmlElement& parent, const TrackValue& track)
        {
            const auto id = track.id.getRaw();
            const auto trackID = track.id;
            const auto name = getTrackName (song, trackID);
            const auto colour = getExchangeColour (getTrackColour (song, trackID, (int) getTrackRow (trackID)));
            const auto isFolder = track.isFolder();
            const auto bus = isFolder && track.bus;
            const auto why = isFolder ? juce::String() : findWhyBounced (song, trackID);

            auto* element = parent.createNewChildElement ("Track");
            element->setAttribute ("contentType", isFolder                                           ? "tracks"
                                                  : hasClips (song, trackID, ClipValue::Kind::audio) ? "audio"
                                                                                                     : "notes");
            element->setAttribute ("loaded", "true");
            element->setAttribute ("id", "t" + juce::String ((juce::int64) id));
            element->setAttribute ("name", name);
            element->setAttribute ("color", toColourText (colour));

            // A plain folder only gathers its tracks; a bus and a track have a channel, an effect's for a track that only
            // takes in others, but not for a drum pad's own, which plays a part of an instrument.
            const auto isEffect = ! track.pad.has_value() && takesInOnly (song, trackID);

            if (! isFolder || bus)
                writeChannel (*element, track, id, isEffect ? "effect" : bus ? "submix" : "regular", why.isNotEmpty());

            if (isFolder)
                writeTracks (*element, trackID);
            else
                writeLanes (track, id, "t" + juce::String ((juce::int64) id));

            // What another DAW can't play, bounced: beside it on an audio track of its own, which plays as its fader did.
            if (why.isNotEmpty())
            {
                const auto bounceID = juce::String ((juce::int64) id) + "b";
                auto* bounced = parent.createNewChildElement ("Track");
                bounced->setAttribute ("contentType", "audio");
                bounced->setAttribute ("loaded", "true");
                bounced->setAttribute ("id", "t" + bounceID);
                bounced->setAttribute ("name", name + bounceSuffix);
                bounced->setAttribute ("color", toColourText (colour));
                writeChannelOf (*bounced, track, "c" + bounceID, "regular", false, false); // an effect channel holds no clips

                auto* lane = lanes->createNewChildElement ("Lanes");
                lane->setAttribute ("track", "t" + bounceID);
                lane->setAttribute ("id", "l" + bounceID);
                auto* clips = lane->createNewChildElement ("Clips");
                clips->setAttribute ("id", "k" + bounceID);
                auto* clip = clips->createNewChildElement ("Clip");
                clip->setAttribute ("time", "0");
                clip->setAttribute ("contentTimeUnit", "seconds");
                clip->setAttribute ("playStart", "0");
                clip->setAttribute ("name", name);
                auto* audio = clip->createNewChildElement ("Audio");
                audio->setAttribute ("channels", 2);
                audio->setAttribute ("sampleRate", (int) bounceRate);
                audio->setAttribute ("id", "a" + bounceID);
                audio->createNewChildElement ("File")->setAttribute ("path", "bounces/" + juce::String ((juce::int64) id) + ".wav");
                writeAutomation (*lane, track, "c" + bounceID);
                content.bounces.emplace_back (trackID, clip);
            }
        }

        size_t getTrackRow (TrackID track) const
        {
            const auto tracks = getTrackIDs (song);
            return (size_t) std::distance (tracks.begin(), std::find (tracks.begin(), tracks.end(), track));
        }

        // Where a channel's sound goes (Mixer.h: getOutput()): the channel of the track or the bus it plays into, or the
        // master's; none for one without an output.
        juce::String findDestination (const TrackValue& track) const
        {
            if (track.noOutput)
                return {};

            const auto output = getOutput (song, track.id);
            return channelID (output.isValid() ? output.getRaw() : 0);
        }

        void writeChannel (juce::XmlElement& element, const TrackValue& track, std::uint64_t id, const char* role, bool bounced)
        {
            // A bounced track keeps its notes, muted: its bounce plays its sound.
            writeChannelOf (element, track, channelID (id), role, ! bounced, bounced);
        }

        void writeChannelOf (juce::XmlElement& element, const TrackValue& track, const juce::String& id, const char* role, bool withDevices,
                             bool muted)
        {
            auto* channel = element.createNewChildElement ("Channel");
            channel->setAttribute ("audioChannels", 2);

            if (const auto destination = findDestination (track); destination.isNotEmpty())
                channel->setAttribute ("destination", destination);

            channel->setAttribute ("role", role);
            channel->setAttribute ("solo", isTrackSoloed (song, track.id) ? "true" : "false");
            channel->setAttribute ("id", id);

            if (withDevices)
                writeDevices (*channel, track.id, getTrackName (song, track.id));

            auto* mute = addParameter (*channel, "Mute", id + "m", "Mute"); // not user text: DAWproject's names
            mute->setAttribute ("value", muted || isTrackMuted (song, track.id, false) ? "true" : "false");
            addPan (*channel, id + "p", readAsWritten (track.pan));
            writeSends (*channel, track.id, id);
            addVolume (*channel, id + "v", toLinear (track.volume));
        }

        void writeSends (juce::XmlElement& channel, TrackID track, const juce::String& id)
        {
            juce::XmlElement* sends = nullptr;

            for (const auto& send : getSendValues (song, track))
            {
                if (sends == nullptr)
                    sends = channel.createNewChildElement ("Sends");

                const auto sendID = id + "s" + juce::String ((juce::int64) send.id.getRaw());
                auto* element = sends->createNewChildElement ("Send");
                element->setAttribute ("destination", channelID (send.to.getRaw()));
                element->setAttribute ("type", send.preFader ? "pre" : "post");
                element->setAttribute ("id", sendID);
                addVolume (*element, sendID + "v", toLinear (send.level));
            }
        }

        // A channel's devices by their IDs (Mixer.h: getDeviceOutline()), a VST3 written from its whole copy, as the song holds
        // it (copyWholeDevice()).
        void writeDevices (juce::XmlElement& channel, TrackID track, const juce::String& where)
        {
            juce::XmlElement* devices = nullptr;

            for (const auto& device : getDeviceOutline (song, track))
            {
                if (device.container.isValid())
                    continue;

                if (! isVst3 (device))
                {
                    leftOut.addIfNotAlreadyThere (words::dawProject::devicePlayed (where, getDeviceName (song, device.id)));
                    continue;
                }

                if (devices == nullptr)
                    devices = channel.createNewChildElement ("Devices");

                writePlugin (*devices, copyWholeDevice (song, device.id));
            }
        }

        void writePlugin (juce::XmlElement& devices, const ElementTree& device)
        {
            const auto id = readID (device.getValue (schema::deviceID));
            const auto elementID = "d" + juce::String ((juce::int64) id);
            auto* plugin = devices.createNewChildElement ("Vst3Plugin");
            const auto preset = takePreset (device);

            // The plug-in's class ID, as its preset holds it (after "VST3" and the preset's version).
            if (preset.getSize() >= 40)
                plugin->setAttribute ("deviceID", juce::String::fromUTF8 (static_cast<const char*> (preset.getData()) + 8, 32));

            plugin->setAttribute ("deviceName", device.getValue (schema::pluginName).toString());
            plugin->setAttribute ("deviceRole", (bool) device.getValue (schema::pluginInstrument) ? "instrument" : "audioFX");
            plugin->setAttribute ("deviceVendor", device.getValue (schema::pluginMaker).toString());
            plugin->setAttribute ("loaded", preset.isEmpty() ? "false" : "true");
            plugin->setAttribute ("id", elementID);
            plugin->setAttribute ("name", device.getValue (schema::pluginName).toString());

            // Its automated parameters, which the automation's points name.
            juce::XmlElement* parameters = nullptr;

            for (const auto& curve : getCurveKeys (song))
            {
                if (curve.device.getRaw() != id)
                    continue;

                if (parameters == nullptr)
                    parameters = plugin->createNewChildElement ("Parameters");

                // not user text: DAWproject's names
                auto* parameter = addParameter (*parameters, "RealParameter", elementID + "p" + curve.parameter, curve.parameter);
                parameter->setAttribute ("parameterID", curve.parameter.getIntValue());
                parameter->setAttribute ("unit", "normalized");
                parameter->setAttribute ("min", "0");
                parameter->setAttribute ("max", "1");
            }

            auto* enabled = addParameter (*plugin, "Enabled", elementID + "e", "On/Off"); // not user text: DAWproject's names
            enabled->setAttribute ("value", (bool) device.getValue (schema::deviceOff) ? "false" : "true");

            if (preset.isEmpty())
            {
                leftOut.addIfNotAlreadyThere (words::dawProject::pluginSettings (device.getValue (schema::pluginName).toString()));
                return;
            }

            const auto path = "plugins/" + elementID + ".vstpreset"; // not user text: DAWproject's names
            plugin->createNewChildElement ("State")->setAttribute ("path", path);
            content.blobs.emplace_back (path, preset);
        }

        // Its state as the song keeps it, a VST3's preset file (sandbox/core/Vst3State.h): what DAWproject holds of a VST3
        // too. None for a state that isn't one (it never loaded here).
        static juce::MemoryBlock takePreset (const ElementTree& device)
        {
            if (auto bytes = readBytes (device.getValue (schema::pluginState).toString());
                bytes.has_value() && sandbox::readVst3Preset (*bytes).has_value())
                return std::move (*bytes);

            return {};
        }

        void writeMaster (juce::XmlElement& structure)
        {
            const auto& master = songTracks.master;
            auto* element = structure.createNewChildElement ("Track");
            element->setAttribute ("contentType", "audio notes");
            element->setAttribute ("loaded", "true");
            element->setAttribute ("id", "tmaster");
            element->setAttribute ("name", "Master");

            auto* channel = element->createNewChildElement ("Channel");
            channel->setAttribute ("audioChannels", 2);
            channel->setAttribute ("role", "master");
            channel->setAttribute ("solo", "false");
            channel->setAttribute ("id", channelID (0));
            writeDevices (*channel, master.id, words::dawProject::theMaster);
            addParameter (*channel, "Mute", "cmasterm", "Mute")->setAttribute ("value", "false"); // not user text: DAWproject's names
            addPan (*channel, "cmasterp", readAsWritten (master.pan));
            addVolume (*channel, "cmasterv", toLinear (master.volume));

            auto* lane = lanes->createNewChildElement ("Lanes");
            lane->setAttribute ("track", "tmaster");
            lane->setAttribute ("id", "lmaster");
            writeAutomation (*lane, master, channelID (0));

            if (lane->getNumChildElements() == 0)
                lanes->removeChildElement (lane, true);
        }

        //==============================================================================
        void writeLanes (const TrackValue& track, std::uint64_t id, const juce::String& trackElementID)
        {
            auto* lane = lanes->createNewChildElement ("Lanes");
            lane->setAttribute ("track", trackElementID);
            lane->setAttribute ("id", "l" + juce::String ((juce::int64) id));
            auto* clips = lane->createNewChildElement ("Clips");
            clips->setAttribute ("id", "k" + juce::String ((juce::int64) id));

            // Its clips by their IDs (Clips.h), in the order the track holds them.
            for (const auto& clip : getClipValues (song, TrackID::fromRaw (id)))
            {
                if (clip.isAudio())
                    writeAudioClip (*clips, clip);
                else
                    writeMidiClip (*clips, clip);
            }

            writeAutomation (*lane, track, channelID (id));
        }

        void writeMidiClip (juce::XmlElement& clips, const ClipValue& clip)
        {
            const auto id = juce::String ((juce::int64) clip.id.getRaw());
            auto* element = clips.createNewChildElement ("Clip");
            element->setAttribute ("time", number (clip.start.inBeats()));
            element->setAttribute ("duration", number (clip.length.inBeats()));
            element->setAttribute ("playStart", number (clip.offset.inBeats()));
            element->setAttribute ("name", getClipName (song, clip));

            if (clip.muted)
                element->setAttribute ("enable", "false");

            auto* notes = element->createNewChildElement ("Notes");
            notes->setAttribute ("id", "n" + id);

            // Its notes as the song holds them (Notes.h), each where it is among the clip's notes, as DAWproject counts them.
            const auto clipID = clip.id;
            const auto contentStart = getContentStart (clip);

            for (const auto& note : getClipNotes (song, clipID))
            {
                if (note.muted || note.slide || note.portamento)
                    leftOut.addIfNotAlreadyThere (words::dawProject::notesMuteSlideGlide);

                if (note.muted || note.slide)
                    continue;

                auto* written = notes->createNewChildElement ("Note");
                written->setAttribute ("time", number ((note.start - contentStart).inBeats()));
                written->setAttribute ("duration", number (note.length.inBeats()));
                written->setAttribute ("channel", note.channel - 1); // counted from 0 there
                written->setAttribute ("key", note.pitch);
                written->setAttribute ("vel", number (note.velocity / 127.0));
            }

            if (! getClipControls (song, clipID).empty())
                leftOut.addIfNotAlreadyThere (words::dawProject::clipsControllerEvents);
        }

        void writeAudioClip (juce::XmlElement& clips, const ClipValue& clip)
        {
            const auto& path = clip.sound.file;
            const auto file = readSongPath (path, song.getFile().getParentDirectory());
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            const auto reader = makeAudioReader (formats, file);

            if (reader == nullptr)
            {
                leftOut.addIfNotAlreadyThere (words::dawProject::fileMissing (file.getFileName()));
                return;
            }

            const auto start = clip.start.inBeats();
            const auto from = clip.fileStart;
            // Where its part ends, as Phazite plays it: one whose end is 0 (an empty file's, a part set to nothing, or a damaged
            // file's clip without one, which the song holds as its description's 0: ClipsValue.h, readClipValue()) plays nothing.
            const auto to = clip.fileEnd;
            const auto end = tempo.toBeats (tempo.toSamples (start) + (to - from));

            auto* element = clips.createNewChildElement ("Clip");
            element->setAttribute ("time", number (start));
            element->setAttribute ("duration", number (end - start));
            element->setAttribute ("contentTimeUnit", "seconds");
            element->setAttribute ("playStart", number (from));
            element->setAttribute ("playStop", number (to));
            element->setAttribute ("fadeTimeUnit", "seconds");
            element->setAttribute ("fadeInTime", number (clip.fadeIn.seconds));
            element->setAttribute ("fadeOutTime", number (clip.fadeOut.seconds));
            element->setAttribute ("name", getClipName (song, clip));

            if (clip.muted)
                element->setAttribute ("enable", "false");

            auto* audio = element->createNewChildElement ("Audio");
            audio->setAttribute ("channels", (int) reader->numChannels);
            audio->setAttribute ("sampleRate", toWhole<int> (reader->sampleRate)); // a file's header says it
            audio->setAttribute ("duration", number ((double) reader->lengthInSamples / reader->sampleRate));
            audio->setAttribute ("id", "a" + juce::String ((juce::int64) clip.id.getRaw()));
            audio->createNewChildElement ("File")->setAttribute ("path", addAudioFile (file));
        }

        // A file's path in the zip: audio/ and its name, a number added where two files have one name.
        juce::String addAudioFile (const juce::File& file)
        {
            if (const auto found = audioFiles.find (file.getFullPathName()); found != audioFiles.end())
                return found->second;

            auto path = "audio/" + file.getFileName(); // not user text: DAWproject's names

            for (int n = 2;
                 std::any_of (audioFiles.begin(), audioFiles.end(), [&path] (const auto& entry) { return entry.second == path; }); ++n)
                // not user text: DAWproject's names
                path = "audio/" + file.getFileNameWithoutExtension() + " " + juce::String (n) + file.getFileExtension();

            audioFiles[file.getFullPathName()] = path;
            content.files.emplace_back (path, file);
            return path;
        }

        // The automation of a channel's fader (its volume and pan), of its sends' levels and of its VST3 plug-ins, as points on
        // its lanes.
        void writeAutomation (juce::XmlElement& lane, const TrackValue& track, const juce::String& channel)
        {
            const auto fader = track.fader.getRaw();
            std::set<std::uint64_t> pluginIDs, sendIDs;

            for (const auto& device : getDeviceOutline (song, track.id))
                if (! device.container.isValid() && isVst3 (device))
                    pluginIDs.insert (device.id.getRaw());

            for (const auto& send : getSendValues (song, track.id))
                sendIDs.insert (send.id.getRaw());

            const auto toGain = [] (float position) { return toLinear (faderPositionToDecibels (position)); };
            const auto toNormalized = [] (float position) { return (double) position; };

            // The song's curves in their order, each read as a value (Automation.h) for a channel it is of.
            for (const auto& curve : getCurveKeys (song))
            {
                const auto device = curve.device.getRaw();
                const auto& parameter = curve.parameter;
                juce::String target, unit;
                std::function<double (float)> toValue;

                if (device == fader && fader != 0 && (parameter == schema::faderVolume || parameter == schema::masterVolume))
                {
                    target = channel + "v", unit = "linear";
                    toValue = toGain;
                }
                else if (device == fader && fader != 0 && (parameter == schema::faderPan || parameter == schema::masterPan))
                {
                    target = channel + "p", unit = "normalized"; // a pan's position, as DAWproject's
                    toValue = toNormalized;
                }
                else if (sendIDs.count (device) > 0 && parameter == schema::sendLevelParameter)
                {
                    target = channel + "s" + juce::String ((juce::int64) device) + "v", unit = "linear"; // writeSends()' Volume
                    toValue = toGain;
                }
                else if (pluginIDs.count (device) > 0)
                {
                    target = "d" + juce::String ((juce::int64) device) + "p" + parameter, unit = "normalized";
                    toValue = toNormalized;
                }
                else
                {
                    continue;
                }

                auto* points = lane.createNewChildElement ("Points");
                points->setAttribute ("unit", unit);
                points->setAttribute ("id", "q" + target);
                points->createNewChildElement ("Target")->setAttribute ("parameter", target);
                writePoints (*points, getCurveValue (song, curve).value_or (CurveValue()), toValue, unit == "linear");
            }
        }

        // A curve's points as another DAW plays them: each with the value it has there, a straight line to the next in the
        // lane's unit (or held, a step at the next), and as many more along each of Phazite's lines as keep those straight
        // lines close to what Phazite plays there (engine/automation/Curve.h; the automation tolerances, above). Phazite's
        // line is straight along the control's travel: on a fader's travel that is no straight line in linear gain (known bug
        // 193: another DAW played other levels between the points), and a bent line is bent in any unit. Two points at one
        // beat are a jump, written so; a line bent all the way is a hold and a jump, at its end (held) or its start.
        static void writePoints (juce::XmlElement& points, const CurveValue& curve, const std::function<double (float)>& toValue,
                                 bool inDecibels)
        {
            std::vector<engine::CurvePoint> read;
            read.reserve (curve.points.size());

            for (const auto& point : curve.points)
                read.push_back ({ point.beat.inBeats(), point.position, point.curve });

            std::stable_sort (read.begin(), read.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
            const engine::Curve line (read);

            const auto add = [&points] (double beat, double value, bool held)
            {
                auto* element = points.createNewChildElement ("RealPoint");
                element->setAttribute ("time", number (beat));
                element->setAttribute ("value", number (value));
                element->setAttribute ("interpolation", held ? "hold" : "linear");
            };

            const auto isClose = [inDecibels] (double written, double played)
            {
                if (! inDecibels)
                    return std::abs (written - played) <= automationToleranceNormalized;

                const auto toDecibels = [] (double gain)
                { return gain > 0.0 ? std::max (automationFloorDb, 20.0 * std::log10 (gain)) : automationFloorDb; };
                return std::abs (toDecibels (written) - toDecibels (played)) <= automationToleranceDb;
            };

            // Points along a line from one beat to another, each value as Phazite plays it there: none where a straight line
            // keeps close, else the middle, and as many on each half. A lambda handed itself, not a std::function that holds
            // it, which would allocate on libstdc++ for its references.
            const auto addAlong = [&isClose, &toValue, &line, &add] (const auto& self, double start, double startValue, double end,
                                                                     double endValue, int halvings) -> void
            {
                auto close = true;

                for (int k = 1; k < probesPerPiece && close; ++k)
                {
                    const auto along = (double) k / probesPerPiece;
                    close = isClose (startValue + (endValue - startValue) * along,
                                     toValue (line.getPositionAt (start + (end - start) * along)));
                }

                if (close || halvings >= maximumHalvings)
                    return;

                const auto middle = (start + end) / 2.0;
                const auto middleValue = toValue (line.getPositionAt (middle));
                self (self, start, startValue, middle, middleValue, halvings + 1);
                add (middle, middleValue, false);
                self (self, middle, middleValue, end, endValue, halvings + 1);
            };

            for (size_t i = 0; i < read.size(); ++i)
            {
                const auto& from = read[i];
                const auto hasLine = i + 1 < read.size() && read[i + 1].beat > from.beat;
                const auto held = hasLine && from.curve >= 1.0f;
                add (from.beat, toValue (from.position), held);

                if (! hasLine || held)
                    continue;

                const auto& to = read[i + 1];

                if (from.curve <= -1.0f)
                    add (from.beat, toValue (to.position), false); // it jumps as it starts, and holds there
                else
                    addAlong (addAlong, from.beat, toValue (from.position), to.beat, toValue (to.position), 0);
            }
        }
    };
} // namespace

DawProjectContent describeDawProject (const Song& song, const juce::String& title, const juce::String& comment)
{
    JUCE_ASSERT_MESSAGE_THREAD
    DawProjectContent content;
    Writer writer { song, content };
    writer.write (title, comment);
    return content;
}

namespace
{
    // What the tests have called before each part of a file the archive copies (setArchivePartSeam()).
    std::function<void (const std::function<bool()>&)> archivePartSeam;

    // The CRC-32 a zip keeps of each entry (ISO 3309's, as zlib's crc32()), taken on from what it was for the bytes before.
    std::uint32_t continueCrc (std::uint32_t crc, const void* data, size_t numBytes)
    {
        static const auto table = []
        {
            std::array<std::uint32_t, 256> values {};

            for (std::uint32_t n = 0; n < 256; ++n)
            {
                auto c = n;

                for (int k = 0; k < 8; ++k)
                    c = (c & 1) != 0 ? 0xedb88320u ^ (c >> 1) : c >> 1;

                values[n] = c;
            }

            return values;
        }();

        crc = ~crc;

        for (const auto byte : std::span (static_cast<const std::uint8_t*> (data), numBytes))
            crc = table[(crc ^ byte) & 0xffu] ^ (crc >> 8);

        return ~crc;
    }

    //==============================================================================
    // A zip written as it goes, in place of JUCE's ZipFile::Builder, which holds each entry whole in memory before it writes
    // it, can't be stopped, and goes on past a write that failed: an entry packed with deflate from memory (a text, a
    // preset), or a file from the disk stored as it is, a part at a time, its CRC and sizes written into its header once it
    // is all there; then the central directory. Sizes and places in 32 bits, without ZIP64, as JUCE's (checkArchiveFits()).
    // Each part of a file waits for shouldStop to say go on. JUCE workaround W41 (docs/juce-workarounds.md).
    class ArchiveWriter
    {
    public:
        ArchiveWriter (juce::FileOutputStream& stream, const std::function<bool()>& stop)
            : out (stream),
              shouldStop (stop)
        {
        }

        bool addPacked (const juce::String& path, const void* data, size_t numBytes, juce::Time time)
        {
            juce::MemoryOutputStream packed;

            {
                juce::GZIPCompressorOutputStream compressor (packed, 9, juce::GZIPCompressorOutputStream::windowBitsRaw);

                // Nothing written for nothing (the compressor takes no empty buffer): it packs it all the same.
                if (numBytes > 0 && ! compressor.write (data, numBytes))
                    return false;

                compressor.flush();
            }

            Entry entry { path,
                          time,
                          deflated,
                          continueCrc (0, data, numBytes),
                          (juce::int64) packed.getDataSize(),
                          (juce::int64) numBytes,
                          out.getPosition() };
            return writeHeader (entry) && out.write (packed.getData(), packed.getDataSize()) && keep (entry);
        }

        bool addStored (const juce::String& path, const juce::File& source)
        {
            juce::FileInputStream in (source);

            if (in.failedToOpen())
                return false;

            Entry entry { path, source.getLastModificationTime(), stored, 0, 0, 0, out.getPosition() };

            if (! writeHeader (entry))
                return false;

            juce::HeapBlock<char> part (partBytes);

            for (;;)
            {
                if (archivePartSeam != nullptr)
                    archivePartSeam (shouldStop);

                if (isStopped())
                    return false;

                const auto numRead = in.read (part, partBytes);

                if (numRead < 0)
                    return false;

                if (numRead == 0)
                    break;

                entry.crc = continueCrc (entry.crc, part, (size_t) numRead);
                entry.size += numRead;

                if (entry.size > maxArchiveBytes || ! out.write (part, (size_t) numRead))
                    return false;
            }

            // Its CRC and sizes into its header, now that they are known.
            entry.packedSize = entry.size;
            const auto end = out.getPosition();
            return out.setPosition (entry.offset + 14) && writeSizes (entry) && out.setPosition (end) && keep (entry);
        }

        // The central directory, and its end.
        bool finish()
        {
            const auto start = out.getPosition();
            auto ok = true;

            for (const auto& entry : entries)
            {
                ok = out.writeInt (0x02014b50) && out.writeShort (versionNeeded) && writeFlagsTo (entry) && out.writeShort (0)
                     && out.writeShort (0) && out.writeShort (0) && out.writeInt (0) && out.writeInt ((int) (std::uint32_t) entry.offset)
                     && writePath (entry) && ok;
            }

            const auto end = out.getPosition();
            ok = out.writeInt (0x06054b50) && out.writeShort (0) && out.writeShort (0) && out.writeShort ((short) entries.size())
                 && out.writeShort ((short) entries.size()) && out.writeInt ((int) (std::uint32_t) (end - start))
                 && out.writeInt ((int) (std::uint32_t) start) && out.writeShort (0) && ok;

            out.flush();
            return ok && out.getStatus().wasOk();
        }

        bool isStopped() const { return shouldStop != nullptr && shouldStop(); }

    private:
        static constexpr short stored = 0, deflated = 8;
        static constexpr short versionNeeded = 20; // 2.0: deflate
        static constexpr int partBytes = 1 << 20;

        struct Entry
        {
            juce::String path;
            juce::Time time;
            short method = stored;
            std::uint32_t crc = 0;
            juce::int64 packedSize = 0, size = 0, offset = 0;
        };

        juce::FileOutputStream& out;
        const std::function<bool()>& shouldStop;
        std::vector<Entry> entries;

        bool keep (const Entry& entry)
        {
            entries.push_back (entry);
            return true;
        }

        // From the version needed on, as a local header and the central directory have them: the version, the flags (the
        // path in UTF-8), the method, the time and date (as MS-DOS keeps them), the CRC, the sizes and the path's length,
        // and no extra field.
        bool writeFlagsTo (const Entry& entry)
        {
            const auto& t = entry.time;
            return out.writeShort (versionNeeded) && out.writeShort ((short) (1 << 11)) && out.writeShort (entry.method)
                   && out.writeShort ((short) ((t.getSeconds() / 2) + (t.getMinutes() << 5) + (t.getHours() << 11)))
                   && out.writeShort ((short) (t.getDayOfMonth() + ((t.getMonth() + 1) << 5) + ((t.getYear() - 1980) << 9)))
                   && writeSizes (entry) && out.writeShort ((short) getBytes (entry.path).size()) && out.writeShort (0);
        }

        bool writeSizes (const Entry& entry)
        {
            return out.writeInt ((int) entry.crc) && out.writeInt ((int) (std::uint32_t) entry.packedSize)
                   && out.writeInt ((int) (std::uint32_t) entry.size);
        }

        bool writePath (const Entry& entry) { return out.write (getBytes (entry.path).data(), getBytes (entry.path).size()); }

        bool writeHeader (const Entry& entry) { return out.writeInt (0x04034b50) && writeFlagsTo (entry) && writePath (entry); }
    };
} // namespace

void setArchivePartSeam (std::function<void (const std::function<bool()>&)> seam)
{
    archivePartSeam = std::move (seam);
}

juce::Result writeDawProject (DawProjectContent& content, const juce::File& bouncesFolder, const juce::File& file,
                              const std::function<bool()>& shouldStop)
{
    // Each bounce's clip as long as its file: its length in seconds, and in beats from the song's start.
    for (const auto& [track, clip] : content.bounces)
    {
        const auto bounce = bouncesFolder.getChildFile (juce::String ((juce::int64) track.getRaw()) + ".wav");
        juce::WavAudioFormat wav;
        const auto reader = makeAudioReader (wav, std::make_unique<juce::FileInputStream> (bounce));

        if (reader == nullptr)
            return juce::Result::fail (words::dawProject::couldntReadBounce);

        const auto seconds = (double) reader->lengthInSamples / reader->sampleRate;
        clip->setAttribute ("duration", number (content.tempo.toBeats (seconds)));
        clip->setAttribute ("playStop", number (seconds));

        if (auto* audio = clip->getChildByName ("Audio"))
            audio->setAttribute ("duration", number (seconds));

        content.files.emplace_back ("bounces/" + bounce.getFileName(), bounce); // not user text: DAWproject's names
    }

    // project.xml and metadata.xml, the files (stored: audio barely compresses) and the presets; refused at once if the archive
    // wouldn't fit what the zip writer holds. JUCE workaround W41 (docs/juce-workarounds.md).
    const auto now = juce::Time::getCurrentTime();
    std::vector<ArchiveEntry> entries;
    std::vector<juce::String> texts;

    for (const auto* xml : { content.project.get(), content.metadata.get() })
    {
        texts.push_back (xml->toString());
        entries.push_back ({ texts.size() == 1 ? "project.xml" : "metadata.xml", (juce::int64) getBytes (texts.back()).size(), true });
    }

    for (const auto& [path, source] : content.files)
        entries.push_back ({ path, source.getSize(), false });

    for (const auto& [path, blob] : content.blobs)
        entries.push_back ({ path, (juce::int64) blob.getSize(), true });

    if (const auto fits = checkArchiveFits (entries); fits.failed())
        return fits;

    // Into a temporary file next to it, which takes its place once complete, and goes if it never does.
    const auto failed = juce::Result::fail (::phazite::text::model::playback::renders::couldntWrite (file.getFileName()));
    file.getParentDirectory().createDirectory();
    juce::TemporaryFile temporary (file);

    {
        juce::FileOutputStream out (temporary.getFile());

        if (! out.openedOk())
            return failed;

        ArchiveWriter archive (out, shouldStop);
        auto written = true;

        for (size_t i = 0; i < texts.size() && written; ++i)
            written = archive.addPacked (entries[i].path, getBytes (texts[i]).data(), getBytes (texts[i]).size(), now);

        for (size_t i = 0; i < content.files.size() && written; ++i)
            written = archive.addStored (content.files[i].first, content.files[i].second);

        for (size_t i = 0; i < content.blobs.size() && written; ++i)
            written = archive.addPacked (content.blobs[i].first, content.blobs[i].second.getData(), content.blobs[i].second.getSize(), now);

        if (! written || ! archive.finish())
            return archive.isStopped() ? juce::Result::fail (words::exports::cancelled) : failed;
    }

    // A file that grew while it was packed could still take it past: never one that says it worked.
    if (temporary.getFile().getSize() > maxArchiveBytes)
        return checkArchiveFits ({ { "the archive", temporary.getFile().getSize(), false } }); // not user text: a size's entry, never shown

    if (! temporary.overwriteTargetFileWithTemporary())
        return juce::Result::fail (words::exports::couldntReplace (file.getFileName()));

    return juce::Result::ok();
}

juce::Result checkDawProjectFits (const DawProjectContent& content, double bounceSeconds)
{
    std::vector<ArchiveEntry> entries;

    for (const auto& [xml, path] :
         { std::pair { content.project.get(), "project.xml" }, std::pair { content.metadata.get(), "metadata.xml" } })
        entries.push_back ({ path, xml != nullptr ? (juce::int64) getBytes (xml->toString()).size() : 0, true });

    for (const auto& [path, source] : content.files)
        entries.push_back ({ path, source.getSize(), false });

    for (const auto& [path, blob] : content.blobs)
        entries.push_back ({ path, (juce::int64) blob.getSize(), true });

    // A bounce's WAV file: its header and its samples, two channels of four bytes, at most.
    const auto bounceBytes = (juce::int64) 4096 + (juce::int64) std::ceil (std::max (0.0, bounceSeconds) * bounceRate) * 2 * 4;

    for (const auto& [track, clip] : content.bounces)
        entries.push_back (
            { "bounces/" + juce::String ((juce::int64) track.getRaw()) + ".wav", bounceBytes, false }); // not user text: DAWproject's names

    return checkArchiveFits (entries);
}

juce::Result checkArchiveFits (const std::vector<ArchiveEntry>& entries)
{
    // What the writer writes for each entry: its local header (30 bytes and its path), what it holds, packed at most as large
    // as deflate's bound (zlib's deflateBound()), and its place in the central directory (46 bytes and its path again); and
    // the directory's end, 22 bytes.
    juce::int64 total = 22;

    for (const auto& entry : entries)
    {
        const auto bytes = std::max ((juce::int64) 0, entry.bytes);
        const auto held = entry.packed ? bytes + (bytes >> 12) + (bytes >> 14) + (bytes >> 25) + 13 : bytes;
        total += 30 + 46 + 2 * (juce::int64) getBytes (entry.path).size() + held;
    }

    if ((int) entries.size() > maxArchiveEntries)
        return juce::Result::fail (words::dawProject::tooManyFiles (juce::String ((int) entries.size()), juce::String (maxArchiveEntries)));

    if (total > maxArchiveBytes)
        return juce::Result::fail (words::dawProject::tooLarge (
            ::phazite::text::units::bytes::gigabytes (juce::String ((double) total / (1024.0 * 1024.0 * 1024.0), 1))));

    return juce::Result::ok();
}

//==============================================================================
namespace
{
    constexpr int bounceBlockSize = 512;

    // A song exported as a DAWproject: its bounces rendered into a temporary folder, then the zip written, on the render's
    // thread; what came of it told on the message thread.
    class DawProjectExport final : public ProgressItem
    {
    public:
        DawProjectExport (Song& s, juce::File f, juce::String t, std::function<void (const juce::Result&)> callback)
            : song (s),
              file (std::move (f)),
              title (std::move (t)),
              onFinished (std::move (callback)),
              alive (std::make_shared<DawProjectExport*> (this))
        {
        }

        ~DawProjectExport() override
        {
            alive = nullptr;  // no call back from here on
            cancelled = true; // an archive being written stops soon
            render = nullptr; // cancels what is left, and waits for its thread
            ownPlugins = nullptr;
            ownInstruments = nullptr;
            bouncesFolder.deleteRecursively();
        }

        void start (PluginHost* pluginHost, const juce::String& comment)
        {
            JUCE_ASSERT_MESSAGE_THREAD
            auto* session = findSession (song);
            PluginInstances* instances = session != nullptr ? &session->getPlugins() : nullptr;

            // The plug-ins' states as they are now, which the song's VST3s go in with as their preset files. An old
            // version's song holds them as they were then.
            if (session != nullptr)
                song.storeDeviceStates();

            // A song no session plays (an old version's): its samplers' instruments loaded first, in the background, by loads of
            // its own (the message thread reads no recording: SamplerInstruments.h, OwnInstrumentLoads), then its plug-ins.
            if (session == nullptr)
            {
                ownInstruments = std::make_unique<OwnInstrumentLoads> (song);
                ownInstruments->whenLoaded ([this, pluginHost, comment] { openPlugins (pluginHost, comment); });
                return;
            }

            begin (instances, comment);
        }

        void openPlugins (PluginHost* pluginHost, const juce::String& comment)
        {
            // Its plug-ins in instances of its own, in the background, opened there too (the review of known bug 166: the
            // render's start opened each while the message thread waited), the export begun once they are in, each played
            // whole from its first block (not faded in as live playback does one that comes in late).
            if (pluginHost != nullptr)
            {
                ownPlugins = std::make_unique<PluginInstances> (song, *pluginHost, bounceRate);
                ownPlugins->sync();
                ownPlugins->whenLoaded (
                    [this, comment]
                    {
                        ownPlugins->forgetJoinsLate();
                        begin (ownPlugins.get(), comment);
                    });
                return;
            }

            begin (nullptr, comment);
        }

        void begin (PluginInstances* instances, const juce::String& comment)
        {
            auto* session = findSession (song);
            content = describeDawProject (song, title, comment);
            std::vector<OfflineRender::Job> jobs;
            const auto end = toSeconds (song, getSongEnd (song));

            // Refused before anything is rendered, where it wouldn't fit what the zip writer holds (JUCE workaround W41).
            if (const auto fits = checkDawProjectFits (content, end + tailSeconds); fits.failed())
            {
                juce::MessageManager::callAsync (
                    [weakAlive = std::weak_ptr<DawProjectExport*> (alive), fits]
                    {
                        if (const auto locked = weakAlive.lock())
                            (*locked)->finish (fits);
                    });
                return;
            }

            for (const auto& [track, clip] : content.bounces)
                jobs.push_back ({ bouncesFolder.getChildFile (juce::String ((juce::int64) track.getRaw()) + ".wav"), end, tailSeconds,
                                  SongPlayer::RenderOf { (std::int64_t) track.getRaw(), true, std::nullopt } });

            if (! jobs.empty())
            {
                bouncesFolder.createDirectory();

                if (session != nullptr && isSongPlaying (song))
                    stopAndReturn (song);
            }

            // The bounces' clips' renders that aren't there yet made on the render's thread first (OfflineRender.h).
            const OfflineRender::Setup setup { .session = jobs.empty() ? nullptr : session,
                                               .makePlayer = [this, instances] { return std::make_unique<SongPlayer> (song, instances); },
                                               .clipsOf = jobs.empty() ? nullptr : &song,
                                               .numThreads = session != nullptr ? session->getHost().getNumThreads() : 1,
                                               .sampleRate = bounceRate,
                                               .blockSize = bounceBlockSize,
                                               .background = session == nullptr,
                                               .notices =
                                                   ownInstruments != nullptr ? ownInstruments->describeFailed() : juce::StringArray() };

            render = std::make_unique<OfflineRender> (
                setup, jobs, OfflineRender::Rendered(),
                [this, weakAlive = std::weak_ptr<DawProjectExport*> (alive)] (const juce::Result& rendered)
                {
                    // On the render's thread, once the bounces are: the zip, which
                    // stops between two parts of a file once this is cancelled.
                    const auto result =
                        rendered.wasOk() ? writeDawProject (content, bouncesFolder, file, [this] { return cancelled.load(); }) : rendered;
                    juce::MessageManager::callAsync (
                        [weakAlive, result]
                        {
                            if (const auto locked = weakAlive.lock())
                                (*locked)->finish (result);
                        });
                });
        }

        float getProgress() const override { return render != nullptr ? render->getProgress() : 0.0f; }
        juce::String getTitle() const override { return words::dawProject::exporting (title); }
        std::optional<RenderWait> getWait() const override { return render != nullptr ? render->findWait() : std::nullopt; }

    private:
        Song& song;
        const juce::File file;
        const juce::String title;
        const std::function<void (const juce::Result&)> onFinished;
        std::shared_ptr<DawProjectExport*> alive;
        const juce::File bouncesFolder = getTemporaryFolder().getNonexistentChildFile ("Phazite DAWproject", {}, false);
        DawProjectContent content;
        std::atomic<bool> cancelled { false };              // what the archive's write asks, on the render's thread
        std::unique_ptr<OwnInstrumentLoads> ownInstruments; // an old version's: what it loads, which goes after the render
        std::unique_ptr<PluginInstances> ownPlugins;        // goes after the render that plays them
        std::unique_ptr<OfflineRender> render;

        void finish (const juce::Result& result)
        {
            render = nullptr; // the project plays its plug-ins again
            ownPlugins = nullptr;

            if (const auto callback = onFinished; callback != nullptr)
                callback (result); // last: it may delete this
        }
    };
} // namespace

std::unique_ptr<ProgressItem> startDawProjectExport (Song& song, PluginHost* pluginHost, const juce::File& file, const juce::String& title,
                                                     const juce::String& comment, std::function<void (const juce::Result&)> onFinished)
{
    auto exporting = std::make_unique<DawProjectExport> (song, file, title, std::move (onFinished));
    exporting->start (pluginHost, comment);
    return exporting;
}

juce::StringArray importDawProjectAsNew (Song& song, const DawProjectFile& in, const UnpackedAudio& beside)
{
    // Moved by a rename, as the folder it was unpacked into is on the project's drive.
    const auto folder = song.getFile().getSiblingFile ("Audio");
    folder.createDirectory();
    UnpackedAudio moved;

    for (const auto& [path, unpacked] : beside.files)
    {
        const auto target = folder.getNonexistentChildFile (unpacked.getFileNameWithoutExtension(), unpacked.getFileExtension(), false);

        if (unpacked.moveFileTo (target))
        {
            moved.files.emplace (path, target);
            moved.made.push_back (target);
        }
    }

    const auto notTaken = takeDawProject (song, in, moved);
    forgetUnusedAudio (moved, song);
    return notTaken;
}

bool importDawProjectAsBranch (ProjectContext& context, std::shared_ptr<const DawProjectFile> in,
                               const std::function<void (std::function<void (bool saved)>)>& saveProjectThen, ImportDone done)
{
    auto* history = getVersionHistory (context);
    auto* open = findSong (context);
    const auto* version = history != nullptr && in != nullptr ? history->findVersion (in->fromVersion) : nullptr;
    const auto refuse = [&done] (const juce::String& why)
    {
        if (done != nullptr)
            done (false, { why });

        return false;
    };

    if (open == nullptr || version == nullptr || in == nullptr || in->project == nullptr)
        return refuse (words::dawProject::notFromVersion);

    // Now left on its branch, never a version open in its place (docs/design/versions.md: A version open).
    if (! backToNow (context))
        return refuse (whyNotBackToNow (context));

    if (const auto whyNot = whyNotSwitchBranch (context); whyNot.isNotEmpty())
        return refuse (whyNot);

    if (! canSwitchBranch (context))
        return refuse (words::dawProject::notWhileBusy);

    // In steps, the window held from the first to the last (known bug 126): the version's song read on the history's thread;
    // made a song of its own here, with what came back taken in (its audio copied into the project); split and kept on the
    // history's thread; a branch from the version, with it, made here; and the switch to it, read there and made here, as any
    // switch is. What it adds takes IDs past the open song's, which no other branch has. A branch made is taken away again if
    // the switch doesn't finish, so that a cancelled import leaves nothing; done is told what came of it once it is over.
    struct Import
    {
        juce::StringArray said;
        juce::String branch;

        // Its audio, unpacked on the history's thread (known bug 126's review): what came of it, once it has, and whether to
        // stop, or to take it back as soon as it is done (an import cancelled or failed meanwhile).
        std::mutex lock;
        UnpackedAudio audio;
        bool unpacked = false, takeBack = false;
        std::atomic<bool> stop { false };
    };

    auto import = std::make_shared<Import>();
    const auto fromVersion = version->id;

    const auto takeInSong = [&context, in, import, fromVersion] (std::optional<SongState> state) -> VersionHistory::Taken
    {
        auto* reading = getVersionHistory (context);
        auto* songNow = findSong (context);
        const auto song = state.has_value() && songNow != nullptr
                              ? makeSong (std::move (*state), songNow->getFile(), songNow->getCacheFolder())
                              : nullptr;

        if (reading == nullptr || song == nullptr)
            return VersionHistory::Taken::refused (words::dawProject::versionUnreadable);

        countIDsFrom (*song, std::max (findNextID (*song), findNextID (*songNow)));
        import->said = takeDawProject (*song, *in, import->audio); // unpacked already: nothing more on this thread

        return VersionHistory::Taken::readAgain (
            [&context, import, fromVersion, taken = getSongState (*song), store = reading->getStore()]() -> VersionHistory::TakeIn
            {
                const auto pieces = splitSong (taken); // cut from its state, on the history's thread
                const auto kept = store->writeSong (pieces);
                store->getPieces().closeFiles();

                return [&context, import, fromVersion, kept, piece = pieces.song]() -> VersionHistory::Taken
                {
                    auto* making = getVersionHistory (context);

                    if (making == nullptr)
                        return false;

                    import->branch = kept ? making->makeBranchWithSong (fromVersion, piece) : juce::String();
                    auto plan = making->prepareSwitch (import->branch, true);

                    if (! plan.has_value())
                        return VersionHistory::Taken::refused (words::dawProject::noBranch);

                    return VersionHistory::Taken::readAgain (
                        [&context, plan = *plan, store = making->getStore()]() -> VersionHistory::TakeIn
                        {
                            auto read = std::make_shared<VersionHistory::SwitchRead> (VersionHistory::readSwitch (*store, plan));
                            return takeInSwitch (context, plan, read, 2);
                        });
                };
            });
    };

    // How far its unpacking is, for the progress window.
    const auto progress = std::make_shared<std::atomic<float>> (-1.0f);

    return startCommandRead (
        context, *history, words::dawProject::reading (getDisplayName (*version), in->file.getFileName()),
        [store = history->getStore(), piece = version->song, takeInSong, import, in, audioFolder = open->getFile().getSiblingFile ("Audio"),
         progress = progress]() -> VersionHistory::TakeIn
        {
            auto state = readCommitState (*store, piece);
            store->getPieces().closeFiles();
            auto audio = unpackDawProjectAudio (
                *in, audioFolder, [import] { return import->stop.load(); }, [progress] (float fraction) { *progress = fraction; });

            {
                const std::scoped_lock held (import->lock);
                import->audio = std::move (audio);
                import->unpacked = true;

                if (import->takeBack)
                    for (const auto& file : import->audio.made)
                        file.deleteFile();
            }

            return [takeInSong, state = std::move (state)] { return takeInSong (state); };
        },
        [&context, import, done, saveProjectThen] (bool did)
        {
            auto* historyNow = getVersionHistory (context);

            // The audio it unpacked that nothing plays taken away: all of it, where it didn't finish (as soon as it is done
            // unpacking, if it isn't yet).
            {
                import->stop = ! did;
                const std::scoped_lock held (import->lock);

                if (! import->unpacked)
                    import->takeBack = true;
                else if (auto* song = findSong (context); did && song != nullptr)
                    forgetUnusedAudio (import->audio, *song);
                else if (import->branch.isEmpty()) // else once the branch made, whose song names them, is gone (below)
                    for (const auto& file : import->audio.made)
                        file.deleteFile();
            }

            if (did)
                saveProjectThen (
                    [&context] (bool saved)
                    {
                        // As every switch: the branch's record names the song made for it until the project file holds it.
                        if (auto* now = getVersionHistory (context); now != nullptr && saved)
                            now->switchSaved();
                    });
            else if (historyNow != nullptr && import->branch.isNotEmpty())
                historyNow->whenNotCopying (
                    [&context, import]
                    {
                        auto* making = getVersionHistory (context);

                        if (making == nullptr)
                            return;

                        // Its audio only once nothing names it: the branch gone. One that can't go now (a commit being
                        // written) stays whole, with the audio it plays, which Clean Up can offer later; and is said.
                        if (making->deleteBranch (import->branch, true))
                        {
                            const std::scoped_lock held (import->lock);

                            for (const auto& file : import->audio.made)
                                file.deleteFile();
                        }
                        else
                        {
                            making->readingProblem = words::dawProject::branchStays;
                            making->tellNow();
                        }
                    });

            if (done != nullptr)
                done (did, did ? import->said : juce::StringArray (historyNow != nullptr ? historyNow->readingProblem : juce::String()));
        },
        progress);
}
} // namespace phazite
