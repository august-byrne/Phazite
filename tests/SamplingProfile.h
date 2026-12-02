// SPDX-License-Identifier: AGPL-3.0-or-later
// A sampling profiler for the benchmarks: where a thread's time goes, by function, a function the compiler inlined counted
// as itself. A thread of its own takes the sampled thread's place every so often (on Windows: the thread held still, its
// registers and the top of its stack copied, then let go, and its frames unwound from the copy, so that nothing that could
// take a lock runs while it is held), and once the run is over each place is named by the program's symbols, the inline
// frames at it included (dbghelp). The period between samples moves by up to an eighth of it either way, from a fixed
// seed, so that work that repeats at about the period (a block) isn't caught at the same places in it every time.
// Elsewhere, and under AddressSanitizer, it takes no samples, which canSample() says.
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace phazite::test
{
class SamplingProfile
{
public:
    // Whether this build takes samples (Windows on x64, without AddressSanitizer).
    static bool canSample() noexcept;

    // Made on the thread it samples, with room for so many samples, taken every so many microseconds on average (a thread
    // of its own spins between them: the system's timer is far coarser).
    SamplingProfile (int maxSamples, double microsecondsApart);
    ~SamplingProfile();

    void start();
    void stop(); // waits for its thread to end

    // The sampled thread marks the stretches it wants enough samples of (a device's process()), so that a run can go on
    // until enough of its samples fell in them: those taken while it was marked.
    void markInside (bool) noexcept;
    int getSamplesTaken() const noexcept;
    int getSamplesMarked() const noexcept;

    // A function seen inside: the samples it was the innermost frame of (its own time), and those it was any frame of
    // (its time with what it called and inlined).
    struct Step
    {
        std::string name {};
        int self = 0, inside = 0;
    };

    struct Result
    {
        int samples = 0;                  // taken
        int inside = 0;                   // whose frames reach the function asked for
        int outside = 0;                  // the rest: what called it
        std::vector<Step> steps;          // every function seen inside, the most self first
        std::vector<std::string> example; // a sample inside whose innermost frame was inlined: its frames, innermost first,
                                          // each with its file and line
    };

    // After stop(): each sample named by its frames, inline frames each a frame of its own, as dbghelp names them; inside
    // where one of them is the function named `within` ("phazite::devices::Synth::process"), and then self for its innermost
    // frame and inside for each function from there out to `within`, once each.
    Result resolve (std::string_view within) const;

private:
    struct Taker;
    const std::unique_ptr<Taker> taker;
};
} // namespace phazite::test
