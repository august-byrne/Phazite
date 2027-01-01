// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/TakeJournal.h"
#include "internal/AudioRecorder.h"
#include "internal/Take.h"
#include "model/base/Numbers.h"
#include "model/base/Song.h"
#include "model/base/TempoValues.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandValue.h"
#include "model/project/internal/Project.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <utility>

#if JUCE_LINUX || JUCE_BSD || JUCE_MAC
    #include <fcntl.h>
    #include <unistd.h>
#endif

namespace phazite
{
namespace
{
    // The words a journal's lines begin with, and what comes after each; and the names of what its first line says.
    // not user text in the block below: a file's words, which its reader looks for
    namespace names
    {
        constexpr const char* take = "take";          // what the take is, as a record (writeTake()): always the first line
        constexpr const char* start = "start";        // where it started: a sample of the song, the engine's clock
        constexpr const char* noteOn = "on";          // the engine's clock, a note, its velocity (1 to 127), its channel (1 to 16)
        constexpr const char* noteOff = "off";        // the engine's clock, a note, its channel
        constexpr const char* allNotesOff = "alloff"; // the engine's clock
        constexpr const char* control = "control";    // the engine's clock, then a controller's value (makeControl())
        constexpr const char* length = "length";      // how long the take is, in samples
        constexpr const char* placed = "placed";      // the song's count of its IDs just before the take's clips were made
        constexpr const char* tried = "try";          // its clips are about to be put back after a crash
        constexpr const char* waits = "waits";        // they couldn't be yet: the song's count of its IDs as it opened
        constexpr const char* setAside = "setAside";  // they aren't any more

        constexpr const char *made = "made", *rate = "rate", *tempos = "tempos", *signatures = "signatures";
        constexpr const char *keepsFrom = "keepsFrom", *punch = "punch", *loop = "loop";
        constexpr const char *audioShift = "audioShift", *midiShift = "midiShift";
        constexpr const char *afterJump = "afterJump", *midi = "midi", *held = "held", *inputs = "inputs";
        constexpr const char *track = "track", *name = "name", *file = "file", *fileEnd = ".wav";
    } // namespace names

    // The words of a WAV file's header (mendWavFile()).
    // not user text in the block below: a file format's
    namespace wav
    {
        constexpr std::string_view form = "RIFF", longForm = "RF64", type = "WAVE", format = "fmt ", lengths = "ds64", sound = "data";
    }

    // The most a take's places and lengths are, in samples: more than a song is long at any rate, and few enough that sums of
    // them stay whole numbers.
    constexpr auto maxSamples = (std::int64_t) 1 << 50;

    // The longest file read as a journal: past where its controllers are thinned (TakeJournals::bytesInFull), room for hours
    // of ten keys held whose pressure never rests, and for the notes of days.
    constexpr juce::int64 longestJournal = (juce::int64) 256 << 20;

    // How often what couldn't be done with a journal is tried again (TakeJournals::keepTrying()).
    constexpr int millisecondsBetweenTries = 5000;

    // Where the sound starts in a take's file, in bytes: JUCE's WAV writer leaves room before the format for the lengths of a
    // file past 4 GB. JUCE workaround W108 (docs/juce-workarounds.md).
    constexpr juce::int64 startOfTakesSound = 104;

    //==========================================================================
    CommandValue makeList (std::initializer_list<CommandValue> values)
    {
        auto list = CommandValue::makeList();

        for (const auto& value : values)
            list.add (value);

        return list;
    }

    void addLine (std::string& text, const CommandValue& line)
    {
        text += writeJson (line);
        text += '\n';
    }

    // The kinds of controllers by their names in the song's file (Schema.h).
    const char* getName (ControlKind kind) noexcept
    {
        switch (kind)
        {
            case ControlKind::controller:
                return schema::controlIsController;
            case ControlKind::pitchWheel:
                return schema::controlIsPitchWheel;
            case ControlKind::channelPressure:
                return schema::controlIsChannelPressure;
            case ControlKind::aftertouch:
                return schema::controlIsAftertouch;
            case ControlKind::programChange:
                return schema::controlIsProgramChange;
        }

        return schema::controlIsController;
    }

    // A controller's value, with the engine's clock before it where it was played, in a line of its own.
    void addControlTo (CommandValue& list, const ControlValue& control)
    {
        list.add (getName (control.kind));
        list.add (control.number);
        list.add (control.value);
        list.add (control.channel);
    }

    void addPlayedLine (std::string& text, const engine::Engine::PlayedEvent& played)
    {
        using Type = devices::NoteEvent::Type;
        const auto& event = played.event;
        const auto channel = (event.channel & 15) + 1;
        const auto pitch = juce::jlimit (0, 127, event.number);

        if (event.type == Type::noteOn)
        {
            const auto velocity = juce::jlimit (1, 127, juce::roundToInt (event.value * 127.0f)); // as a take's notes have it
            addLine (text, makeList ({ names::noteOn, played.clock, pitch, velocity, channel }));
        }
        else if (event.type == Type::noteOff)
        {
            addLine (text, makeList ({ names::noteOff, played.clock, pitch, channel }));
        }
        else if (event.type == Type::allNotesOff)
        {
            addLine (text, makeList ({ names::allNotesOff, played.clock }));
        }
        else if (const auto control = Take::toControl (event))
        {
            auto line = makeList ({ names::control, played.clock });
            addControlTo (line, *control);
            addLine (text, line);
        }
    }

    CommandValue writeTrack (const TakeJournal::Track& track)
    {
        auto record = CommandValue::makeRecord();
        record.set (names::track, track.id.getRaw());
        record.set (names::name, track.name);
        return record;
    }

    CommandValue writeTake (const TakeJournal& take)
    {
        auto record = CommandValue::makeRecord();
        record.set (names::made, (std::int64_t) take.made);
        record.set (names::rate, take.rate);

        auto tempos = CommandValue::makeList(), signatures = CommandValue::makeList();

        for (const auto& tempo : take.tempos)
            tempos.add (makeList ({ tempo.beat, tempo.bpm, (double) tempo.curve }));

        for (const auto& signature : take.signatures)
            signatures.add (makeList ({ signature.beat, signature.numerator, signature.denominator }));

        record.set (names::tempos, tempos);
        record.set (names::signatures, signatures);

        if (take.keepsFrom.has_value())
            record.set (names::keepsFrom, take.keepsFrom->inBeats());

        if (take.punch.has_value())
            record.set (names::punch, makeList ({ take.punch->getStart().inBeats(), take.punch->getEnd().inBeats() }));

        if (take.loop.has_value())
            record.set (names::loop, makeList ({ take.loop->getStart().inBeats(), take.loop->getEnd().inBeats() }));

        record.set (names::audioShift, take.audioShift);
        record.set (names::midiShift, take.midiShift);
        record.set (names::afterJump, take.afterJump);

        if (take.midi.has_value())
            record.set (names::midi, writeTrack (*take.midi));

        auto held = CommandValue::makeList(), inputs = CommandValue::makeList();

        for (const auto& control : take.held)
        {
            auto one = CommandValue::makeList();
            addControlTo (one, control);
            held.add (one);
        }

        for (const auto& input : take.inputs)
        {
            auto one = writeTrack (input.track);
            one.set (names::file, input.file);
            inputs.add (one);
        }

        record.set (names::held, held);
        record.set (names::inputs, inputs);
        return makeList ({ names::take, record });
    }

    //==========================================================================
    // A value read as a number within a range, or none.
    std::optional<std::int64_t> readWhole (const CommandValue* value, std::int64_t from, std::int64_t to)
    {
        const auto number = value != nullptr ? value->asInteger() : std::nullopt;
        return number.has_value() && *number >= from && *number <= to ? number : std::nullopt;
    }

    std::optional<double> readNumber (const CommandValue* value, double from, double to)
    {
        const auto number = value != nullptr ? value->asNumber() : std::nullopt;
        return number.has_value() && *number >= from && *number <= to ? number : std::nullopt;
    }

    // Four items of a list from one on: a controller's kind, number, value and channel, each within what its kind can have.
    std::optional<ControlValue> readControl (const CommandValue& list, int first)
    {
        const auto kindName = list[first].asText();
        const auto number = readWhole (&list[first + 1], 0, 127), channel = readWhole (&list[first + 3], 1, 16);

        for (const auto kind : { ControlKind::controller, ControlKind::pitchWheel, ControlKind::channelPressure, ControlKind::aftertouch,
                                 ControlKind::programChange })
        {
            if (! kindName.has_value() || *kindName != getName (kind))
                continue;

            const auto value = readWhole (&list[first + 2], 0, getHighestValue (kind));

            if (! number.has_value() || ! value.has_value() || ! channel.has_value() || list.size() != first + 4)
                return std::nullopt;

            return ControlValue { {}, kind, hasNumber (kind) ? (int) *number : 0, (int) *value, (int) *channel };
        }

        return std::nullopt;
    }

    // A controller's value as the engine plays it: what Take::toControl() makes the value of.
    devices::NoteEvent toEvent (const ControlValue& control)
    {
        using Type = devices::NoteEvent::Type;
        const auto channel = control.channel - 1;
        const auto fraction = (float) control.value / 127.0f;

        switch (control.kind)
        {
            case ControlKind::controller:
                return { Type::controller, 0, control.number, fraction, channel };
            case ControlKind::pitchWheel:
                return { Type::pitchBend, 0, 0, (float) (control.value - 8192) / 8192.0f, channel };
            case ControlKind::channelPressure:
                return { Type::channelPressure, 0, 0, fraction, channel };
            case ControlKind::aftertouch:
                return { Type::aftertouch, 0, control.number, fraction, channel };
            case ControlKind::programChange:
                return { Type::programChange, 0, control.value, 0.0f, channel };
        }

        return {};
    }

    std::optional<TakeJournal::Track> readTrack (const CommandValue& record)
    {
        const auto id = readWhole (record.find (names::track), 1, (std::int64_t) schema::maxID - 1);
        const auto* name = record.find (names::name);
        const auto text = name != nullptr ? name->asText() : std::nullopt;

        if (! id.has_value() || ! text.has_value())
            return std::nullopt;

        return TakeJournal::Track { TrackID::fromRaw ((std::uint64_t) *id), *text };
    }

    // A take's sound file by its name alone, so that no journal names a file outside its project's folder: none that steps
    // along a path, or that juce::File takes for the start of one ("~" on Linux and macOS, which no take's name begins with
    // on any system: makeUsableFileName()).
    bool isFileOfATake (const juce::String& name)
    {
        return name.endsWithIgnoreCase (names::fileEnd) && ! name.startsWithChar ('~') && ! name.containsAnyOf ("/\\:");
    }

    // Two beats of the song, one after the other.
    std::optional<BeatRange> readRange (const CommandValue& list)
    {
        const auto from = readNumber (&list[0], 0.0, schema::maxBeats), to = readNumber (&list[1], 0.0, schema::maxBeats);

        if (! from.has_value() || ! to.has_value() || *to < *from || list.size() != 2)
            return std::nullopt;

        return BeatRange (BeatPosition::fromBeats (*from), BeatPosition::fromBeats (*to));
    }

    // What the first line says of the take, or none where any of it is missing or is nothing a take has.
    std::optional<TakeJournal> readTake (const CommandValue& line)
    {
        if (line[0].asText() != juce::String (names::take) || ! line[1].isRecord() || line.size() != 2)
            return std::nullopt;

        const auto& record = line[1];
        TakeJournal take;
        const auto made = readWhole (record.find (names::made), 0, std::numeric_limits<std::int64_t>::max());
        const auto rate = readNumber (record.find (names::rate), 1000.0, 1.0e6);
        const auto audioShift = readWhole (record.find (names::audioShift), -maxSamples, maxSamples);
        const auto midiShift = readWhole (record.find (names::midiShift), -maxSamples, maxSamples);
        const auto* afterJump = record.find (names::afterJump);
        const auto goesOn = afterJump != nullptr ? afterJump->asBoolean() : std::nullopt;
        const auto *tempos = record.find (names::tempos), *signatures = record.find (names::signatures);
        const auto *held = record.find (names::held), *inputs = record.find (names::inputs);

        if (! made.has_value() || ! rate.has_value() || ! audioShift.has_value() || ! midiShift.has_value() || ! goesOn.has_value())
            return std::nullopt;

        for (const auto* list : { tempos, signatures, held, inputs })
            if (list == nullptr || ! list->isList())
                return std::nullopt;

        take.made = *made;
        take.rate = *rate;
        take.audioShift = *audioShift;
        take.midiShift = *midiShift;
        take.afterJump = *goesOn;

        // The tempo map, each kind in the song's order, one at least.
        for (int i = 0; i < tempos->size(); ++i)
        {
            const auto& tempo = (*tempos)[i];
            const auto beat = readNumber (&tempo[0], take.tempos.empty() ? 0.0 : take.tempos.back().beat, schema::maxBeats);
            const auto bpm = readNumber (&tempo[1], minTempo, maxTempo), curve = readNumber (&tempo[2], -1.0, 1.0);

            if (! beat.has_value() || ! bpm.has_value() || ! curve.has_value() || tempo.size() != 3)
                return std::nullopt;

            take.tempos.push_back ({ *beat, *bpm, (float) *curve });
        }

        for (int i = 0; i < signatures->size(); ++i)
        {
            const auto& signature = (*signatures)[i];
            const auto beat = readNumber (&signature[0], take.signatures.empty() ? 0.0 : take.signatures.back().beat, schema::maxBeats);
            const auto numerator = readWhole (&signature[1], 1, 32), denominator = readWhole (&signature[2], 1, 32);

            if (! beat.has_value() || ! numerator.has_value() || ! denominator.has_value() || signature.size() != 3
                || ! isValid (TimeSignature { (int) *numerator, (int) *denominator }))
                return std::nullopt;

            take.signatures.push_back ({ *beat, (int) *numerator, (int) *denominator });
        }

        if (take.tempos.empty() || take.signatures.empty())
            return std::nullopt;

        if (const auto* keeps = record.find (names::keepsFrom))
        {
            const auto beat = readNumber (keeps, 0.0, schema::maxBeats);

            if (! beat.has_value())
                return std::nullopt;

            take.keepsFrom = BeatPosition::fromBeats (*beat);
        }

        for (const auto& [name, range] : { std::pair (names::punch, &take.punch), std::pair (names::loop, &take.loop) })
            if (const auto* list = record.find (name))
                if (*range = readRange (*list); ! range->has_value())
                    return std::nullopt;

        if (const auto* midi = record.find (names::midi))
            if (take.midi = readTrack (*midi); ! take.midi.has_value())
                return std::nullopt;

        for (int i = 0; i < held->size(); ++i)
        {
            const auto control = readControl ((*held)[i], 0);

            if (! control.has_value())
                return std::nullopt;

            take.held.push_back (*control);
        }

        for (int i = 0; i < inputs->size(); ++i)
        {
            const auto& input = (*inputs)[i];
            const auto track = readTrack (input);
            const auto* file = input.find (names::file);
            const auto name = file != nullptr ? file->asText() : std::nullopt;

            if (! track.has_value() || ! name.has_value() || ! isFileOfATake (*name))
                return std::nullopt;

            take.inputs.push_back ({ *track, *name });
        }

        return take;
    }

    // What became of putting a take back, as its journal says it, and as the take then is.
    const char* getWord (TakeFate fate) noexcept
    {
        switch (fate)
        {
            case TakeFate::tried:
                return names::tried;
            case TakeFate::waits:
                return names::waits;
            case TakeFate::setAside:
                return names::setAside;
        }

        return names::tried;
    }

    void setFate (TakeJournal& take, TakeFate fate, std::uint64_t idCountAsOpened)
    {
        switch (fate)
        {
            case TakeFate::tried:
                ++take.tries;
                return;
            case TakeFate::waits:
                take.tries = 0;
                take.placed.reset();
                take.waitedFrom = std::min (take.waitedFrom.value_or (idCountAsOpened), idCountAsOpened);
                return;
            case TakeFate::setAside:
                take.isSetAside = true;
                return;
        }
    }

    // What a line after the first says, added to the take; false where it says nothing a take writes.
    bool readLine (const CommandValue& line, TakeJournal& take)
    {
        using Type = devices::NoteEvent::Type;
        const auto word = line[0].asText();
        const auto clock = readWhole (&line[1], 0, maxSamples); // or a sample, or a length: the first of most

        const auto addEvent = [&take, &clock] (const devices::NoteEvent& event)
        {
            if (! clock.has_value() || ! take.midi.has_value())
                return false;

            take.played.push_back ({ (std::int64_t) take.midi->id.getRaw(), event, *clock });
            return true;
        };

        if (! word.has_value())
            return false;

        if (*word == names::start)
        {
            const auto at = readWhole (&line[2], 0, maxSamples);

            if (! clock.has_value() || ! at.has_value() || take.start.has_value() || line.size() != 3)
                return false;

            take.start = TakeJournal::Start { *clock, *at };
            return true;
        }

        if (*word == names::noteOn || *word == names::noteOff)
        {
            const auto isOn = *word == names::noteOn;
            const auto pitch = readWhole (&line[2], 0, 127), channel = readWhole (&line[isOn ? 4 : 3], 1, 16);
            const auto velocity = isOn ? readWhole (&line[3], 1, 127) : std::optional<std::int64_t> (0);

            if (! pitch.has_value() || ! velocity.has_value() || ! channel.has_value() || line.size() != (isOn ? 5 : 4))
                return false;

            return addEvent ({ isOn ? Type::noteOn : Type::noteOff, 0, (int) *pitch, (float) *velocity / 127.0f, (int) *channel - 1 });
        }

        if (*word == names::allNotesOff)
            return line.size() == 2 && addEvent ({ Type::allNotesOff, 0, 0, 0.0f });

        if (*word == names::control)
        {
            const auto control = readControl (line, 2);
            return control.has_value() && addEvent (toEvent (*control));
        }

        if (*word == names::length)
        {
            if (! clock.has_value() || line.size() != 2)
                return false;

            take.length = std::max (take.length, *clock);
            return true;
        }

        if (*word == names::placed || *word == names::waits)
        {
            // A count that a song goes on from: a later one is given anew as the song loads (Schema.h).
            const auto count = readWhole (&line[1], 1, (std::int64_t) schema::maxCountedID - 1);

            if (! count.has_value() || line.size() != 2)
                return false;

            if (*word == names::waits)
                setFate (take, TakeFate::waits, (std::uint64_t) *count);
            else
                take.placed = (std::uint64_t) *count;

            return true;
        }

        for (const auto fate : { TakeFate::tried, TakeFate::setAside })
        {
            if (*word != getWord (fate) || line.size() != 1)
                continue;

            setFate (take, fate, 0);
            return true;
        }

        return false;
    }

    // Where a WAV file's header says how much sound there is: a WAV file is chunks, each a name of four letters, its length in
    // bytes and so many bytes, and one more after an odd number. The sound is the "data" chunk, the last a take writes. An
    // RF64 file says the lengths in its "ds64" chunk, as they can be past 4 GB.
    struct WavHeader
    {
        juce::int64 soundStart = 0, longLengths = 0; // where they are in the file: the sound's first byte; the "ds64" chunk's
        juce::int64 formLength = 0, soundLength = 0; // as it says: the whole file's but its first 8 bytes, and the sound's
        int frameBytes = 0;
        bool isLong = false;
    };

    // None for a file that is none, or whose sound starts further on than any take's.
    std::optional<WavHeader> readWavHeader (juce::InputStream& stream)
    {
        constexpr juce::int64 longestHeader = 1 << 16;
        const auto fileLength = stream.getTotalLength();
        const auto readName = [&stream]
        {
            char name[4] {};
            stream.read (name, 4);
            return std::string (name, 4);
        };
        const auto readLength = [&stream] { return (juce::int64) (juce::uint32) stream.readInt(); };

        WavHeader header;
        const auto form = readName();
        header.formLength = readLength();
        header.isLong = form == wav::longForm;

        if ((! header.isLong && form != wav::form) || readName() != wav::type)
            return std::nullopt;

        while (stream.getPosition() + 8 <= std::min (fileLength, longestHeader))
        {
            const auto name = readName();
            const auto length = readLength();
            const auto from = stream.getPosition();

            if (name == wav::sound)
            {
                header.soundStart = from;

                if (! header.isLong)
                    header.soundLength = length;

                return header.isLong && header.longLengths == 0 ? std::nullopt : std::optional (header);
            }

            if (name == wav::lengths && length >= 16 && header.isLong)
            {
                header.longLengths = from;
                header.formLength = stream.readInt64();
                header.soundLength = stream.readInt64();
            }
            else if (name == wav::format && length >= 16)
            {
                stream.skipNextBytes (12);
                header.frameBytes = (int) (juce::uint16) stream.readShort();
            }

            if (! stream.setPosition (from + length + (length & 1)))
                return std::nullopt;
        }

        return std::nullopt;
    }

    // Whether a file's header says how long the file is, and how much of it is sound: all that comes after it to the file's
    // end, but for whole chunks, another program's, which saved the file again. Where a crash came between a header's two
    // lengths, which are written one after the other, the sound's is still an older one, and what comes after so much sound
    // is more of it: that begins no chunk of so many letters and bytes that ends where the file does.
    bool isHeaderWhole (juce::InputStream& stream, const WavHeader& header)
    {
        constexpr int mostChunks = 100;
        const auto fileLength = stream.getTotalLength();

        if (header.formLength + 8 != fileLength || header.soundLength < 0)
            return false;

        auto end = header.soundStart + header.soundLength; // of the chunk before, without the byte after an odd number
        auto isOdd = (header.soundLength & 1) != 0;

        for (int i = 0; i <= mostChunks && end <= fileLength; ++i)
        {
            const auto next = end + (isOdd ? 1 : 0);

            if (end == fileLength || next == fileLength)
                return true;

            char name[4] {};

            if (! stream.setPosition (next) || stream.read (name, 4) != 4
                || std::any_of (std::begin (name), std::end (name), [] (char letter) { return letter < ' ' || letter > '~'; }))
                return false;

            const auto length = (juce::int64) (juce::uint32) stream.readInt();
            end = next + 8 + length;
            isOdd = (length & 1) != 0;
        }

        return false;
    }

    // Has the system write out to the drive what a file holds so far, through a hand on it of our own, as JUCE's stream that
    // writes the file does so on its own thread alone. On Windows that stream lets nobody have one, and the system writes the
    // file out by itself within seconds. JUCE workaround W107 (docs/juce-workarounds.md).
    void writeOutToDrive ([[maybe_unused]] const juce::File& file)
    {
#if JUCE_LINUX || JUCE_BSD || JUCE_MAC
        if (const auto handle = ::open (file.getFullPathName().toRawUTF8(), O_RDONLY | O_CLOEXEC); handle >= 0)
        {
            ::fsync (handle);
            ::close (handle);
        }
#endif
    }
} // namespace

//==============================================================================
std::optional<TakeJournal> readTakeJournal (std::string_view text)
{
    std::optional<TakeJournal> take;

    for (std::size_t at = 0; at < text.size();)
    {
        const auto end = text.find ('\n', at);

        if (end == std::string_view::npos)
            break; // cut short

        const auto line = readJson (text.substr (at, end - at));

        if (! line.value.has_value() || ! line.value->isList())
            break;

        if (! take.has_value())
            take = readTake (*line.value);
        else if (! readLine (*line.value, *take))
            break;

        if (! take.has_value())
            break;

        at = end + 1;
        take->bytes = at;
    }

    return take;
}

std::optional<TakeJournal> readTakeJournal (const juce::File& file)
{
    juce::MemoryBlock text;

    if (file.getSize() > longestJournal || ! file.loadFileAsData (text))
        return std::nullopt;

    return readTakeJournal (std::string_view (text.begin(), text.getSize())).value_or (TakeJournal {});
}

std::string writeTakeJournal (const TakeJournal& take)
{
    std::string text;
    addLine (text, writeTake (take));

    if (take.start.has_value())
        addLine (text, makeList ({ names::start, take.start->sample, take.start->clock }));

    for (const auto& played : take.played)
        addPlayedLine (text, played);

    if (take.length > 0)
        addLine (text, makeList ({ names::length, take.length }));

    if (take.waitedFrom.has_value())
        addLine (text, makeList ({ names::waits, *take.waitedFrom }));

    if (take.placed.has_value())
        addLine (text, makeList ({ names::placed, *take.placed }));

    for (int i = 0; i < take.tries; ++i)
        addLine (text, makeList ({ names::tried }));

    if (take.isSetAside)
        addLine (text, makeList ({ names::setAside }));

    return text;
}

bool addToJournal (const juce::File& file, TakeJournal& take, TakeFate fate, std::uint64_t idCountAsOpened)
{
    std::string line;
    addLine (line, fate == TakeFate::waits ? makeList ({ getWord (fate), idCountAsOpened }) : makeList ({ getWord (fate) }));

    // After the last whole line: what comes after a line cut short would never be read.
    juce::FileOutputStream stream (file, 0);

    if (! stream.openedOk() || ! stream.setPosition ((juce::int64) take.bytes) || stream.truncate().failed()
        || ! stream.write (line.data(), line.size()))
        return false;

    setFate (take, fate, idCountAsOpened);
    take.bytes += line.size();
    return true;
}

TakeSound mendWavFile (const juce::File& file)
{
    using State = TakeSound::State;

    // On Windows a file that the cloud keeps (OneDrive, Dropbox) says that it is a link too, one to itself: JUCE workaround W35
    // (docs/juce-workarounds.md).
    if (file.isSymbolicLink() && isLinkElsewhere (file, true, file.getLinkedTarget()))
        return { State::unreadable };

    if (! file.existsAsFile())
        return { State::gone };

    std::optional<WavHeader> header;
    juce::int64 fileLength = 0;
    auto isWhole = false;

    {
        juce::FileInputStream stream (file);

        if (stream.openedOk())
        {
            header = readWavHeader (stream);
            fileLength = stream.getTotalLength();
            isWhole = header.has_value() && isHeaderWhole (stream, *header);
        }

        if (stream.getStatus().failed())
            return { State::held };
    }

    // A take's is 24-bit, of one channel or two.
    if (! header.has_value() || (header->frameBytes != 3 && header->frameBytes != 6))
        return { State::unreadable };

    const auto [soundStart, longLengths, formLength, soundLength, frameBytes, isLong] = *header;
    const auto isTakes = soundStart == startOfTakesSound;

    if (isWhole && (isTakes || soundLength >= frameBytes))
        return { State::plays, soundLength / frameBytes };

    if (! isTakes)
        return { State::unreadable };

    // As many whole frames as the file holds, and as a header of 32-bit lengths can say.
    const auto most = isLong ? std::numeric_limits<juce::int64>::max() : (juce::int64) 0xffffffff - soundStart;
    const auto frames = std::min (fileLength - soundStart, most) / frameBytes;
    const auto length = frames * frameBytes;

    // With the byte after an odd number of them, where the file ends without it. The sound's own length last, which the file
    // is read by: until it is written, the file plays what it did.
    const auto end = soundStart + length + (length & 1);
    juce::FileOutputStream stream (file, 0);
    const auto isMended = stream.openedOk() && (end <= fileLength || (stream.setPosition (fileLength) && stream.writeByte (0)))
                          && stream.setPosition (isLong ? longLengths : 4)
                          && (isLong ? stream.writeInt64 (end - 8) && stream.writeInt64 (length)
                                     : stream.writeInt ((int) (juce::uint32) (end - 8)) && stream.setPosition (soundStart - 4)
                                           && stream.writeInt ((int) (juce::uint32) length));

    return isMended ? TakeSound { State::plays, frames } : TakeSound { State::held };
}

//==============================================================================
// The file, on the journals' thread alone once it is handed there: made as its first lines are written.
class TakeJournalWriter::File
{
public:
    // A new one beside a project's file, or one that is there, to go on after its whole lines; of a take with these sound files.
    File (const juce::File& project, std::vector<juce::File> takeSounds)
        : projectFile (project),
          sounds (std::move (takeSounds))
    {
    }

    File (const juce::File& journal, std::size_t wholeLines, std::vector<juce::File> takeSounds)
        : sounds (std::move (takeSounds)),
          file (journal),
          bytes ((juce::int64) wholeLines)
    {
    }

    void write (const std::string& text, bool toDrive)
    {
        // What couldn't be written (a full drive) waits, and is tried again each time the journal goes out to the drive.
        const auto hasFailed = ! unwritten.empty();
        unwritten += text;

        if (! unwritten.empty() && (! hasFailed || toDrive) && add (unwritten))
            unwritten.clear();

        if (toDrive)
            writeOut();
    }

    // The last of it: these lines, then the one that says that the take is in the song, all of it out to the drive with the
    // take's sound, whole by now. Where they can't all be written, that one alone, after those there; and where even that
    // can't, the journal goes, or it would put the take back a second time.
    void end (const std::string& text, const std::string& placed)
    {
        if (add (unwritten + text + placed) || add (placed))
            writeOut();
        else
            remove();

        stream = nullptr;
    }

    void remove()
    {
        stream = nullptr;

        if (file == juce::File() || file.deleteFile())
            return;

        // One that another program holds open stays, but says that its take isn't to be put back.
        std::string line;
        addLine (line, makeList ({ names::setAside }));
        add (line);
        stream = nullptr;
    }

private:
    const juce::File projectFile;
    const std::vector<juce::File> sounds;
    juce::File file;
    std::unique_ptr<juce::FileOutputStream> stream; // straight through to the system, so that a crash keeps what was written
    juce::int64 bytes = 0;                          // of its whole lines
    std::string unwritten;                          // the lines since a write that failed

    // Adds whole lines after those there; false where they can't all be written.
    bool add (const std::string& text)
    {
        if (stream == nullptr && ! open())
            return false;

        if (stream->write (text.data(), text.size()))
        {
            bytes += (juce::int64) text.size();
            return true;
        }

        stream = nullptr; // JUCE's writes nothing more after that: the next try opens another
        return false;
    }

    bool open()
    {
        if (file == juce::File())
            file = Project::getNewTakeJournalFile (projectFile);

        // The folder of the backups where the project's own is there still, and never that one.
        if (const auto backups = file.getParentDirectory(); backups.getParentDirectory().isDirectory())
            backups.createDirectory();

        // After its whole lines: what came after half a one would never be read.
        stream = std::make_unique<juce::FileOutputStream> (file, 0);

        if (stream->openedOk() && stream->setPosition (bytes) && stream->truncate().wasOk())
            return true;

        stream = nullptr;
        return false;
    }

    void writeOut()
    {
        if (stream != nullptr)
            stream->flush();

        for (const auto& sound : sounds)
            writeOutToDrive (sound);
    }
};

TakeJournalWriter::TakeJournalWriter (BackgroundJobs& j, std::shared_ptr<File> f, double rate, std::size_t inFull)
    : jobs (j),
      file (std::move (f)),
      millisecond (roundToWhole<std::int64_t> (Take::controlSeconds * rate)),
      bytesInFull (inFull),
      lastValue (Take::numControlKeys, -1),
      lastSince (Take::numControlKeys, -1)
{
}

void TakeJournalWriter::addStart (std::int64_t sample, std::int64_t clock)
{
    addLine (lines, makeList ({ names::start, sample, clock }));
}

void TakeJournalWriter::addPlayed (const devices::NoteEvent& event, std::int64_t clock)
{
    if (const auto control = Take::toControl (event))
    {
        const auto key = Take::getKey (control->kind, control->number, control->channel);

        if (std::exchange (lastValue[key], control->value) == control->value)
            return;

        if (const auto last = lastSince[key];
            last >= 0 && (written > bytesInFull || clock - playedSince[(size_t) last].clock < millisecond))
        {
            playedSince[(size_t) last].event = event;
            return;
        }

        lastSince[key] = (int) playedSince.size();
    }

    playedSince.push_back ({ 0, event, clock });
}

void TakeJournalWriter::addPlayedLines()
{
    if (playedSince.empty())
        return;

    for (const auto& played : playedSince)
        addPlayedLine (lines, played);

    playedSince.clear();
    std::fill (lastSince.begin(), lastSince.end(), -1);
}

void TakeJournalWriter::addLength (std::int64_t length)
{
    addPlayedLines();
    addLine (lines, makeList ({ names::length, length }));
}

void TakeJournalWriter::addPlaced (std::uint64_t idCount)
{
    if (isPlaced)
        return;

    addPlayedLines();
    std::string placed;
    addLine (placed, makeList ({ names::placed, idCount }));
    jobs.add ([to = file, text = std::exchange (lines, std::string()), placed] (const BackgroundJobs::ShouldStop&)
              { to->end (text, placed); });
}

void TakeJournalWriter::write (bool toDrive)
{
    addPlayedLines();

    if (lines.empty() && ! toDrive)
        return;

    written += lines.size();
    jobs.add ([to = file, text = std::exchange (lines, std::string()), toDrive] (const BackgroundJobs::ShouldStop&)
              { to->write (text, toDrive); });
}

void TakeJournalWriter::drop()
{
    jobs.add ([dropped = file] (const BackgroundJobs::ShouldStop&) { dropped->remove(); });
}

//==============================================================================
namespace
{
    std::vector<juce::File> getSounds (const Song& song, const TakeJournal& take)
    {
        std::vector<juce::File> sounds;

        for (const auto& input : take.inputs)
            sounds.push_back (getRecordingsFolder (song).getChildFile (input.file));

        return sounds;
    }
} // namespace

TakeJournals::TakeJournals (const Song& s, std::size_t inFull)
    : song (s),
      bytesInFull (inFull)
{
}

TakeJournals::~TakeJournals()
{
    stopTimer();

    for (const auto& file : files)
        jobs.add ([file] (const BackgroundJobs::ShouldStop&) { file->remove(); });

    tryAgain();
    jobs.waitForAll();
}

std::unique_ptr<TakeJournalWriter> TakeJournals::begin (const TakeJournal& take)
{
    if (song.getFile() == juce::File())
        return {};

    files.push_back (std::make_shared<TakeJournalWriter::File> (song.getFile(), getSounds (song, take)));
    std::unique_ptr<TakeJournalWriter> writer (new TakeJournalWriter (jobs, files.back(), take.rate, bytesInFull));
    writer->lines = writeTakeJournal (take);
    writer->write();
    return writer;
}

std::unique_ptr<TakeJournalWriter> TakeJournals::goOnWith (const juce::File& journal, const TakeJournal& take)
{
    files.push_back (std::make_shared<TakeJournalWriter::File> (journal, take.bytes, getSounds (song, take)));
    std::unique_ptr<TakeJournalWriter> writer (new TakeJournalWriter (jobs, files.back(), take.rate, bytesInFull));
    writer->isPlaced = take.placed.has_value();
    return writer;
}

void TakeJournals::keepTrying (std::function<bool()> what)
{
    if (what())
        return;

    ++numKept;
    jobs.add ([this, again = std::move (what)] (const BackgroundJobs::ShouldStop&) { undone.push_back (again); });
    startTimer (millisecondsBetweenTries);
}

void TakeJournals::tryAgain()
{
    jobs.add ([this] (const BackgroundJobs::ShouldStop&)
              { numDone += (int) std::erase_if (undone, [] (const std::function<bool()>& again) { return again(); }); });
}

void TakeJournals::timerCallback()
{
    if (numDone == numKept)
        stopTimer();
    else
        tryAgain();
}

void TakeJournals::waitUntilWritten()
{
    tryAgain();
    jobs.waitForAll();
}
} // namespace phazite
