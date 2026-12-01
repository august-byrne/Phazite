// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite's synths and its drum sampler do when a note needs a voice and every voice sounds (src/devices/synth/, wavetable/,
// fm/, sampler/, drums/, and the pool they share, core/VoicePool.h): each takes the voice its rule says, the first found of two
// alike, and fades out what it played over a few milliseconds, however many it takes at once, as a chord does.
// The synths played as the engine plays them, on their runners (DspProbe.h); the drum sampler alone.
#include "DspProbe.h"
#include "TestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/fm/FmSynth.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "model/devices/internal/Devices.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace
{
namespace devices = phazite::devices;
namespace probe = phazite::test::probe;

// The sound some notes make on a new device of a type, at its defaults: the sampler's 808 looped, so that it holds on as the
// synths' notes do rather than dying away.
probe::Sound playNotes (const devices::DeviceInfo& info, double rate, int numSamples, const std::vector<devices::NoteEvent>& notes)
{
    probe::Device device (info);

    if (info.typeID == std::string_view (devices::Sampler::typeID))
        device.set ("loopOn", 1.0f);

    device.prepare (rate, 512);
    return device.played (probe::makeSilence (numSamples), 512, notes);
}
} // namespace

TEST_CASE ("Each synth fades out every voice that a chord takes on one sample, rather than all but one cut dead")
{
    // Sixteen notes held, every voice of each synth, then a chord of eight on one sample, which takes the eight oldest. What
    // the chord took away is what the sixteen and the chord play apart, less what they play together; and the eight oldest
    // alone are what it took. Each faded out over the 3 ms of a voice taken, what was taken away is what they played, faded
    // in by a ramp from nothing over those 3 ms: measured as how far it is from that, its power against theirs. Cut dead,
    // all of a taken voice is taken away at once.
    constexpr double rate = 44100.0;
    constexpr int chordAt = 4410, length = chordAt + 441;
    const auto fadeStep = 1.0 / (0.003 * rate);

    std::vector<devices::NoteEvent> held, oldest, chord;

    for (int i = 0; i < 16; ++i)
        held.push_back (probe::noteOn (i, 40 + i, 0.8f));

    oldest.assign (held.begin(), held.begin() + 8);

    for (int i = 0; i < 8; ++i)
        chord.push_back (probe::noteOn (chordAt, 60 + i, 0.8f));

    auto together = held;
    together.insert (together.end(), chord.begin(), chord.end());

    for (const auto* typeID : { devices::Synth::typeID, devices::FmSynth::typeID, devices::Sampler::typeID })
    {
        CAPTURE (std::string (typeID));
        const auto* info = phazite::findOwnDevice (typeID);
        REQUIRE (info != nullptr);

        const auto all = playNotes (*info, rate, length, together);
        const auto heldAlone = playNotes (*info, rate, length, held);
        const auto chordAlone = playNotes (*info, rate, length, chord);
        const auto taken = playNotes (*info, rate, length, oldest);

        auto before = 0.0, away = 0.0, notes = 0.0;

        for (int channel = 0; channel < 2; ++channel)
        {
            for (int i = 0; i < length; ++i)
            {
                const auto gone =
                    (double) heldAlone.getSample (channel, i) + chordAlone.getSample (channel, i) - all.getSample (channel, i);

                if (i < chordAt)
                {
                    before = std::max (before, std::abs (gone));
                    continue;
                }

                const auto faded = (double) taken.getSample (channel, i) * std::min (1.0, (i - chordAt) * fadeStep);
                away += (gone - faded) * (gone - faded);
                notes += (double) taken.getSample (channel, i) * taken.getSample (channel, i);
            }
        }

        const auto unlikeFade = away / notes;
        CAPTURE (unlikeFade);
        CHECK (before < 1.0e-5); // the same, sample for sample, before the chord
        REQUIRE (notes > 1.0e-3);
        CHECK (unlikeFade < 0.001);
    }
}

TEST_CASE ("The Synth's new note, every voice sounding, takes one let go of before an older one still held")
{
    // Sixteen notes held, every voice of the Synth, the sixth let go of; then a note on, while the sixth rings out: it takes the
    // sixth, rather than the oldest, still held (the Synth's VoiceRules, VoicePool.h). What the note took away (what the sixteen
    // and the note play apart, less what they play together) is, once its fade is over, what the sixth plays on its voice:
    // the first six with the sixth let go of, less the first five; and the note on that voice is the first five and the note,
    // less the first five: each note on the voice it has among the sixteen.
    constexpr double rate = 44100.0;
    constexpr int releaseAt = 2205, stealAt = 4410, afterFade = stealAt + 200, length = stealAt + 2205;
    std::vector<devices::NoteEvent> held;

    for (int i = 0; i < 16; ++i)
        held.push_back (probe::noteOn (i, 40 + i, 0.8f));

    std::vector<devices::NoteEvent> firstFive (held.begin(), held.begin() + 5), firstSix (held.begin(), held.begin() + 6);
    firstSix.push_back (probe::noteOff (releaseAt, 45));
    auto letGo = held;
    letGo.push_back (probe::noteOff (releaseAt, 45));
    auto all = letGo;
    all.push_back (probe::noteOn (stealAt, 70, 0.8f));
    auto fiveAndNote = firstFive;
    fiveAndNote.push_back (probe::noteOn (stealAt, 70, 0.8f));

    const auto* info = phazite::findOwnDevice (devices::Synth::typeID);
    REQUIRE (info != nullptr);
    const auto together = playNotes (*info, rate, length, all), apart = playNotes (*info, rate, length, letGo),
               fiveWithNote = playNotes (*info, rate, length, fiveAndNote), six = playNotes (*info, rate, length, firstSix),
               five = playNotes (*info, rate, length, firstFive);
    auto away = 0.0, ringing = 0.0;

    for (int channel = 0; channel < 2; ++channel)
    {
        for (int i = afterFade; i < length; ++i)
        {
            const auto note = (double) fiveWithNote.getSample (channel, i) - five.getSample (channel, i);
            const auto taken = apart.getSample (channel, i) + note - together.getSample (channel, i);
            const auto sixth = (double) six.getSample (channel, i) - five.getSample (channel, i);
            away += (taken - sixth) * (taken - sixth);
            ringing += sixth * sixth;
        }
    }

    const auto unlikeTheSixth = away / ringing;
    CAPTURE (unlikeTheSixth);
    REQUIRE (ringing > 1.0e-3); // the sixth still rings out as the note comes, so that it is taken rather than free
    CHECK (unlikeTheSixth < 0.001);
}

namespace
{
std::shared_ptr<const devices::DrumSampler::Sound> makeSine (double frequency, double rate)
{
    auto sound = std::make_shared<devices::DrumSampler::Sound>();
    sound->sampleRate = rate;
    sound->audio.setSize (1, (int) rate);

    for (int i = 0; i < sound->audio.getNumSamples(); ++i)
        sound->audio.setSample (0, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * frequency * i / rate)));

    return sound;
}
} // namespace

TEST_CASE ("Of two drum hits dying away alike, a hit that needs a voice takes the first found")
{
    // Two hits at once on pads 61 and 62, each held 10 ms and decaying over a second, as loud as each other at every sample;
    // thirty held on pad 60; then a 33rd hit. The two rank alike (the drum sampler's VoiceRules: the quietest dying away), and
    // the first found is taken: the first voice, pad 61's, hit first. What the hit took away, once its fade is over, is what
    // pad 61 plays alone, and nothing of pad 62's.
    using devices::DrumSampler;
    constexpr double rate = 48000.0;
    constexpr int stealAt = 4800, afterFade = stealAt + 300, length = 9600;
    auto values = probe::getDefaultValues (DrumSampler::info);

    for (const auto pad : { 61, 62 })
    {
        values[(size_t) DrumSampler::getParameterIndex (pad, DrumSampler::attack)] = 0.0f;
        values[(size_t) DrumSampler::getParameterIndex (pad, DrumSampler::hold)] = 10.0f;
        values[(size_t) DrumSampler::getParameterIndex (pad, DrumSampler::decay)] = 1000.0f;
    }

    const auto playHits = [&values] (const std::vector<devices::NoteEvent>& hits)
    {
        DrumSampler sampler;
        sampler.prepare (rate, 512);
        sampler.setSound (60, makeSine (220.0, rate));
        sampler.setSound (61, makeSine (330.0, rate));
        sampler.setSound (62, makeSine (440.0, rate));
        auto sound = probe::makeSilence (length);
        probe::playAlone (sampler, values, sound, 512, hits);
        return sound;
    };

    std::vector<devices::NoteEvent> first { probe::noteOn (0, 61), probe::noteOn (0, 62) };

    for (int i = 1; i <= DrumSampler::maxVoices - 2; ++i)
        first.push_back (probe::noteOn (i, 60));

    auto all = first;
    all.push_back (probe::noteOn (stealAt, 60));
    const std::vector<devices::NoteEvent> hit { probe::noteOn (stealAt, 60) };

    const auto together = playHits (all), apart = playHits (first), last = playHits (hit);
    const auto pad61 = playHits ({ probe::noteOn (0, 61) }), pad62 = playHits ({ probe::noteOn (0, 62) });
    auto unlike61 = 0.0, unlike62 = 0.0, ringing = 0.0;

    for (int i = afterFade; i < length; ++i)
    {
        const auto taken = (double) apart.getSample (0, i) + last.getSample (0, i) - together.getSample (0, i);
        unlike61 = std::max (unlike61, std::abs (taken - pad61.getSample (0, i)));
        unlike62 = std::max (unlike62, std::abs (taken - pad62.getSample (0, i)));
        ringing = std::max (ringing, (double) std::abs (pad61.getSample (0, i)));
    }

    CAPTURE (unlike61);
    CAPTURE (unlike62);
    REQUIRE (ringing > 0.05); // still dying away as the hit comes
    CHECK (unlike61 < 1.0e-5);
    CHECK (unlike62 > 0.05);
}
