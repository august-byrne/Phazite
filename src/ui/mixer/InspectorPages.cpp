// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InspectorPages.h"
#include "InspectorFields.h"
#include "InspectorPage.h"
#include "InspectorTrackPage.h"
#include "StripRows.h"
#include "devices/core/DeviceInfo.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/TimelineModel.h"
#include "model/automation/AutomationModel.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/chords/ChordModel.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "player/mixer/LevelSource.h"
#include "ui/components/ParameterText.h"
#include "ui/components/PictureList.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/CommandUI.h"
#include "ui/playlist/ChordLane.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/timeline/SongPlaceText.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/ui-playlist.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;
namespace units = ::phazite::text::units;

namespace
{
    namespace about = words::inspector::about;

    // The lowest and the highest of the items' values.
    template <typename Item, typename ValueOf>
    std::pair<double, double> findRange (const std::vector<Item>& items, ValueOf&& valueOf)
    {
        auto lowest = (double) valueOf (items.front()), highest = lowest;

        for (const auto& item : items)
        {
            lowest = std::min (lowest, (double) valueOf (item));
            highest = std::max (highest, (double) valueOf (item));
        }

        return { lowest, highest };
    }

    // The field shows the range of the items' values.
    template <typename Item, typename ValueOf>
    void showRange (MultiField& field, const std::vector<Item>& items, ValueOf&& valueOf)
    {
        const auto [lowest, highest] = findRange (items, valueOf);
        field.show (lowest, highest);
    }

    // A field of places in the song, as the rulers and the transport bar count them; and one of lengths from a place, which its
    // page moves as what it shows does.
    void setUpPlaceField (MultiField& field, const ProjectContext& context)
    {
        field.format = [&context] (double beat) { return formatExactBarPosition (getBars (context), BeatPosition::fromBeats (beat)); };
        field.parse = [&context] (const juce::String& text) -> std::optional<double>
        {
            const auto place = parseBarPosition (getBars (context), text);
            return place.has_value() ? std::optional (place->inBeats()) : std::nullopt;
        };
    }

    void setUpLengthField (MultiField& field, const ProjectContext& context, const BeatPosition& start)
    {
        field.format = [&context, &start] (double beats)
        { return formatSongLength (getBars (context), start, BeatDuration::fromBeats (beats)); };
        field.parse = [&context, &start] (const juce::String& text) -> std::optional<double>
        {
            const auto length = parseSongLength (getBars (context), text, start);
            return length.has_value() ? std::optional (length->inBeats()) : std::nullopt;
        };
    }

    // How long a fade is, in seconds, as a device's times are written and typed: in milliseconds, a longer one in seconds.
    const devices::ParameterInfo& getFadeInfo()
    {
        static const devices::ParameterInfo info { .id = "fade", // not user text: read by its unit alone
                                                   .name = {},
                                                   .minimum = 0.0f,
                                                   .maximum = 3600000.0f,
                                                   .unit = devices::Unit::milliseconds };
        return info;
    }

    juce::String formatFade (double seconds)
    {
        const auto milliseconds = (float) (seconds * 1000.0);
        return milliseconds < 0.05f ? juce::String (units::milliseconds (std::string_view ("0")))
                                    : formatParameterValue (getFadeInfo(), milliseconds);
    }

    std::optional<double> parseFade (const juce::String& text)
    {
        const auto milliseconds = parseParameterValue (getFadeInfo(), text);
        return milliseconds.has_value() ? std::optional (*milliseconds / 1000.0) : std::nullopt;
    }

    //==============================================================================
    // Several tracks: what they share, each changed by as much, so that their balance stays, or set alike. What only one has at
    // a time (its instrument, its effects, where it goes) is that one's page.
    struct TracksPage : public InspectorPage
    {
        TracksPage (CommandBridge& bridge, ProjectContext& c, std::vector<TrackID> shown)
            : InspectorPage (words::inspector::texts::tracks),
              commands (bridge),
              context (c),
              tracks (std::move (shown))
        {
            title.letChooseColour (words::inspector::tooltips::theTracksColors,
                                   [this] (juce::Component& mark)
                                   {
                                       showColourMenu (mark, title.getColour(),
                                                       [&projectContext = context, shownTracks = tracks] (TrackColourKey chosen)
                                                       { setTrackColours (projectContext, shownTracks, chosen); });
                                   });

            playsKey.setClickingTogglesState (false); // it shows what the song holds
            playsKey.setTooltip (words::inspector::tooltips::playsTheTracksOr);
            playsKey.onClick = [this] { commands.invoke ("track.mute"); }; // the selected tracks, which these are
            title.addAction (playsKey);

            for (auto* field : { &volumeField, &panField })
            {
                const auto property = field == &volumeField ? TrackProperty::volume : TrackProperty::pan;
                field->change = [this, property] (double amount) { changeTracks (context, tracks, property, amount); };
                field->set = [this, property] (double value)
                {
                    setTracksTo (context, tracks, property, value);
                    updateValues(); // which the song doesn't tell of
                };
            }

            volumeField.setTooltip (words::inspector::tooltips::theTracksVolumes);
            volumeField.format = [] (double dB) { return formatDecibels (dB); };
            volumeField.parse = [] (const juce::String& text) { return parseDecibels (text); };
            panField.setTooltip (words::inspector::tooltips::theTracksPans);
            panField.format = [] (double pan) { return formatPan (pan); };
            panField.parse = [] (const juce::String& text) { return parsePan (text); };

            for (const auto mode : { AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
                modeBox.addItem (getAutomationModeName (mode), (int) mode + 1);

            modeBox.setTitle (words::inspector::titles::automationMode);
            modeBox.setTooltip (::phazite::text::ui::playlist::playlistAutomation::header::modeTip);
            modeBox.onChange = [this]
            {
                for (const auto track : tracks)
                    setAutomationMode (context, track, (AutomationMode) (modeBox.getSelectedId() - 1));
            };

            addRow (words::inspector::rows::volume, volumeField);
            addRow (words::inspector::rows::pan, panField);
            startGroup();
            addRow (words::inspector::rows::automation, modeBox);
            refresh();
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::tracks)
                return false;

            tracks = selected.tracks;
            refresh();
            return true;
        }

        void refresh() override
        {
            juce::StringArray names;
            std::set<TrackColourKey> colours;
            std::set<AutomationMode> modes;

            for (const auto track : tracks)
            {
                if (const auto row = getTrackRow (context, track))
                {
                    names.add (row->name);
                    colours.insert (row->colour);
                    modes.insert (getAutomationMode (context, track));
                }
            }

            if (names.isEmpty())
                return;

            title.showName (about::tracks ((size_t) names.size()));
            title.setColour (*colours.begin());
            setAbout (text::joinList (names));
            modeBox.setSelectedId (modes.size() == 1 ? (int) *modes.begin() + 1 : 0, juce::dontSendNotification);
            updateValues();
        }

        // Their volumes and pans move as they play (automation), and their switches change nothing of the song.
        void updateValues() override
        {
            for (auto* field : { &volumeField, &panField })
            {
                std::vector<double> values;

                for (const auto track : tracks)
                    if (const auto value =
                            getTrackProperty (context, track, field == &volumeField ? TrackProperty::volume : TrackProperty::pan))
                        values.push_back (*value);

                // A silent track's volume isn't among the others', which move without it (changeTracks()).
                if (const auto isSilent = [] (double value) { return value <= LevelSource::silenceDb; };
                    field == &volumeField && ! std::all_of (values.begin(), values.end(), isSilent))
                    std::erase_if (values, isSilent);

                setRowVisible (*field, ! values.empty()); // plain folders alone have no pan

                if (! values.empty())
                    showRange (*field, values, [] (double value) { return value; });
            }

            playsKey.setToggleState (std::any_of (tracks.begin(), tracks.end(),
                                                  [this] (TrackID track)
                                                  {
                                                      const auto state = getMuteSolo (context, track);
                                                      return state.has_value() && ! state->muted;
                                                  }),
                                     juce::dontSendNotification);
        }

        CommandBridge& commands;
        ProjectContext& context;
        std::vector<TrackID> tracks;
        MultiField volumeField { context, words::inspector::rows::volume, -100.0, 6.0, 0.5, words::inspector::texts::changeVolume };
        MultiField panField { context, words::inspector::rows::pan, -1.0, 1.0, 0.01, words::inspector::texts::changePan };
        juce::ComboBox modeBox;
        PowerSwitch playsKey { words::inspector::titles::plays };
    };

    //==============================================================================
    // Clips: what they are called, where they are and how long, and whether they are aliases; of audio clips their gain, pitch
    // and fades too. Several share the fields and the switch, which act on all of them.
    struct ClipsPage : public InspectorPage
    {
        ClipsPage (CommandBridge& bridge, ProjectContext& c, std::vector<ClipID> shown)
            : InspectorPage (getKindOf (shown)),
              commands (bridge),
              context (c),
              clips (std::move (shown))
        {
            const auto setUp = [this] (MultiField& field, ClipProperty property, const juce::String& tooltip)
            {
                field.setTooltip (tooltip);
                field.change = [this, property] (double amount) { changeClips (context, clips, property, amount); };
                field.set = [this, property] (double value)
                {
                    setClipsTo (context, clips, property, value);
                    refresh();
                };
            };

            setUp (startField, ClipProperty::start, words::inspector::texts::whereTheClipsStart);
            setUpPlaceField (startField, context);
            setUp (lengthField, ClipProperty::length, words::inspector::texts::howLongTheClips);
            setUpLengthField (lengthField, context, start);

            setUp (gainField, ClipProperty::gain, words::inspector::texts::howLoudTheClips);
            gainField.format = [] (double dB) { return formatDecibels (dB); };
            gainField.parse = [] (const juce::String& text) { return parseDecibels (text); };

            setUp (pitchField, ClipProperty::pitch, words::inspector::texts::howFarTheClips);
            pitchField.format = [] (double semitones)
            {
                return units::semitones ((semitones > 0.0 ? "+" : "")
                                         + juce::String (semitones, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));
            };

            for (auto* field : { &fadeInField, &fadeOutField })
            {
                setUp (*field, field == &fadeInField ? ClipProperty::fadeIn : ClipProperty::fadeOut,
                       words::inspector::tooltips::howLongTheFade);
                field->format = [] (double seconds) { return formatFade (seconds); };
                field->parse = [] (const juce::String& text) { return parseFade (text); };
            }

            // Their key in the title, as a track's: lit, they play (the owner, 2026-12-20).
            playsKey.setClickingTogglesState (false); // it shows what the song holds
            playsKey.setTooltip (words::inspector::tooltips::playsTheClipsOr);
            playsKey.onClick = [this] { invokeOnClips ("edit.mute"); }; // Mute, one undo step, as the playlist's
            title.addAction (playsKey);

            // A name of their own, which the playlist shows over them; none, and each is called after its track.
            title.letRename (words::inspector::tooltips::aNameThePlaylist,
                             [this] (const juce::String& name)
                             {
                                 renameClips (context, clips, name);
                                 refresh();
                             });

            setUpValue (aliasesLabel);
            setButtonIntent (makeUniqueButton, ButtonIntent::act);
            makeUniqueButton.setTooltip (words::inspector::tooltips::makesTheClipsCopies);
            makeUniqueButton.onClick = [this] { invokeOnClips ("clip.makeUnique"); };

            // The fade shapes are commands, ticked for the shape the clips have.
            for (int i = 0; i < (int) std::size (fadeShapes); ++i)
                shapeBox.addItem (fadeShapes[i].name, i + 1);

            shapeBox.setTitle (words::inspector::titles::fadeShape);
            shapeBox.setTooltip (words::inspector::tooltips::howTheClipsFades);
            shapeBox.onChange = [this]
            {
                if (const auto index = shapeBox.getSelectedId() - 1; juce::isPositiveAndBelow (index, (int) std::size (fadeShapes)))
                    invokeOnClips (fadeShapes[index].command);
            };

            addRow (words::inspector::rows::starts, startField);
            addRow (words::inspector::rows::length, lengthField);
            startGroup();
            addRow (words::inspector::rows::gain, gainField);
            addRow (words::inspector::rows::pitch, pitchField);
            startGroup();
            addRow (words::inspector::rows::fadeIn, fadeInField);
            addRow (words::inspector::rows::fadeOut, fadeOutField);
            addRow (words::inspector::rows::fadeShape, shapeBox);
            startGroup();
            addRow (words::inspector::rows::aliases, aliasesLabel);
            addRow ({}, makeUniqueButton);
            refresh();
        }

        static juce::String getKindOf (const std::vector<ClipID>& shown)
        {
            return shown.size() == 1 ? words::inspector::texts::clip : words::inspector::texts::clips;
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::clips)
                return false;

            clips = selected.clips;
            setKind (getKindOf (clips));
            refresh();
            return true;
        }

        // A command that acts on the selected clips, with these selected.
        void invokeOnClips (const juce::String& id)
        {
            auto& selection = context.getSongSelection();

            if (selection.getClips() != clips)
            {
                selection.clear();

                for (const auto clip : clips)
                    selection.add (clip);
            }

            commands.invoke (id);
        }

        void refresh() override
        {
            std::vector<ClipInfo> infos;
            std::vector<AudioClipInfo> audio;

            for (const auto id : clips)
            {
                if (const auto info = getClip (context, id))
                    infos.push_back (*info);

                if (const auto info = getAudioClip (context, id))
                    audio.push_back (*info);
            }

            if (infos.empty())
                return;

            showNames (infos);
            showAbout (infos, audio.size());

            // Stepped by the time signature's beat where the earliest starts, as their text counts (an eighth in 6/8).
            const auto startOf = [] (const ClipInfo& info) { return info.range.getStart().inBeats(); };
            start = BeatPosition::fromBeats (findRange (infos, startOf).first);
            startField.setStep (getBeatLength (context, start).inBeats());
            lengthField.setStep (getBeatLength (context, start).inBeats());
            showRange (startField, infos, startOf);
            showRange (lengthField, infos, [] (const ClipInfo& info) { return info.range.getLength().inBeats(); });

            const auto allAudio = audio.size() == infos.size();

            if (allAudio)
            {
                showRange (gainField, audio, [] (const AudioClipInfo& info) { return info.gain; });
                showRange (pitchField, audio, [] (const AudioClipInfo& info) { return info.pitch; });
                showRange (fadeInField, audio,
                           [this] (const AudioClipInfo& info) { return getClipFadeSeconds (context, info.clip.id, true); });
                showRange (fadeOutField, audio,
                           [this] (const AudioClipInfo& info) { return getClipFadeSeconds (context, info.clip.id, false); });
            }

            for (auto* row : std::initializer_list<juce::Component*> { &gainField, &pitchField, &fadeInField, &fadeOutField, &shapeBox })
                setRowVisible (*row, allAudio);

            playsKey.setToggleState (! std::all_of (infos.begin(), infos.end(), [] (const ClipInfo& info) { return info.muted; }),
                                     juce::dontSendNotification);
            showAliases (infos);
            refreshShape();
        }

        // One clip's name, or how many there are. The field opens with the name of their own, if they share one, else with
        // nothing, over the name each is called after, or "Several names".
        void showNames (const std::vector<ClipInfo>& infos)
        {
            const auto& first = infos.front();
            const auto shown = infos.size() == 1 ? (first.name.isNotEmpty() ? first.name : juce::String (words::inspector::clips::clip))
                                                 : juce::String (words::inspector::clips::clipCount (infos.size()));
            const auto sameName = std::all_of (infos.begin(), infos.end(), [&first] (const ClipInfo& info)
                                               { return info.name == first.name && info.namedAfterTrack == first.namedAfterTrack; });
            title.showName (shown, sameName && ! first.namedAfterTrack ? first.name : juce::String(),
                            ! sameName              ? juce::String (words::inspector::clips::severalNames)
                            : first.namedAfterTrack ? juce::String (words::inspector::clips::tracksName (first.name))
                                                    : juce::String());
        }

        void showAbout (const std::vector<ClipInfo>& infos, size_t numAudio)
        {
            std::set<TrackID> tracks;

            for (const auto& info : infos)
                tracks.insert (info.track);

            const auto row = getTrackRow (context, infos.front().track);
            const auto isOne = infos.size() == 1, onOneTrack = tracks.size() == 1 && row.has_value();
            const auto what = numAudio == 0              ? juce::String (isOne ? about::midiClip : about::midiClips)
                              : numAudio == infos.size() ? juce::String (isOne ? about::audioClip : about::audioClips)
                                                         : juce::String (about::bothClips);
            setAbout (about::on (what, onOneTrack ? row->name : juce::String (about::tracks (tracks.size()))));
            title.setColour (onOneTrack ? std::optional (row->colour) : std::nullopt);
        }

        // How many other clips play what these play, which a change to these changes too.
        void showAliases (const std::vector<ClipInfo>& infos)
        {
            std::set<ClipID> others;
            auto linked = false;

            for (const auto& info : infos)
            {
                if (info.linked && others.count (info.id) == 0)
                {
                    const auto group = getLinkedClips (context, info.id);
                    others.insert (group.begin(), group.end());
                    linked = true;
                }
            }

            for (const auto id : clips)
                others.erase (id);

            aliasesLabel.setText (others.empty() ? juce::String (words::inspector::clips::onlyThese)
                                                 : juce::String (words::inspector::clips::others (others.size())),
                                  juce::dontSendNotification);
            setRowVisible (aliasesLabel, linked);
            setRowVisible (makeUniqueButton, linked);
        }

        void refreshShape()
        {
            auto ticked = 0;

            for (int i = 0; i < (int) std::size (fadeShapes) && context.getSongSelection().getClips() == clips; ++i)
                if (const auto* command = commands.getRegistry().find (fadeShapes[i].command))
                    if (command->isTicked != nullptr && command->isTicked())
                        ticked = i + 1;

            shapeBox.setSelectedId (ticked, juce::dontSendNotification);
        }

        void updateValues() override
        {
            if (shapeBox.isVisible() && ! shapeBox.isPopupActive())
                refreshShape();
        }

        struct FadeShape
        {
            text::Text name;
            const char* command;
            FadeCurve curve; // the curve its command gives the fades
        };

        static constexpr FadeShape fadeShapes[] = { { words::inspector::fadeShapes::linear, "clip.fadeLinear", linearFade },
                                                    { words::inspector::fadeShapes::convex, "clip.fadeConvex", convexFade },
                                                    { words::inspector::fadeShapes::concave, "clip.fadeConcave", concaveFade },
                                                    { words::inspector::fadeShapes::sCurve, "clip.fadeSCurve", sCurveFade } };

        // A fade shape's picture: a fade in across the box, its gain from the bottom to the top as the engine plays it
        // (getFadeGain()).
        static juce::Path drawFadeShape (int shape, juce::Rectangle<float> box)
        {
            constexpr int points = 24;
            const auto curve = fadeShapes[(size_t) juce::jlimit (0, (int) std::size (fadeShapes) - 1, shape)].curve;
            juce::Path picture;

            for (int i = 0; i <= points; ++i)
            {
                const auto along = (float) i / (float) points;
                const juce::Point<float> at { box.getX() + along * box.getWidth(),
                                              box.getBottom() - getFadeGain (curve, along) * box.getHeight() };

                if (i == 0)
                    picture.startNewSubPath (at);
                else
                    picture.lineTo (at);
            }

            return picture;
        }

        CommandBridge& commands;
        ProjectContext& context;
        std::vector<ClipID> clips;
        BeatPosition start; // the earliest clip's, where lengths are counted in bars
        MultiField startField { context, words::inspector::texts::starts, 0.0, 100000.0, 1.0, words::inspector::texts::moveClips };
        MultiField lengthField {
            context, words::inspector::texts::length, 0.0, 100000.0, 1.0, words::inspector::texts::changeClipLength
        }; // the model keeps a 64th at least
        MultiField gainField { context, words::inspector::texts::gain,          minClipGain, maxClipGain,
                               0.5,     words::inspector::texts::changeClipGain };
        MultiField pitchField { context, words::inspector::texts::pitch,          -maxClipPitch, maxClipPitch,
                                1.0,     words::inspector::texts::changeClipPitch };
        MultiField fadeInField { context, words::inspector::rows::fadeIn, 0.0, 3600.0, 0.01, words::inspector::texts::changeFadeIn };
        MultiField fadeOutField { context, words::inspector::rows::fadeOut, 0.0, 3600.0, 0.01, words::inspector::texts::changeFadeOut };
        PowerSwitch playsKey { words::inspector::titles::plays };
        PictureList shapeBox { drawFadeShape }; // each shape beside its picture
        juce::Label aliasesLabel;               // how many other clips play what these play
        juce::TextButton makeUniqueButton { words::inspector::texts::makeUnique };
    };

    //==============================================================================
    // Notes selected in the piano roll: where they start, how long they are, their pitch, velocity and MIDI channel, whether
    // they glide, and whether they play. Several share the fields, which act on all of them, as Bitwig's inspector edits notes.
    struct NotesPage : public InspectorPage
    {
        NotesPage (CommandBridge& bridge, ProjectContext& c, std::vector<NoteRef> shown)
            : InspectorPage (getKindOf (shown)),
              commands (bridge),
              context (c),
              notes (std::move (shown))
        {
            const auto setUp = [this] (MultiField& field, NoteProperty property, const juce::String& tooltip)
            {
                field.setTooltip (tooltip);
                field.change = [this, property] (double amount) { changeNotes (context, notes, property, amount); };
                field.set = [this, property] (double value)
                {
                    setNotesTo (context, notes, property, value);
                    refresh();
                };
            };

            setUp (startField, NoteProperty::start, words::inspector::texts::whereTheNotesStart);
            setUpPlaceField (startField, context);
            setUp (lengthField, NoteProperty::length, words::inspector::texts::howLongTheNotes);
            setUpLengthField (lengthField, context, start);

            setUp (pitchField, NoteProperty::pitch, words::inspector::texts::theNotesPitchDrag);
            pitchField.format = [] (double pitch) { return getPitchName ((int) std::lround (pitch)); };
            pitchField.parse = [] (const juce::String& text) { return parsePitch (text); };

            setUp (velocityField, NoteProperty::velocity, words::inspector::texts::howHardTheNotes);
            velocityField.format = [] (double velocity) { return juce::String ((int) std::lround (velocity)); };

            setUp (channelField, NoteProperty::channel, words::inspector::texts::theNotesMidiChannel);
            channelField.format = [] (double channel) { return juce::String ((int) std::lround (channel)); };

            // Their key in the title, as a clip's.
            playsKey.setClickingTogglesState (false); // it shows what the song holds
            playsKey.setTooltip (words::inspector::tooltips::playsTheNotesOr);
            playsKey.onClick = [this] { commands.invoke ("edit.mute"); }; // the selected notes, which these are
            title.addAction (playsKey);

            // Whether they glide, as the piano roll's menu of a note switches it: options, lit while every one of them has it.
            glide.slide.onClick = [this] { commands.invoke ("note.slide"); };
            glide.portamento.onClick = [this] { commands.invoke ("note.portamento"); };

            addRow (words::inspector::rows::starts, startField);
            addRow (words::inspector::rows::length, lengthField);
            startGroup();
            addRow (words::inspector::rows::pitch, pitchField);
            addRow (words::inspector::rows::velocity, velocityField);
            startGroup();
            addRow (words::inspector::rows::glide, glide);
            addRow (words::inspector::rows::channel, channelField);
            refresh();
        }

        static juce::String getKindOf (const std::vector<NoteRef>& shown)
        {
            return shown.size() == 1 ? words::inspector::texts::note : words::inspector::texts::notes;
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::notes)
                return false;

            notes = selected.notes;
            setKind (getKindOf (notes));
            refresh();
            return true;
        }

        void refresh() override
        {
            std::vector<NoteData> shown;
            std::set<ClipID> clips;

            for (const auto ref : notes)
            {
                if (const auto note = getNote (context, ref))
                {
                    shown.push_back (*note);
                    clips.insert (note->clip);
                }
            }

            if (shown.empty())
                return;

            const auto startOf = [] (const NoteData& note) { return note.start.inBeats(); };
            start = BeatPosition::fromBeats (findRange (shown, startOf).first);
            showRange (startField, shown, startOf);
            showRange (lengthField, shown, [] (const NoteData& note) { return note.length.inBeats(); });
            showRange (pitchField, shown, [] (const NoteData& note) { return note.pitch; });
            showRange (velocityField, shown, [] (const NoteData& note) { return note.velocity; });
            showRange (channelField, shown, [] (const NoteData& note) { return note.channel; });

            const auto all = [&shown] (auto&& has) { return std::all_of (shown.begin(), shown.end(), has); };
            playsKey.setToggleState (! all ([] (const NoteData& note) { return note.muted; }), juce::dontSendNotification);
            glide.slide.setToggleState (all ([] (const NoteData& note) { return note.slide; }), juce::dontSendNotification);
            glide.portamento.setToggleState (all ([] (const NoteData& note) { return note.portamento; }), juce::dontSendNotification);

            // In their clip, in its track's colour; or in how many.
            const auto clip = getNoteClip (context, shown.front().clip);
            const auto isOne = shown.size() == 1, inOneClip = clips.size() == 1 && clip.has_value();
            const auto where = inOneClip ? clip->name : juce::String (words::inspector::clips::clipCount (clips.size()));
            title.showName (isOne ? getPitchName (shown.front().pitch) : juce::String (words::inspector::notes::noteCount (shown.size())));
            title.setColour (clip.has_value() ? std::optional (clip->colour) : std::nullopt);
            setAbout (isOne ? about::noteIn (where) : about::notesIn (where));
        }

        // The two ways a note glides, side by side.
        struct GlideRow : public juce::Component
        {
            GlideRow()
            {
                slide.setTooltip (words::inspector::tooltips::slideNote);
                portamento.setTooltip (words::inspector::tooltips::portamentoNote);

                for (auto* button : { &slide, &portamento })
                {
                    setButtonIntent (*button, ButtonIntent::toggle);
                    addAndMakeVisible (button);
                }
            }

            void resized() override
            {
                auto area = getLocalBounds();
                slide.setBounds (area.removeFromLeft (std::min (slide.getBestWidthForHeight (getHeight()), area.getWidth() / 2)));
                area.removeFromLeft (Space::xs);
                portamento.setBounds (area);
            }

            juce::TextButton slide { words::inspector::notes::slide }, portamento { words::inspector::notes::portamento };
        };

        CommandBridge& commands;
        ProjectContext& context;
        std::vector<NoteRef> notes;
        BeatPosition start; // the earliest note's, where lengths are counted in bars
        MultiField startField { context, words::inspector::texts::starts, 0.0, 100000.0, 0.25, words::inspector::texts::moveNotes };
        MultiField lengthField {
            context, words::inspector::texts::length, 0.0, 1024.0, 0.25, words::inspector::texts::changeNoteLength
        }; // the model keeps a 64th at least
        MultiField pitchField { context, words::inspector::texts::pitch, 0.0, 127.0, 1.0, words::inspector::texts::transposeNotes };
        MultiField velocityField { context, words::inspector::texts::velocity, 1.0, 127.0, 1.0, words::inspector::texts::changeVelocity };
        MultiField channelField { context, words::inspector::texts::channel, 1.0, 16.0, 1.0, words::inspector::texts::changeChannel };
        PowerSwitch playsKey { words::inspector::titles::plays };
        GlideRow glide;
    };

    //==============================================================================
    // Automation points selected in a lane: where they are, their value, and how the line after each bends. Several share the
    // fields, which act on all of them.
    struct AutomationPage : public InspectorPage
    {
        AutomationPage (ProjectContext& c, const ParameterRef& ref, std::vector<int> shown)
            : InspectorPage (words::inspector::texts::automation),
              context (c),
              parameter (ref),
              indices (std::move (shown)),
              handle (getParameter (c, ref)),
              target (getAutomationTarget (c, ref))
        {
            positionField.setTooltip (words::inspector::tooltips::whereThePointsAre);
            setUpPlaceField (positionField, context);
            positionField.change = [this] (double amount)
            { moveAutomationPoints (context, parameter, indices, BeatDuration::fromBeats (amount), 0.0f); };
            positionField.set = [this] (double value)
            { moveAutomationPoints (context, parameter, indices, BeatDuration::fromBeats (value - earliest), 0.0f); };

            // The field holds the points' positions along the control's travel, so that a drag or a scroll moves them evenly
            // along it, as their lane does; it shows and takes them in the parameter's own units.
            valueField.setTooltip (words::inspector::tooltips::thePointsValueDrag);
            // A plug-in's as it writes and reads them, asked of its helper without waiting (known bug 166): the field shows its
            // text again once it has come, and sets a value typed once the plug-in has read it.
            valueField.format = [this] (double position)
            {
                return formatParameterText (handle, getParameterKind(), fromControlPosition (handle.getRange(), (float) position),
                                            [safeField = juce::Component::SafePointer<MultiField> (&valueField)]
                                            {
                                                if (safeField != nullptr)
                                                    safeField->updateText();
                                            });
            };
            valueField.parse = [this] (const juce::String& text) { return parseValue (text); };
            valueField.change = [this] (double amount)
            { moveAutomationPoints (context, parameter, indices, {}, toFloat (amount, noNumber)); };
            valueField.set = [this] (double position)
            { setAutomationPointPositions (context, parameter, indices, toFloat (position, noNumber)); };

            if (handle.readsTextLater())
                valueField.parseLater = [this] (const juce::String& text, std::function<void (std::optional<double>)> then)
                {
                    parseParameterText (
                        valueField, handle, getParameterKind(), text,
                        [then = std::move (then), range = handle.getRange()] (std::optional<float> value)
                        { then (value.has_value() ? std::optional ((double) toControlPosition (range, *value)) : std::nullopt); });
                };

            curveField.setTooltip (words::inspector::tooltips::howTheLineAfter);
            curveField.format = [] (double bend) { return juce::String (units::percent (juce::roundToInt (bend * 100.0))); };
            curveField.parse = [] (const juce::String& text) -> std::optional<double>
            {
                const auto read = text.containsAnyOf ("0123456789") ? readFiniteDouble (text) : std::nullopt;
                return read.has_value() ? std::optional (*read / 100.0) : std::nullopt;
            };
            curveField.change = [this] (double)
            { setAutomationCurves (context, parameter, indices, toFloat (curveField.getValue(), noNumber)); };
            curveField.set = [this] (double value) { setAutomationCurves (context, parameter, indices, toFloat (value, noNumber)); };

            addRow (words::inspector::rows::position, positionField);
            addRow (words::inspector::rows::value, valueField);
            addRow (words::inspector::rows::curve, curveField);
            refresh();
        }

        // Other points of the same parameter (another parameter's have another handle).
        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::automation || selected.parameter != parameter)
                return false;

            indices = selected.points;
            refresh();
            return true;
        }

        // A value as the parameter's lane and control show it, and one typed so, as the position along the travel it is at.
        ParameterKind getParameterKind() const { return target.has_value() ? target->kind : ParameterKind::other; }

        std::optional<double> parseValue (const juce::String& text) const
        {
            const auto value = parseParameterText (handle, getParameterKind(), text);
            return value.has_value() ? std::optional ((double) toControlPosition (handle.getRange(), *value)) : std::nullopt;
        }

        void refresh() override
        {
            const auto points = getAutomationPoints (context, parameter);
            std::vector<AutomationPoint> shown;

            for (const auto index : indices)
                if (juce::isPositiveAndBelow (index, (int) points.size()))
                    shown.push_back (points[(size_t) index]);

            if (shown.empty())
                return;

            const auto beatOf = [] (const AutomationPoint& point) { return point.beat.inBeats(); };
            earliest = findRange (shown, beatOf).first;
            showRange (positionField, shown, beatOf);
            showRange (valueField, shown, [] (const AutomationPoint& point) { return point.position; });
            showRange (curveField, shown, [] (const AutomationPoint& point) { return point.curve; });

            // What they move, and on which track.
            const auto name = target.has_value()
                                  ? juce::String (words::inspector::automation::parameterOfDevice (target->deviceName, target->name))
                                  : handle.getName();
            const auto row = target.has_value() ? getTrackRow (context, target->track) : std::nullopt;
            title.showName (shown.size() == 1 ? juce::String (words::inspector::automation::point)
                                              : juce::String (words::inspector::automation::points (shown.size())));
            title.setColour (row.has_value() ? std::optional (row->colour) : std::nullopt);
            setAbout (row.has_value() ? juce::String (about::on (name, row->name)) : name);
        }

        ProjectContext& context;
        const ParameterRef parameter;
        std::vector<int> indices;
        const ParameterHandle handle;
        const std::optional<AutomationTarget> target;
        double earliest = 0.0; // the earliest point's beat
        MultiField positionField { context, words::inspector::texts::position,
                                   0.0,     100000.0,
                                   0.25,    words::inspector::texts::moveAutomationPoints };
        MultiField valueField {
            context, words::inspector::texts::value, 0.0, 1.0, 0.01, words::inspector::texts::moveAutomationPoints
        }; // along the travel
        MultiField curveField { context, words::inspector::texts::curve, -1.0, 1.0, 0.01, words::inspector::texts::bendAutomation };
    };

    //==============================================================================
    // A section: its name and color, where it is and how long, how intense it is meant to be, and its tip. Where it is and how
    // long are read alone here: changing them moves everything in it and after it, which a drag in the playlist shows.
    struct SectionPage : public InspectorPage
    {
        SectionPage (ProjectContext& c, SectionID id)
            : InspectorPage (words::inspector::texts::section),
              context (c),
              section (id)
        {
            title.letRename (words::inspector::tooltips::theSectionsNameType,
                             [this] (const juce::String& name)
                             {
                                 renameSection (context, section, name);
                                 refresh();
                             });
            title.letChooseColour (words::inspector::tooltips::theSectionsColorBehind,
                                   [this] (juce::Component& mark)
                                   {
                                       showColourMenu (mark, title.getColour(),
                                                       [&projectContext = context, shownSection = section] (TrackColourKey chosen)
                                                       { setSectionColour (projectContext, shownSection, chosen); });
                                   });

            for (auto* label : { &startLabel, &lengthLabel, &energyLabel })
                setUpValue (*label);

            energyLabel.setTooltip (words::inspector::section::energyTip);
            setAbout (about::section);
            addRow (words::inspector::rows::starts, startLabel);
            addRow (words::inspector::rows::length, lengthLabel);
            startGroup();
            addRow (words::inspector::rows::energy, energyLabel);
            addRow (words::inspector::rows::tip, tip);
            refresh();
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::section)
                return false;

            section = selected.section;
            refresh();
            return true;
        }

        void refresh() override
        {
            const auto shown = getSongSection (context, section);

            if (! shown.has_value())
                return;

            const auto start = shown->range.getStart();
            title.showName (shown->name);
            title.setColour (shown->colour);
            startLabel.setText (formatExactBarPosition (getBars (context), start), juce::dontSendNotification);
            lengthLabel.setText (formatSongLength (getBars (context), start, shown->range.getLength()), juce::dontSendNotification);
            energyLabel.setText (units::percent (juce::roundToInt (shown->energy * 100.0f)), juce::dontSendNotification);
            tip.setText (shown->tip, juce::dontSendNotification);
            setRowVisible (tip, shown->tip.isNotEmpty());
        }

        ProjectContext& context;
        SectionID section;
        juce::Label startLabel, lengthLabel, energyLabel;
        Paragraph tip;
    };

    //==============================================================================
    // With nothing selected, the song: its tempo and its time signature, which the transport bar changes, its key, and how long
    // it is.
    struct SongPage : public InspectorPage
    {
        explicit SongPage (ProjectContext& c)
            : InspectorPage (words::inspector::texts::song),
              context (c)
        {
            title.showName (words::inspector::texts::song);

            for (auto* label : { &tempoLabel, &signatureLabel, &lengthLabel })
                setUpValue (*label);

            // The key the chord lane's chords are in, from the song's start (a change of key further on is the lane's).
            keyButton.setOpensMenu (true);
            keyButton.setTitle (words::inspector::titles::key);
            keyButton.setTooltip (words::inspector::tooltips::theSongsKeyThe);
            keyButton.onClicked = [this] (bool)
            {
                auto& projectContext = context;
                getKeyChoiceMenu (getLaneKeyAt (context, {}), [&projectContext] (Key key) { setLaneKey (projectContext, {}, key); })
                    .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&keyButton));
            };

            hint.setText (words::inspector::labels::selectATrackClips, juce::dontSendNotification);
            setThemeColour (hint, juce::Label::textColourId, &Palette::textMuted);
            addRow (words::inspector::rows::tempo, tempoLabel);
            addRow (words::inspector::rows::timeSignature, signatureLabel);
            addRow (words::inspector::rows::key, keyButton);
            addRow (words::inspector::rows::length, lengthLabel);
            startGroup();
            addParagraph (hint);
            refresh();
        }

        void refresh() override
        {
            const auto numTracks = getAllPlaylistTracks (context).size(), numSections = getSongSections (context).size();
            const juce::String tracks (about::tracks (numTracks));
            setAbout (numSections == 0 ? tracks : juce::String (about::song (tracks, juce::String (about::sections (numSections)))));

            tempoLabel.setText (describeSongTempo(), juce::dontSendNotification);
            signatureLabel.setText (describeTimeSignatures(), juce::dontSendNotification);
            keyButton.setButtonText (describeKey (getLaneKeyAt (context, {})));

            // In bars, and in minutes and seconds, as a listener counts it.
            const auto end = getTimelineEnd (context);
            lengthLabel.setText (words::inspector::song::lengthAndTime (formatSongLength (getBars (context), {}, end - BeatPosition()),
                                                                        formatDuration (getSecondsAt (context, end))),
                                 juce::dontSendNotification);
        }

        // The song's tempo, "120 BPM"; or, while it changes along the song (the tempo lane), how far: "50 to 260 BPM".
        juce::String describeSongTempo() const
        {
            const auto tempos = getTempoChanges (context);

            if (tempos.size() <= 1)
                return formatTempo (getTempoHandle (context).getValue());

            const auto [lowest, highest] = std::minmax_element (tempos.begin(), tempos.end(),
                                                                [] (const TempoChange& a, const TempoChange& b) { return a.bpm < b.bpm; });
            return units::tempo (units::range (formatTempoValue (lowest->bpm), formatTempoValue (highest->bpm)));
        }

        // Its time signature, or where it changes along the song (the rulers' flags), each it has, as they come: "4/4 and 3/4".
        juce::String describeTimeSignatures() const
        {
            juce::StringArray names;

            for (const auto& change : getTimeSignatureChanges (context))
                names.addIfNotAlreadyThere (formatTimeSignature (change.signature));

            return text::joinList (names);
        }

        ProjectContext& context;
        juce::Label tempoLabel, signatureLabel, lengthLabel;
        strip::RowButton keyButton;
        Paragraph hint;
    };
} // namespace

std::unique_ptr<InspectorPage> makeInspectorPage (CommandBridge& commands, ProjectContext& context, const Inspector::Target& target)
{
    using Kind = Inspector::Target::Kind;

    switch (target.kind)
    {
        case Kind::track:
            return std::make_unique<InspectorTrackPage> (commands, context, target.track);
        case Kind::tracks:
            return std::make_unique<TracksPage> (commands, context, target.tracks);
        case Kind::clips:
            return std::make_unique<ClipsPage> (commands, context, target.clips);
        case Kind::notes:
            return std::make_unique<NotesPage> (commands, context, target.notes);
        case Kind::automation:
            return std::make_unique<AutomationPage> (context, target.parameter, target.points);
        case Kind::section:
            return std::make_unique<SectionPage> (context, target.section);
        case Kind::song:
            return std::make_unique<SongPage> (context);
        case Kind::none:
        default:
            return nullptr;
    }
}
} // namespace phazite::ui
