// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite reads of an audio file without playing it: how long it is, at what rate and in how many channels, whether it
// is a loop that knows its beats, and its key, and its identity on the disk; with the readers of the formats it reads.
// Message thread only, but for readAudioFileInfo(), readFileIdentity(), getTempoFromName(), getKeyFromName(),
// getAudioFormats() and noteFilesWritten().
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace phazite
{
// A sound's key, as its name or its loop data say (docs/design.md, section 11): a root, and minor or major where they say;
// a one-shot tuned to a note has the note alone ("Kick (F)").
struct SoundKey
{
    enum class Mode
    {
        note, // the root alone
        major,
        minor
    };

    int root = 0; // 0 is C, 1 C#, ..., 11 B
    Mode mode = Mode::note;

    bool operator== (const SoundKey&) const = default;
    bool operator< (const SoundKey& other) const noexcept { return root != other.root ? root < other.root : mode < other.mode; }

    juce::String describe() const;     // "F", "F major", "F# minor", in sharps as Phazite names keys (NoteValues.h)
    juce::String getShortName() const; // "F", "Fmaj", "F#m": in a row, beside a sound's name
};

struct AudioFileInfo
{
    // What a file's loop data (a WAV file's acid chunk, an AIFF file's Apple loop data) say of it, if it has them: that it
    // is a loop of loopBeats, or that it plays once.
    enum class LoopData
    {
        none,
        loop,
        oneShot
    };

    juce::int64 lengthInSamples = 0;
    double sampleRate = 0.0;
    int numChannels = 0;
    double loopBeats = 0.0; // as a loop, how many beats it lasts; 0 for a sound that isn't one
    LoopData loopData = LoopData::none;
    std::optional<SoundKey> key {}; // the root note its loop data name, with Apple loop data's minor or major

    bool isValid() const noexcept { return sampleRate > 0.0; }
    double getSeconds() const noexcept { return sampleRate > 0.0 ? (double) lengthInSamples / sampleRate : 0.0; }
};

// A file's, read once for each time it was written (by its path, its size and when it was last changed); one that isn't
// there, or that no format reads, is invalid.
AudioFileInfo getAudioFileInfo (const juce::File&);

// A file's identity on the disk: its path, when it was last written and how long it is, in one string, which a file written
// again in its place changes. What Phazite's player keeps of each file it plays (player/playback/internal/SongPlayer.h), and
// what a render of a clip's file is named for (model/arrangement/internal/AudioClips.h: getRenderFile()), so that a file
// written again plays as it is now, and a source written again asks for a render of its own (known bug 198).
// askFileIdentity() asks the disk now. getFileIdentity() asks it only if it wasn't asked about the file in the last
// trustFilesMilliseconds (by Phazite's clock, devices/core/Clock.h, which a test holds) or since Phazite wrote a sound file
// (noteFilesWritten()), and gives what was found then otherwise; asked, if given, says whether it asked. A file that isn't
// there is asked about every time. Message thread.
juce::String askFileIdentity (const juce::File&);
juce::String getFileIdentity (const juce::File&, bool* asked = nullptr);
inline constexpr juce::uint32 trustFilesMilliseconds = 1000;

// The same identity as the disk says now, neither kept nor counted nor told: for what asks the disk on a thread of its own
// (model/arrangement/internal/Transients.h). Any thread.
juce::String readFileIdentity (const juce::File&);

// When a read of the disk began, by Phazite's clock, and how many times Phazite had written sound files by then
// (noteFilesWritten()): from when what it found may be trusted. Any thread.
struct FileReadStart
{
    juce::uint32 at = 0;
    std::uint64_t filesWritten = 0;
};

FileReadStart startFileRead() noexcept;

// A file's identity as one read of the disk found it, whether the file was there then (one that isn't has no time and no
// length), and when that read began: read now (findFileIdentity(), any thread), or made of the size and the time a reader
// read the file by (makeFoundIdentity(): a device's sound, kept by those, model/devices/internal/SamplerSound.h), which asks
// the disk nothing more. What takeFileIdentity() takes.
struct FoundIdentity
{
    juce::String identity;
    bool there = false;
    FileReadStart start;
};

FoundIdentity findFileIdentity (const juce::File&);
FoundIdentity makeFoundIdentity (const juce::File&, juce::int64 size, juce::int64 modifiedMilliseconds, FileReadStart);

// The identity an ask of the disk (above) last found for a file, however long ago, without asking: nothing for a file never
// asked about. For what paints, which never asks the disk (a clip's waveform: src/ui/playlist/ClipWaveform.cpp), and learns of a
// file written again from the listeners below. Message thread.
juce::String findKnownFileIdentity (const juce::File&);

// Whether the last ask of the disk about a file (above) found it not there, and if so, the count of asks then
// (countFileIdentityAsks()); nothing for a file found there, or never asked about. Without asking: for what keeps which of its
// own files are there (ClipRenders.h), which an ask by what plays them may find gone; and for what plays a file, which plays
// none that its ask found not there (player/playback/internal/SongPlayer.h). Message thread.
std::optional<std::uint64_t> findWhenFoundGone (const juce::File&);

// An identity read on another thread (readFileIdentity()) kept as the one known for a file none is known for yet, so that a
// later ask that finds the file changed tells the listeners below; trusted by no getFileIdentity(), which asks the disk.
// Message thread.
void keepFileIdentity (const juce::File&, const juce::String& identity);

// An identity found by a read made elsewhere (FoundIdentity: a look at the files a song plays on a thread of its own,
// model/project/internal/ProjectContext.h: lookAgainAtFiles(); a device's sound loaded, model/devices/internal/) taken as an
// ask of the disk takes what it finds, and trusted as one from when the read began (getFileIdentity() asks no more within
// trustFilesMilliseconds, unless Phazite wrote a sound file since): one of a file nothing is known of is known from then on;
// one that differs from what is known is too, counted as an ask (countFileIdentityAsks(), findWhenFoundGone()), and told to
// the listeners below, as askFileIdentity() tells them. Message thread.
void takeFileIdentity (const juce::File&, const FoundIdentity&);

// Everything known of files (their identities, above, and what getAudioFileInfo() read of them) forgotten, as the app's
// session closes a project (src/app/ProjectSession.h: setProject()), so that the record holds the files of the song open and
// of what was asked about since, not those of every song opened since Phazite started: what the one open project's parts
// hold of it they find again (a plan asks, a device's sound loaded takes it). Only there: a context made to build a song
// (an example song's, model/project/ExampleSongs.h) leaves it as it is. And how many entries the two hold now, for the tests.
// Message thread.
void forgetKnownFiles();
std::size_t countKnownFiles();

// For the tests' checks that a plan compiled from what changed plays as a fresh player's whole compile (tests/PlanCheck.h),
// set by nothing else, for the second compile of one comparison: while one lives, an ask of the disk about a file
// (askFileIdentity(), and so getFileIdentity()) answers what is known of it, and asks the disk only about a file nothing is
// known of, once. So the two compiles see one state of the disk: a clip's render that a job made in the background lands
// between them (ClipRenders.h) is in neither, where the first found it not there, not in the second alone. Message thread.
class HeldFileIdentities
{
public:
    HeldFileIdentities();
    ~HeldFileIdentities();

    JUCE_DECLARE_NON_COPYABLE (HeldFileIdentities)
};

// How many times the disk was asked about a file's identity (askFileIdentity()), with the reads taken that changed what was
// known (takeFileIdentity()), for tests and for findWhenFoundGone().
std::uint64_t countFileIdentityAsks() noexcept;

// Phazite wrote a sound file where a song may play one already (a DAWproject's audio unpacked at a path that was free): the
// disk is asked again about each file at its next getFileIdentity(). Any thread.
void noteFilesWritten() noexcept;

// Hears of a file whose identity was found changed by an ask of the disk, or by a read taken (takeFileIdentity()): ClipRenders,
// which a source written again gives another render to make (model/arrangement/internal/ClipRenders.h), the hits found in
// files (Transients.h), which drop the file's, a clip's waveform, which shows the file again, and a song's playback session,
// whose next plan plays the file as it is now (player/playback/internal/PlaybackSession.h). Told on the message thread, as the
// ask is made.
class FileIdentityListener
{
public:
    virtual ~FileIdentityListener() = default;
    virtual void fileIdentityChanged (const juce::File&) = 0;
};

void addFileIdentityListener (FileIdentityListener&);
void removeFileIdentityListener (FileIdentityListener&);

// What a reader tells of its file, with the file's name: its beats as a loop come from its loop data (the beats a WAV file's
// acid chunk or an AIFF file's Apple loop data say, unless they say it plays once), or else from a tempo in its name at
// which it lasts whole bars of four beats, when it lasts from one second to a minute; and the key its loop data say. From
// any thread.
AudioFileInfo readAudioFileInfo (const juce::AudioFormatReader&, const juce::String& name);

// A tempo in a name ("Break 120 BPM", "loop_128bpm"): a number from 50 to 250 just before or after "bpm".
std::optional<double> getTempoFromName (const juce::String&);

// A key in a name, as sample packs write them: a note from A to G with a sharp or a flat ("F#", "Bb"), and "m", "min",
// "minor", "maj" or "major" after it or as the next word ("Am", "C#min", "F# Minor", "Cmaj7"). A note alone counts where the
// name sets it apart: as its last word ("808 Long F"), in brackets ("Kick (F)"), with a sharp or a flat, or after "key" or
// "root" ("Key of G"); notesAlone false counts none of those, for a folder's name. A capital M is no minor ("FM Bass"), nor
// is a word that merely starts with a note ("Ambient", "Bass"). The first key with minor or major wins, else the first note.
std::optional<SoundKey> getKeyFromName (const juce::String&, bool notesAlone = true);

// Whether two names say the same of a sound: the same words, whatever their capitals and whatever is between them
// ("Shaker_Loop", "shaker loop"); or the same words but for a tempo (getTempoFromName()) and a key (getKeyFromName()) that
// only one of them gives, or both alike ("Shaker 82 BPM", "Shaker"), with words besides those. Names with a word the other
// hasn't ("Shaker 2", "Shaker") or with different tempos or keys ("Vox Am", "Vox Em") aren't alike.
bool areNamesAlike (const juce::String&, const juce::String&);

// The formats Phazite reads audio files in: JUCE's (WAV, AIFF, FLAC, Ogg Vorbis, Opus, MP3 and what the system adds) and its
// own of M4A files (M4aFile.h), from any thread. registerAudioFormats() gives the same to a manager of a caller's own, which
// reads the user's files too.
juce::AudioFormatManager& getAudioFormats();
void registerAudioFormats (juce::AudioFormatManager&);

// The names of the files these read, as a file chooser takes them ("*.wav;*.aiff").
juce::String getSoundFilePattern();

// The highest rate a sound file may say it has: a WAV's header takes any number for it (4 GHz, in a file made to), and
// what plays a sound steps through it by its rate (a sampler's voices; a clip's resampler, which a file at thousands of
// times the engine's rate would ask for a ratio as large).
inline constexpr double highestSampleRate = 768000.0;

// A reader of a sound file, by Phazite's formats (getAudioFormats()) or by the formats a caller keeps of its own; or of a
// stream in one format. None for one that no format reads, or that isn't sound Phazite plays: a rate that isn't a number,
// not above 0 or above highestSampleRate, no channels, or a negative length. Every reader of a sound file Phazite makes is
// made here, so that nothing reads a sound at a rate beyond the bound (tools/check-architecture.sh can't count this: a new
// reader is made through these). From any thread, as the formats allow.
std::unique_ptr<juce::AudioFormatReader> makeAudioReader (const juce::File&);
std::unique_ptr<juce::AudioFormatReader> makeAudioReader (juce::AudioFormatManager&, const juce::File&);
std::unique_ptr<juce::AudioFormatReader> makeAudioReader (juce::AudioFormat&, std::unique_ptr<juce::InputStream>);

// Why a sound file has nothing to play, as a sentence for the user, who knows it by this name: no reader of it
// (makeAudioReader()), for what its format says of it, or not one sample. Empty for a file that has. Any thread, which reads it.
juce::String findWhyNoSound (const juce::File&, const juce::String& name);

// Silence in place of every sample read from a file that isn't sound (devices::soundOf(): not a number, an infinity, or beyond
// any level sound has), as a float file can hold: a sampler reading one between its samples spreads it to its neighbours, its
// filters keep it for the rest of the note, and the engine silences the whole mix while any track plays one (its last line
// of defence). For what a device reads whole from a file before it plays it. How many samples it cleared. From any thread.
int clearWhatIsNotSound (juce::AudioBuffer<float>&) noexcept;
} // namespace phazite
