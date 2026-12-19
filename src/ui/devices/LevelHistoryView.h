// SPDX-License-Identifier: AGPL-3.0-or-later
// The last two bars of a dynamics device's sound, at the tempo where the song's playhead is, scrolling from right to
// left (docs/design.md, section 9), as FabFilter's compressor and limiter scroll theirs; with what the device listens
// to on the same time line as what it does to the sound, as Kickstart and ShaperBox draw the kick under what it ducks,
// so that each hit shows the dip it causes and whether the sound comes back before the next one (the owner,
// 2026-11-10): how loud the sound comes in (pale) and goes out (in the device's colour, over it), so that where it is
// turned down what goes out dips under what came in; and how far it is turned down (red, hanging from the top, its
// deepest dips numbered), or, while the device listens to another track through its sidechain, its key, that track as a
// line in its colour, named; and faint lines at the time signature's beats, stronger ones at the bars, where the song
// was as it played, which scroll with the sound, so that a kick on the beat lands on a line. It always shows two bars:
// it has no speed to set. A line across at a level the device sets (a limiter's ceiling, a ducking compressor's
// threshold) moves with a drag up or down near it, as one undo step, and keeps every graph's grammar there (graph::HandleDrag:
// Shift fine, a double-click for its default, a right-click for its menu): there the pointer becomes an up-and-down arrow,
// the line lights up, and the hint bar says what a drag does. Its editor pushes the readings since the last tick at each
// tick: the compressor's and the limiter's, a reading every half millisecond (devices/core/LevelTrail.h), through TrailReader.
#pragma once

#include "DeviceGraph.h"
#include "devices/core/LevelTrail.h"
#include "model/arrangement/TrackColours.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/ParameterHandle.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <deque>
#include <functional>
#include <span>
#include <vector>

namespace phazite::ui
{
class LevelHistoryView : public juce::Component,
                         public juce::TooltipClient
{
public:
    // Levels from lowestLevel to 0 dB; reductions down to reductionRange dB, from the top.
    LevelHistoryView (const juce::String& title, float lowestLevel, float reductionRange);

    using SongTime = DeviceHandle::SongTime;
    static constexpr double barsShown = 2.0;

    // A reading, in decibels: the loudest in, the loudest out, how far it was turned down at its deepest (0 or more), and,
    // while it listens to another track (setKey()), that track's loudest, as its detector hears it.
    struct Levels
    {
        float input = -200.0f, output = -200.0f, reduction = 0.0f, key = -200.0f;
    };

    // A tick's readings, oldest first, taken at a moment (milliseconds, by juce::Time::getMillisecondCounterHiRes()) with where
    // the song was then (DeviceHandle::getSongTime()), each over an even share of the time since the tick before (a device's
    // trail, devices/core/LevelTrail.h, gives a reading every half millisecond), which it is drawn across: a tick that came
    // late draws as wide as it lasted, and a short peak between two ticks shows. It keeps a reading for each half pixel column
    // at most, the loudest and deepest of those that fall in it, and draws a line through them, each in the middle of its
    // time, so that readings fewer than its columns draw as lines between them, not as steps.
    void push (double milliseconds, const SongTime&, std::span<const Levels>);

    // Afresh: no readings and no lines, until the next push (an editor shown again: DisplayTicker::Display::shownAgain()), so
    // that nothing is drawn across the time nobody looked.
    void clear();

    // Its readings, oldest first, where each is drawn across (from the reading before it to its own moment; the first, at
    // its moment alone, in its own coordinates), and how far each turned the sound down (below 0, up).
    int getNumReadings() const noexcept;
    juce::Range<float> getReadingSpan (int index) const;
    float getReduction (int index) const;

    // How long it shows across its width: two bars at the tempo where the playhead was at the newest reading.
    double getSpanMilliseconds() const noexcept { return span; }

    // Where it draws a moment, in its own coordinates: the newest reading's at its right edge.
    float getXForTime (double milliseconds) const;

    // The beat and bar lines it shows now, oldest first, each at the moment the song passed it.
    struct Line
    {
        double milliseconds = 0.0;
        bool bar = false;
    };

    std::vector<Line> getLines() const;

    // The line across: its parameter (the caller's handle, which must outlive this or be taken away first), named
    // ("Ceiling") and which it is, for the sentences that name it; or none.
    enum class LineKind
    {
        threshold,
        ceiling
    };

    void setLine (ParameterHandle*, const juce::String& name, LineKind = LineKind::threshold);
    bool hasLine() const noexcept { return line != nullptr; }
    bool isLineLit() const; // under the pointer, or dragged

    // How far it turns down shows from the top: down to this many decibels over this share of its height (at first its
    // reduction range over half of it). Over all of it, as far as its lowest level, it reads on the levels' scale.
    void setReductionScale (float decibels, float shareOfHeight);

    // Or, for a device that turns the sound up as well as down (the compressor's Transient), its gain as a line through the
    // middle of its height, up as far as it turned the sound up and down as far as it turned it down, to this many decibels
    // at its top and bottom: the readings' reductions then below 0 where it turned up. None (0) draws reductions from the top.
    void setGainAroundMiddle (float decibels);
    bool showsGainAroundMiddle() const noexcept { return gainRange > 0.0f; }

    // The track the device listens to through its sidechain (its key), named and in its colour; an empty name for none. With
    // one, it shows the sound it ducks, what came in, pale, and what went out over it in the device's colour, each duck a dip
    // under what came in, and the key as a line in its colour beside the threshold's, as Kickstart and ShaperBox draw the
    // kick over what it ducks (the owner, 2026-11-11: the key with how far it turned down, red from the top, "just shows
    // the duck envelope mirrored"). Without one, how far it turned down hangs from the top in red, as Pro-C's does.
    void setKey (const juce::String& name, TrackColourKey);
    juce::String getKeyName() const { return keyName; }
    bool showsReduction() const noexcept { return keyName.isEmpty(); }

    // The newest reading's reduction, and what came in then, as shown.
    float getNewestReduction() const;
    float getNewestInput() const;

    float getYForLevel (float decibels) const; // in its own coordinates

    // The numbers it draws over its traces, each on the graph's ground so that it reads over them, in its own coordinates: the
    // line's name and level at its right end, above the line, or under it where above would leave the graph (a ceiling near
    // 0 dB); then, while how far it turned down shows from the top, its deepest dips' decibels, each under its tip where it
    // clears the loudest of what went out there, or else at the graph's top, over how far it turned down. Each lies inside
    // the graph; a dip's number that would meet one placed before it goes just under that one where it clears what went
    // out there, and otherwise gives way.
    std::vector<graph::PlacedText> getLabels() const;

    // Near the line, what a drag does; nothing elsewhere.
    juce::String getTooltip() override;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    struct Reading
    {
        double milliseconds = 0.0; // where its time ends
        float input = 0.0f, output = 0.0f, reduction = 0.0f, key = -200.0f;
    };

    const float lowest;
    float reductionRange, reductionShare = 0.5f;
    float gainRange = 0.0f;       // setGainAroundMiddle()'s
    std::deque<Reading> readings; // oldest first: those in view, and the one before them that their traces start from
    std::deque<Line> lines;
    SongTime lastSong;
    double span = 4000.0;
    int pushes = 0;
    DrawnNumbers drawn;
    ParameterHandle* line = nullptr;
    graph::HandleDrag drag { *this }; // what moves the line
    juce::String lineName, keyName;
    LineKind lineKind = LineKind::threshold;
    TrackColourKey keyColour {};
    float placedLevel = 0.0f; // the line's value its handle was placed at

    void describe(); // for screen readers: what it shows, and how its line moves
    graph::LevelAxis getLevels() const;
    float getReductionY (float reduction) const;                // the reduction's tip, hanging from the top
    float getHighestOutputY (juce::Range<float> columns) const; // what went out at its loudest between two columns
    void addLines (double fromMilliseconds, double toMilliseconds, const SongTime&);
    bool isFlat() const; // nothing in view but silence, without lines: a picture that doesn't move
    juce::Path makeTrace (float Reading::* value, const std::function<float (float)>& yFor) const; // through its readings
};

//==============================================================================
// A dynamics device's trail (devices/core/LevelTrail.h) brought into its history at each refresh, the same for every device
// that keeps one (the Compressor, the Limiter): the trail listened to from the first refresh on, and the readings it took
// since the last pushed, each as the device's editor reads it. A refresh between two of the device's blocks brings none (a
// block can be longer than a refresh), and draws nothing; only after several in a row (the device asleep), or where the
// history has nothing yet (shown again), is it silence.
class TrailReader
{
public:
    TrailReader()
        : pulled ((size_t) devices::LevelTrail::capacity),
          levels ((size_t) devices::LevelTrail::capacity)
    {
    }

    // The trail's readings since the last refresh (none for a device that isn't there), each as toLevels makes it of a
    // devices::LevelReading, into the history at a moment, where the song was then; silent, silence as the device's editor shows it.
    template <typename ToLevels>
    void push (devices::LevelTrail* trail, LevelHistoryView& history, double milliseconds, const LevelHistoryView::SongTime& song,
               const LevelHistoryView::Levels& silent, ToLevels&& toLevels)
    {
        auto numPulled = 0;

        if (trail != nullptr)
        {
            trail->setListening (true);
            numPulled = trail->pull (pulled.data(), (int) pulled.size());
        }

        for (int i = 0; i < numPulled; ++i)
            levels[(size_t) i] = toLevels (pulled[(size_t) i]);

        emptyRefreshes = numPulled == 0 ? emptyRefreshes + 1 : 0;

        if (emptyRefreshes > refreshesToSilence || (numPulled == 0 && history.getNumReadings() == 0))
            levels[(size_t) numPulled++] = silent; // the trail holds one reading fewer than its capacity: there is room

        history.push (milliseconds, song, std::span (levels).first ((size_t) numPulled));
    }

private:
    std::vector<devices::LevelReading> pulled;
    std::vector<LevelHistoryView::Levels> levels;
    int emptyRefreshes = 0;                      // refreshes in a row that brought no reading
    static constexpr int refreshesToSilence = 4; // after which the device is taken to sleep
};
} // namespace phazite::ui
