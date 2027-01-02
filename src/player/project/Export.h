// SPDX-License-Identifier: AGPL-3.0-or-later
// Export (docs/design.md, section 18; roadmap step 1.8): the song rendered to a WAV, FLAC or MP3 file, or to the one a share
// link has (SharedSong.h), through the master's devices, from its start to its end (getSongEnd()) with the tails of notes and
// effects after it, and normalized to an integrated loudness (EBU R128, ITU-R BS.1770) if asked, never pushing its true peak
// over a ceiling. Phazite's engine plays it offline (player/playback/internal/OfflineRender.h), into a temporary file next to
// the chosen one, which replaces it only when it is complete; the file is then measured again, for the report.
//
// Or its stems (roadmap step 2.11): a file for each channel that reaches the master (internal/ExportScope.h: getStemChannels()),
// so that together they add up to the mix without the master's devices, all from the song's start so that they line up,
// in the same format and never normalized. They go into a folder, written next to it and swapped in only when every
// stem is complete; the folder they replace goes to the recycle bin.
//
// Or the song and its stems for a share link, whose page switches them on and off: the song as ever, and beside it all of
// the stems in one file, each with the sound that the master gives the song, so that together they are the song as it was
// played (internal/SharedStems.h).
//
// Or a part of the song or of its stems (ExportPart.h: the loop or a section; roadmap step S5.8), written the same way: as the
// song has it there, to the sample, or as a loop that repeats without a gap.
//
// Or the notes of the song's tracks, or of a part of them, as a MIDI file for other programs (model/project/internal/
// MidiFileWriter.h; roadmap step S5.8): made of the song as it is, with nothing played, so the song plays on meanwhile.
#pragma once

#include "ExportPart.h"
#include "model/base/Progress.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
struct ExportSettings
{
    enum class Format
    {
        wav,
        flac,
        mp3,
        opus, // Opus at 256 kbit/s in an MP4 file, for a share link: the song at its own level
        midi  // the notes alone, in a MIDI file: no sound, so no stems and none of what follows but a part
    };

    Format format = Format::wav;
    double sampleRate = 44100.0;          // for an MP3, at most maxMp3SampleRate; for Opus, opusSampleRate
    int bitDepth = 24;                    // 16 or 24 (dithered when 16), or 32 for WAV's floating point; an MP3 has none
    int bitRate = 320;                    // an MP3's, in kbit/s
    std::optional<double> loudnessTarget; // integrated LUFS; none leaves the mix as it is; never for stems
    double truePeakCeiling = -1.0;        // dBTP, which normalizing never pushes the true peak over
    bool stems = false;                   // the stems, into a folder, rather than the song into a file; for Opus, beside it
    std::vector<double> waveformBars {};  // the bars to report the waveform of (SharedSong::bars); none for no waveform
    std::optional<ExportPart> part {};    // a part of the song in the place of the whole; never for Opus, nor as a loop for MIDI
};

// The choices offered: sample rates (MP3 has none over 48 kHz), bit depths, an MP3's bit rates, and the range of loudness
// targets and ceilings.
inline constexpr double exportSampleRates[] { 44100.0, 48000.0, 88200.0, 96000.0 };
inline constexpr double maxMp3SampleRate = 48000.0;
inline constexpr double opusSampleRate = 48000.0; // the one it plays at, whatever it is made of
inline constexpr int exportBitDepths[] { 16, 24, 32 };
inline constexpr int exportBitRates[] { 128, 192, 256, 320 };
inline constexpr double minLoudnessTarget = -30.0, maxLoudnessTarget = -5.0;
inline constexpr double minTruePeakCeiling = -6.0, maxTruePeakCeiling = 0.0;

// Whether the settings can be written: a sample rate offered for the format, a bit depth offered (32 bits for WAV only) or,
// for an MP3, a bit rate, a loudness target and a ceiling in their ranges, no loudness target for stems nor for Opus, and no
// part of the song for Opus; for MIDI, which has no sound, only that there are no stems, no loudness target and no loop.
bool isValid (const ExportSettings&);

// ".wav", ".flac", ".mp3", ".mid" or, for Opus, ".mp4".
juce::String getFileSuffix (ExportSettings::Format);

// The folder an export of stems writes next to the song's file: "<song> Stems". And the one file that has all of them beside
// a song written as Opus: "<song> Stems.mp4".
juce::File getStemsFolder (const juce::File& songFile);
juce::File getStemsFile (const juce::File& songFile);

// The file a part of the song goes into, next to the song's, by what its name says of it (SongPart::fileName):
// "<song> (Chorus).wav"; its stems go into the folder next to that one: "<song> (Chorus) Stems".
juce::File getPartFile (const juce::File& songFile, const juce::String& partName);

// What an export wrote: its file, measured again (or for Opus, which nothing here reads back, as it was played), or why there
// is none. For stems, file is their folder, and stems the files in it, in the mixer's order; they aren't measured. For the
// song as Opus with its stems, file is the song's, and stems the one they are in. A MIDI file has nothing to measure: seconds
// is how long what it covers of the song is.
struct ExportReport
{
    juce::Result result = juce::Result::ok();
    juce::File file {};
    double seconds = 0.0;
    double integratedLufs = -100.0; // -100 for silence, or for less than 400 ms of sound
    double truePeakDb = -100.0;
    juce::Array<juce::File> stems {};
    // What the user should be told that the export went without, a sentence each: a sampler's instrument that couldn't be read, which
    // played silent (OfflineRender::getNotices()), and the plug-ins that weren't there to play (internal/LeftOutPlugins.h); and
    // the notes a MIDI file has nothing for.
    juce::StringArray notices {};
    int noteTracks = 0;                     // how many tracks a MIDI file has the notes of
    std::vector<unsigned char> waveform {}; // of ExportSettings::waveformBars (internal/SharedSong.h: measureWaveform())
};

// How many LU the file is under the loudness target because the true-peak ceiling held its gain back (normalizing is one
// gain: it never limits), or 0 when it met the target, within half an LU, or had none.
double getLoudnessShortfall (const ExportSettings&, const ExportReport&);

// An export in progress, the song's or its stems', rendering on a thread of its own while this lives (stems one after
// another; internal/Export.h starts one). It stops playback first, has the project's plug-ins while it renders, and lets
// the project play again when it is done; a MIDI file's has nothing to do with either, and only writes. The report comes on the
// message thread, once, after the render
// thread has finished; deleting this first cancels the export, without a report, and leaves any file or folder that was
// there. Delete it on the message thread; the project must outlive it.
class SongExport
{
public:
    ~SongExport();

    float getProgress() const;                 // from 0 to 1
    std::optional<RenderWait> getWait() const; // a plug-in it waits for (model/base/Progress.h)

    struct Impl; // the render, and what its thread shares with this (Export.cpp)
    explicit SongExport (std::unique_ptr<Impl>);

private:
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE (SongExport)
};
} // namespace phazite
