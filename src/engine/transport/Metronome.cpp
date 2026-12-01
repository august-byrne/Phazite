// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Metronome.h"
#include "Click.h"

#include <algorithm>
#include <cmath>

namespace phazite::engine
{
void Metronome::prepare (double sampleRate)
{
    click = makeClick (sampleRate, false);
    accentClick = makeClick (sampleRate, true);
    clicking = nullptr;
    numClickStarts = 0;
}

void Metronome::continueClick (float* const* outputs, int numOutputs, int from, int to) noexcept
{
    // The click playing on, as far as a sample of the part.
    if (clicking == nullptr)
        return;

    const auto length = std::min (to - from, clicking->getNumSamples() - clickPosition);
    const auto* samples = clicking->getReadPointer (0, clickPosition);

    for (int channel = 0; channel < numOutputs; ++channel)
        if (outputs[channel] != nullptr)
            juce::FloatVectorOperations::add (outputs[channel] + from, samples, length);

    clickPosition += length;

    if (clickPosition >= clicking->getNumSamples())
        clicking = nullptr;
}

void Metronome::addClickStart (std::int64_t partClock, int start, int latency, bool accent) noexcept
{
    // As late as the song's sound comes out of the master. A click past the 64 waiting (a delay of seconds at a fast tempo)
    // is dropped.
    if (numClickStarts < (int) clickStarts.size())
        clickStarts[(size_t) ((firstClickStart + numClickStarts++) % (int) clickStarts.size())] = { partClock + start + latency, accent };
}

void Metronome::play (float* const* outputs, int numOutputs, std::int64_t partClock, int numSamples) noexcept
{
    // Each click that starts in the part, the one sounding playing on until then (a click that should have started before
    // starts at once).
    auto done = 0;

    for (; numClickStarts > 0; --numClickStarts)
    {
        const auto& next = clickStarts[(size_t) firstClickStart];

        if (next.clock >= partClock + numSamples)
            break;

        const auto start = (int) std::max<std::int64_t> (done, next.clock - partClock);
        continueClick (outputs, numOutputs, done, start);
        done = start;
        clicking = next.accent ? &accentClick : &click;
        clickPosition = 0;
        firstClickStart = (firstClickStart + 1) % (int) clickStarts.size();
    }

    continueClick (outputs, numOutputs, done, numSamples);
}

void Metronome::findCountInClicks (const CountIn& countIn, int numSamples, std::int64_t partClock, int latency) noexcept
{
    // The time signature's beats in the bar before where the song starts, as long as a bar there at the tempo there, each
    // counted from the bar the playhead is in: each starts a click, a bar's first the accented one.
    const auto from = (double) (countIn.length - countIn.left);

    // From the first beat after the sample before this stretch, as the song's clicks are (findClicks()).
    const auto earliest = countIn.firstBeat + std::max (0.0, from - 1.0) / countIn.samplesPerBeat;

    for (auto count = std::ceil ((earliest - countIn.barStart) / countIn.beatLength - 1.0e-9);; count += 1.0)
    {
        const auto beat = countIn.barStart + count * countIn.beatLength;
        const auto at = std::ceil ((beat - countIn.firstBeat) * countIn.samplesPerBeat - 1.0e-6) - from;

        if (at >= numSamples || beat >= countIn.firstBeat + countIn.barLength - 1.0e-9)
            break;

        if (at < 0.0)
            continue; // the stretch before played it

        const auto inBar = (beat - countIn.barStart) / countIn.barLength;
        addClickStart (partClock, (int) at, latency, std::abs (inBar - std::round (inBar)) < 1.0e-6);
    }
}

void Metronome::findClicks (const TempoMap& tempo, std::int64_t songSample, int offset, int numSamples, std::int64_t partClock,
                            int latency) noexcept
{
    // Each of the time signature's beats starts a click at the first sample at or after it, a bar's first the accented one.
    // A beat that falls between the sample before this stretch and its first is first heard on its first, so the beats are
    // looked for from that sample on: from this stretch's own, such a beat is past already, and the stretch before, which
    // ends there, leaves its click to this one.
    const auto from = (double) songSample;
    const auto to = from + numSamples;

    for (auto beat = tempo.getBeatAtOrAfter (tempo.toBeats (std::max (0.0, from - 1.0)));; beat = tempo.getNextBeat (beat))
    {
        const auto at = std::ceil (tempo.toSamples (beat) - 1.0e-6);

        if (at >= to)
            break;

        if (at < from)
            continue; // the stretch before played it

        addClickStart (partClock, offset + (int) (at - from), latency, std::abs (tempo.getBarStart (beat) - beat) < 1.0e-6);
    }
}
} // namespace phazite::engine
