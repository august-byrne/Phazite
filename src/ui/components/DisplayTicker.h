// SPDX-License-Identifier: AGPL-3.0-or-later
// One timer for every display that changes while it shows (level meters, device editors' meters, curves, scopes and knobs'
// values, and every view's look at values that tell it nothing as they change: the mixer's strips, the inspector, the bars),
// rather than one each (docs/archive/performance-audit.md, U5 and section 8): it ticks 30 times a second, and each display at
// the rate it asks for, and only the displays that show, so that one behind another tab, of a device not shown or in a closed
// window costs nothing; and what they repaint is painted together, in one pass of the window.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>
#include <vector>

namespace phazite::ui
{
class DisplayTicker : private juce::Timer
{
public:
    static constexpr int ticksPerSecond = 30;

    // How many of the ticker's ticks apart a display that asks for so many ticks a second is ticked: the whole number whose
    // rate is nearest (15 a second: every second tick; 8: every fourth, 7.5 a second; 4: every eighth, 3.75 a second; once a
    // minute: every 1,800th). A rate is above 0 and at most ticksPerSecond: one higher is served at every tick, and one of 0
    // or less is a mistake (an assertion), whose display the timer never ticks.
    static int getTicksApart (double timesPerSecond);

    // A display that the ticker brings up to date: a component, ticked while it shows.
    class Display
    {
    public:
        // Ticked at every tick of the ticker, or at a rate of its own: at every getTicksApart (timesPerSecond)th tick, those of
        // every display at the same rate together.
        explicit Display (juce::Component& shown, double timesPerSecond = ticksPerSecond);
        virtual ~Display();

        // Brings what it shows up to date, repainting what changed; called while its component shows.
        virtual void tick() = 0;

        // Its component shows at its tick after it didn't at its tick before (as it first shows, and again after another tab or
        // page, another device or a closed window hid it): called before that tick, so that it starts afresh from what plays
        // now, not from what played while nobody looked. Its taps and meters, which went on taking the sound meanwhile, are
        // drained (devices::DeviceScope::drain(), MeterValue::take()), its histories emptied and its spectra at rest.
        virtual void shownAgain() {}

    protected:
        // Ticked at another rate from the ticker's next tick on (the hint bar, quicker while a drag's readout shows).
        void setTimesPerSecond (double);

    private:
        juce::Component& shownBy;
        juce::SharedResourcePointer<DisplayTicker> ticker;
        int ticksApart = 1;  // ticked at the ticker's ticks this divides
        bool showed = false; // at its last tick

        friend class DisplayTicker;
        JUCE_DECLARE_NON_COPYABLE (Display)
    };

    ~DisplayTicker() override;

    // Every display that shows looks again now, whatever its rate. For tests, which mean that by it; the timer's own ticks
    // don't move on.
    void tickNow();

    // One tick of the timer, done now: the displays whose turn it is (each at its rate) that show. The timer does it
    // ticksPerSecond times a second; tests that count what the timer does at its rates call it.
    void tickOnce();

private:
    // The displays, in the order they came. A tick walks them by index: one added meanwhile goes at the end and waits for the
    // next tick, and one removed meanwhile leaves a gap (nullptr), which goes once no walk is under way.
    std::vector<Display*> displays;
    int registered = 0;     // the displays, gaps apart
    int walks = 0;          // the walks under way (a tick within a tick)
    bool hasGaps = false;   // a display removed during a walk
    juce::uint64 ticks = 0; // the timer's ticks so far, which tell whose turn it is

    void add (Display&);
    void remove (Display&);
    void walk (bool everyDisplay);
    void timerCallback() override { tickOnce(); }
};

// A display that calls a function at its ticks: for a look a component takes at a rate of its own, beside what it is (a
// panel's look at what tells it nothing, a few times a second, and another once a second).
class TickedLook final : public DisplayTicker::Display
{
public:
    TickedLook (juce::Component& shown, double timesPerSecond, std::function<void()> lookAt)
        : Display (shown, timesPerSecond),
          look (std::move (lookAt))
    {
    }

private:
    std::function<void()> look;

    void tick() override { look(); }
};

// The numbers a display draws from, so that its tick() repaints it only when they change (docs/archive/performance-audit.md,
// section 8): the tick gathers them (its parameters' values, where an LFO is, levels, a history's readings) and repaints if
// they differ from the last tick's. In silence, with nothing turned, a display then repaints nothing.
class DrawnNumbers
{
public:
    // Keeps these numbers in place of the last tick's; true if they differ.
    bool changed (std::vector<float> numbers);

private:
    std::vector<float> last;
};
} // namespace phazite::ui
