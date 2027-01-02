// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/MixCheck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <utility>
#include <vector>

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

        void add (const StereoPower& power, double share)
        {
            left += power.left * share;
            right += power.right * share;
            product += power.product * share;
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

    // The input with what several rules read worked out once: each track's bands in each bar, and how loud its lows are there.
    class Mix
    {
    public:
        explicit Mix (const MixInput& toRead)
            : input (toRead),
              windows (*toRead.windows)
        {
            for (const auto& track : input.tracks)
            {
                bars.push_back (addUp (track.measure));
                lowLevels.push_back (findLowLevels (track.measure));
            }

            masterBars = addUp (input.master);

            for (int bar = 0; bar < getNumBars(); ++bar)
            {
                loudestLows = std::max (loudestLows, getAll (bar, 0, numLowBands));
                loudestLowLevels.push_back (0.0);

                for (const auto& levels : lowLevels)
                    loudestLowLevels.back() = std::max (loudestLowLevels.back(), levels[(std::size_t) bar]);
            }
        }

        const MixInput& input;
        const engine::MixWindows& windows;

        int getNumTracks() const { return (int) input.tracks.size(); }
        int getNumBars() const { return windows.getNumBars(); }
        int getFirstWindow (int bar) const { return windows.firstOfBar[(std::size_t) bar]; }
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

        // Whether a bar's lows count, and the tracks whose do (mixLimits::loudLows, lowsOfAll, faintestLows).
        bool hasLows (int bar) const
        {
            const auto lows = getAll (bar, 0, numLowBands);
            return lows >= std::max (loudestLows * toPower (-mixLimits::loudLows), toPower (mixLimits::faintestLows))
                   && lows >= getAll (bar, 0, numBands) * toPower (-mixLimits::lowsOfAll);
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

        // Whether a track's lows, while they sound, are heard in a bar at all, and whether they are as loud there as the
        // loudest or not much quieter (mixLimits::faintestLows, crowdedLowsUnder).
        bool soundsInLows (int track, int bar) const
        {
            return lowLevels[(std::size_t) track][(std::size_t) bar] >= toPower (mixLimits::faintestLows);
        }

        bool isLoudInLows (int track, int bar) const
        {
            return lowLevels[(std::size_t) track][(std::size_t) bar]
                   >= loudestLowLevels[(std::size_t) bar] * toPower (-mixLimits::crowdedLowsUnder);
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

        // The fewest bars running that count: so many, or all of a song shorter than that.
        int getFewestRunning (int ofLongerSong = mixLimits::barsRunning) const { return std::min (ofLongerSong, getNumBars()); }

    private:
        using BarSums = std::array<Sum, (std::size_t) numBands>;

        std::vector<std::vector<BarSums>> bars;
        std::vector<BarSums> masterBars;
        std::vector<std::vector<double>> lowLevels; // of each track, in each bar
        std::vector<double> loudestLowLevels;       // in each bar
        double loudestLows = 0.0;                   // of any bar, every track's together

        std::vector<BarSums> addUp (const MixMeasure& measure) const
        {
            std::vector<BarSums> sums ((std::size_t) getNumBars());

            for (int bar = 0; bar < getNumBars(); ++bar)
            {
                const auto first = getFirstWindow (bar);
                const auto last = getFirstWindow (bar + 1);

                for (int window = first; window < last; ++window)
                    for (std::size_t band = 0; band < (std::size_t) numBands; ++band)
                        sums[(std::size_t) bar][band].add (measure.windows[(std::size_t) window].bands[band], 1.0 / (last - first));
            }

            return sums;
        }

        // How loud a track's lows are in each bar while they sound: the mean of its windows, each weighed by its own power, so
        // that the rests between a kick's hits don't make them quieter than the bass that is held on through both.
        std::vector<double> findLowLevels (const MixMeasure& measure) const
        {
            std::vector<double> levels;

            for (int bar = 0; bar < getNumBars(); ++bar)
            {
                auto all = 0.0, weighed = 0.0;

                for (int window = getFirstWindow (bar); window < getFirstWindow (bar + 1); ++window)
                {
                    auto power = 0.0;

                    for (std::size_t band = 0; band < (std::size_t) numLowBands; ++band)
                        power += measure.windows[(std::size_t) window].bands[band].getPower();

                    all += power;
                    weighed += power * power;
                }

                levels.push_back (weighed / std::max (none, all));
            }

            return levels;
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
                if (const auto peak = track.measure.windows[(std::size_t) worstWindow].peak; peak > loudest)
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
                const auto valueA = (double) first.measure.lows[i];
                const auto valueB = (double) second.measure.lows[i];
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

    // How much of a track's lows over some bars another covers, from 0 to 1: what sounds while that one is as loud in the same
    // band or louder (mixLimits::crowdedAlike). A held bass covers a kick's hits; one that plays between them covers next to
    // nothing of them, though over the bar it is as loud as they are.
    double getCovered (const Mix& mix, int track, int by, const BarRun& bars)
    {
        const auto under = toPower (-mixLimits::crowdedAlike);
        auto covered = 0.0, lows = 0.0;

        for (int window = mix.getFirstWindow (bars.first); window < mix.getFirstWindow (bars.last + 1); ++window)
        {
            for (std::size_t band = 0; band < (std::size_t) numLowBands; ++band)
            {
                const auto own = (double) mix.getWindow (track, window)[band].getPower();
                lows += own;

                if (mix.getWindow (by, window)[band].getPower() >= own * under)
                    covered += own;
            }
        }

        return covered / std::max (none, lows);
    }

    // Whether a track plays little but lows while they sound (mixLimits::mostlyLows), as it leaves its fader: each window's share
    // of them weighed by how loud they are, so that the hi-hats between its hits don't make a kick less of one.
    bool isMostlyLows (const Mix& mix, int track, const BarRun& bars)
    {
        auto weighed = 0.0, lows = 0.0;

        for (int window = mix.getFirstWindow (bars.first); window < mix.getFirstWindow (bars.last + 1); ++window)
        {
            auto low = 0.0, whole = 0.0;

            for (std::size_t band = 0; band < (std::size_t) numBands; ++band)
            {
                const auto power = (double) mix.getTrack (track).own.windows[(std::size_t) window].bands[band].getPower();
                whole += power;

                if (band < (std::size_t) numLowBands)
                    low += power;
            }

            weighed += low * low / std::max (none, whole);
            lows += low;
        }

        return weighed >= lows * mixLimits::mostlyLows;
    }

    // Whether two tracks crowd each other's lows over some bars, taken together: one covers the other's, and both are among
    // the loudest there (mixLimits::crowdedLowsUnder), or the one that is covered has little else to be heard by.
    bool doCrowdLows (const Mix& mix, int a, int b, const BarRun& bars)
    {
        auto areLoud = true;

        for (int bar = bars.first; bar <= bars.last; ++bar)
            areLoud = areLoud && mix.isLoudInLows (a, bar) && mix.isLoudInLows (b, bar);

        const auto isCovered = [&mix, &bars, areLoud] (int track, int by)
        { return getCovered (mix, track, by, bars) >= mixLimits::crowdedTogether && (areLoud || isMostlyLows (mix, track, bars)); };

        return isCovered (a, b) || isCovered (b, a);
    }

    // Of two tracks over a bar in a band, how much of what the one holds sounds while the two are as loud as each other
    // (mixLimits::crowdedAlike), from 0 to 1, for the one that has the more of it.
    double getTogether (const Mix& mix, int a, int b, int bar, int band)
    {
        const auto under = toPower (-mixLimits::crowdedAlike);
        auto togetherA = 0.0, togetherB = 0.0, allA = 0.0, allB = 0.0;

        for (int window = mix.getFirstWindow (bar); window < mix.getFirstWindow (bar + 1); ++window)
        {
            const auto ofA = (double) mix.getWindow (a, window)[(std::size_t) band].getPower();
            const auto ofB = (double) mix.getWindow (b, window)[(std::size_t) band].getPower();
            allA += ofA;
            allB += ofB;

            if (std::min (ofA, ofB) >= std::max (ofA, ofB) * under)
            {
                togetherA += ofA;
                togetherB += ofB;
            }
        }

        return std::max (togetherA / std::max (none, allA), togetherB / std::max (none, allB));
    }

    // How much of two sounds is in the same place, from 0 to 1 (alike). From left to right: nothing of one hard left and one
    // hard right. And so and from the middle to the sides: half of one in the middle and one whose sides have nothing in common.
    double getShared (double shareOfA, double shareOfB)
    {
        return std::min (shareOfA, shareOfB) + std::min (1.0 - shareOfA, 1.0 - shareOfB);
    }

    double getSharedSides (const Sum& a, const Sum& b)
    {
        const auto getLeft = [] (const Sum& sum) { return sum.left / std::max (none, sum.left + sum.right); };
        return getShared (getLeft (a), getLeft (b));
    }

    double getSharedPlace (const Sum& a, const Sum& b)
    {
        const auto getMiddle = [] (const Sum& sum) { return sum.getMono() / std::max (none, sum.getMono() + sum.getSide()); };
        return std::min (getSharedSides (a, b), getShared (getMiddle (a), getMiddle (b)));
    }

    // The pairs of these tracks that crowd each other, but for those of which one plays through the other.
    template <typename Crowd>
    std::set<Pair> findPairs (const Mix& mix, const std::vector<int>& tracks, const Crowd& doCrowd)
    {
        std::set<Pair> pairs;

        for (std::size_t i = 0; i < tracks.size(); ++i)
            for (std::size_t j = i + 1; j < tracks.size(); ++j)
                if (! mix.areLinked (tracks[i], tracks[j]) && doCrowd (tracks[i], tracks[j]))
                    pairs.insert ({ tracks[i], tracks[j] });

        return pairs;
    }

    std::set<Pair> findCrowdedLows (const Mix& mix, int bar)
    {
        if (! mix.hasLows (bar))
            return {};

        std::vector<int> sounding;

        for (int track = 0; track < mix.getNumTracks(); ++track)
            if (mix.soundsInLows (track, bar))
                sounding.push_back (track);

        return findPairs (mix, sounding,
                          [&mix, bar] (int a, int b)
                          {
                              const auto lowsOfA = mix.get (a, bar, 0, numLowBands), lowsOfB = mix.get (b, bar, 0, numLowBands);
                              return getSharedSides (lowsOfA, lowsOfB) >= mixLimits::crowdedPlace && doCrowdLows (mix, a, b, { bar, bar });
                          });
    }

    // Whether a track's lows are in each of these bars, no more than mixLimits::loudLows under those of the bar that has the
    // most of them: not in one into which only the last note of the bar before rings on.
    bool hasLowsInEach (const Mix& mix, int track, const BarRun& bars)
    {
        auto least = std::numeric_limits<double>::max(), most = 0.0;

        for (int bar = bars.first; bar <= bars.last; ++bar)
        {
            const auto lows = mix.get (track, bar, 0, numLowBands).getPower();
            least = std::min (least, lows);
            most = std::max (most, lows);
        }

        return least >= most * toPower (-mixLimits::loudLows);
    }

    // Of the bars that two tracks crowd each other's lows in, those so many running that have the lows of both and over which
    // they do as a whole too: two basses that take turns bar by bar meet in each, as what rings on past the bar line is under
    // the other's next note.
    Hits keepWhole (const Mix& mix, const Pair& pair, const Hits& hits, int running)
    {
        auto kept = mix.makeHits();

        for (int first = 0; first + running <= mix.getNumBars(); ++first)
        {
            const auto from = hits.begin() + first;
            const BarRun bars { first, first + running - 1 };

            if (std::all_of (from, from + running, [] (char hit) { return hit != 0; }) && hasLowsInEach (mix, pair.first, bars)
                && hasLowsInEach (mix, pair.second, bars) && doCrowdLows (mix, pair.first, pair.second, bars))
                std::fill_n (kept.begin() + first, running, (char) 1);
        }

        return kept;
    }

    std::set<Pair> findCrowdedMids (const Mix& mix, int bar)
    {
        const auto whole = mix.getAll (bar, 0, numBands);
        std::set<Pair> pairs;

        if (whole <= nothing)
            return pairs;

        for (int band = numLowBands; band < harshBand; ++band)
        {
            const auto all = mix.getAll (bar, band, band + 1);

            if (all < whole * toPower (-mixLimits::crowdedBand))
                continue;

            std::vector<int> large;

            for (int track = 0; track < mix.getNumTracks(); ++track)
                if (mix.get (track, bar, band, band + 1).getPower() >= all * toPower (-mixLimits::crowdedShare))
                    large.push_back (track);

            pairs.merge (findPairs (mix, large,
                                    [&mix, bar, band] (int a, int b)
                                    {
                                        return getSharedPlace (mix.get (a, bar, band, band + 1), mix.get (b, bar, band, band + 1))
                                                   >= mixLimits::crowdedPlace
                                               && getTogether (mix, a, b, bar, band) >= mixLimits::crowdedTogether;
                                    }));
        }

        return pairs;
    }

    // Two tracks are named once for the same bars: for the lows they lose, or crowd (which reach into the band above), before
    // the mids. What pairs are named for so far, and what this adds to it.
    void checkCrowding (const Mix& mix, std::map<Pair, Place>& named, bool lows, std::vector<MixProblem>& problems)
    {
        std::map<Pair, Place> places;

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
            for (const auto& pair : lows ? findCrowdedLows (mix, bar) : findCrowdedMids (mix, bar))
                if (const auto already = named.find (pair); already == named.end() || already->second.hits[(std::size_t) bar] == 0)
                    findPlace (places, pair, mix).hit (bar, 0.0f);

        const auto fewest = mix.getFewestRunning (lows ? mixLimits::barsRunning : mixLimits::barsCrowdingMids);
        std::vector<std::pair<Pair, std::vector<BarRun>>> pairs;

        for (const auto& [pair, place] : places)
            if (auto runs = toRuns (lows ? keepWhole (mix, pair, place.hits, fewest) : place.hits, fewest); ! runs.empty())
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
        auto harsh = mix.makeHits();

        for (int bar = 0; bar < mix.getNumBars(); ++bar)
        {
            const auto power = mix.getMaster (bar, 0, numBands).getPower();
            const auto below = mix.getMaster (bar, numLowBands, harshBand).getPower();
            const auto there = mix.getMaster (bar, harshBand, harshBand + 1).getPower();

            if (power > nothing && power >= mean * toPower (-mixLimits::harshBarUnderMean)
                && toDecibels (there) - toDecibels (below) >= mixLimits::harsh && there > nothing)
                harsh[(std::size_t) bar] = 1;
        }

        std::map<std::vector<TrackID>, Place> places;

        for (const auto& run : toRuns (harsh, mix.getFewestRunning()))
        {
            // The track that has the most of it over these bars, as a hi-hat and a lead may have it by turns.
            std::vector<TrackID> most;
            auto mostPower = 0.0;

            for (int track = 0; track < mix.getNumTracks(); ++track)
            {
                auto ofTrack = 0.0;

                for (int bar = run.first; bar <= run.last; ++bar)
                    ofTrack += mix.get (track, bar, harshBand, harshBand + 1).getPower();

                if (ofTrack > mostPower)
                {
                    mostPower = ofTrack;
                    most = { mix.getTrack (track).id };
                }
            }

            for (int bar = run.first; bar <= run.last; ++bar)
                findPlace (places, most, mix).hit (bar, 0.0f);
        }

        for (const auto& [tracks, place] : places)
            problems.push_back ({ MixProblemKind::harsh, tracks, toRuns (place.hits) });
    }

    void checkBassWidth (const Mix& mix, std::vector<MixProblem>& problems)
    {
        std::map<std::vector<TrackID>, Place> places;
        const auto isWide = [] (const Sum& sum) { return getMonoLoss (sum) >= mixLimits::monoLossOfLows; };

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

            // What makes no track wide by itself, but the mix: two basses panned apart that cancel, or an effect on the master.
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
                    const auto power = (double) mix.getWindow (other, window)[band].getPower();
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
            return loudness > MixMeasure::silent ? toPower (loudness) : 0.0;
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
                    peak = std::max (peak, checked.measure.windows[(std::size_t) window].peak);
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
