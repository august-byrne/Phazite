// SPDX-License-Identifier: AGPL-3.0-or-later
// Golden renders (tests/golden/renders): songs made through the model (TestSong.h), each showing what plays in a song, are
// rendered offline through the reference engine and the candidate (RenderHarness.h), and
// the levels of each 100 ms block are compared with a committed fingerprint, so that a change to how Phazite plays a song
// fails a test. Each render is checked first, so that a broken one never becomes the golden file. GoldenFiles.h says how to
// regenerate them.
#include "RenderHarness.h"
#include "TestSong.h"
#include "devices/drums/DrumSampler.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "devices/wavetable/FactoryWavetables.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/InstrumentLoads.h"
#include "player/devices/internal/SamplerInstruments.h"

#include <algorithm>
#include <cmath>

using phazite::test::Fingerprint;
using phazite::test::TestSong;

namespace
{
using phazite::test::describeLevels;
using phazite::test::estimateFrequency;
using phazite::test::floorDb;
using phazite::test::formatLevel;
using phazite::test::getPower;
using phazite::test::isBetween;
using phazite::test::isLouder;

phazite::BeatPosition beat (double b)
{
    return phazite::BeatPosition::fromBeats (b);
}

phazite::test::GoldenRender golden (const char* name, const char* about, double seconds,
                                    std::function<bool (const Fingerprint&, const juce::AudioBuffer<float>&)> check)
{
    return { name,
             juce::String ("Golden render (tests/GoldenRenderTests.cpp): ") + about
                 + " Regenerate with PHAZITE_UPDATE_GOLDEN=1 (CLAUDE.md).",
             seconds, std::move (check) };
}

//==============================================================================
// The mix, at 120 BPM (a beat is 0.5 s): Low, a 220 Hz tone from 0 to 2 s whose volume falls from 0 to -12 dB, and
// High, a quieter 660 Hz tone from 1 to 2.5 s, panned halfway left, with a send after its fader to a reverb's track; both
// in a bus at -3 dB. (No digits in the files' names: Phazite would read a tempo in them and stretch the clips.)
void addMix (TestSong& song)
{
    song.setTempo (120.0);
    const auto low = song.firstTrack;
    song.rename (low, "Low");
    const auto high = song.addTrack ("High");

    const auto sounds = song.getSoundsFolder();
    song.addAudioClip (low, phazite::test::writeSound (sounds.getChildFile ("Low Tone.wav"), 2.0, 220.0, 0.5f), 0.0);
    song.addAudioClip (high, phazite::test::writeSound (sounds.getChildFile ("High Tone.wav"), 1.5, 660.0, 0.25f), 2.0);

    song.addAutomation (song.getVolumeParameter (low), { { beat (0.0), phazite::decibelsToFaderPosition (0.0f) },
                                                         { beat (4.0), phazite::decibelsToFaderPosition (-12.0f) } });
    song.setPan (high, -0.5f);

    const auto bus = song.addBus ("Bus", { low, high });
    song.setVolume (bus, -3.0f);
    song.addEffectTrack (high, phazite::devices::Reverb::typeID);
}

// Low alone in the middle, High panned left, the reverb's tail after both, and the tail fading.
bool soundsLikeTheMix (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    REQUIRE (fingerprint.size() == 40);

    // 0.5-0.6 s: Low alone, in the middle.
    const auto& lowAlone = fingerprint[5].rms;
    const auto lowInTheMiddle = lowAlone[0] > -30.0f && lowAlone[1] > -30.0f && std::abs (lowAlone[0] - lowAlone[1]) < 0.01f;
    CHECK_MESSAGE (lowInTheMiddle,
                   ("0.50-0.60 s: Low alone should be above -30 dBFS and as loud on each side; its RMS is " + describeLevels (lowAlone))
                       .toStdString());

    // 1.5-1.6 s: High too, panned left.
    const auto& withHigh = fingerprint[15].rms;
    const auto highOnTheLeft = withHigh[0] > withHigh[1] + 0.5f;
    CHECK_MESSAGE (
        highOnTheLeft,
        ("1.50-1.60 s: with High, panned left, the left side should be louder; the RMS is " + describeLevels (withHigh)).toStdString());

    // 2.6-2.7 s: both tones have ended, and the reverb's tail is left.
    const auto& tail = fingerprint[26].rms;
    const auto hasTail = std::max (tail[0], tail[1]) > floorDb + 10.0f;
    CHECK_MESSAGE (hasTail, ("2.60-2.70 s: the reverb's tail should be above " + formatLevel (floorDb + 10.0f) + " dBFS; its RMS is "
                             + describeLevels (tail))
                                .toStdString());

    // 3.9-4.0 s: the tail has faded, on each side.
    const auto& faded = fingerprint[39].rms;
    auto tailFades = true;

    for (size_t channel = 0; channel < faded.size(); ++channel)
        tailFades = tailFades && std::max (faded[channel], floorDb) < std::max (tail[channel], floorDb) - 6.0f;

    CHECK_MESSAGE (
        tailFades,
        ("3.90-4.00 s: the reverb's tail should have faded by 6 dB since 2.60-2.70 s; its RMS is " + describeLevels (faded)).toStdString());

    return lowInTheMiddle && highOnTheLeft && hasTail && tailFades;
}

//==============================================================================
constexpr double exodusSeconds = 24.0; // its intro, 8 bars speeding up from 50 BPM to 114 (22.5 s), and the theme's first beats

// Something in every block of its 24 seconds (the drums, the basses and the arpeggio play through the intro, a narrow
// band at first between the master's high-pass and low-pass, which open bar by bar), and the intro swelling into the
// theme, quieter at first, as its recording's does; and the theme's first kick, with the filters open, peaking high.
bool soundsLikeExodus (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    REQUIRE (fingerprint.size() == (size_t) std::lround (exodusSeconds * 10.0));
    auto everywhere = true;

    for (const auto& block : fingerprint)
        everywhere = everywhere && std::min (block.rms[0], block.rms[1]) > -50.0f;

    CHECK_MESSAGE (everywhere, "every 100 ms of the Exodus example should be above -50 dBFS on each side");

    // The intro's first four seconds and the theme's first second, by their blocks' average level.
    const auto average = [&fingerprint] (int from, int to)
    {
        auto sum = 0.0f;

        for (auto i = from; i < to; ++i)
            sum += fingerprint[(size_t) i].rms[0];

        return sum / (float) (to - from);
    };

    const auto intro = average (0, 40), theme = average (228, 240);
    const auto louder = theme > intro + 2.0f;
    CHECK_MESSAGE (louder, ("the theme should be 2 dB louder than the intro's start; the intro is " + formatLevel (intro)
                            + " dBFS and the theme " + formatLevel (theme) + " dBFS")
                               .toStdString());

    const auto firstKick = std::max ({ fingerprint[225].peak[0], fingerprint[226].peak[0], fingerprint[227].peak[0] });
    const auto kick = firstKick > -12.0f;
    CHECK_MESSAGE (kick,
                   ("22.50-22.80 s: the theme's first kick should peak above -12 dBFS; it peaks at " + formatLevel (firstKick) + " dBFS")
                       .toStdString());

    return everywhere && louder && kick;
}

//==============================================================================
// The synth song, at 120 BPM: Phazite's synth with its first oscillator on Saw Build, low in the table, and
// its second on Vowels an octave down, each in unison four times over and spread across the stereo field, its third
// envelope lifting the first oscillator up its table at each note's start, through its filter: a chord from 0 to 1.5 s,
// another from 1.5 to 3 s, then the release.
void addSynthSong (TestSong& song)
{
    using phazite::devices::Synth;
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    const auto synth = song.setInstrument (track, Synth::typeID);

    const auto device = phazite::getDeviceHandle (song.context, synth);
    device.setFactoryWavetable (0, phazite::devices::findFactoryWavetable ("Saw Build"));
    device.setFactoryWavetable (1, phazite::devices::findFactoryWavetable ("Vowels"));

    song.setParameter (synth, "osc1Position", 0.2f);
    song.setParameter (synth, "osc2On", 1.0f);
    song.setParameter (synth, "osc2Pitch", -12.0f);
    song.setParameter (synth, "osc2Position", 0.5f);
    song.setParameter (synth, "osc2Level", 0.5f);
    song.setParameter (synth, "unisonVoices", 3.0f); // four
    song.setParameter (synth, "unisonDetune", 15.0f);
    song.setParameter (synth, "mod2Source", (float) Synth::ModSource::envelope3);
    song.setParameter (synth, "mod2Target", (float) Synth::ModTarget::osc1Position);
    song.setParameter (synth, "mod2Amount", 0.6f);

    const auto clip = song.addMidiClip (track, 0.0, 6.0);
    song.addChord (clip, { 48, 51, 55, 58 }, 0.0, 3.0);
    song.addChord (clip, { 44, 48, 51, 55 }, 3.0, 3.0);
}

// Something on each side while the chords play, wider than the middle somewhere (its unison spreads it), and quiet once
// they have rung out.
bool soundsLikeTheSynth (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    REQUIRE (fingerprint.size() == 40);
    auto playing = true, wide = false;

    for (size_t block = 1; block < 29; ++block)
    {
        const auto& rms = fingerprint[block].rms;
        playing = playing && std::min (rms[0], rms[1]) > -40.0f;
        wide = wide || std::abs (rms[0] - rms[1]) > 0.05f;
    }

    CHECK_MESSAGE (playing, "0.10-2.90 s: the chords should be above -40 dBFS on each side");
    CHECK_MESSAGE (wide, "0.10-2.90 s: the unison should make the sides differ somewhere");

    const auto& after = fingerprint[37].rms;
    const auto quiet = std::max (after[0], after[1]) < -60.0f;
    CHECK_MESSAGE (quiet, ("3.70-3.80 s: the chords should have rung out; the RMS is " + describeLevels (after)).toStdString());
    return playing && wide && quiet;
}

// A sine that starts loud and dies away (by 60 dB a second), for a clip played backwards: written as writeSound() writes
// tones, in mono.
juce::File writeDecay (const juce::File& file, double seconds, double frequency)
{
    constexpr double sampleRate = 44100.0;
    juce::AudioBuffer<float> buffer (1, (int) (seconds * sampleRate));

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const auto t = i / sampleRate;
        buffer.setSample (0, i, (float) (0.5 * std::pow (10.0, -3.0 * t) * std::sin (juce::MathConstants<double>::twoPi * frequency * t)));
    }

    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    return file;
}

//==============================================================================
// Phazite's drum sampler as it is made, with its kit, for two bars at 120 BPM: a kick on the first and third beats, a snare
// on the second and fourth, and a closed hi-hat, quieter, on every half beat.
void addDrumSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::DrumSampler::typeID);
    const auto clip = song.addMidiClip (track, 0.0, 8.0);

    for (int beatNumber = 0; beatNumber < 8; ++beatNumber)
        song.addNote (clip, beatNumber % 2 == 0 ? 36 : 38, beatNumber, 0.25);

    for (int half = 0; half < 16; ++half)
        song.addNote (clip, 42, half * 0.5, 0.25, 80);
}

// Each beat's hit is louder than the end of the beat before it, and the first kick is loud.
bool soundsLikeTheDrums (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    auto hits = true;

    for (size_t beatNumber = 1; beatNumber < 8; ++beatNumber)
        hits = isLouder (fingerprint, beatNumber * 5, beatNumber * 5 - 1, 3.0f, "each beat's hit") && hits;

    const auto kick = fingerprint.front().peak[0] > -18.0f;
    CHECK_MESSAGE (
        kick, ("0.00-0.10 s: the kick should peak above -18 dBFS; it peaks at " + formatLevel (fingerprint.front().peak[0])).toStdString());
    return hits && kick;
}

//==============================================================================
// Phazite's drum sampler with its kit and three pads' filters on, at 120 BPM: the kick through a resonant low pass at
// 150 Hz, the snare through a high pass at 2 kHz, and the closed hi-hat through a band pass at 8 kHz that a soft hit closes
// by up to three octaves. Each alone for a beat first (the kick, the snare, the hi-hat hit hard, then softly), then a bar
// of them together: the kick on the first and third beats, the snare on the second and fourth, the hi-hat on every half
// beat, hard and soft in turn.
void addDrumFiltersSong (TestSong& song)
{
    using phazite::devices::DrumSampler;
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    const auto drums = song.setInstrument (track, DrumSampler::typeID);
    song.setParameter (drums, "pad36FilterOn", 1.0f);
    song.setParameter (drums, "pad36Filter", (float) DrumSampler::FilterType::lowPass);
    song.setParameter (drums, "pad36Cutoff", 150.0f);
    song.setParameter (drums, "pad36Resonance", 0.6f);
    song.setParameter (drums, "pad38FilterOn", 1.0f);
    song.setParameter (drums, "pad38Filter", (float) DrumSampler::FilterType::highPass);
    song.setParameter (drums, "pad38Cutoff", 2000.0f);
    song.setParameter (drums, "pad42FilterOn", 1.0f);
    song.setParameter (drums, "pad42Filter", (float) DrumSampler::FilterType::bandPass);
    song.setParameter (drums, "pad42Cutoff", 8000.0f);
    song.setParameter (drums, "pad42VelocityToCutoff", 36.0f);

    const auto clip = song.addMidiClip (track, 0.0, 8.0);
    song.addNote (clip, 36, 0.0, 0.25);
    song.addNote (clip, 38, 1.0, 0.25);
    song.addNote (clip, 42, 2.0, 0.25, 127);
    song.addNote (clip, 42, 3.0, 0.25, 32);

    for (int beatNumber = 4; beatNumber < 8; ++beatNumber)
        song.addNote (clip, beatNumber % 2 == 0 ? 36 : 38, beatNumber, 0.25);

    for (int half = 8; half < 16; ++half)
        song.addNote (clip, 42, half * 0.5, 0.25, half % 2 == 0 ? 127 : 48);
}

// The band of a block that holds the most.
size_t findLoudestBand (const Fingerprint& fingerprint, size_t block)
{
    const auto& bands = fingerprint[block].bands;
    return (size_t) (std::max_element (bands.begin(), bands.end()) - bands.begin());
}

// A block's bands, for a check's message.
juce::String describeBands (const Fingerprint& fingerprint, size_t block)
{
    juce::String text;

    for (const auto band : fingerprint[block].bands)
        text << formatLevel (band) << " ";

    return text.trimEnd();
}

// Each filter heard alone: the kick low, with nothing from 1.4 kHz up; the snare high, its body (177 to 707 Hz) well under
// its top (5.7 to 11.3 kHz); the hi-hat hit hard loudest from 5.7 kHz up, little of it under 1.4 kHz, and hit softly
// darker, its band pass closed. Then each kick of the bar louder than the end of the beat before it.
bool soundsLikeTheFilteredDrums (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    REQUIRE (fingerprint.size() == 40);
    constexpr size_t kick = 1, snare = 5, hardHat = 10, softHat = 15; // a block of each alone

    const auto& kickBands = fingerprint[kick].bands;
    const auto lowKick = findLoudestBand (fingerprint, kick) <= 2
                         && std::all_of (kickBands.begin() + 6, kickBands.end(), [&kickBands] (float band)
                                         { return band < *std::max_element (kickBands.begin(), kickBands.end()) - 50.0f; });
    CHECK_MESSAGE (lowKick, ("0.10-0.20 s: the kick, low-passed at 150 Hz, should be loudest under 177 Hz with every band from 1.4 kHz up "
                             "50 dB under it; its bands are "
                             + describeBands (fingerprint, kick))
                                .toStdString());

    const auto& snareBands = fingerprint[snare].bands;
    const auto highSnare = std::max (snareBands[3], snareBands[4]) < snareBands[8] - 10.0f;
    CHECK_MESSAGE (highSnare, ("0.50-0.60 s: the snare, high-passed at 2 kHz, should have its body 10 dB under its top; its bands are "
                               + describeBands (fingerprint, snare))
                                  .toStdString());

    const auto& hard = fingerprint[hardHat].bands;
    const auto& soft = fingerprint[softHat].bands;
    const auto brightHat = findLoudestBand (fingerprint, hardHat) == 8 && hard[5] < hard[8] - 20.0f;
    CHECK_MESSAGE (brightHat, ("1.00-1.10 s: the hi-hat hit hard, band-passed at 8 kHz, should be loudest from 5.7 to 11.3 kHz, 20 dB over "
                               "707 Hz to 1.4 kHz; its bands are "
                               + describeBands (fingerprint, hardHat))
                                  .toStdString());

    const auto darkerSoftly = hard[8] - hard[6] > soft[8] - soft[6] + 5.0f;
    CHECK_MESSAGE (darkerSoftly, ("1.50-1.60 s: the hi-hat hit softly should be darker than hit hard, its band pass closed: 1.4 to 2.8 kHz "
                                  "5 dB nearer its top; its bands are "
                                  + describeBands (fingerprint, softHat) + ", hit hard " + describeBands (fingerprint, hardHat))
                                     .toStdString());

    auto kicks = true;

    for (const auto beatNumber : { (size_t) 4, (size_t) 6 })
        kicks = isLouder (fingerprint, beatNumber * 5, beatNumber * 5 - 1, 3.0f, "each kick of the bar") && kicks;

    return lowKick && highSnare && brightHat && darkerSoftly && kicks;
}

//==============================================================================
// Phazite's sampler as it is made, playing its 808 at 120 BPM: C2, its root, from 0 to 0.75 s, C3 from 1 to 1.75 s and G2
// from 2 to 2.75 s.
void addSamplerSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::Sampler::typeID);
    const auto clip = song.addMidiClip (track, 0.0, 6.0);
    song.addNote (clip, 36, 0.0, 1.5);
    song.addNote (clip, 48, 2.0, 1.5);
    song.addNote (clip, 43, 4.0, 1.5);
}

// Whether a stretch of a render plays a pitch, within a share of it either way.
bool playsPitch (const juce::AudioBuffer<float>& audio, double startSeconds, double seconds, double hertz, double within,
                 const juce::String& why)
{
    const auto measured = estimateFrequency (audio, 0, phazite::test::renderSampleRate, startSeconds, seconds);
    const auto inTune = std::abs (measured / hertz - 1.0) < within;
    CHECK_MESSAGE (inTune, (juce::String (startSeconds, 2) + "-" + juce::String (startSeconds + seconds, 2) + " s: " + why + " at "
                            + juce::String (hertz, 1) + " Hz; it plays " + juce::String (measured, 1) + " Hz")
                               .toStdString());
    return inTune;
}

// Each note in tune against the root key, nothing between them, and nothing once the last has let go.
bool soundsLikeTheSampler (const Fingerprint& fingerprint, const juce::AudioBuffer<float>& audio)
{
    auto ok = playsPitch (audio, 0.25, 0.45, 65.41, 0.05, "C2, the 808's root, should play it as it is");
    ok = playsPitch (audio, 1.25, 0.45, 130.81, 0.05, "C3 should play it an octave up") && ok;
    ok = playsPitch (audio, 2.25, 0.45, 98.0, 0.05, "G2 should play it a fifth up") && ok;
    ok = isLouder (fingerprint, 10, 8, 20.0f, "a note let go stops, and the next starts") && ok;
    return isBetween (fingerprint, 35, -100.0f, -60.0f, "nothing plays after the last note") && ok;
}

// Phazite's sampler playing an instrument (SamplerInstruments.h) of what SFZ files are made of, each on keys of its own,
// at 120 BPM (a beat is half a second): two velocity layers on A3 (soft 220 Hz, loud 330 Hz); a round robin of two on C4
// (300, then 400 Hz); a release sound on E4 (600 Hz, as its key comes up); a quarter of a second of 480 Hz looped on G4;
// a cut group, A4's hum (250 Hz) cut by B4 (500 Hz); and D4 (350 Hz) held by the sustain pedal after its key is up. The
// one below a key's played on its own key. Loaded before the render, as a render waits for none.
void addSamplerInstrumentSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    const auto sampler = song.setInstrument (track, phazite::devices::Sampler::typeID);
    const auto folder = song.getSoundsFolder().getChildFile ("Kinds");
    phazite::test::writeSound (folder.getChildFile ("soft.wav"), 2.0, 220.0);
    phazite::test::writeSound (folder.getChildFile ("loud.wav"), 2.0, 330.0);
    phazite::test::writeSound (folder.getChildFile ("first.wav"), 2.0, 300.0);
    phazite::test::writeSound (folder.getChildFile ("second.wav"), 2.0, 400.0);
    phazite::test::writeSound (folder.getChildFile ("release.wav"), 0.4, 600.0);
    phazite::test::writeSound (folder.getChildFile ("loop.wav"), 0.25, 480.0); // 11,025 samples, 120 whole turns
    phazite::test::writeSound (folder.getChildFile ("hum.wav"), 2.0, 250.0);
    phazite::test::writeSound (folder.getChildFile ("cut.wav"), 2.0, 500.0);
    phazite::test::writeSound (folder.getChildFile ("held.wav"), 2.0, 350.0);
    const auto instrument = folder.getChildFile ("Kinds.sfz");
    REQUIRE (instrument.replaceWithText ("<group> ampeg_release=0.05\n"
                                         "<region> sample=soft.wav key=57 hivel=80\n"
                                         "<region> sample=loud.wav key=57 lovel=81\n"
                                         "<region> sample=first.wav key=60 seq_length=2 seq_position=1\n"
                                         "<region> sample=second.wav key=60 seq_length=2 seq_position=2\n"
                                         "<region> sample=release.wav key=64 trigger=release loop_mode=one_shot\n"
                                         "<region> sample=loop.wav key=67 loop_mode=loop_continuous loop_start=0 loop_end=11024\n"
                                         "<region> sample=hum.wav key=69 group=1 off_by=2\n"
                                         "<region> sample=cut.wav key=71 group=2\n"
                                         "<region> sample=held.wav key=62\n"));
    auto& played = *phazite::findSong (song.context);
    REQUIRE (phazite::setSamplerInstrument (played, sampler, instrument));
    REQUIRE (phazite::test::runTimersUntil (
        [&] { return phazite::getInstrumentInfo (played, sampler).state == phazite::InstrumentInfo::State::loaded; }));

    const auto clip = song.addMidiClip (track, 0.0, 12.0);
    song.addNote (clip, 57, 0.0, 1.0, 40);  // 0 to 0.5 s: soft
    song.addNote (clip, 57, 1.0, 1.0, 120); // 0.5 to 1 s: loud
    song.addNote (clip, 60, 2.0, 0.8);      // 1 to 1.4 s: the first of the round
    song.addNote (clip, 60, 3.0, 0.8);      // 1.5 to 1.9 s: the second
    song.addNote (clip, 64, 4.0, 0.5);      // 2 to 2.25 s: nothing, then its release sound
    song.addNote (clip, 67, 5.5, 1.5);      // 2.75 to 3.5 s: looped past its recording's end
    song.addNote (clip, 69, 7.0, 2.0);      // 3.5 to 4.5 s: the hum, cut at 3.8 s
    song.addNote (clip, 71, 7.6, 0.8);      // 3.8 to 4.2 s: what cuts it
    auto& model = *phazite::findSong (song.context);
    const auto beat = [] (double at) { return phazite::BeatPosition::fromBeats (at); };
    phazite::addControl (model, clip, beat (9.2), phazite::ControlKind::controller, 64, 127); // 4.6 s: the pedal down
    song.addNote (clip, 62, 9.4, 0.4);                                                        // 4.7 to 4.9 s: held by it
    phazite::addControl (model, clip, beat (10.6), phazite::ControlKind::controller, 64, 0);  // 5.3 s: up
}

// Each kind plays as an SFZ instrument says, and nothing plays where none should.
bool soundsLikeTheInstrument (const Fingerprint& fingerprint, const juce::AudioBuffer<float>& audio)
{
    auto ok = playsPitch (audio, 0.1, 0.3, 220.0, 0.03, "a soft A3 should play the soft layer");
    ok = playsPitch (audio, 0.6, 0.3, 330.0, 0.03, "a loud A3 should play the loud layer") && ok;
    ok = playsPitch (audio, 1.05, 0.3, 300.0, 0.03, "the first C4 should play the round's first") && ok;
    ok = playsPitch (audio, 1.55, 0.3, 400.0, 0.03, "the second C4 should play the round's second") && ok;
    ok = isBetween (fingerprint, 21, -100.0f, -60.0f, "E4's key down plays nothing") && ok;
    ok = playsPitch (audio, 2.3, 0.25, 600.0, 0.03, "E4's key coming up should play its release sound") && ok;
    ok = playsPitch (audio, 3.1, 0.35, 480.0, 0.03, "G4 should loop its quarter of a second while held") && ok;
    ok = playsPitch (audio, 3.55, 0.2, 250.0, 0.03, "A4 should hum") && ok;
    ok = playsPitch (audio, 3.9, 0.25, 500.0, 0.03, "B4 should play alone, its group cutting A4's hum") && ok;
    ok = isBetween (fingerprint, 44, -100.0f, -60.0f, "the hum stays cut once B4 lets go") && ok;
    ok = playsPitch (audio, 5.0, 0.25, 350.0, 0.03, "D4 should ring on under the pedal after its key is up") && ok;
    return isBetween (fingerprint, 56, -100.0f, -60.0f, "nothing plays once the pedal is up") && ok;
}

// Four hits a quarter of a second apart, at 900, 600, 450 and 300 Hz, each dying away within it, at 48 kHz: what the
// sampler slices.
juce::File writeHits (const juce::File& file)
{
    constexpr double sampleRate = 48000.0;
    constexpr double pitches[] = { 900.0, 600.0, 450.0, 300.0 };
    const auto spacing = (int) (0.25 * sampleRate);
    juce::AudioBuffer<float> buffer (1, 4 * spacing);

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const auto t = (i % spacing) / sampleRate;
        const auto pitch = pitches[i / spacing];
        buffer.setSample (0, i, (float) (0.6 * std::exp (-t / 0.03) * std::sin (juce::MathConstants<double>::twoPi * pitch * t)));
    }

    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    return file;
}

// The hits on the sampler, sliced where each begins, at 120 BPM: the last slice on the first beat, then the third, the
// second and the first, each on its note.
void addSliceSong (TestSong& song)
{
    using phazite::devices::Sampler;
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    const auto sampler = song.setInstrument (track, Sampler::typeID);
    REQUIRE (phazite::getDeviceHandle (song.context, sampler).setSampleFile (writeHits (song.getSoundsFolder().getChildFile ("Hits.wav"))));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    song.setParameter (sampler, "mode", (float) Sampler::Mode::slice);
    song.setParameter (sampler, "sensitivity", 1.0f);
    const auto clip = song.addMidiClip (track, 0.0, 4.0);

    for (int slice = 0; slice < 4; ++slice)
        song.addNote (clip, Sampler::firstSliceNote + 3 - slice, slice, 0.5);
}

// Each note plays its slice's hit: 300 Hz first, then 450, 600 and 900; a slice ends where the next hit begins.
bool soundsLikeTheSlices (const Fingerprint& fingerprint, const juce::AudioBuffer<float>& audio)
{
    auto ok = playsPitch (audio, 0.01, 0.1, 300.0, 0.03, "the first note should play the fourth slice");
    ok = playsPitch (audio, 0.51, 0.1, 450.0, 0.03, "the second should play the third") && ok;
    ok = playsPitch (audio, 1.01, 0.1, 600.0, 0.03, "the third should play the second") && ok;
    ok = playsPitch (audio, 1.51, 0.1, 900.0, 0.03, "the fourth should play the first") && ok;
    ok = isLouder (fingerprint, 5, 8, 30.0f, "the second note's slice ends where the next hit begins, a quarter second in") && ok;
    return isBetween (fingerprint, 25, -100.0f, -60.0f, "nothing plays after the last slice") && ok;
}

//==============================================================================
// Phazite's FM synth as it is made, its electric piano: three chords of two beats each at 120 BPM, C, F and G major, then
// their release.
void addFmSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::FmSynth::typeID);
    const auto clip = song.addMidiClip (track, 0.0, 6.0);
    song.addChord (clip, { 48, 52, 55 }, 0.0, 2.0);
    song.addChord (clip, { 53, 57, 60 }, 2.0, 2.0);
    song.addChord (clip, { 55, 59, 62 }, 4.0, 2.0);
}

// The chords play, each struck louder than the last was as it ended (the piano dies away as it is held), and they ring
// out after their release.
bool soundsLikeTheEPiano (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    auto ok = true;

    for (size_t block = 1; block < 29; ++block)
        ok = isBetween (fingerprint, block, -40.0f, 0.0f, "the chords play") && ok;

    ok = isLouder (fingerprint, 10, 9, 1.0f, "the second chord is struck") && ok;
    ok = isLouder (fingerprint, 20, 19, 1.0f, "the third chord is struck") && ok;
    return isLouder (fingerprint, 15, 39, 20.0f, "their release has rung out") && ok;
}

//==============================================================================
// A tone played plain from 0 to 1 s, then again from 2 to 3 s turned down 6 dB by its clip's gain, at 120 BPM.
void addClipGainSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto tone = phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 1.0, 440.0, 0.25f);
    song.addAudioClip (song.firstTrack, tone, 0.0);
    const auto quieter = song.addAudioClip (song.firstTrack, tone, 4.0);
    phazite::setClipGain (song.context, quieter, -6.0f);
}

bool soundsLikeClipGain (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    const auto plain = getPower (fingerprint[5]);
    auto ok = isBetween (fingerprint, 5, -30.0f, -6.0f, "the tone plays");
    ok = isBetween (fingerprint, 25, plain - 6.5f, plain - 5.5f, "the second clip is 6 dB quieter") && ok;
    ok = isBetween (fingerprint, 15, -100.0f, floorDb, "nothing plays between the clips") && ok;
    return isBetween (fingerprint, 35, -100.0f, floorDb, "nothing plays after them") && ok;
}

// Four tones of 0.9 s, one each second at 120 BPM, each fading in over its first 0.3 s and out over its last 0.3 s, with
// linear, convex, concave and S-curve fades.
void addFadesSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto tone = phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 0.9, 330.0, 0.25f);
    int i = 0;

    for (const auto* shape : { "clip.fadeLinear", "clip.fadeConvex", "clip.fadeConcave", "clip.fadeSCurve" })
    {
        const auto start = 2.0 * i++;
        const auto clip = song.addAudioClip (song.firstTrack, tone, start);
        phazite::fadeClipTo (song.context, clip, true, beat (start + 0.6));
        phazite::fadeClipTo (song.context, clip, false, beat (start + 1.2));
        song.select (clip);
        song.run (shape);
    }
}

bool soundsLikeFades (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    auto ok = true;

    for (size_t clip = 0; clip < 4; ++clip)
    {
        const auto start = clip * 10;
        ok = isLouder (fingerprint, start + 4, start, 6.0f, "each clip fades in") && ok;
        ok = isLouder (fingerprint, start + 4, start + 8, 3.0f, "each clip fades out") && ok;
    }

    return ok;
}

// A loop of clicks played at 120 BPM, which its name says, in a song at 90 BPM: it follows the song's tempo, a click on
// every beat, 0.667 s apart.
void addStretchedSong (TestSong& song)
{
    song.setTempo (90.0);
    const auto clicks = phazite::test::writeClicks (song.getSoundsFolder(), 8, 120.0);
    const auto clip = song.addAudioClip (song.firstTrack, clicks, 0.0);
    const auto info = phazite::getAudioClip (song.context, clip);
    REQUIRE (info.has_value());
    CHECK (info->followsTempo);
    song.waitForClipRenders();
}

bool soundsLikeClicksAt90 (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    auto ok = true;

    for (int click = 1; click < 6; ++click)
    {
        const auto onset = (size_t) (click * 20 / 3); // the block of the click on the beat, 2/3 s each
        const auto between = (size_t) ((click * 20 - 10) / 3);
        ok = isLouder (fingerprint, onset, between, 15.0f, "each beat's click, 0.667 s apart") && ok;
    }

    return ok;
}

// A 220 Hz tone pitched up an octave by its clip, at 120 BPM: it plays at 440 Hz, as long as it was.
void addPitchedSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto tone = phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Low Tone.wav"), 3.0, 220.0, 0.25f);
    const auto clip = song.addAudioClip (song.firstTrack, tone, 0.0);
    phazite::setClipPitch (song.context, clip, 12.0f);
    song.waitForClipRenders();
}

bool soundsLikeAnOctaveUp (const Fingerprint& fingerprint, const juce::AudioBuffer<float>& audio)
{
    const auto frequency = phazite::test::estimateFrequency (audio, 0, phazite::test::renderSampleRate, 1.0, 1.0);
    const auto octaveUp = std::abs (frequency - 440.0) < 5.0;
    CHECK_MESSAGE (octaveUp, ("1-2 s: the tone should be at 440 Hz; it is at " + juce::String (frequency, 1) + " Hz").toStdString());
    auto ok = isBetween (fingerprint, 15, -30.0f, -6.0f, "the tone plays");
    return isBetween (fingerprint, 35, -100.0f, floorDb, "it lasts as long as it did") && ok && octaveUp;
}

// A tone that dies away, played backwards by its clip at 120 BPM: it swells instead.
void addReversedSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto decay = writeDecay (song.getSoundsFolder().getChildFile ("Decay.wav"), 3.0, 330.0);
    const auto clip = song.addAudioClip (song.firstTrack, decay, 0.0);
    phazite::setClipReversed (song.context, clip, true);
    song.waitForClipRenders();
}

bool soundsLikeASwell (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    return isLouder (fingerprint, 28, 5, 20.0f, "it swells");
}

//==============================================================================
// A chord on the synth from 0 to 0.5 s and a higher note from 0.5 to 1 s at 120 BPM, and an alias of their clip from 2 to
// 3 s; the higher note is added to the original after the alias was made, and plays in both.
void addAliasSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::Synth::typeID);
    const auto clip = song.addMidiClip (track, 0.0, 2.0);
    song.addChord (clip, { 60, 64, 67 }, 0.0, 1.0);
    song.copyClip (clip, 4.0, true);
    song.addNote (clip, 72, 1.0, 1.0);
}

bool soundsLikeAnAlias (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    auto ok = true;

    for (size_t block = 0; block < 10; ++block)
    {
        const auto original = getPower (fingerprint[block]);
        ok = isBetween (fingerprint, block + 20, original - 1.0f, original + 1.0f, "the alias plays what its original does") && ok;
    }

    return ok;
}

//==============================================================================
// A tone at 120 BPM whose volume is automated through each kind of line: from 0 dB down to -24 dB at 1 s bent as far as a
// line bends (staying high, then falling), back up to 0 dB at 2 s bent the other way (rising at once), holding there until
// 3 s and jumping down to -12 dB. Played as the lane draws it.
void addAutomationSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.addAudioClip (track, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 4.0, 440.0, 0.25f), 0.0);

    const auto db = [] (float decibels) { return phazite::decibelsToFaderPosition (decibels); };
    song.addAutomation (song.getVolumeParameter (track), { { beat (0.0), db (0.0f), 0.5f },
                                                           { beat (2.0), db (-24.0f), -0.5f },
                                                           { beat (4.0), db (0.0f), 1.0f },
                                                           { beat (6.0), db (-12.0f) },
                                                           { beat (8.0), db (-12.0f) } });
}

bool soundsLikeTheAutomation (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    const auto held = getPower (fingerprint[22]);
    auto ok = isBetween (fingerprint, 5, held - 2.5f, held + 0.5f, "bent, the volume stays near 0 dB half way to 1 s");
    ok = isLouder (fingerprint, 0, 9, 9.0f, "then it falls toward -24 dB at 1 s") && ok;
    ok = isLouder (fingerprint, 19, 10, 9.0f, "it comes back up to 0 dB at 2 s") && ok;
    ok = isBetween (fingerprint, 14, held - 2.5f, held + 0.5f, "bent the other way, it is near 0 dB again half way back") && ok;
    ok = isBetween (fingerprint, 28, held - 0.5f, held + 0.5f, "it holds at 0 dB until 3 s") && ok;
    return isBetween (fingerprint, 33, held - 12.5f, held - 11.5f, "then it jumps down to -12 dB") && ok;
}

// A tone at 120 BPM whose pan is automated from left to right over 4 s.
void addPanAutomationSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.addAudioClip (track, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 4.0, 440.0, 0.25f), 0.0);
    song.addAutomation (song.getPanParameter (track), { { beat (0.0), -1.0f }, { beat (8.0), 1.0f } });
}

bool soundsLikeAPanSweep (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    const auto left = fingerprint[1].rms[0] > fingerprint[1].rms[1] + 6.0f;
    const auto middle = std::abs (fingerprint[20].rms[0] - fingerprint[20].rms[1]) < 1.0f;
    const auto right = fingerprint[38].rms[1] > fingerprint[38].rms[0] + 6.0f;
    CHECK_MESSAGE (left, ("0.1-0.2 s: panned left; the RMS is " + describeLevels (fingerprint[1].rms)).toStdString());
    CHECK_MESSAGE (middle, ("2.0-2.1 s: in the middle; the RMS is " + describeLevels (fingerprint[20].rms)).toStdString());
    CHECK_MESSAGE (right, ("3.8-3.9 s: panned right; the RMS is " + describeLevels (fingerprint[38].rms)).toStdString());
    return left && middle && right;
}

// A high chord on the synth at 120 BPM through Phazite's filter, its cutoff automated to stay at 100 Hz for 2 s, then go up to
// 10 kHz by 3 s (an even turn of its knob, through the octaves evenly): the chord comes up as the filter opens.
void addDeviceAutomationSong (TestSong& song)
{
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::Synth::typeID);
    const auto filter = song.addEffect (track, phazite::devices::FilterEffect::typeID);
    song.addAutomation ({ filter, "cutoff" }, { { beat (0.0), 100.0f }, { beat (4.0), 100.0f }, { beat (6.0), 10000.0f } });
    const auto clip = song.addMidiClip (track, 0.0, 8.0);
    song.addChord (clip, { 72, 76, 79 }, 0.0, 8.0);
}

bool soundsLikeAnOpeningFilter (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    return isLouder (fingerprint, 30, 10, 20.0f, "the chord comes up as the filter opens");
}

//==============================================================================
// At 90 BPM in 3/4: a short note on every beat on the synth, a beat lasting 0.667 s.
void addTempoSong (TestSong& song)
{
    song.setTempo (90.0);
    song.setTimeSignature (3, 4);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::Synth::typeID);
    const auto clip = song.addMidiClip (track, 0.0, 6.0);

    for (int beatNumber = 0; beatNumber < 6; ++beatNumber)
        song.addNote (clip, 60, beatNumber, 0.25);
}

bool soundsLikeBeatsAt90 (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
{
    auto ok = true;

    for (int note = 1; note < 6; ++note)
    {
        const auto onset = (size_t) std::ceil (note * 20.0 / 3.0); // the first whole block after the note starts
        ok = isLouder (fingerprint, onset, onset - 2, 3.0f, "a note on each beat, 0.667 s apart") && ok;
    }

    return ok;
}

// A song made by a function, rendered as a golden render (checkGoldenRender()).
void renders (void (*make) (TestSong&), const phazite::test::GoldenRender& render)
{
    TestSong song;
    make (song);
    phazite::test::dispatchPendingMessages();
    phazite::test::checkGoldenRender (song.context, render);
}

//==============================================================================
// A fingerprint as long as a 4-second render's, with the same levels in every block and on both sides: every band 10 dB
// under the sides' level, around 220 Hz, in the block's middle.
Fingerprint makeFingerprint (float rms, float peak)
{
    phazite::test::BlockLevels levels;
    levels.rms.fill (rms);
    levels.peak.fill (peak);
    levels.bands.fill (rms - 10.0f);
    levels.hertz.fill (220.0f);
    levels.centre.fill (50.0f);
    return Fingerprint (40, levels);
}

// Stereo audio at the renders' rate, each sample what a function gives for it, the same on both sides.
juce::AudioBuffer<float> makeAudio (double seconds, const std::function<double (int sample)>& valueAt)
{
    juce::AudioBuffer<float> audio (2, (int) std::lround (seconds * phazite::test::renderSampleRate));

    for (int i = 0; i < audio.getNumSamples(); ++i)
        for (int channel = 0; channel < 2; ++channel)
            audio.setSample (channel, i, (float) valueAt (i));

    return audio;
}

double toneAt (int sample, double hertz, double amplitude)
{
    return amplitude * std::sin (juce::MathConstants<double>::twoPi * hertz * sample / phazite::test::renderSampleRate);
}

// Whether a comparison lists a difference in something ("8 kHz band", "left frequency").
bool lists (const juce::StringArray& differences, const char* what)
{
    return std::any_of (differences.begin(), differences.end(), [what] (const juce::String& line) { return line.contains (what); });
}
} // namespace

//==============================================================================
TEST_SUITE ("golden")
{
    TEST_CASE ("Golden files: render fingerprints match within a tolerance, above a floor")
    {
        using phazite::test::compareFingerprints;
        using phazite::test::writeFingerprint;

        const auto golden = makeFingerprint (-20.0f, -17.0f);
        const auto goldenText = writeFingerprint (golden, "about");

        // One block on each line, its levels with two decimals; a fingerprint matches itself.
        CHECK (goldenText.contains ("\n    { \"start\": 1.2, \"rms\": [-20.00, -20.00], \"peak\": [-17.00, -17.00], \"bands\": [-30.00, "
                                    "-30.00, -30.00, -30.00, -30.00, -30.00, -30.00, -30.00, -30.00, -30.00], \"hertz\": [220.0, 220.0], "
                                    "\"centre\": [50.00, 50.00] },\n"));
        CHECK (goldenText.contains ("\n  \"bandEdges\": [44.2, 88.4, 176.8, 353.6, 707.1, 1414.2, 2828.4, 5656.9, 11313.7],\n"));
        CHECK (compareFingerprints (goldenText, goldenText).isEmpty());

        // Within the tolerance: a level 0.04 dB louder.
        auto louder = golden;
        louder[12].rms[0] = -19.96f;
        CHECK (compareFingerprints (goldenText, writeFingerprint (louder, "about")).isEmpty());

        // Beyond it: 0.1 dB louder is a difference, listed with its block, side and levels.
        louder[12].rms[0] = -19.9f;
        const auto differences = compareFingerprints (goldenText, writeFingerprint (louder, "about"));
        REQUIRE (differences.size() == 1);
        CHECK (differences[0] == juce::String ("1.20-1.30 s, left RMS: expected -20.00 dBFS, got -19.90 dBFS"));

        // Below the floor, levels are all silence: -80 and -95 dBFS are the same.
        auto quiet = golden;
        auto quieter = golden;
        quiet[30].peak.fill (-80.0f);
        quieter[30].peak.fill (-95.0f);
        CHECK (compareFingerprints (writeFingerprint (quiet, "about"), writeFingerprint (quieter, "about")).isEmpty());

        // A band matches as a level does: 0.04 dB off is the same, 3 dB off a difference that names the band.
        auto brighter = golden;
        brighter[12].bands[8] = -29.96f;
        CHECK (compareFingerprints (goldenText, writeFingerprint (brighter, "about")).isEmpty());
        brighter[12].bands[8] = -27.0f;
        const auto bandChange = compareFingerprints (goldenText, writeFingerprint (brighter, "about"));
        REQUIRE (bandChange.size() == 1);
        CHECK (bandChange[0] == juce::String ("1.20-1.30 s, 8 kHz band: expected -30.00 dBFS, got -27.00 dBFS"));

        // A frequency within half a percent is the same; a semitone up is a difference.
        auto sharper = golden;
        sharper[12].hertz[0] = 221.0f;
        CHECK (compareFingerprints (goldenText, writeFingerprint (sharper, "about")).isEmpty());
        sharper[12].hertz[0] = 233.1f;
        const auto pitchChange = compareFingerprints (goldenText, writeFingerprint (sharper, "about"));
        REQUIRE (pitchChange.size() == 1);
        CHECK (pitchChange[0] == juce::String ("1.20-1.30 s, left frequency: expected 220.0 Hz, got 233.1 Hz"));

        // A centre within 0.03 ms is the same; 0.05 ms later, two samples, is a difference.
        auto later = golden;
        later[12].centre[1] = 50.03f;
        CHECK (compareFingerprints (goldenText, writeFingerprint (later, "about")).isEmpty());
        later[12].centre[1] = 50.05f;
        const auto timeChange = compareFingerprints (goldenText, writeFingerprint (later, "about"));
        REQUIRE (timeChange.size() == 1);
        CHECK (timeChange[0] == juce::String ("1.20-1.30 s, right centre: expected 50.00 ms, got 50.05 ms"));

        // Under the floor, a side's frequency and centre are noise, and aren't compared.
        auto noise = quiet;
        quiet[30].rms.fill (-80.0f);
        noise[30].rms.fill (-90.0f);
        noise[30].hertz.fill (5000.0f);
        noise[30].centre.fill (10.0f);
        CHECK (compareFingerprints (writeFingerprint (quiet, "about"), writeFingerprint (noise, "about")).isEmpty());

        // A fingerprint without the bands isn't compared block by block.
        const auto withoutBands =
            goldenText.replace ("  \"bandEdges\": [44.2, 88.4, 176.8, 353.6, 707.1, 1414.2, 2828.4, 5656.9, 11313.7],\n", "");
        const auto formatChange = compareFingerprints (withoutBands, goldenText);
        REQUIRE (formatChange.size() == 1);
        CHECK (formatChange[0].startsWith ("bandEdges: expected nothing, got"));

        // A render of another length differs in its number of blocks, which aren't compared one by one.
        auto shorter = golden;
        shorter.pop_back();
        const auto lengthChange = compareFingerprints (goldenText, writeFingerprint (shorter, "about"));
        REQUIRE (lengthChange.size() == 1);
        CHECK (lengthChange[0] == juce::String ("blocks: expected 40, got 39"));

        // Another rate or block size isn't compared block by block either.
        const auto otherRate = compareFingerprints (goldenText, writeFingerprint (golden, "about", 48000, 4800));
        REQUIRE (otherRate.size() == 2);
        CHECK (otherRate[0] == juce::String ("sampleRate: expected 44100, got 48000"));

        // A render that differs everywhere lists only the first differences.
        CHECK (compareFingerprints (goldenText, writeFingerprint (makeFingerprint (-10.0f, -7.0f), "about")).size()
               == phazite::test::maxListedDifferences);
    }

    TEST_CASE ("Golden files: a fingerprint tells a tone's band and frequency and where a hit is, which its level alone doesn't")
    {
        using phazite::test::compareAudio;
        using phazite::test::getFingerprint;
        constexpr double rate = phazite::test::renderSampleRate;

        // A 1 kHz tone at half of full scale: in its band (the sixth, 707 Hz to 1.4 kHz), which is well above its neighbours
        // and far above the ends; at 1 kHz; and, steady, in the block's middle.
        const auto tone = getFingerprint (makeAudio (1.0, [] (int i) { return toneAt (i, 1000.0, 0.5); }));
        REQUIRE (tone.size() == 10);
        const auto& steady = tone[5];
        CHECK (steady.rms[0] == doctest::Approx (-9.03f).epsilon (0.001));
        CHECK (steady.bands[5] > steady.rms[0] - 3.0f); // both sides together, a little under through its band's edges
        CHECK (steady.bands[5] > steady.bands[4] + 8.0f);
        CHECK (steady.bands[5] > steady.bands[6] + 8.0f);
        CHECK (steady.bands[0] < -80.0f);
        CHECK (steady.bands[9] < -80.0f);
        CHECK (steady.hertz[0] == doctest::Approx (1000.0f).epsilon (0.001));
        CHECK (steady.hertz[1] == doctest::Approx (1000.0f).epsilon (0.001));
        CHECK (steady.centre[0] == doctest::Approx (50.0f).epsilon (0.001));

        // The same an octave up is in the next band, at twice the frequency, as loud.
        const auto octaveUp = getFingerprint (makeAudio (1.0, [] (int i) { return toneAt (i, 2000.0, 0.5); }));
        CHECK (octaveUp[5].rms[0] == doctest::Approx (steady.rms[0]).epsilon (0.001));
        CHECK (octaveUp[5].bands[6] > octaveUp[5].bands[5] + 8.0f);
        CHECK (octaveUp[5].hertz[0] == doctest::Approx (2000.0f).epsilon (0.001));

        // A single sample in the third block, 1234 samples into it: its centre is there, to the sample.
        const auto hit = getFingerprint (makeAudio (1.0, [] (int i) { return i == 2 * 4410 + 1234 ? 0.5 : 0.0; }));
        CHECK (hit[2].centre[0] == doctest::Approx (1234.5 / rate * 1000.0).epsilon (0.0001));
        CHECK (hit[3].rms[0] == -100.0f);
        CHECK (hit[3].hertz[0] == 0.0f);

        // A loud low tone with a little 10 kHz, 46 dB under it; and the same with the 10 kHz 3 dB louder, as a filter wrong
        // there would leave it. The sides' RMS and peak are the same within the tolerance; the 8 kHz band and the frequency
        // tell them apart.
        const auto lowAndHigh = [] (double high)
        { return makeAudio (1.0, [high] (int i) { return toneAt (i, 200.0, 0.5) + toneAt (i, 10000.0, high); }); };
        const auto differences = compareAudio (lowAndHigh (0.0025), lowAndHigh (0.0025 * 1.4125), rate);
        CHECK (lists (differences, "8 kHz band"));
        CHECK (lists (differences, "frequency"));
        CHECK (! lists (differences, "RMS"));
        CHECK (! lists (differences, "peak"));

        // The same hit two samples late: as loud in every band, and its centre tells.
        const auto hitAt = [] (int sample) { return makeAudio (0.5, [sample] (int i) { return i == sample ? 0.5 : 0.0; }); };
        const auto late = compareAudio (hitAt (5000), hitAt (5002), rate);
        REQUIRE (late.size() == 2);
        CHECK (late[0] == juce::String ("0.10-0.20 s, left centre: expected 13.39 ms, got 13.44 ms"));
    }

    TEST_CASE ("Golden render: two tones through a bus, a send to a reverb's track, automation and pan")
    {
        TestSong song;
        addMix (song);
        phazite::test::dispatchPendingMessages();
        phazite::test::checkGoldenRender (
            song.context,
            golden ("mix", "two tones through a bus, a send to a reverb's track, volume automation and pan.", 4.0, soundsLikeTheMix));
    }

    TEST_CASE ("Golden render: the Exodus example song's intro and the start of its theme")
    {
        TestSong song (TestSong::Start::exodus);
        phazite::test::dispatchPendingMessages();
        phazite::test::checkGoldenRender (song.context, golden ("exodus",
                                                                "the Exodus example song's intro (its notes from a MIDI file, its tempo "
                                                                "ramping from 50 BPM to 114: the Dark Synthwave Kit with four pads on "
                                                                "tracks of their own, a rolling FM bass over a sweeping wavetable sub, "
                                                                "and an arpeggio in four layers, each with its plate, on two buses "
                                                                "that pump under a muted track's kick through sidechains; the "
                                                                "master's EQ, its high-pass and low-pass in automation lanes and its "
                                                                "limiter) and the start of its theme at 114 BPM.",
                                                                exodusSeconds, soundsLikeExodus));
    }

    TEST_CASE ("Golden render: two chords on Phazite's synth, in unison, an envelope sweeping each note's table")
    {
        TestSong song;
        addSynthSong (song);
        phazite::test::dispatchPendingMessages();
        phazite::test::checkGoldenRender (song.context, golden ("synth",
                                                                "two chords on Phazite's synth, its two oscillators in "
                                                                "unison, an envelope sweeping each note's table.",
                                                                4.0, soundsLikeTheSynth));
    }

    TEST_CASE ("Golden render: two bars of a beat on Phazite's drum sampler with its kit")
    {
        renders (addDrumSong,
                 golden ("drums", "two bars of kick, snare and hi-hat on Phazite's drum sampler with its kit.", 4.0, soundsLikeTheDrums));
    }

    TEST_CASE ("Golden render: a beat on Phazite's drum sampler through its pads' filters, low pass, high pass and band pass")
    {
        renders (addDrumFiltersSong, golden ("drums-filters",
                                             "a beat on Phazite's drum sampler with its kit, the kick through a resonant low pass, the "
                                             "snare through a high pass and the closed hi-hat through a band pass that soft hits close.",
                                             4.0, soundsLikeTheFilteredDrums));
    }

    TEST_CASE ("Golden render: Phazite's sampler as it is made, its 808 at its root key, an octave and a fifth up")
    {
        renders (addSamplerSong, golden ("sampler",
                                         "Phazite's sampler as it is made, its 808 bass played at its root key, C2, then an octave "
                                         "and a fifth up.",
                                         4.0, soundsLikeTheSampler));
    }

    TEST_CASE ("Golden render: an SFZ instrument on Phazite's sampler, its velocity layers, round robin, release sound, loop, "
               "cut group and the pedal")
    {
        renders (addSamplerInstrumentSong, golden ("sampler-instrument",
                                                   "an SFZ instrument on Phazite's sampler: two velocity layers, a round robin of "
                                                   "two, a release sound, a looped recording, a cut group and a note held by the "
                                                   "sustain pedal.",
                                                   6.0, soundsLikeTheInstrument));
    }

    TEST_CASE ("Golden render: four hits in a sound file sliced on Phazite's sampler, each slice on its note")
    {
        renders (addSliceSong, golden ("sampler-slices",
                                       "four hits in a sound file at 48 kHz, sliced where each begins on Phazite's sampler, "
                                       "played last to first, each slice on its note.",
                                       3.0, soundsLikeTheSlices));
    }

    TEST_CASE ("Golden render: three chords on Phazite's FM synth as it is made, its electric piano")
    {
        renders (addFmSong, golden ("fm",
                                    "three chords on Phazite's FM synth as it is made, its electric piano of two pairs of "
                                    "operators, then their release.",
                                    4.0, soundsLikeTheEPiano));
    }

    TEST_CASE ("Golden render: a tone played plain, then 6 dB quieter by its clip's gain")
    {
        renders (addClipGainSong,
                 golden ("audio-gain", "a tone in an audio clip, then in another turned down 6 dB by its gain.", 4.0, soundsLikeClipGain));
    }

    TEST_CASE ("Golden render: audio clips fading in and out, linear, convex, concave and S-curve")
    {
        renders (addFadesSong,
                 golden ("audio-fades", "four audio clips fading in and out over 0.3 s: linear, convex, concave and S-curve fades.", 4.0,
                         soundsLikeFades));
    }

    TEST_CASE ("Golden render: a loop of clicks made at 120 BPM follows a song at 90 BPM")
    {
        renders (addStretchedSong,
                 golden ("audio-stretched", "a loop of clicks made at 120 BPM in a song at 90 BPM, stretched to follow its tempo.", 4.0,
                         soundsLikeClicksAt90));
    }

    TEST_CASE ("Golden render: a tone pitched up an octave by its clip, as long as it was")
    {
        renders (addPitchedSong,
                 golden ("audio-pitched", "a 220 Hz tone pitched up an octave by its audio clip.", 4.0, soundsLikeAnOctaveUp));
    }

    TEST_CASE ("Golden render: a tone that dies away, played backwards by its clip")
    {
        renders (addReversedSong,
                 golden ("audio-reversed", "a tone that dies away, played backwards by its audio clip.", 4.0, soundsLikeASwell));
    }

    TEST_CASE ("Golden render: an alias plays what its original does, a note added later too")
    {
        renders (addAliasSong,
                 golden ("aliases", "a chord and a note on Phazite's synth, and an alias of their clip.", 4.0, soundsLikeAnAlias));
    }

    TEST_CASE ("Golden render: volume automation through bent lines, a hold and a jump")
    {
        renders (addAutomationSong, golden ("automation-volume", "a tone whose volume automation bends down and up, holds, then jumps.",
                                            4.0, soundsLikeTheAutomation));
    }

    TEST_CASE ("Golden render: pan automation from left to right")
    {
        renders (addPanAutomationSong,
                 golden ("automation-pan", "a tone whose pan automation sweeps from left to right.", 4.0, soundsLikeAPanSweep));
    }

    TEST_CASE ("Golden render: a device's parameter automated, a filter opening on a chord")
    {
        renders (addDeviceAutomationSong,
                 golden ("automation-device", "a chord on Phazite's synth through its filter, whose cutoff automation opens it.", 4.0,
                         soundsLikeAnOpeningFilter));
    }

    TEST_CASE ("Golden render: notes on the beats of a song at 90 BPM in 3/4")
    {
        renders (addTempoSong, golden ("tempo", "a short note on every beat of a song at 90 BPM in 3/4.", 4.0, soundsLikeBeatsAt90));
    }
}
