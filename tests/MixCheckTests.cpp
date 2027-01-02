// SPDX-License-Identifier: AGPL-3.0-or-later
// Check Mix (src/player/mixer/MixCheckModel.h): each problem planted in sounds made for it, found at its bars and by its
// tracks, with a clean mix finding none; then planted in songs, rendered and checked as the command does, which leaves the
// song and its history as they were.
#include "EnginePlayback.h"
#include "SandboxedPlugins.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/eq/Equalizer.h"
#include "devices/stereo/Stereo.h"
#include "engine/analysis/MixMeter.h"
#include "player/mixer/Freezing.h"
#include "player/mixer/MixCheckModel.h"
#include "player/mixer/internal/MixCheck.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/SongRange.h"
#include "song/arrangement/SongSelection.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/Song.h"
#include "song/base/TrackColours.h"
#include "song/base/internal/SongHistory.h"
#include "song/commands/CommandRegistry.h"
#include "song/commands/CommandValue.h"
#include "song/devices/internal/DrumKit.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Mixer.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/TempoModel.h"
#include "song/transport/internal/Playhead.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using phazite::BarRun;
using phazite::MixProblem;
using phazite::MixProblemKind;
using phazite::MixTarget;
using phazite::TrackID;
using phazite::engine::MixMeter;
using Stage = phazite::MixCheckStatus::Stage;

namespace
{
//==============================================================================
// A mix made of sounds rather than of a song: bars of a second each, 0 to 7, whose tones have whole cycles a second, so
// that one that starts, stops or changes at a bar line does so at a crossing of zero.
constexpr double rate = 48000.0;
constexpr int numBars = 8;

using Stereo = std::pair<float, float>;
using Sound = std::function<Stereo (int bar, double seconds)>;

float sine (double seconds, double frequency, float amplitude, double phase = 0.0)
{
    return amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * seconds + phase);
}

Sound tone (double frequency, float amplitude, int first = 0, int last = numBars - 1)
{
    return [frequency, amplitude, first, last] (int bar, double seconds)
    {
        const auto value = bar >= first && bar <= last ? sine (seconds, frequency, amplitude) : 0.0f;
        return Stereo { value, value };
    };
}

// The two every mix here has, clean together: a bass and a lead.
Sound bass()
{
    return tone (70.0, 0.2f);
}

Sound lead()
{
    return tone (440.0, 0.1f);
}

// What the rules read of these tracks, whose IDs are 1, 2..., added up into the master, each playing in every bar; its parts
// are of four bars.
phazite::MixInput makeInput (const std::vector<Sound>& sounds, int bars = numBars)
{
    std::vector<std::int64_t> barStarts;

    for (int bar = 0; bar <= bars; ++bar)
        barStarts.push_back ((std::int64_t) (bar * rate));

    phazite::MixInput input;
    input.windows = std::make_shared<const phazite::engine::MixWindows> (phazite::engine::makeMixWindows (barStarts, rate));

    for (int bar = 0; bar < bars; bar += 4)
        input.parts.push_back ({ bar, std::min (bar + 4, bars) - 1 });

    const auto length = (int) barStarts.back();
    juce::AudioBuffer<float> master (2, length), audio (2, length);
    master.clear();

    const auto measure = [&input] (const juce::AudioBuffer<float>& toMeasure, bool isMaster)
    {
        MixMeter meter (input.windows, { .truePeak = isMaster, .lows = ! isMaster });
        meter.process (toMeasure.getArrayOfReadPointers(), 2, toMeasure.getNumSamples());
        return meter.finish();
    };

    for (std::size_t i = 0; i < sounds.size(); ++i)
    {
        for (int sample = 0; sample < length; ++sample)
        {
            const auto [left, right] = sounds[i]((int) (sample / rate), sample / rate);
            audio.setSample (0, sample, left);
            audio.setSample (1, sample, right);
        }

        for (int channel = 0; channel < 2; ++channel)
            master.addFrom (channel, 0, audio, channel, 0, length);

        phazite::MixInput::Track track;
        track.id = TrackID::fromRaw (i + 1);
        track.plays.assign ((std::size_t) input.windows->getNumWindows(), 1);
        track.own = measure (audio, false);
        track.measure = track.own; // no bus, and nothing on the master
        input.tracks.push_back (std::move (track));
    }

    input.master = measure (master, true);
    return input;
}

// The same mix over and over, as long as a song: its windows again, not measured again.
phazite::MixInput repeat (phazite::MixInput input, int times)
{
    std::vector<std::int64_t> barStarts;

    for (int bar = 0; bar <= numBars * times; ++bar)
        barStarts.push_back ((std::int64_t) (bar * rate));

    const auto again = [times] (auto& values)
    {
        const auto once = values;

        for (int i = 1; i < times; ++i)
            values.insert (values.end(), once.begin(), once.end());
    };

    input.windows = std::make_shared<const phazite::engine::MixWindows> (phazite::engine::makeMixWindows (barStarts, rate));
    input.parts = { { 0, numBars * times - 1 } };
    again (input.master.windows);

    for (auto& track : input.tracks)
    {
        again (track.plays);
        again (track.own.windows);
        again (track.measure.windows);
        again (track.measure.lows);
    }

    return input;
}

std::vector<TrackID> tracks (std::vector<std::uint64_t> numbers)
{
    std::vector<TrackID> ids;

    for (const auto number : numbers)
        ids.push_back (TrackID::fromRaw (number));

    return ids;
}

// The one problem a mix has, which says what it is where there are none or several.
void checkOnlyProblem (const std::vector<MixProblem>& problems, MixProblemKind kind, const std::vector<TrackID>& of,
                       const std::vector<BarRun>& bars)
{
    juce::String found;

    for (const auto& problem : problems)
    {
        found << "kind " << (int) problem.kind << ", " << (int) problem.tracks.size() << " tracks, bars";

        for (const auto& run : problem.bars)
            found << " " << run.first << "-" << run.last;

        found << "; ";
    }

    INFO (found);
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].kind == kind);
    CHECK (problems[0].tracks == of);
    CHECK (problems[0].bars == bars);
}
} // namespace

TEST_CASE ("A clean mix has no problems")
{
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead() })).empty());
    CHECK (phazite::findMixProblems ({}).empty()); // nor one of nothing
}

TEST_CASE ("Clipping is found at its bar, on the track that peaks highest there")
{
    // The lead 22 dB up in bar 4.
    const auto input = makeInput ({ bass(), [] (int bar, double seconds)
                                    {
                                        const auto value = sine (seconds, 440.0, bar == 4 ? 1.3f : 0.1f);
                                        return Stereo { value, value };
                                    } });
    const auto problems = phazite::findMixProblems (input);
    checkOnlyProblem (problems, MixProblemKind::clipping, tracks ({ 2 }), { { 4, 4 } });
    CHECK (problems[0].amount > 2.0f); // 1.3 is 2.3 dB over by itself
    CHECK (problems[0].amount < 3.6f); // and 1.5, with the bass, 3.5
}

TEST_CASE ("A true peak over -1 dBTP is found where no sample clips")
{
    // At a quarter of the rate, an eighth of a cycle on: its samples lie at 0.707 of its peaks.
    const auto input = makeInput ({ bass(), lead(), [] (int bar, double seconds)
                                    {
                                        const auto phase = juce::MathConstants<double>::pi / 4.0;
                                        const auto value = bar == 2 ? sine (seconds, rate / 4.0, 0.95f, phase) : 0.0f;
                                        return Stereo { value, value };
                                    } });
    checkOnlyProblem (phazite::findMixProblems (input), MixProblemKind::truePeak, {}, { { 2, 2 } });
}

TEST_CASE ("A track whose sides cancel in mono is found in the part it plays in")
{
    const auto input = makeInput ({ bass(), lead(), [] (int bar, double seconds)
                                    {
                                        const auto value = bar >= 4 ? sine (seconds, 1500.0, 0.1f) : 0.0f;
                                        return Stereo { value, -value };
                                    } });
    checkOnlyProblem (phazite::findMixProblems (input), MixProblemKind::mono, tracks ({ 3 }), { { 4, 7 } });
}

TEST_CASE ("A mix whose sides cancel though no track's do is found as the whole mix's")
{
    // Two tracks, one hard left and the other the same hard right, upside down: a widening device split over two tracks. Each
    // alone loses only the 3 dB a panned sound does.
    const auto left = [] (int, double seconds) { return Stereo { sine (seconds, 440.0, 0.1f), 0.0f }; };
    const auto right = [] (int, double seconds) { return Stereo { 0.0f, sine (seconds, 440.0, -0.1f) }; };
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), left, right })), MixProblemKind::mono, {}, { { 0, 7 } });
}

TEST_CASE ("Two tracks whose lows cancel are found at their bar, and aren't said to crowd each other too")
{
    const auto problems = phazite::findMixProblems (makeInput ({ bass(), lead(), tone (70.0, -0.2f, 2, 4) }));
    checkOnlyProblem (problems, MixProblemKind::lowsCancel, tracks ({ 1, 3 }), { { 2, 4 } });
    CHECK (problems[0].amount > 20.0f);
}

TEST_CASE ("Two tracks as loud as each other in the same lows are found, but not for a bar or two of a longer song")
{
    // 5 Hz apart, so that they neither add up nor cancel over a bar.
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (75.0, 0.2f, 2, 5) })), MixProblemKind::crowdedLows,
                      tracks ({ 1, 3 }), { { 2, 5 } });
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (75.0, 0.2f, 3, 4) })).empty());

    // A bar that its last note is only held on into, for 80 ms, isn't one of them.
    const auto heldOn = [] (int bar, double seconds)
    {
        const auto value = (bar >= 2 && bar <= 5) || (bar == 6 && seconds < 6.08) ? sine (seconds, 75.0, 0.2f) : 0.0f;
        return Stereo { value, value };
    };
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), heldOn })), MixProblemKind::crowdedLows, tracks ({ 1, 3 }),
                      { { 2, 5 } });

    // Nor panned apart, as two guitars.
    const auto left = [] (int, double seconds) { return Stereo { sine (seconds, 70.0, 0.2f), 0.0f }; };
    const auto right = [] (int, double seconds) { return Stereo { 0.0f, sine (seconds, 75.0, 0.2f) }; };
    CHECK (phazite::findMixProblems (makeInput ({ left, right, lead() })).empty());

    // Nor where the lows are next to nothing of the song: 11 dB under the rest of it.
    CHECK (phazite::findMixProblems (makeInput ({ tone (70.0, 0.02f), tone (75.0, 0.02f), lead() })).empty());

    // Nor for the lows that are left in a break, 17 dB under the bass's.
    CHECK (phazite::findMixProblems (makeInput ({ tone (70.0, 0.2f, 0, 3), tone (65.0, 0.02f, 4, 7), tone (75.0, 0.02f, 4, 7) })).empty());

    // A loop of two bars has both.
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (75.0, 0.2f) }, 2)), MixProblemKind::crowdedLows,
                      tracks ({ 1, 3 }), { { 0, 1 } });
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (75.0, 0.2f, 1) }, 2)).empty());
}

TEST_CASE ("Two basses that take turns bar by bar don't crowd each other, though each rings on under the other's next note")
{
    const auto inTurn = [] (int first, double frequency, double fading)
    {
        return [first, frequency, fading] (int bar, double seconds)
        {
            const auto rings = bar > 0 ? std::exp (-fading * std::fmod (seconds, 1.0)) : 0.0;
            const auto value = sine (seconds, frequency, 0.2f) * (bar % 2 == first ? 1.0f : (float) rings);
            return Stereo { value, value };
        };
    };
    CHECK (phazite::findMixProblems (makeInput ({ inTurn (0, 65.0, 8.0), inTurn (1, 75.0, 8.0), lead() })).empty());

    // Held on through the other's turn, they do.
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ inTurn (0, 65.0, 0.2), inTurn (1, 75.0, 0.2), lead() })),
                      MixProblemKind::crowdedLows, tracks ({ 1, 2 }), { { 1, 7 } });
}

TEST_CASE ("A bass crowds the kick where it is as loud as its hits or louder, not where it only sounds between them or well under them")
{
    // A hit a bar, which is gone well before the next, so that over the bar it is 7 dB quieter than it sounds; and a bass that
    // swells up between the hits as a ducked one does, as loud as they are over the bar.
    const auto hits = [] (float amplitude)
    {
        return [amplitude] (int, double seconds)
        {
            const auto value = sine (seconds, 60.0, amplitude) * (float) std::exp (-6.0 * std::fmod (seconds, 1.0));
            return Stereo { value, value };
        };
    };
    const auto kick = hits (0.2f);
    const auto ducked = [] (int, double seconds)
    {
        const auto value = sine (seconds, 64.0, 0.2f) * (float) std::exp (-6.0 * (1.0 - std::fmod (seconds, 1.0)));
        return Stereo { value, value };
    };
    CHECK (phazite::findMixProblems (makeInput ({ kick, ducked, lead() })).empty());

    // One that holds on under the hits: as loud as they begin, twice that, which they drown in, and half of it.
    for (const auto amplitude : { 0.125f, 0.25f })
        checkOnlyProblem (phazite::findMixProblems (makeInput ({ kick, tone (64.0, amplitude), lead() })), MixProblemKind::crowdedLows,
                          tracks ({ 1, 2 }), { { 0, 7 } });

    CHECK (phazite::findMixProblems (makeInput ({ kick, tone (64.0, 0.06f), lead() })).empty());

    // However far the kick is turned down, as nothing else of it is left to hear: until it is far quieter than the mix, and
    // no more than that.
    for (const auto amplitude : { 0.1f, 0.05f, 0.02f })
        checkOnlyProblem (phazite::findMixProblems (makeInput ({ hits (amplitude), tone (64.0, 0.2f), lead() })),
                          MixProblemKind::crowdedLows, tracks ({ 1, 2 }), { { 0, 7 } });

    checkOnlyProblem (phazite::findMixProblems (makeInput ({ hits (0.002f), tone (64.0, 0.2f), lead() })), MixProblemKind::farQuieter,
                      tracks ({ 1 }), { { 0, 7 } });

    // But not the thump of a sound that has more to hear.
    const auto thump = [thumps = hits (0.1f)] (int bar, double seconds)
    {
        const auto value = thumps (bar, seconds).first + sine (seconds, 700.0, 0.05f);
        return Stereo { value, value };
    };
    auto input = makeInput ({ thump, tone (64.0, 0.2f), lead() });
    CHECK (phazite::findMixProblems (input).empty());

    // Nor where a filter on the master leaves nothing of it but that.
    input.tracks[0].measure = makeInput ({ hits (0.1f) }).tracks[0].measure;
    CHECK (phazite::findMixProblems (input).empty());
}

TEST_CASE ("Two tracks that crowd each other's lows aren't said to crowd the mids these reach into as well")
{
    // 100 and 105 Hz leave a tenth of themselves and more over 120 Hz, where nothing else here is louder.
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ tone (100.0, 0.2f), lead(), tone (105.0, 0.2f, 1) })),
                      MixProblemKind::crowdedLows, tracks ({ 1, 3 }), { { 1, 7 } });
}

TEST_CASE ("The five pairs that crowd the lows over the most bars are listed, and one left out is found in the mids it crowds too")
{
    // Three tracks in the first half and three in the second: six pairs, of which those with track 6 meet for the fewest bars.
    const auto withMids = [] (double low, double mid, int first)
    {
        return [low, mid, first] (int bar, double seconds)
        {
            const auto value = bar >= first ? sine (seconds, low, 0.2f) + sine (seconds, mid, 0.1f) : 0.0f;
            return Stereo { value, value };
        };
    };
    const auto problems =
        phazite::findMixProblems (makeInput ({ tone (60.0, 0.2f, 0, 7), tone (65.0, 0.2f, 0, 7), tone (70.0, 0.2f, 0, 7),
                                               tone (60.0, 0.2f, 8, 15), withMids (65.0, 440.0, 8), withMids (70.0, 420.0, 10) },
                                             16));
    REQUIRE (problems.size() == 6);

    for (std::size_t i = 0; i < 5; ++i)
    {
        CHECK (problems[i].kind == MixProblemKind::crowdedLows);
        CHECK (problems[i].tracks != tracks ({ 5, 6 }));
    }

    CHECK (problems[5].kind == MixProblemKind::crowdedMids);
    CHECK (problems[5].tracks == tracks ({ 5, 6 }));
    CHECK (problems[5].bars == std::vector<BarRun> { { 10, 15 } });
}

TEST_CASE ("Two tracks crowd the same mids through most of a part, and don't for less of it, much quieter or panned apart")
{
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (420.0, 0.1f, 1, 6) })), MixProblemKind::crowdedMids,
                      tracks ({ 2, 3 }), { { 1, 6 } });
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (420.0, 0.1f, 1, 5) })).empty());

    // 8 dB quieter, and 4: the lead covers it there, and it has its other octaves.
    for (const auto amplitude : { 0.04f, 0.06f })
        CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (420.0, amplitude) })).empty());

    const auto left = [] (int, double seconds) { return Stereo { sine (seconds, 440.0, 0.1f), 0.0f }; };
    const auto right = [] (int, double seconds) { return Stereo { 0.0f, sine (seconds, 420.0, 0.1f) }; };
    CHECK (phazite::findMixProblems (makeInput ({ bass(), left, right })).empty());

    // Nor do one in the middle and one that is wide, its sides a quarter of a cycle apart.
    const auto wide = [] (int, double seconds)
    { return Stereo { sine (seconds, 420.0, 0.1f), sine (seconds, 420.0, 0.1f, juce::MathConstants<double>::halfPi) }; };
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), wide })).empty());
}

TEST_CASE ("Harshness between 2 and 5 kHz is found at its bars, on the track it comes from, but not for a bar or two")
{
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (3000.0, 0.25f, 5, 7) })), MixProblemKind::harsh,
                      tracks ({ 3 }), { { 5, 7 } });
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), tone (3000.0, 0.25f, 5, 6) })).empty()); // the top of a riser

    // Two that have it by turns: the one that has the more of it.
    const auto inEveryOther = [] (int first, float amplitude)
    {
        return [first, amplitude] (int bar, double seconds)
        {
            const auto value = bar >= 2 && bar <= 5 && bar % 2 == first ? sine (seconds, 3000.0, amplitude) : 0.0f;
            return Stereo { value, value };
        };
    };
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), inEveryOther (0, 0.2f), inEveryOther (1, 0.25f) })),
                      MixProblemKind::harsh, tracks ({ 4 }), { { 2, 5 } });
}

TEST_CASE ("A bass whose sides cancel more than they agree is wide, but not for a bar or two, nor what is left where no bass plays")
{
    // Its sides so much of a cycle apart up to a bar, from the third on.
    constexpr auto cycle = juce::MathConstants<double>::twoPi;
    const auto wideUpTo = [] (int last, double apart)
    {
        return [last, apart] (int bar, double seconds)
        {
            const auto isWide = bar >= 2 && bar <= last;
            return Stereo { sine (seconds, 70.0, 0.2f), sine (seconds, 70.0, 0.2f, isWide ? apart : 0.0) };
        };
    };
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ wideUpTo (4, cycle * 3 / 8), lead() })), MixProblemKind::wideBass,
                      tracks ({ 1 }), { { 2, 4 } });
    CHECK (phazite::findMixProblems (makeInput ({ wideUpTo (3, cycle * 3 / 8), lead() })).empty());

    // Sides with nothing in common, as a wide chorus makes them, lose 3 dB in mono, and 5 for a while: a wide sound, and no
    // problem.
    for (const auto apart : { 0.25, 0.31 })
        CHECK (phazite::findMixProblems (makeInput ({ wideUpTo (7, cycle * apart), lead() })).empty());

    // A pad's wide lows, 20 dB under the bass's, which rests in the second half.
    const auto pad = [] (int, double seconds)
    {
        const auto over = sine (seconds, 900.0, 0.04f);
        return Stereo { over + sine (seconds, 90.0, 0.02f), over + sine (seconds, 90.0, 0.02f, cycle * 3 / 8) };
    };
    CHECK (phazite::findMixProblems (makeInput ({ tone (70.0, 0.2f, 0, 3), lead(), pad })).empty());
}

TEST_CASE ("A bass with one side upside down is wide and no more, unless what it has over its lows cancels in mono too")
{
    const auto upsideDown = [] (float overtone)
    {
        return [overtone] (int, double seconds)
        {
            const auto value = sine (seconds, 70.0, 0.2f) + sine (seconds, 1500.0, overtone);
            return Stereo { value, -value };
        };
    };
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ upsideDown (0.0f), lead() })), MixProblemKind::wideBass, tracks ({ 1 }),
                      { { 0, 7 } });

    // Alone, all that the mix has over the lows is its own.
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ upsideDown (0.0f) })), MixProblemKind::wideBass, tracks ({ 1 }), { { 0, 7 } });

    const auto problems = phazite::findMixProblems (makeInput ({ upsideDown (0.1f), lead() }));
    REQUIRE (problems.size() == 2);
    CHECK (problems[0].kind == MixProblemKind::mono);
    CHECK (problems[0].tracks == tracks ({ 1 }));
    CHECK (problems[1].kind == MixProblemKind::wideBass);
}

TEST_CASE ("A silent track is found where its clips play, and a far quieter one, unless it is there to be listened to")
{
    auto input = makeInput ({ bass(), lead(), tone (1500.0, 0.0f) });
    std::fill (input.tracks[2].plays.begin(), input.tracks[2].plays.end(), (char) 0);
    std::fill_n (input.tracks[2].plays.begin() + 10, 20, (char) 1); // bars 1 and 2, 10 windows each
    checkOnlyProblem (phazite::findMixProblems (input), MixProblemKind::silent, tracks ({ 3 }), { { 1, 2 } });

    input.tracks[2].isBalanced = false; // a ghost kick's
    CHECK (phazite::findMixProblems (input).empty());

    const auto problems = phazite::findMixProblems (makeInput ({ bass(), lead(), tone (1500.0, 0.001f) }));
    checkOnlyProblem (problems, MixProblemKind::farQuieter, tracks ({ 3 }), { { 0, 7 } });
    CHECK (problems[0].amount >= phazite::mixLimits::farQuieter);

    // As a record's crackle beside the hi-hats: 14 dB under what is at its pitches it is heard, however far it is under the mix,
    // and 26 dB under it isn't.
    const auto hats = tone (9000.0, 0.01f);
    CHECK (phazite::findMixProblems (makeInput ({ bass(), lead(), hats, tone (11000.0, 0.002f) })).empty());
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ bass(), lead(), hats, tone (11000.0, 0.0005f) })), MixProblemKind::farQuieter,
                      tracks ({ 4 }), { { 0, 7 } });

    // A mix of nothing but silence has one problem, its own, not one for each track.
    checkOnlyProblem (phazite::findMixProblems (makeInput ({ tone (70.0, 0.0f), tone (440.0, 0.0f) })), MixProblemKind::silent, {}, {});
}

TEST_CASE ("A mix's loudness range is a problem where it is very wide, or almost nothing in a song long enough to have parts")
{
    auto input = makeInput ({ bass(), lead() });
    input.master.loudnessRange = 25.0f;
    checkOnlyProblem (phazite::findMixProblems (input), MixProblemKind::wideRange, {}, {});

    // These 8 seconds have no parts to tell; the 64 of a song made of them have.
    input.master.loudnessRange = 0.5f;
    CHECK (phazite::findMixProblems (input).empty());
    auto song = repeat (input, 8);
    checkOnlyProblem (phazite::findMixProblems (song), MixProblemKind::narrowRange, {}, {});
    song.master.loudnessRange = 1.5f;
    CHECK (phazite::findMixProblems (song).empty());
}

TEST_CASE ("A mix's loudness is held against the target chosen, and against none")
{
    const auto check = [] (std::optional<float> loudness, MixTarget target)
    {
        const auto problem = phazite::checkLoudness (loudness, target);
        return problem.has_value() ? std::optional (problem->kind) : std::nullopt;
    };

    CHECK (check (-9.0f, MixTarget::streaming) == std::optional (MixProblemKind::tooLoud));
    CHECK (check (-20.0f, MixTarget::streaming) == std::optional (MixProblemKind::tooQuiet));
    CHECK_FALSE (check (-13.0f, MixTarget::streaming).has_value());
    CHECK_FALSE (check (-9.0f, MixTarget::loud).has_value());
    CHECK (check (-14.0f, MixTarget::broadcast) == std::optional (MixProblemKind::tooLoud));
    CHECK_FALSE (check (-23.5f, MixTarget::broadcast).has_value());
    CHECK_FALSE (check (-40.0f, MixTarget::none).has_value());
    CHECK_FALSE (check (std::nullopt, MixTarget::streaming).has_value()); // too short or too quiet to say
}

//==============================================================================
namespace
{
// A song at 120 BPM in 4/4, six bars of 2 seconds: a bass (its first track) and a lead, which are clean together. Without a
// target of loudness, which the tests of the other problems would have to meet.
struct MixSong : public phazite::test::TestSong
{
    MixSong()
    {
        rename (bassTrack, "Bass");
        addTone (bassTrack, "Bass", 70.0, 0.2f, 0, songBars);
        leadClip = addTone (leadTrack, "Lead", 440.0, 0.1f, 0, songBars);
        phazite::setMixTarget (context, MixTarget::none);
    }

    static constexpr int songBars = 6;
    const TrackID bassTrack = firstTrack, leadTrack = addTrack ("Lead");
    phazite::ClipID leadClip {};

    // A tone from a bar on (from 0), so many bars long.
    phazite::ClipID addTone (TrackID track, const juce::String& name, double frequency, float amplitude, int firstBar, int bars)
    {
        const auto file = getSoundsFolder().getChildFile (name + ".wav");
        phazite::test::writeSound (file, bars * 2.0, frequency, amplitude);
        const auto clip = addAudioClip (track, file, firstBar * 4.0);
        waitForClipRenders();
        return clip;
    }

    // A sound of two sides from a bar on (from 0), so many bars long, given by the seconds since that bar.
    phazite::ClipID addSound (TrackID track, const juce::String& name, const std::function<Stereo (double seconds)>& sound, int firstBar,
                              int bars)
    {
        const auto file = getSoundsFolder().getChildFile (name + ".wav");
        juce::AudioBuffer<float> audio (2, (int) (bars * 2.0 * rate));

        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const auto [left, right] = sound (i / rate);
            audio.setSample (0, i, left);
            audio.setSample (1, i, right);
        }

        {
            file.getParentDirectory().createDirectory();
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            const auto writer = juce::WavAudioFormat().createWriterFor (
                stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
            REQUIRE (writer != nullptr);
            REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        }

        const auto clip = addAudioClip (track, file, firstBar * 4.0);
        REQUIRE (clip.isValid());
        waitForClipRenders();
        return clip;
    }

    phazite::Song& getSong() const { return *findSong (context); }
    phazite::MixCheckStatus getStatus() const { return phazite::getMixCheckStatus (context); }

    // A problem of its own: the bass with its left side upside down, which makes it wide.
    void makeBassWide() { setParameter (addEffect (bassTrack, phazite::devices::Stereo::typeID), "invertLeft", 1.0f); }

    // Recording onto a new track, a quarter of a second in.
    void startTake (phazite::test::EnginePlayback& playback)
    {
        const auto vocals = addTrack ("Vocals");
        phazite::setTrackInput (context, vocals, "1");
        phazite::setInputMonitoring (context, vocals, phazite::InputMonitoring::never);
        phazite::setArmed (context, vocals, true);
        phazite::startRecording (getSong());
        REQUIRE (phazite::isRecording (getSong()));
        playback.play (0.25);
    }

    // Checks the mix as the command does, and waits for its results.
    phazite::MixCheckStatus check()
    {
        const auto before = renders.finished.size();
        run ("mix.check"); // which begins once the song's plug-ins have given their settings
        REQUIRE (phazite::test::dispatchMessagesUntil ([this, before] { return renders.finished.size() > before; }));
        auto status = getStatus();
        INFO (status.whyFailed);
        REQUIRE (status.stage == Stage::checked);
        CHECK (status.isCurrent);
        CHECK (renders.shown == nullptr);
        return status;
    }
};

// The one problem a song has.
void checkOnlyFinding (const phazite::MixCheckStatus& status, MixProblemKind kind, const std::vector<TrackID>& of,
                       const std::vector<BarRun>& bars)
{
    juce::String found;

    for (const auto& finding : status.findings)
        found << finding.problem << " (" << finding.trackNames << ": " << finding.barNames << "); ";

    INFO (found);
    REQUIRE (status.findings.size() == 1);
    CHECK (status.findings[0].kind == kind);
    CHECK (status.findings[0].tracks == of);
    CHECK (status.findings[0].bars == bars);
}

bool hasFinding (const phazite::MixCheckStatus& status, MixProblemKind kind)
{
    return std::any_of (status.findings.begin(), status.findings.end(),
                        [kind] (const phazite::MixFinding& finding) { return finding.kind == kind; });
}
} // namespace

TEST_CASE ("A clean song has no problems, and checking it changes neither the song nor its history")
{
    MixSong s;
    const auto& song = *findSong (s.context);
    const auto before = phazite::test::copyWholeSong (song);
    const auto stepsBefore = song.getHistory().countDone();
    const auto undoBefore = song.getHistory().getUndoName();
    CHECK (s.getStatus().stage == Stage::unchecked);

    const auto status = s.check();
    CHECK (status.findings.empty());
    CHECK (status.loudness.has_value());
    CHECK (status.truePeak.has_value());

    CHECK (phazite::test::copyWholeSong (song).isEquivalentTo (before));
    CHECK (song.getHistory().countDone() == stepsBefore);
    CHECK (song.getHistory().countAhead() == 0);
    CHECK (song.getHistory().getUndoName() == undoBefore);
}

TEST_CASE ("A clip boosted into clipping at bar 5 is found there, by its track")
{
    MixSong s;
    const auto vocals = s.addTrack ("Vocals");
    const auto clip = s.addTone (vocals, "Vocals", 1500.0, 0.4f, 4, 1);
    phazite::setClipGain (s.context, clip, 11.0f);
    s.waitForClipRenders();

    const auto status = s.check();
    checkOnlyFinding (status, MixProblemKind::clipping, { vocals }, { { 4, 4 } });
    const auto& finding = status.findings[0];
    CHECK (finding.trackNames == juce::String ("Vocals"));
    CHECK (finding.barNames == juce::String ("Bar 5"));
    CHECK (finding.range.getStart() == phazite::BeatPosition::fromBeats (16.0));
    CHECK (finding.range.getEnd() == phazite::BeatPosition::fromBeats (20.0));
    CHECK (finding.why.isNotEmpty());

    // Renamed since, it is called by its name now; its gain put back, the check is of another song.
    s.rename (vocals, "Choir");
    CHECK (s.getStatus().findings[0].trackNames == juce::String ("Choir"));
    phazite::setClipGain (s.context, clip, 0.0f);
    CHECK_FALSE (phazite::isMixCheckCurrent (s.context));
    CHECK (s.check().findings.empty());
}

TEST_CASE ("A kick with its polarity flipped against the bass is found")
{
    MixSong s;
    const auto kick = s.addTrack ("Kick");
    s.addTone (kick, "Kick", 70.0, 0.2f, 1, 3);
    CHECK_FALSE (s.check().findings.empty()); // in phase, the two crowd the same lows

    const auto stereo = s.addEffect (kick, phazite::devices::Stereo::typeID);
    s.setParameter (stereo, "invertLeft", 1.0f);
    s.setParameter (stereo, "invertRight", 1.0f);
    CHECK_FALSE (phazite::isMixCheckCurrent (s.context));
    checkOnlyFinding (s.check(), MixProblemKind::lowsCancel, { s.bassTrack, kick }, { { 1, 3 } });

    // On a bus of their own too, into which nothing of the two comes: neither is silent by itself.
    s.addBus ("Low End", { s.bassTrack, kick });
    checkOnlyFinding (s.check(), MixProblemKind::lowsCancel, { s.bassTrack, kick }, { { 1, 3 } });
}

TEST_CASE ("A bass with one side upside down is wide, and a pad's section that cancels in mono is found by its bars")
{
    SUBCASE ("the bass")
    {
        MixSong s;
        s.makeBassWide();
        const auto status = s.check();
        checkOnlyFinding (status, MixProblemKind::wideBass, { s.bassTrack }, { { 0, 5 } });
        CHECK (status.findings[0].barNames == juce::String ("Bars 1 to 6"));
    }

    SUBCASE ("the pad")
    {
        MixSong s;
        const auto pad = s.addTrack ("Pad");
        s.addTone (pad, "Pad", 1500.0, 0.1f, 3, 3);
        s.setParameter (s.addEffect (pad, phazite::devices::Stereo::typeID), "invertLeft", 1.0f);
        checkOnlyFinding (s.check(), MixProblemKind::mono, { pad }, { { 3, 5 } });
    }
}

TEST_CASE ("A loud tone at 3 kHz is harsh, and a track turned all the way down can't be heard")
{
    MixSong s;
    const auto whistle = s.addTrack ("Whistle");
    s.addTone (whistle, "Whistle", 3000.0, 0.3f, 2, 3);

    SUBCASE ("the tone")
    {
        checkOnlyFinding (s.check(), MixProblemKind::harsh, { whistle }, { { 2, 4 } });
    }

    SUBCASE ("turned down")
    {
        // A value set by hand, which tells no one: the check before it is of another song all the same.
        CHECK (s.check().isCurrent);
        s.setVolume (whistle, -100.0f);
        CHECK_FALSE (phazite::isMixCheckCurrent (s.context));
        checkOnlyFinding (s.check(), MixProblemKind::silent, { whistle }, { { 2, 4 } });
    }

    SUBCASE ("muted, it is left out on purpose")
    {
        auto& selection = s.context.getSongSelection();
        selection.selectOnly (whistle);
        s.run ("track.mute");
        CHECK (s.check().findings.empty());
    }

    SUBCASE ("with no output, it isn't in the mix either")
    {
        phazite::setNoOutput (s.context, whistle);
        CHECK (s.check().findings.empty());
    }
}

TEST_CASE ("A song that nobody hears has one problem, the whole mix's, and Show Me goes to the whole song")
{
    MixSong s;
    phazite::getMasterVolume (s.context).setValue (0.0f);
    const auto status = s.check();
    checkOnlyFinding (status, MixProblemKind::silent, {}, {});
    CHECK (status.findings[0].trackNames == juce::String ("The whole mix"));
    CHECK (status.findings[0].barNames == juce::String ("Whole song"));
    CHECK (status.findings[0].why.contains ("master"));

    s.context.getSongSelection().selectOnly (s.leadTrack);
    phazite::showMixFinding (s.context, status.findings[0]);
    CHECK (s.context.getSongSelection().getTracks() == std::vector { s.leadTrack });
    CHECK (s.context.getSongRange().getRange()
           == phazite::BeatRange (phazite::BeatPosition::fromBeats (0.0), phazite::BeatPosition::fromBeats (24.0)));
}

TEST_CASE ("A problem's bars and beats are the song's where its tempo and its time signature change")
{
    MixSong s;
    const auto beat = [] (double beats) { return phazite::BeatPosition::fromBeats (beats); };
    phazite::addTimeSignatureChange (s.context, beat (8.0), { 3, 4 }); // from bar 3, whose beats last a second each
    phazite::addTempoChange (s.context, beat (8.0), 60.0);
    const auto whistle = s.addTrack ("Whistle");
    const auto file = phazite::test::writeSound (s.getSoundsFolder().getChildFile ("Whistle.wav"), 9.0, 3000.0, 0.3f);
    REQUIRE (s.addAudioClip (whistle, file, 11.0).isValid()); // bars 4 to 6
    s.waitForClipRenders();

    const auto status = s.check();
    checkOnlyFinding (status, MixProblemKind::harsh, { whistle }, { { 3, 5 } });
    CHECK (status.findings[0].barNames == juce::String ("Bars 4 to 6"));
    CHECK (status.findings[0].range == phazite::BeatRange (beat (11.0), beat (20.0)));
}

TEST_CASE ("What a track loses in mono is judged section by section")
{
    // A pad whose sides agree for three bars and cancel for three: half of it is left in mono over the whole song, which is
    // what a wide pad loses, and nothing of it in the second half.
    MixSong s;
    const auto pad = s.addTrack ("Pad");
    s.addSound (
        pad, "Pad",
        [] (double seconds)
        {
            const auto value = sine (seconds, 1500.0, 0.1f);
            return Stereo { value, seconds < 6.0 ? value : -value };
        },
        0, MixSong::songBars);
    CHECK (s.check().findings.empty());

    REQUIRE (phazite::addSectionAt (s.context, phazite::BeatPosition::fromBeats (12.0)).isValid());
    CHECK (phazite::isMixCheckCurrent (s.context)); // it sounds as it did
    checkOnlyFinding (s.check(), MixProblemKind::mono, { pad }, { { 3, 5 } });
}

TEST_CASE ("A track turned far down by the bus it plays into, or by the folder that bus is in, is far quieter than the mix")
{
    MixSong s;
    const auto bus = s.addBus ("Melodies", { s.leadTrack });

    SUBCASE ("the bus")
    {
        s.setVolume (bus, -40.0f);
    }

    SUBCASE ("the folder")
    {
        // A plain one turns what is in it, the bus and the bus's own track: 20 dB each.
        const auto folder = phazite::insertFolder (s.getSong(), bus, nullptr);
        REQUIRE (folder.isValid());
        phazite::moveTrackIntoFolder (s.getSong(), bus, folder);
        phazite::setMixedAsBus (s.context, folder, false);
        CHECK (s.check().findings.empty());
        s.setVolume (folder, -20.0f);
    }

    checkOnlyFinding (s.check(), MixProblemKind::farQuieter, { s.leadTrack }, { { 0, 5 } });
}

TEST_CASE ("What the buses and the master do to a track is heard: a bass they duck under the kick, cut the lows of or make mono")
{
    MixSong s;

    SUBCASE ("ducked, by the bus that its own is in")
    {
        // A hit a beat, which the bass covers as it holds on under it.
        const auto kick = s.addTrack ("Kick");
        s.addSound (
            kick, "Kick",
            [] (double seconds)
            {
                const auto value = sine (seconds, 60.0, 0.2f) * (float) std::exp (-12.0 * std::fmod (seconds, 0.5));
                return Stereo { value, value };
            },
            0, MixSong::songBars);
        const auto lowEnd = s.addBus ("Low End", { s.bassTrack });
        const auto music = s.addBus ("Music", { lowEnd, s.leadTrack });
        REQUIRE (phazite::getOutput (s.getSong(), s.bassTrack) == lowEnd);
        REQUIRE (phazite::getOutput (s.getSong(), lowEnd) == music);
        checkOnlyFinding (s.check(), MixProblemKind::crowdedLows, { kick, s.bassTrack }, { { 0, 5 } });

        const auto ducker = phazite::duckUnder (s.context, music, kick);
        REQUIRE (ducker.isValid());
        s.setParameter (ducker, "threshold", -30.0f); // under the hits, which are at -14 dBFS
        CHECK (s.check().findings.empty());
    }

    SUBCASE ("cut, by its bus")
    {
        const auto strings = s.addTrack ("Strings");
        s.addSound (
            strings, "Strings",
            [] (double seconds)
            {
                const auto value = sine (seconds, 75.0, 0.2f) + sine (seconds, 900.0, 0.05f);
                return Stereo { value, value };
            },
            0, MixSong::songBars);
        const auto bus = s.addBus ("Orchestra", { strings });
        checkOnlyFinding (s.check(), MixProblemKind::crowdedLows, { s.bassTrack, strings }, { { 0, 5 } });

        const auto equalizer = s.addEffect (bus, phazite::devices::Equalizer::typeID);
        s.setParameter (equalizer, "band1On", 1.0f); // its low cut
        s.setParameter (equalizer, "band1Frequency", 300.0f);
        CHECK (s.check().findings.empty());
    }

    SUBCASE ("darkened, by the master: one that is nothing but lows past it was not by itself")
    {
        // The bass covers its thump, 12 dB under it.
        const auto strings = s.addTrack ("Strings");
        s.addSound (
            strings, "Strings",
            [] (double seconds)
            {
                const auto value = sine (seconds, 75.0, 0.05f) + sine (seconds, 3000.0, 0.05f);
                return Stereo { value, value };
            },
            0, MixSong::songBars);
        CHECK (s.check().findings.empty());

        const auto equalizer = s.addEffect ({}, phazite::devices::Equalizer::typeID);
        s.setParameter (equalizer, "band8On", 1.0f); // its high cut
        s.setParameter (equalizer, "band8Frequency", 600.0f);
        CHECK (s.check().findings.empty());
    }

    SUBCASE ("made mono, by the master")
    {
        // Another bass, its sides three eighths of a cycle apart.
        s.context.getSongSelection().selectOnly (s.bassTrack);
        s.run ("track.mute");
        const auto wide = s.addTrack ("Wide Bass");
        s.addSound (
            wide, "Wide Bass", [] (double seconds)
            { return Stereo { sine (seconds, 70.0, 0.3f), sine (seconds, 70.0, 0.3f, juce::MathConstants<double>::twoPi * 3 / 8) }; }, 0,
            MixSong::songBars);
        checkOnlyFinding (s.check(), MixProblemKind::wideBass, { wide }, { { 0, 5 } });

        s.setParameter (s.addEffect ({}, phazite::devices::Stereo::typeID), "mono", 1.0f);
        CHECK (s.check().findings.empty());
    }
}

TEST_CASE ("Nothing is said of the silence of a track that is heard elsewhere")
{
    MixSong s;

    SUBCASE ("a drum sampler whose only pad has a track of its own")
    {
        const auto drums = s.addTrack ("Drums");
        const auto sampler = s.setInstrument (drums, phazite::devices::DrumSampler::typeID);
        const auto clip = s.addMidiClip (drums, 0.0, 8.0);

        for (int beat = 0; beat < 8; ++beat)
            s.addNote (clip, 42, beat, 0.5);

        CHECK_FALSE (hasFinding (s.check(), MixProblemKind::silent)); // heard on the drums' own
        REQUIRE (phazite::givePadItsOwnTrack (s.getSong(), sampler, 42).isValid());
        CHECK_FALSE (hasFinding (s.check(), MixProblemKind::silent));
    }

    SUBCASE ("one turned all the way down, under a send before its fader")
    {
        const auto whistle = s.addTrack ("Whistle");
        s.addTone (whistle, "Whistle", 1500.0, 0.1f, 2, 2);
        REQUIRE (phazite::addSend (s.getSong(), whistle, s.addTrack ("Echo"), true).isValid());
        s.setVolume (whistle, -100.0f);
        CHECK (s.check().findings.empty());
    }
}

TEST_CASE ("A check stays current through what nobody hears: names, colors, a track armed, a plug-in's settings saved")
{
    const phazite::test::TestPlugin plugin;
    MixSong s;
    const auto device = phazite::test::TestPlugin::add (s.getSong(), s.leadTrack);
    s.waitForPlugins();
    phazite::test::TestPlugin::setGain (s.getSong(), device, 0.5f); // in its own window: the song doesn't hold it yet
    CHECK (s.check().findings.empty());
    s.saveWithPluginStates();
    CHECK (phazite::isMixCheckCurrent (s.context));

    s.rename (s.leadTrack, "Melody");
    phazite::setTrackColours (s.context, { s.leadTrack }, phazite::TrackColourKey::bluishGreen);
    phazite::renameClips (s.context, { s.leadClip }, "First try");
    phazite::setTrackInput (s.context, s.leadTrack, "1"); // without which it can't be armed
    phazite::setArmed (s.context, s.leadTrack, true);
    CHECK (phazite::isArmed (s.context, s.leadTrack));
    CHECK (phazite::isMixCheckCurrent (s.context));

    // A pan is heard, and its Undo takes it back.
    s.setPan (s.leadTrack, -0.5f);
    CHECK_FALSE (phazite::isMixCheckCurrent (s.context));
    s.run ("edit.undo");
    CHECK (phazite::isMixCheckCurrent (s.context));
}

TEST_CASE ("Show Me does nothing while a take is recorded, which would go on from there")
{
    MixSong s;
    s.makeBassWide();
    const auto status = s.check();
    REQUIRE (status.findings.size() == 1);

    phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
    s.startTake (playback);
    const auto selected = s.context.getSongSelection().getTracks();
    phazite::showMixFinding (s.context, status.findings[0]);
    CHECK (phazite::isRecording (s.getSong()));
    CHECK (phazite::getPlayheadBeat (s.getSong()) > phazite::BeatPosition::fromBeats (0.25));
    CHECK (s.context.getSongSelection().getTracks() == selected);
    phazite::stopRecording (s.getSong());
}

TEST_CASE ("Show Me selects a problem's tracks and bars and puts the playhead there, changing nothing in the song")
{
    MixSong s;
    const auto kick = s.addTrack ("Kick");
    s.addTone (kick, "Kick", 70.0, 0.2f, 1, 3);
    const auto status = s.check();
    REQUIRE_FALSE (status.findings.empty());

    const auto& song = *findSong (s.context);
    const auto stepsBefore = song.getHistory().countDone();
    phazite::showMixFinding (s.context, status.findings[0]);

    const auto selected = s.context.getSongSelection().getTracks();
    CHECK (selected.size() == 2);
    CHECK (std::find (selected.begin(), selected.end(), s.bassTrack) != selected.end());
    CHECK (std::find (selected.begin(), selected.end(), kick) != selected.end());
    CHECK (s.context.getSongRange().getRange()
           == phazite::BeatRange (phazite::BeatPosition::fromBeats (4.0), phazite::BeatPosition::fromBeats (16.0)));
    CHECK (phazite::getPlayheadBeat (song) == phazite::BeatPosition::fromBeats (4.0));
    CHECK (song.getHistory().countDone() == stepsBefore);
}

TEST_CASE ("A dismissed problem stays dismissed in the next check, until it is brought back or another song opens")
{
    MixSong s;
    s.makeBassWide();
    const auto status = s.check();
    REQUIRE (status.findings.size() == 1);
    CHECK_FALSE (status.findings[0].dismissed);

    phazite::dismissMixFinding (s.context, status.findings[0]);
    CHECK (s.getStatus().findings[0].dismissed);
    CHECK (s.check().findings[0].dismissed);
    phazite::restoreMixFindings (s.context);
    CHECK_FALSE (s.getStatus().findings[0].dismissed);

    s.reopen();
    CHECK (s.getStatus().stage == Stage::unchecked);
    CHECK (s.getStatus().findings.empty());
}

TEST_CASE ("A problem of two tracks stays dismissed whichever of them comes first in the song")
{
    MixSong s;
    const auto kick = s.addTrack ("Kick");
    s.addTone (kick, "Kick", 75.0, 0.2f, 1, 3);
    const auto first = s.check();
    checkOnlyFinding (first, MixProblemKind::crowdedLows, { s.bassTrack, kick }, { { 1, 3 } });
    phazite::dismissMixFinding (s.context, first.findings[0]);

    phazite::moveTracksTo (s.context, { kick }, s.bassTrack, phazite::TrackDrop::before);
    const auto second = s.check();
    checkOnlyFinding (second, MixProblemKind::crowdedLows, { kick, s.bassTrack }, { { 1, 3 } });
    CHECK (second.findings[0].dismissed);
}

TEST_CASE ("A check cancelled leaves the results of the one before it, and one whose project closes leaves nothing")
{
    MixSong s;
    s.makeBassWide();
    REQUIRE (s.check().findings.size() == 1);

    s.run ("mix.check");
    REQUIRE (s.renders.shown != nullptr);
    CHECK (s.getStatus().stage == Stage::running);
    s.renders.shown = nullptr; // Cancel, as the window's progress lets go of it
    const auto status = s.getStatus();
    CHECK (status.stage == Stage::checked);
    CHECK (status.findings.size() == 1);

    s.run ("mix.check");
    REQUIRE (s.renders.shown != nullptr);
    s.renders.shown = nullptr; // as the window lets go of it before its project goes
    s.reopen();
    CHECK (s.getStatus().stage == Stage::unchecked);
    CHECK (s.getStatus().findings.empty());
    CHECK (s.check().findings.size() == 1);
}

TEST_CASE ("A check stopped by a plug-in's crash says why, and has no results")
{
    const phazite::test::SandboxedPlugins sandboxed;
    MixSong s;
    const auto crashing = s.addEffect (s.leadTrack, "PhaziteTestCrash");
    s.setParameter (crashing, "20", 1.0f); // it crashes in its next block

    s.run ("mix.check");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return ! s.renders.finished.isEmpty(); }));
    const auto status = s.getStatus();
    CHECK (status.stage == Stage::failed);
    CHECK (status.whyFailed.contains ("crashed"));
    CHECK (status.findings.empty());
    CHECK_FALSE (status.isCurrent);
    REQUIRE (s.renders.finished.size() == 1);
    CHECK (s.renders.finished[0].contains ("crashed"));
}

TEST_CASE ("The user's own check stops the song; an AI is refused one while the song plays, records or is worked on")
{
    MixSong s;
    const auto* start = s.commands.find ("mix.startCheck");
    REQUIRE (start != nullptr);
    const auto ask = [start] { return start->performWith (phazite::CommandValue::makeRecord()); };

    SUBCASE ("while it plays")
    {
        phazite::test::EnginePlayback playback;
        phazite::playOrStop (s.getSong());
        REQUIRE (phazite::isSongPlaying (s.getSong()));
        const auto refused = ask();
        CHECK_FALSE (refused.ok);
        CHECK_FALSE (refused.busy); // trying again doesn't help: the user stops it
        CHECK (s.getStatus().stage == Stage::unchecked);
        CHECK (phazite::isSongPlaying (s.getSong()));

        CHECK (s.check().findings.empty());
        CHECK_FALSE (phazite::isSongPlaying (s.getSong()));
    }

    SUBCASE ("while it records")
    {
        phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::loopback);
        s.startTake (playback);
        CHECK_FALSE (ask().ok);
        CHECK (phazite::getWhyNotCheckMix (s.context).isNotEmpty());
        CHECK_FALSE (phazite::CommandRegistry::isEnabled (*s.commands.find ("mix.check")));
        CHECK (phazite::isRecording (s.getSong()));
        phazite::stopRecording (s.getSong());
        CHECK (phazite::getWhyNotCheckMix (s.context).isEmpty());
    }

    SUBCASE ("while a track is frozen")
    {
        s.context.getSongSelection().selectOnly (s.leadTrack);
        phazite::toggleFreeze (s.context, s.renders);
        REQUIRE (s.renders.shown != nullptr);
        const auto refused = ask();
        CHECK_FALSE (refused.ok);
        CHECK (refused.busy);
        s.renders.shown = nullptr;
    }
}

TEST_CASE ("An AI starts a check and reads its results")
{
    MixSong s;
    const auto* start = s.commands.find ("mix.startCheck");
    const auto* read = s.commands.find ("mix.getCheck");
    REQUIRE (start != nullptr);
    REQUIRE (read != nullptr);

    // Neither is a change, so neither starts a branch; but only the second just reads, as a check holds the window.
    CHECK (start->leavesSong);
    CHECK_FALSE (start->readsOnly);
    CHECK (read->readsOnly);
    s.makeBassWide();

    const auto started = start->performWith (phazite::CommandValue::makeRecord());
    REQUIRE (started.ok);
    CHECK_FALSE (start->performWith (phazite::CommandValue::makeRecord()).ok); // one at a time
    REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return s.getStatus().stage != Stage::running; }));

    const auto result = read->performWith (phazite::CommandValue::makeRecord());
    REQUIRE (result.ok);
    const auto* stage = result.value.find ("stage");
    REQUIRE (stage != nullptr);
    CHECK (stage->asText().value_or (juce::String()) == juce::String ("checked"));
    const auto* problems = result.value.find ("problems");
    REQUIRE (problems != nullptr);
    REQUIRE (problems->size() == 1);
    const auto* kind = (*problems)[0].find ("kind");
    REQUIRE (kind != nullptr);
    CHECK (kind->asText().value_or (juce::String()) == juce::String ("wideBass"));
}

TEST_CASE ("Check Mix has nothing to check in an empty song")
{
    phazite::test::TestSong s;
    CHECK (phazite::getWhyNotCheckMix (s.context).isNotEmpty());
    const auto* check = s.commands.find ("mix.check");
    REQUIRE (check != nullptr);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*check));
}
