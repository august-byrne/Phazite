// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/MixCheck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numeric>

namespace phazite
{
namespace
{
    using engine::MixMeasure;
    using engine::StereoPower;

    constexpr int numBands = MixMeasure::numBands, numLowBands = MixMeasure::numLowBands, harshBand = MixMeasure::harshBand;

    using Bands = std::array<StereoPower, (std::size_t) numBands>;
    using Hits = std::vector<char>; // for each bar, whether a problem is there

    // Under which a power says nothing (-60 dBFS), and what stands for none in a logarithm.
    constexpr double nothing = 1.0e-6, none = 1.0e-15;

    float toDecibels (double power)
    {
        return (float) (10.0 * std::log10 (std::max (power, none)));
    }

    float amplitudeToDecibels (float amplitude)
    {
        return toDecibels ((double) amplitude * amplitude);
    }

    double toPower (float decibels)
    {
        return std::pow (10.0, decibels / 10.0);
    }

    // Powers added up over windows, in doubles: a song's windows are thousands.
    struct Sum
    {
        double left = 0.0, right = 0.0, product = 0.0;

        void add (const StereoPower& power, double gain)
        {
            left += power.left * gain;
            right += power.right * gain;
            product += power.product * gain;
        }

        double getPower() const { return (left + right) / 2.0; }
        double getMono() const { return std::max (0.0, (left + right + 2.0 * product) / 4.0); }
        double getSide() const { return std::max (0.0, (left + right - 2.0 * product) / 4.0); }
    };

    // What of a sound's power goes as its sides are added up, in decibels.
    float getMonoLoss (const Sum& sum)
    {
        return toDecibels (sum.getPower()) - toDecibels (sum.getMono());
    }

    // The input with what several rules read worked out once: each track's bands in each bar, at its gain to the master.
    class Mix
    {
    public:
        explicit Mix (const MixInput& toRead)
            : input (toRead),
              windows (*toRead.windows)
        {
            for (const auto& track : input.tracks)
            {
                powerGains.push_back ((double) track.gain * track.gain);
                bars.push_back (addUp (track.measure, powerGains.back()));
            }

            masterBars = addUp (input.master, 1.0);

            for (int bar = 0; bar < getNumBars(); ++bar)
                loudestLows = std::max (loudestLows, getAll (bar, 0, numLowBands));
        }

        const MixInput& input;
        const engine::MixWindows& windows;

        int getNumTracks() const { return (int) input.tracks.size(); }
        int getNumBars() const { return windows.getNumBars(); }
        int getFirstWindow (int bar) const { return windows.firstOfBar[(std::size_t) bar]; }
        double getPowerGain (int track) const { return powerGains[(std::size_t) track]; }
        const MixInput::Track& getTrack (int track) const { return input.tracks[(std::size_t) track]; }

        const Bands& getWindow (int track, int window) const { return getTrack (track).measure.windows[(std::size_t) window].bands; }

        // A track's bands from one to before another over a bar, a window's mean; and the master's.
        Sum get (int track, int bar, int from, int to) const { return add (bars[(std::size_t) track][(std::size_t) bar], from, to); }
        Sum getMaster (int bar, int from, int to) const { return add (masterBars[(std::size_t) bar], from, to); }

        // Of every track together, each by itself, as if none cancelled another.
        double getAll (int bar, int from, int to) const
        {
            auto power = 0.0;

            for (int track = 0; track < getNumTracks(); ++track)
                power += get (track, bar, from, to).getPower();

            return power;
        }

        // Whether a bar's lows count, and the tracks whose do (mixLimits::loudLows, faintestLows).
        bool hasLows (int bar) const
        {
            return getAll (bar, 0, numLowBands)
                   >= std::max (loudestLows * toPower (-mixLimits::loudLows), toPower (mixLimits::faintestLows));
        }

        std::vector<int> findLoudLows (int bar) const
        {
            if (! hasLows (bar))
                return {};

            auto loudest = 0.0;

            for (int track = 0; track < getNumTracks(); ++track)
                loudest = std::max (loudest, get (track, bar, 0, numLowBands).getPower());

            const auto least = std::max (loudest * toPower (-mixLimits::loudLows), toPower (mixLimits::faintestLows));
            std::vector<int> loud;

            for (int track = 0; track < getNumTracks(); ++track)
                if (get (track, bar, 0, numLowBands).getPower() >= least)
                    loud.push_back (track);

            return loud;
        }

        bool areLinked (int a, int b) const
        {
            const auto first = getTrack (a).id;
            const auto second = getTrack (b).id;
            return std::any_of (
                input.linked.begin(), input.linked.end(), [first, second] (const auto& pair)
                { return (pair.first == first && pair.second == second) || (pair.first == second && pair.second == first); });
        }

        Hits makeHits() const { return Hits ((std::size_t) getNumBars(), 0); }

        // The fewest bars running that count (mixLimits::barsRunning).
        int getFewestRunning() const { return std::min (mixLimits::barsRunning, getNumBars()); }

    private:
        using BarSums = std::array<Sum, (std::size_t) numBands>;

        std::vector<double> powerGains;
        std::vector<std::vector<BarSums>> bars;
        std::vector<BarSums> masterBars;
        double loudestLows = 0.0; // of any bar, every track's together

        std::vector<BarSums> addUp (const MixMeasure& measure, double gain) const
        {
            std::vector<BarSums> sums ((std::size_t) getNumBars());

            for (int bar = 0; bar < getNumBars(); ++bar)
            {
                const auto first = getFirstWindow (bar);
                const auto last = getFirstWindow (bar + 1);

                for (int window = first; window < last; ++window)
                    for (std::size_t band = 0; band < (std::size_t) numBands; ++band)
                        sums[(std::size_t) bar][band].add (measure.windows[(std::size_t) window].bands[band], gain / (last - first));
            }

            return sums;
        }

        static Sum add (const BarSums& sums, int from, int to)
        {
            Sum total;

            for (int band = from; band < to; ++band)
            {
                const auto& sum = sums[(std::size_t) band];
                total.left += sum.left;
                total.right += sum.right;
                total.product += sum.product;
            }

            return total;
        }
    };

    std::vector<BarRun> toRuns (const Hits& hits, int shortest = 1)
    {
        std::vector<BarRun> runs;

        for (int bar = 0; bar < (int) hits.size(); ++bar)
        {
            if (hits[(std::size_t) bar] == 0)
                continue;

            const auto first = bar;

            while (bar + 1 < (int) hits.size() && hits[(std::size_t) bar + 1] != 0)
                ++bar;

            if (bar - first + 1 >= shortest)
                runs.push_back ({ first, bar });
        }

        return runs;
    }

    int countBars (const std::vector<BarRun>& runs)
    {
        auto count = 0;

        for (const auto& run : runs)
            count += run.last - run.first + 1;

        return count;
    }

    // Where the same thing goes wrong with the same tracks, the bars together, with the worst of it.
    struct Place
    {
        Hits hits {};
        float worst = 0.0f;

        void hit (int bar, float amount)
        {
            hits[(std::size_t) bar] = 1;
            worst = std::max (worst, amount);
        }
    };

    template <typename Key>
    Place& findPlace (std::map<Key, Place>& places, const Key& key, const Mix& mix)
    {
        auto& place = places[key];

        if (place.hits.empty())
            place.hits = mix.makeHits();

        return place;
    }

    using Pair = std::pair<int, int>; // two tracks, by their places in the input

    //==============================================================================
    void checkPeaks (const Mix& mix, std::vector<MixProblem>& problems)
    {
        auto clips = mix.makeHits();
        auto peaks = mix.makeHits();
        auto worstClip = 0.0f, worstPeak = 0.0f;
        auto worstWindow = 0;
        const auto& windows = mix.input.master.windows;
        const auto ceiling = std::pow (10.0f, (mixLimits::truePeak + mixLimits::truePeakTolerance) / 20.0f);

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            auto highestPeak = 0.0f;

            for (int window = mix.getFirstWindow (bar); window < mix.getFirstWindow (bar + 1); ++window)
            {
                const auto& measured = windows[(std::size_t) window];
                highestPeak = std::max (highestPeak, measured.truePeak);

                if (measured.peak > mixLimits::clipping)
                {
                    clips[(std::size_t) bar] = 1;

                    if (measured.peak > worstClip)
                    {
                        worstClip = measured.peak;
                        worstWindow = window;
                    }
                }
            }

            // A bar that clips has a true peak over the ceiling too: said once, as the worse of the two.
            if (clips[(std::size_t) bar] == 0 && highestPeak > ceiling)
            {
                peaks[(std::size_t) bar] = 1;
                worstPeak = std::max (worstPeak, highestPeak);
            }
        }

        if (worstClip > 0.0f)
        {
            // The track that peaks highest where it clips most: the first to turn down.
            MixProblem problem { MixProblemKind::clipping, {}, toRuns (clips), amplitudeToDecibels (worstClip) };
            auto loudest = 0.0f;

            for (const auto& track : mix.input.tracks)
            {
                if (const auto peak = track.measure.windows[(std::size_t) worstWindow].peak * track.gain; peak > loudest)
                {
                    loudest = peak;
                    problem.tracks = { track.id };
                }
            }

            problems.push_back (std::move (problem));
        }

        if (worstPeak > 0.0f)
            problems.push_back ({ MixProblemKind::truePeak, {}, toRuns (peaks), amplitudeToDecibels (worstPeak) });
    }

    void checkRange (const Mix& mix, std::vector<MixProblem>& problems)
    {
        const auto range = mix.input.master.loudnessRange;

        if (! range.has_value())
            return;

        const auto seconds = mix.windows.starts.empty() ? 0.0 : (double) mix.windows.starts.back() / mix.windows.sampleRate;

        if (*range > mixLimits::widestRange)
            problems.push_back ({ MixProblemKind::wideRange, {}, {}, *range });
        else if (*range < mixLimits::narrowestRange && seconds >= mixLimits::shortestSongForRange)
            problems.push_back ({ MixProblemKind::narrowRange, {}, {}, *range });
    }

    void checkMono (const Mix& mix, std::vector<MixProblem>& problems)
    {
        std::map<std::vector<TrackID>, Place> places;

        // Of a part's bars, from the lows up.
        const auto addPart = [] (const BarRun& part, const auto& ofBar)
        {
            Sum total;

            for (int bar = part.first; bar <= part.last; ++bar)
            {
                const Sum sum = ofBar (bar);
                total.left += sum.left;
                total.right += sum.right;
                total.product += sum.product;
            }

            return total;
        };

        for (const auto& part : mix.input.parts)
        {
            auto all = 0.0;

            for (int bar = part.first; bar <= part.last; ++bar)
                all += mix.getAll (bar, numLowBands, numBands);

            std::vector<int> atFault;
            std::vector<TrackID> named;
            auto worst = 0.0f;

            for (int track = 0; track < mix.getNumTracks(); ++track)
            {
                const auto sum = addPart (part, [&mix, track] (int bar) { return mix.get (track, bar, numLowBands, numBands); });
                const auto lows = addPart (part, [&mix, track] (int bar) { return mix.get (track, bar, 0, numLowBands); });
                const auto loss = getMonoLoss (sum);

                if (sum.getPower() > nothing && sum.getPower() >= all * toPower (-mixLimits::monoAudible)
                    && sum.getPower() >= lows.getPower() * toPower (-mixLimits::monoUnderLows) && loss >= mixLimits::monoLossOfTrack)
                {
                    atFault.push_back (track);
                    named.push_back (mix.getTrack (track).id);
                    worst = std::max (worst, loss);
                }
            }

            if (atFault.empty())
            {
                const auto master = addPart (part, [&mix] (int bar) { return mix.getMaster (bar, numLowBands, numBands); });
                const auto lows = addPart (part, [&mix] (int bar) { return mix.getMaster (bar, 0, numLowBands); });
                worst = getMonoLoss (master);

                if (master.getPower() <= nothing || master.getPower() < lows.getPower() * toPower (-mixLimits::monoUnderLows)
                    || worst < mixLimits::monoLossOfMix)
                    continue;
            }

            // The bars of the part where it is: every one where no bar alone says so.
            const auto isAt = [&mix, &atFault] (int bar)
            {
                if (atFault.empty())
                {
                    const auto sum = mix.getMaster (bar, numLowBands, numBands);
                    return sum.getPower() > nothing && getMonoLoss (sum) >= mixLimits::monoLossOfMix;
                }

                return std::any_of (atFault.begin(), atFault.end(),
                                    [&mix, bar] (int track)
                                    {
                                        const auto sum = mix.get (track, bar, numLowBands, numBands);
                                        return sum.getPower() > nothing && getMonoLoss (sum) >= mixLimits::monoLossOfTrack;
                                    });
            };

            auto& place = findPlace (places, named, mix);
            auto anyBar = false;

            for (int bar = part.first; bar <= part.last; ++bar)
            {
                if (isAt (bar))
                {
                    place.hit (bar, worst);
                    anyBar = true;
                }
            }

            if (! anyBar)
                for (int bar = part.first; bar <= part.last; ++bar)
                    place.hit (bar, worst);
        }

        for (const auto& [tracks, place] : places)
            problems.push_back ({ MixProblemKind::mono, tracks, toRuns (place.hits), place.worst });
    }

    // How much of two tracks' lows goes as they sound together in a bar, in decibels: 0 where too little of both does.
    float getLowsLost (const Mix& mix, int a, int b, int bar)
    {
        struct Window
        {
            double ofA = 0.0, ofB = 0.0, product = 0.0;
        };

        const auto& first = mix.getTrack (a);
        const auto& second = mix.getTrack (b);
        std::vector<Window> measured;
        auto loudestA = 0.0, loudestB = 0.0;

        for (int window = mix.getFirstWindow (bar); window < mix.getFirstWindow (bar + 1); ++window)
        {
            const auto from = (std::size_t) mix.windows.firstLow[(std::size_t) window];
            const auto to = (std::size_t) mix.windows.firstLow[(std::size_t) window + 1];
            Window powers;

            if (to > first.measure.lows.size() || to > second.measure.lows.size())
                return 0.0f;

            for (auto i = from; i < to; ++i)
            {
                const auto valueA = (double) first.measure.lows[i] * first.gain;
                const auto valueB = (double) second.measure.lows[i] * second.gain;
                powers.ofA += valueA * valueA;
                powers.ofB += valueB * valueB;
                powers.product += valueA * valueB;
            }

            loudestA = std::max (loudestA, powers.ofA);
            loudestB = std::max (loudestB, powers.ofB);
            measured.push_back (powers);
        }

        const auto under = toPower (-mixLimits::sounding);
        Window together;
        auto count = 0;

        for (const auto& powers : measured)
        {
            if (powers.ofA > 0.0 && powers.ofB > 0.0 && powers.ofA >= loudestA * under && powers.ofB >= loudestB * under)
            {
                together.ofA += powers.ofA;
                together.ofB += powers.ofB;
                together.product += powers.product;
                ++count;
            }
        }

        if (count < mixLimits::fewestWindows)
            return 0.0f;

        const auto apart = together.ofA + together.ofB;
        return toDecibels (apart) - toDecibels (std::max (0.0, apart + 2.0 * together.product));
    }

    // Two tracks whose lows cancel, and the bars they do in, which the crowded ones leave out.
    std::map<Pair, Place> checkLowsCancelling (const Mix& mix, std::vector<MixProblem>& problems)
    {
        std::map<Pair, Place> places;

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            const auto loud = mix.findLoudLows (bar);

            for (std::size_t i = 0; i < loud.size(); ++i)
                for (std::size_t j = i + 1; j < loud.size(); ++j)
                    if (! mix.areLinked (loud[i], loud[j]))
                        if (const auto lost = getLowsLost (mix, loud[i], loud[j], bar); lost >= mixLimits::lowsLost)
                            findPlace (places, Pair { loud[i], loud[j] }, mix).hit (bar, lost);
        }

        for (const auto& [pair, place] : places)
            problems.push_back ({ MixProblemKind::lowsCancel,
                                  { mix.getTrack (pair.first).id, mix.getTrack (pair.second).id },
                                  toRuns (place.hits),
                                  // Two that cancel whole lose more than any number says.
                                  std::min (place.worst, 60.0f) });

        return places;
    }

    // Of two tracks in a band over a bar, how much of what the one holds sounds while the other is as loud as it there, from 0 to
    // 1, for the one that has the more of it: a kick whose hits a held bass covers, where a bass between the hits covers next to
    // nothing of them, though over the bar it is as loud as they are.
    double getAlike (const Mix& mix, int a, int b, int bar, int band)
    {
        const auto get = [&mix, band] (int track, int window)
        { return (double) mix.getWindow (track, window)[(std::size_t) band].getPower() * mix.getPowerGain (track); };

        const auto under = toPower (-mixLimits::crowdedAlike);
        auto alikeA = 0.0, alikeB = 0.0, allA = 0.0, allB = 0.0;

        for (int window = mix.getFirstWindow (bar); window < mix.getFirstWindow (bar + 1); ++window)
        {
            const auto ofA = get (a, window);
            const auto ofB = get (b, window);
            allA += ofA;
            allB += ofB;

            if (std::min (ofA, ofB) >= std::max (ofA, ofB) * under)
            {
                alikeA += ofA;
                alikeB += ofB;
            }
        }

        return std::max (alikeA / std::max (none, allA), alikeB / std::max (none, allB));
    }

    // How much of two sounds is in the same place, from 0 to 1 (alike): nothing of one hard left and one hard right, and half of
    // one in the middle and one whose sides have nothing in common.
    double getSharedPlace (const Sum& a, const Sum& b)
    {
        const auto getShared = [] (double ofA, double ofB) { return std::min (ofA, ofB) + std::min (1.0 - ofA, 1.0 - ofB); };
        const auto getLeft = [] (const Sum& sum) { return sum.left / std::max (none, sum.left + sum.right); };
        const auto getMiddle = [] (const Sum& sum) { return sum.getMono() / std::max (none, sum.getMono() + sum.getSide()); };
        return std::min (getShared (getLeft (a), getLeft (b)), getShared (getMiddle (a), getMiddle (b)));
    }

    // Two tracks are named once for the same bars: for the lows they lose, or crowd (which reach into the band above), before
    // the mids. What pairs are named for so far, and what this adds to it.
    void checkCrowding (const Mix& mix, std::map<Pair, Place>& named, bool lows, std::vector<MixProblem>& problems)
    {
        const auto firstBand = lows ? 0 : numLowBands;
        const auto endBand = lows ? numLowBands : harshBand;
        std::map<Pair, Place> places;

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            const auto whole = mix.getAll (bar, 0, numBands);

            if (whole <= nothing || (lows && ! mix.hasLows (bar)))
                continue;

            for (int band = firstBand; band < endBand; ++band)
            {
                const auto all = mix.getAll (bar, band, band + 1);

                if (all < whole * toPower (-mixLimits::crowdedBand))
                    continue;

                std::vector<int> large;

                for (int track = 0; track < mix.getNumTracks(); ++track)
                    if (mix.get (track, bar, band, band + 1).getPower() >= all * toPower (-mixLimits::crowdedShare))
                        large.push_back (track);

                for (std::size_t i = 0; i < large.size(); ++i)
                {
                    for (std::size_t j = i + 1; j < large.size(); ++j)
                    {
                        const auto a = large[i];
                        const auto b = large[j];
                        const auto already = named.find (Pair { a, b });

                        if (! mix.areLinked (a, b) && (already == named.end() || already->second.hits[(std::size_t) bar] == 0)
                            && (lows
                                || getSharedPlace (mix.get (a, bar, band, band + 1), mix.get (b, bar, band, band + 1))
                                       >= mixLimits::crowdedPlace)
                            && getAlike (mix, a, b, bar, band) >= mixLimits::crowdedTogether)
                            findPlace (places, Pair { a, b }, mix).hit (bar, 0.0f);
                    }
                }
            }
        }

        std::vector<std::pair<Pair, std::vector<BarRun>>> pairs;

        for (const auto& [pair, place] : places)
            if (auto runs = toRuns (place.hits, mix.getFewestRunning()); ! runs.empty())
                pairs.emplace_back (pair, std::move (runs));

        std::stable_sort (pairs.begin(), pairs.end(),
                          [] (const auto& a, const auto& b) { return countBars (a.second) > countBars (b.second); });

        if ((int) pairs.size() > mixLimits::mostPairs)
            pairs.resize ((std::size_t) mixLimits::mostPairs);

        // Those listed are named, so that the mids don't name them for the same bars again. One left out of the list still may be.
        for (auto& [pair, runs] : pairs)
        {
            for (const auto& run : runs)
                for (int bar = run.first; bar <= run.last; ++bar)
                    findPlace (named, pair, mix).hit (bar, 0.0f);

            problems.push_back ({ lows ? MixProblemKind::crowdedLows : MixProblemKind::crowdedMids,
                                  { mix.getTrack (pair.first).id, mix.getTrack (pair.second).id },
                                  std::move (runs) });
        }
    }

    void checkHarshness (const Mix& mix, std::vector<MixProblem>& problems)
    {
        auto mean = 0.0;
        auto sounding = 0;

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            if (const auto power = mix.getMaster (bar, 0, numBands).getPower(); power > nothing)
            {
                mean += power;
                ++sounding;
            }
        }

        if (sounding == 0)
            return;

        mean /= sounding;
        std::map<std::vector<TrackID>, Place> places;

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            const auto power = mix.getMaster (bar, 0, numBands).getPower();
            const auto below = mix.getMaster (bar, numLowBands, harshBand).getPower();
            const auto there = mix.getMaster (bar, harshBand, harshBand + 1).getPower();

            if (power <= nothing || power < mean * toPower (-mixLimits::harshBarUnderMean)
                || toDecibels (there) - toDecibels (below) < mixLimits::harsh || there <= nothing)
                continue;

            std::vector<TrackID> most;
            auto mostPower = 0.0;

            for (int track = 0; track < mix.getNumTracks(); ++track)
            {
                if (const auto ofTrack = mix.get (track, bar, harshBand, harshBand + 1).getPower(); ofTrack > mostPower)
                {
                    mostPower = ofTrack;
                    most = { mix.getTrack (track).id };
                }
            }

            findPlace (places, most, mix).hit (bar, 0.0f);
        }

        for (const auto& [tracks, place] : places)
            problems.push_back ({ MixProblemKind::harsh, tracks, toRuns (place.hits) });
    }

    void checkBassWidth (const Mix& mix, std::vector<MixProblem>& problems)
    {
        std::map<std::vector<TrackID>, Place> places;
        const auto isWide = [] (const Sum& sum) { return toDecibels (sum.getSide()) - toDecibels (sum.getMono()) >= -mixLimits::wideBass; };

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            auto anyTrack = false;

            for (const auto track : mix.findLoudLows (bar))
            {
                if (isWide (mix.get (track, bar, 0, numLowBands)))
                {
                    findPlace (places, std::vector { mix.getTrack (track).id }, mix).hit (bar, 0.0f);
                    anyTrack = true;
                }
            }

            // What makes no track wide by itself, but the mix: two basses panned apart, or a device on the master.
            if (const auto master = mix.getMaster (bar, 0, numLowBands);
                ! anyTrack && mix.hasLows (bar) && master.getPower() >= toPower (mixLimits::faintestLows) && isWide (master))
                findPlace (places, std::vector<TrackID> {}, mix).hit (bar, 0.0f);
        }

        for (const auto& [tracks, place] : places)
            if (auto runs = toRuns (place.hits, mix.getFewestRunning()); ! runs.empty())
                problems.push_back ({ MixProblemKind::wideBass, tracks, std::move (runs) });
    }

    // Whether a track, however quiet, is heard at pitches of its own in these windows (mixLimits::heardInBand, heardBand).
    bool isHeard (const Mix& mix, int track, const std::vector<int>& heardAt)
    {
        std::array<double, (std::size_t) numBands> own {}, all {};

        for (int other = 0; other < mix.getNumTracks(); ++other)
        {
            for (const auto window : heardAt)
            {
                for (std::size_t band = 0; band < (std::size_t) numBands; ++band)
                {
                    const auto power = (double) mix.getWindow (other, window)[band].getPower() * mix.getPowerGain (other);
                    all[band] += power;

                    if (other == track)
                        own[band] += power;
                }
            }
        }

        const auto whole = std::accumulate (all.begin(), all.end(), 0.0);

        for (std::size_t band = 0; band < (std::size_t) numBands; ++band)
            if (all[band] >= whole * toPower (-mixLimits::heardBand) && own[band] >= all[band] * toPower (-mixLimits::heardInBand))
                return true;

        return false;
    }

    void checkBalance (const Mix& mix, std::vector<MixProblem>& problems)
    {
        const auto numWindows = mix.windows.getNumWindows();
        const auto getLoudness = [&mix] (int track, int window)
        {
            const auto loudness = mix.getTrack (track).measure.windows[(std::size_t) window].loudness;
            return loudness > MixMeasure::silent ? toPower (loudness) * mix.getPowerGain (track) : 0.0;
        };

        // Of every track together, in each window.
        std::vector<double> ofAll ((std::size_t) numWindows, 0.0);

        for (int track = 0; track < mix.getNumTracks(); ++track)
            for (int window = 0; window < numWindows; ++window)
                ofAll[(std::size_t) window] += getLoudness (track, window);

        for (int track = 0; track < mix.getNumTracks(); ++track)
        {
            const auto& checked = mix.getTrack (track);

            if (! checked.isBalanced)
                continue;

            auto bars = mix.makeHits();
            auto peak = 0.0f;
            auto loudest = 0.0;
            auto playsAny = false;

            for (int bar = 0; bar < mix.getNumBars(); ++bar)
            {
                for (int window = mix.getFirstWindow (bar); window < mix.getFirstWindow (bar + 1); ++window)
                {
                    if (checked.plays[(std::size_t) window] == 0)
                        continue;

                    bars[(std::size_t) bar] = 1;
                    playsAny = true;
                    peak = std::max (peak, checked.measure.windows[(std::size_t) window].peak * checked.gain);
                    loudest = std::max (loudest, getLoudness (track, window));
                }
            }

            if (! playsAny)
                continue;

            if (amplitudeToDecibels (peak) < mixLimits::silent)
            {
                problems.push_back ({ MixProblemKind::silent, { checked.id }, toRuns (bars) });
                continue;
            }

            // Where it is loudest, against every track there.
            auto own = 0.0, all = 0.0;
            std::vector<int> loud;

            for (int window = 0; window < numWindows; ++window)
            {
                const auto loudness = getLoudness (track, window);

                if (checked.plays[(std::size_t) window] == 0 || loudness <= 0.0 || loudness < loudest * toPower (-mixLimits::trackGate))
                    continue;

                own += loudness;
                all += ofAll[(std::size_t) window];
                loud.push_back (window);
            }

            if (own > 0.0)
                if (const auto under = toDecibels (all) - toDecibels (own); under >= mixLimits::farQuieter && ! isHeard (mix, track, loud))
                    problems.push_back ({ MixProblemKind::farQuieter, { checked.id }, toRuns (bars), under });
        }
    }
} // namespace

std::vector<MixProblem> findMixProblems (const MixInput& input)
{
    std::vector<MixProblem> problems;

    if (input.windows == nullptr || input.windows->getNumWindows() == 0)
        return problems;

    // A mix that nobody hears has that one: what its tracks are each by themselves says nothing then.
    const auto isHeard = [] (const MixMeasure::Window& window) { return amplitudeToDecibels (window.peak) >= mixLimits::silent; };

    if (std::none_of (input.master.windows.begin(), input.master.windows.end(), isHeard))
        return { MixProblem { MixProblemKind::silent } };

    const Mix mix (input);
    checkPeaks (mix, problems);
    checkRange (mix, problems);
    checkMono (mix, problems);
    auto named = checkLowsCancelling (mix, problems);
    checkCrowding (mix, named, true, problems);
    checkCrowding (mix, named, false, problems);
    checkHarshness (mix, problems);
    checkBassWidth (mix, problems);
    checkBalance (mix, problems);

    const auto getFirstBar = [] (const MixProblem& problem) { return problem.bars.empty() ? 0 : problem.bars.front().first; };
    std::stable_sort (problems.begin(), problems.end(), [&getFirstBar] (const MixProblem& a, const MixProblem& b)
                      { return a.kind != b.kind ? a.kind < b.kind : getFirstBar (a) < getFirstBar (b); });
    return problems;
}

std::optional<MixTargetLevel> getTargetLevel (MixTarget target)
{
    switch (target)
    {
        case MixTarget::streaming:
            return MixTargetLevel { -14.0f, 2.0f };
        case MixTarget::broadcast:
            return MixTargetLevel { -23.0f, 1.0f };
        case MixTarget::loud:
            return MixTargetLevel { -9.0f, 2.0f };
        case MixTarget::none:
            break;
    }

    return std::nullopt;
}

std::optional<MixProblem> checkLoudness (std::optional<float> integrated, MixTarget target)
{
    const auto level = getTargetLevel (target);

    if (! integrated.has_value() || ! level.has_value() || std::abs (*integrated - level->loudness) <= level->tolerance)
        return std::nullopt;

    return MixProblem { *integrated > level->loudness ? MixProblemKind::tooLoud : MixProblemKind::tooQuiet, {}, {}, *integrated };
}
} // namespace phazite
