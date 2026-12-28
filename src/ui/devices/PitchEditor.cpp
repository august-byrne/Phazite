// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PitchEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "devices/pitch/Pitch.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/DisplayTicker.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <memory>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Pitch;

    constexpr double lowestNote = 12.0, highestNote = 108.0; // C0 to C8
    constexpr int middleC = 60;
    constexpr double alone = 3.0, among = 0.7; // semitones from a reading to the next within which a note goes on: alone, or among others
    constexpr int numStrengths = 4;            // how many ways a note is drawn, from the quietest to the loudest
    constexpr float quietest = -40.0f;         // decibels under the loudest: where a note's strength begins
    constexpr int ticksToSilence = 4;          // refreshes in a row without a block played after which the device is taken to rest

    double toNote (float hertz)
    {
        return 69.0 + 12.0 * std::log2 ((double) hertz / 440.0);
    }

    juce::String getNoteName (double note)
    {
        return juce::MidiMessage::getMidiNoteName (juce::roundToInt (note), true, true, 4); // as the piano roll names its keys
    }
} // namespace

class PitchEditor::Notes : public juce::Component,
                           public juce::TooltipClient,
                           private DisplayTicker::Display
{
public:
    explicit Notes (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          pitch (getParameterOf (device, Pitch::pitch))
    {
        setTitle (words::pitchEditor::titles::notes);
        setDescription (words::pitchEditor::descriptions::notesOfTheLast);
        setOpaque (true);
        drag.onCancelled = [this] { repaint(); };

        // One handle, all of it: the Pitch.
        drag.makeHandles = [this]
        {
            return std::vector<graph::Handle> { { .parameters = { &pitch },
                                                  .shape = graph::Handle::Shape::area,
                                                  .fieldAtPointer = true,
                                                  .cursor = juce::MouseCursor::UpDownResizeCursor } };
        };
    }

    float getYForNote (double note) const
    {
        const auto area = getArea();
        return area.getBottom() - (float) ((note - lowestNote) / (highestNote - lowestNote)) * area.getHeight();
    }

    int getNumReadingsWithNotes() const
    {
        return (int) std::count_if (readings.begin(), readings.end(), [] (const Reading& each) { return each.numNotes > 0; });
    }

    std::vector<double> getNewestNotes (bool movedToo) const
    {
        std::vector<double> newest;

        if (! readings.empty())
            for (int i = 0; i < readings.back().numNotes; ++i)
                newest.push_back (readings.back().notes[(size_t) i].number + (movedToo ? readings.back().moved : 0.0));

        return newest;
    }

    // The note that sounds alone, as it comes in and as it goes out; nothing of several, whose partials are no notes of a tune.
    juce::String getReadout() const
    {
        const auto in = getNewestNotes (false), out = getNewestNotes (true);

        if (in.size() != 1)
            return {};

        const auto from = getNoteName (in[0]), to = getNoteName (out[0]);
        return from == to ? from : juce::String (words::pitchEditor::readouts::moved (from, to));
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        g.fillAll (p.background);
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());
        const auto area = getArea();

        for (auto note = (int) lowestNote; note <= (int) highestNote; note += 12)
        {
            g.setColour (p.text.withAlpha (note == middleC ? GraphTint::zeroLine : GraphTint::grid));
            g.drawHorizontalLine (juce::roundToInt (getYForNote (note)), area.getX(), area.getRight());
        }

        graph::paintLabels (g, p, labels);

        {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (area.toNearestInt());
            paintNotes (g, p.text.withAlpha (GraphTint::marker), false);
            paintNotes (g, getDeviceTint (*this), true);
        }

        graph::paintReadouts (g, p, getLocalBounds().toFloat(), drag.getReadout(), getReadout());
    }

    // The Pitch moves as far as the notes would for the pointer to stay on them, by whole semitones, from where it was set by
    // hand, as one undo step; a press changes nothing (graph::HandleDrag).
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
            drag.take (*handle);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto semitone = getArea().getHeight() / (float) (highestNote - lowestNote);
        drag.moveAlong (
            0, drag.getMoved (e).y, [semitone] (float value) { return -value * semitone; },
            [semitone] (float y) { return std::round (-y / semitone); });
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }
    void resized() override { placeLabels(); }
    void lookAndFeelChanged() override { placeLabels(); }

private:
    struct Note
    {
        double number = 0.0; // a MIDI note's, with any part of a semitone
        int strength = 0;    // of numStrengths
        int next = -1;       // the note of the reading after this one's that it goes on as; -1 for none
        bool goesOn = false; // from one of the reading before
    };

    // What the device heard at a refresh, over the time since the one before, and how far it moved it, in semitones.
    struct Reading
    {
        double milliseconds = 0.0; // where its time ends
        double moved = 0.0;
        int numNotes = 0;
        std::array<Note, (size_t) devices::Shifter::mostTones> notes {};
    };

    DeviceHandle device;
    ParameterHandle pitch;
    graph::HandleDrag drag { *this }; // after the handle it moves
    std::deque<Reading> readings;     // oldest first: those in view, and the one before them that their lines come from
    std::vector<graph::PlacedText> labels;
    std::uint32_t blocksSeen = 0;
    int ticksWithoutBlocks = 0, pushes = 0;
    DrawnNumbers drawn;

    juce::Rectangle<float> getArea() const { return getLocalBounds().toFloat().reduced (1.0f); }

    // Each C's name, just over its line at the left, under the row of the readouts.
    void placeLabels()
    {
        const juce::Font font { juce::FontOptions (TextSize::small) };
        const auto area =
            getArea().withTop (graph::getReadoutRow (getLocalBounds().toFloat()).getBottom()).reduced ((float) Space::xs, 0.0f);
        labels.clear();

        // Every second one first, so that where they don't all fit, those left are as far apart as each other.
        for (const auto first : { middleC - 48, middleC - 36 })
            for (auto note = first; note < (int) highestNote; note += 24)
                graph::placeLabel (labels, font, getNoteName (note), { area.getX(), getYForNote (note) - font.getHeight() }, area,
                                   graph::MoveBack::acrossOnly);
    }

    // Shown again: the notes of what plays now, not of what played while nobody looked.
    void shownAgain() override { readings.clear(); }

    void tick() override
    {
        Reading now { .milliseconds = juce::Time::getMillisecondCounterHiRes() };

        if (auto* played = findProcessor<Pitch> (device))
        {
            const auto blocks = played->getNumBlocksPlayed();
            ticksWithoutBlocks = blocks == blocksSeen ? ticksWithoutBlocks + 1 : 0;
            blocksSeen = blocks;
            now.moved = 0.5 * ((double) played->getShift (0) + (double) played->getShift (1));

            if (ticksWithoutBlocks < ticksToSilence)
                takeNotes (now, *played);
        }

        push (now);
        const auto isEmpty = std::all_of (readings.begin(), readings.end(), [] (const Reading& each) { return each.numNotes == 0; });

        // A history of silence doesn't move.
        if (drawn.changed ({ isEmpty ? -1.0f : (float) (pushes % 1000000) }))
            repaint();
    }

    static void takeNotes (Reading& reading, const Pitch& played)
    {
        for (int i = 0; i < devices::Shifter::mostTones; ++i)
        {
            const auto tone = played.getTone (i);

            if (! (tone.hertz > 0.0f))
                continue;

            const auto level = juce::Decibels::gainToDecibels (tone.level, quietest);
            const auto strength = juce::jlimit (0, numStrengths - 1, (int) ((1.0f - level / quietest) * (float) numStrengths));
            reading.notes[(size_t) reading.numNotes++] = { .number = toNote (tone.hertz), .strength = strength };
        }
    }

    // After the readings there are, each of its notes going on from the nearest of the last's that no other goes on from.
    void push (Reading reading)
    {
        if (! readings.empty())
        {
            auto& last = readings.back();
            const auto near = last.numNotes == 1 && reading.numNotes == 1 ? alone : among;

            for (int i = 0; i < reading.numNotes; ++i)
            {
                auto& note = reading.notes[(size_t) i];
                auto nearest = near;
                auto from = -1;

                for (int j = 0; j < last.numNotes; ++j)
                    if (const auto away = std::abs (last.notes[(size_t) j].number - note.number);
                        last.notes[(size_t) j].next < 0 && away < nearest)
                    {
                        nearest = away;
                        from = j;
                    }

                if (from >= 0)
                {
                    last.notes[(size_t) from].next = i;
                    note.goesOn = true;
                }
            }
        }

        readings.push_back (reading);
        ++pushes;

        while (readings.size() > 1 && readings[1].milliseconds <= reading.milliseconds - 1000.0 * secondsShown)
            readings.pop_front();
    }

    float getXFor (double milliseconds) const
    {
        const auto area = getArea();
        return area.getRight() - (float) ((readings.back().milliseconds - milliseconds) / (1000.0 * secondsShown)) * area.getWidth();
    }

    // Each note as a line through its readings, as they came in or as they go out.
    void paintNotes (juce::Graphics& g, juce::Colour colour, bool movedToo) const
    {
        std::array<juce::Path, (size_t) numStrengths> lines;
        const auto place = [&] (size_t reading, int note)
        {
            const auto& each = readings[reading];
            return juce::Point<float> { getXFor (each.milliseconds),
                                        getYForNote (each.notes[(size_t) note].number + (movedToo ? each.moved : 0.0)) };
        };

        for (size_t first = 0; first < readings.size(); ++first)
            for (int i = 0; i < readings[first].numNotes; ++i)
            {
                if (readings[first].notes[(size_t) i].goesOn && first > 0)
                    continue; // drawn with the note it goes on from

                // From where the time of its first reading begins.
                auto strength = readings[first].notes[(size_t) i].strength;
                auto at = place (first, i);
                auto* line = &lines[(size_t) strength];
                line->startNewSubPath (first > 0 ? at.withX (getXFor (readings[first - 1].milliseconds)) : at);
                line->lineTo (at);

                for (auto reading = first, note = (size_t) i; readings[reading].notes[note].next >= 0;)
                {
                    note = (size_t) readings[reading].notes[note].next;
                    ++reading;

                    if (const auto now = readings[reading].notes[note].strength; now != strength)
                    {
                        strength = now;
                        line = &lines[(size_t) strength];
                        line->startNewSubPath (at);
                    }

                    at = place (reading, (int) note);
                    line->lineTo (at);
                }
            }

        for (size_t i = 0; i < lines.size(); ++i)
        {
            g.setColour (colour.withMultipliedAlpha ((float) (i + 1) / (float) numStrengths));
            g.strokePath (lines[i], juce::PathStrokeType (GraphTint::curveWidth, juce::PathStrokeType::curved));
        }
    }
};

//==============================================================================
PitchEditor::PitchEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    addHeaderChoice (Pitch::mode,
                     { words::pitchEditor::tooltips::voice, words::pitchEditor::tooltips::bass, words::pitchEditor::tooltips::chords });
    notes = &keep (std::make_unique<Notes> (device));

    // The picture first, taking the width, untitled; then what moves the pitch over what moves the formants, untitled, as their
    // large knobs say what they are; and what makes a double. Where each shows alone (a third of the dock), the Notes name the
    // picture, and the Tuning and the Timbre the two, under tabs (a shorter dock) on a page the Controls name.
    namespace parts = words::pitchEditor::parts;
    const auto tuning = makeHeroPart ({ Pitch::pitch }, { Pitch::fine, Pitch::glide }).withName (parts::tuning);
    const auto timbre = makeHeroPart ({ Pitch::formant }, { Pitch::keepFormants }).withName (parts::timbre);
    const auto doubled = makeControlsPart (parts::doubling, { Pitch::spread, Pitch::delay }, 1);
    const DeviceLayout::Part picture { .title = {},
                                       .name = parts::notes,
                                       .content = notes,
                                       .width = 300,
                                       .height = tuning.height + Space::s + timbre.height,
                                       .minimumHeight = GraphTint::minimumHeight,
                                       .grows = true,
                                       .minimumWidth = GraphTint::minimumWidth,
                                       .titleSwitch = nullptr,
                                       .heightsAt = nullptr,
                                       .takesWidth = true };
    setParts ({ { picture }, { tuning, timbre }, { doubled } });
    nameColumnOf (*tuning.content, parts::controls);
}

PitchEditor::~PitchEditor() = default;

juce::Component& PitchEditor::getNotes() const noexcept
{
    return *notes;
}

float PitchEditor::getYForNote (double note) const
{
    return notes->getYForNote (note);
}

int PitchEditor::getNumReadingsWithNotes() const
{
    return notes->getNumReadingsWithNotes();
}

std::vector<double> PitchEditor::getNotesIn() const
{
    return notes->getNewestNotes (false);
}

std::vector<double> PitchEditor::getNotesOut() const
{
    return notes->getNewestNotes (true);
}

juce::String PitchEditor::getReadout() const
{
    return notes->getReadout();
}
} // namespace phazite::ui
