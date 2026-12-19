// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FmEditor.h"
#include "DeviceTint.h"
#include "devices/core/Values.h"
#include "devices/dsp/Envelopes.h"
#include "devices/fm/FmSynth.h"
#include "model/base/Utf8.h"
#include "text/Text.h"
#include "ui/components/Controls.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::FmSynth;
    using Field = FmSynth::Field;

    // The algorithm's part: its name between its arrows, its picture over the harmonics, and Timbre under them.
    constexpr int algorithmWidth = 128, stepHeight = 20, soundHeight = 26, timbreGap = Space::xs, leastPictureHeight = 56;

    // An operator's head in the overview: its switch, its number's badge, and what it does in the algorithm where there is
    // room. And the selected operator's envelope: as tall as it would be at any width, and its least.
    constexpr int badgeWidth = 20, envelopeHeight = 90, leastEnvelopeHeight = 40;

    juce::String getParameterName (devices::DeviceParameter parameter)
    {
        const auto name = FmSynth::info.parameters[(size_t) parameter.getIndex()].name;
        return phazite::toString (name);
    }

    // What each algorithm is good for, as the eight say it under their pictures.
    constexpr text::Text algorithmUses[] = {
        words::fmEditor::algorithmUses::chain,         words::fmEditor::algorithmUses::twoBendAStack,
        words::fmEditor::algorithmUses::chainAndOne,   words::fmEditor::algorithmUses::threeBendOne,
        words::fmEditor::algorithmUses::twoPairs,      words::fmEditor::algorithmUses::stackBesideOne,
        words::fmEditor::algorithmUses::oneBendsThree, words::fmEditor::algorithmUses::fourHeard,
    };

    static_assert (std::size (algorithmUses) == (size_t) FmSynth::numAlgorithms);

    juce::String getAlgorithmName (int index)
    {
        const auto name = FmSynth::info.parameters[(size_t) FmSynth::algorithm].choices[(size_t) index];
        return phazite::toString (name);
    }

    // A carrier (heard) in the device's colour, a modulator in modulation's.
    juce::Colour getRoleColour (const juce::Component& component, bool carrier)
    {
        return carrier ? getDeviceTint (component) : getPalette (component).modulation;
    }

    // "Heard", or what an operator modulates, the highest first: "→ 3 2 1".
    juce::String getTargetsText (int algorithm, int op)
    {
        if (FmSynth::isCarrier (algorithm, op))
            return words::fmEditor::texts::heard;

        auto text = juce::String (words::fmEditor::targets::arrow);
        const auto targets = FmSynth::getTargets (algorithm, op);

        for (int target = FmSynth::numOperators - 1; target >= 0; --target)
            if ((targets >> target) & 1)
                text << " " << (target + 1);

        return text;
    }

    // What an operator modulates, in words: "operator 1", "operators 3, 2 and 1".
    juce::String describeTargets (int algorithm, int op)
    {
        juce::StringArray numbers;
        const auto targets = FmSynth::getTargets (algorithm, op);

        for (int target = FmSynth::numOperators - 1; target >= 0; --target)
            if ((targets >> target) & 1)
                numbers.add (juce::String (target + 1));

        if (numbers.size() == 1)
            return words::fmEditor::targets::one (numbers[0]);

        return words::fmEditor::targets::several (text::joinList (numbers));
    }

    // Where each operator sits in an algorithm's picture, from 0 to 1 across and up: the carriers along the bottom, the
    // highest number on the left; each modulator a row above the highest of what it modulates, over the middle of what it
    // modulates, so that a pair's modulator stands over its carrier and a stack stands straight, and the operators of a row
    // at least `apart` from each other, in their order.
    std::array<juce::Point<float>, FmSynth::numOperators> placeOperators (const FmSynth::Algorithm& algorithm, float apart)
    {
        constexpr int count = FmSynth::numOperators;
        std::array<int, count> rows {};

        for (int op = 0; op < count; ++op)
        {
            auto row = 0;

            for (int below = 0; below < op; ++below)
                if ((algorithm.modulatedBy[(size_t) below] >> op) & 1)
                    row = std::max (row, rows[(size_t) below] + 1);

            rows[(size_t) op] = row;
        }

        const auto highest = *std::max_element (rows.begin(), rows.end());
        std::array<juce::Point<float>, count> places {};

        for (int row = 0; row <= highest; ++row)
        {
            std::vector<int> inRow;

            for (int op = count - 1; op >= 0; --op)
                if (rows[(size_t) op] == row)
                    inRow.push_back (op);

            std::vector<float> xs;

            for (size_t n = 0; n < inRow.size(); ++n)
            {
                if (row == 0)
                {
                    xs.push_back (((float) n + 0.5f) / (float) inRow.size());
                    continue;
                }

                auto sum = 0.0f;
                auto targets = 0;

                for (int below = 0; below < count; ++below)
                {
                    if ((algorithm.modulatedBy[(size_t) below] >> inRow[n]) & 1)
                    {
                        sum += places[(size_t) below].x;
                        ++targets;
                    }
                }

                xs.push_back (targets > 0 ? sum / (float) targets : 0.5f);
            }

            // Those that would overlap spread out evenly around the middle of where they would be, in their order, until none
            // do; then the row stays inside.
            for (int pass = 0; pass < count; ++pass)
            {
                auto moved = false;

                for (size_t first = 0; first < xs.size();)
                {
                    auto last = first;

                    while (last + 1 < xs.size() && xs[last + 1] - xs[last] < apart - 1.0e-4f)
                        ++last;

                    if (last > first)
                    {
                        auto middle = 0.0f;

                        for (auto n = first; n <= last; ++n)
                            middle += xs[n] / (float) (last - first + 1);

                        for (auto n = first; n <= last; ++n)
                            xs[n] = middle + ((float) (n - first) - (float) (last - first) * 0.5f) * apart;

                        moved = true;
                    }

                    first = last + 1;
                }

                if (! moved)
                    break;
            }

            const auto shift = std::max (0.0f, -xs.front()) - std::max (0.0f, xs.back() - 1.0f);

            for (size_t n = 0; n < inRow.size(); ++n)
                places[(size_t) inRow[n]] = { std::clamp (xs[n] + shift, 0.0f, 1.0f), highest > 0 ? (float) row / (float) highest : 0.0f };
        }

        return places;
    }

    // How an algorithm's picture shows each operator: lit (from 0 to 1) as its envelope moves, switched on, fed back (from
    // -1 to 1), under the pointer, and selected (its controls shown beside the overview).
    struct OperatorLook
    {
        float lit = 0.0f;
        bool on = true;
        float feedback = 0.0f;
        bool hovered = false;
        bool selected = false;
    };

    using Looks = std::array<OperatorLook, FmSynth::numOperators>;

    // An algorithm's picture: each operator a box with its number, the carriers in the device's colour along the bottom and
    // the modulators in modulation's above what they modulate, each modulator's line down into what it modulates, the
    // carriers' lines into the one along the bottom, which goes down out of the picture (what is heard), and a loop at the
    // side of each operator fed back (dashed while it is fed back toward a square), the selected one on a wash. Returns each
    // operator's box.
    std::array<juce::Rectangle<float>, FmSynth::numOperators> paintAlgorithm (juce::Graphics& g, const juce::Component& component,
                                                                              juce::Rectangle<float> area, int index, const Looks& looks,
                                                                              float boxWidth)
    {
        constexpr int count = FmSynth::numOperators;
        const auto& p = getPalette (component);
        const auto& shape = FmSynth::getAlgorithm (index);
        const auto boxHeight = std::round (boxWidth * 0.75f);
        const auto loop = std::round (boxWidth * 0.3f);
        const auto inner = area.withTrimmedTop (boxHeight * 0.5f + loop + 2.0f)
                               .withTrimmedBottom (boxHeight * 0.5f + boxHeight * 0.7f)
                               .withTrimmedLeft (boxWidth * 0.5f + 1.0f)
                               .withTrimmedRight (boxWidth * 0.5f + loop + 2.0f);
        const auto places = placeOperators (shape, (boxWidth + boxWidth * 0.35f + loop) / std::max (1.0f, inner.getWidth()));
        std::array<juce::Rectangle<float>, count> boxes {};

        for (int op = 0; op < count; ++op)
            boxes[(size_t) op] = juce::Rectangle<float> (boxWidth, boxHeight)
                                     .withCentre ({ std::round (inner.getX() + places[(size_t) op].x * inner.getWidth()),
                                                    std::round (inner.getBottom() - places[(size_t) op].y * inner.getHeight()) });

        // Each modulator's line into what it modulates: down from its box, across, and down into the box's top.
        const auto lineWidth = std::max (1.0f, boxWidth / 14.0f);
        g.setColour (p.textMuted);

        for (int op = 0; op < count; ++op)
        {
            for (int from = op + 1; from < count; ++from)
            {
                if (((shape.modulatedBy[(size_t) op] >> from) & 1) == 0)
                    continue;

                const auto start = boxes[(size_t) from].getCentre().withY (boxes[(size_t) from].getBottom());
                const auto end = boxes[(size_t) op].getCentre().withY (boxes[(size_t) op].getY());
                const auto middle = std::round ((start.y + end.y) * 0.5f);
                juce::Path line;
                line.startNewSubPath (start);
                line.lineTo (start.x, middle);
                line.lineTo (end.x, middle);
                line.lineTo (end);
                g.strokePath (line, juce::PathStrokeType (lineWidth));
            }
        }

        // The carriers' lines into the one along the bottom, and down from its middle out of the picture: what is heard.
        const auto tint = getDeviceTint (component);
        const auto bottom = std::round (inner.getBottom() + boxHeight * 0.5f + boxHeight * 0.45f);
        auto leftmost = area.getRight(), rightmost = area.getX();

        g.setColour (tint);

        for (int op = 0; op < count; ++op)
        {
            if (! FmSynth::isCarrier (index, op))
                continue;

            const auto x = boxes[(size_t) op].getCentreX();
            leftmost = std::min (leftmost, x);
            rightmost = std::max (rightmost, x);
            g.drawLine (x, boxes[(size_t) op].getBottom(), x, bottom, lineWidth);
        }

        const auto out = std::round ((leftmost + rightmost) * 0.5f);
        g.drawLine (leftmost - lineWidth * 0.5f, bottom, rightmost + lineWidth * 0.5f, bottom, lineWidth);
        g.drawLine (out, bottom, out, area.getBottom(), lineWidth);

        // Each operator's feedback, a loop out of its right side and back into its top, as thick as it is deep.
        for (int op = 0; op < count; ++op)
        {
            const auto& look = looks[(size_t) op];

            if (std::abs (look.feedback) < 0.005f)
                continue;

            const auto& box = boxes[(size_t) op];
            juce::Path path;
            const auto enter = box.getRight() - box.getWidth() * 0.25f;
            path.startNewSubPath (box.getRight(), box.getCentreY());
            path.lineTo (box.getRight() + loop, box.getCentreY());
            path.lineTo (box.getRight() + loop, box.getY() - loop);
            path.lineTo (enter, box.getY() - loop);
            path.lineTo (enter, box.getY());
            const juce::PathStrokeType stroke (lineWidth * (1.0f + 1.2f * std::abs (look.feedback)));
            g.setColour (getRoleColour (component, FmSynth::isCarrier (index, op)));

            if (look.feedback < 0.0f)
            {
                juce::Path dashed;
                const float dashes[] = { 2.0f, 2.0f };
                stroke.createDashedStroke (dashed, path, dashes, 2);
                g.fillPath (dashed);
            }
            else
            {
                g.strokePath (path, stroke);
            }
        }

        // The boxes: filled in their roles' colours, brighter as they are lit; hollow while off; the selected one on the
        // selection's wash, wider than its box; ringed under the pointer.
        const auto font = juce::Font (juce::FontOptions (TextSize::small)).boldened(); // never smaller (getTextSizeFor())

        for (int op = 0; op < count; ++op)
        {
            const auto& look = looks[(size_t) op];
            const auto& box = boxes[(size_t) op];
            const auto colour = getRoleColour (component, FmSynth::isCarrier (index, op));
            const auto radius = getShapeCorner (component, std::min (cornerRadius, boxHeight * 0.25f));

            if (look.selected)
            {
                g.setColour (p.selected);
                g.fillRoundedRectangle (box.expanded (3.0f), radius + 3.0f);
            }

            if (look.on)
            {
                const auto fill = p.background.interpolatedWith (colour, 0.45f + 0.55f * std::clamp (look.lit, 0.0f, 1.0f));
                g.setColour (fill);
                g.fillRoundedRectangle (box, radius);
                g.setColour (colour);
                g.drawRoundedRectangle (box.reduced (0.5f), radius, 1.0f);
                g.setColour (getInkFor (fill));
            }
            else
            {
                g.setColour (p.background);
                g.fillRoundedRectangle (box, radius);
                g.setColour (colour.withAlpha (0.6f));
                g.drawRoundedRectangle (box.reduced (0.5f), radius, 1.0f);
                g.setColour (p.textMuted);
            }

            g.setFont (font);
            g.drawText (juce::String (op + 1), box, juce::Justification::centred, false);

            if (look.hovered)
            {
                g.setColour (p.focus);
                g.drawRoundedRectangle (box.expanded (2.0f), radius + 2.0f, 1.5f);
            }
        }

        return boxes;
    }

    // A wave's picture, one cycle across the box: an operator's wave as its option shows it.
    juce::Path makeWavePicture (int option, juce::Rectangle<float> box)
    {
        const auto shape = (FmSynth::Wave) option;
        juce::Path line;

        for (int i = 0; i <= 24; ++i)
        {
            const auto place = (float) i / 24.0f;
            const auto value = shape == FmSynth::Wave::sine       ? std::sin (juce::MathConstants<float>::twoPi * place)
                               : shape == FmSynth::Wave::triangle ? (place < 0.25f   ? 4.0f * place
                                                                     : place < 0.75f ? 2.0f - 4.0f * place
                                                                                     : 4.0f * place - 4.0f)
                               : shape == FmSynth::Wave::saw      ? (i == 24 ? -1.0f : 1.0f - 2.0f * place)
                                                                  : (place < 0.5f ? 1.0f : -1.0f);
            const juce::Point<float> at { box.getX() + place * box.getWidth(), box.getCentreY() - value * box.getHeight() * 0.5f };

            if (i == 0)
                line.startNewSubPath (at);
            else
                line.lineTo (at);
        }

        return line;
    }

    // While a parameter (a switch) is on, as the device's values say.
    ParameterEntry::Test isOnIn (devices::DeviceParameter parameter)
    {
        return [index = (size_t) parameter.getIndex()] (const std::vector<float>& values)
        { return index < values.size() && devices::isOn (values[index]); };
    }

    // Both tests at once.
    ParameterEntry::Test bothOf (ParameterEntry::Test first, ParameterEntry::Test second)
    {
        return [first, second] (const std::vector<float>& values) { return first (values) && second (values); };
    }
} // namespace

//==============================================================================
// The algorithm: its name between the arrows that step through the eight, its picture, and under it the harmonics the
// operators make together for a note at middle C as it strikes, or as the newest note plays (FmSynth::draw()), as FM is
// taught: the more modulation, the more harmonics and the higher they reach, where the ratios put them. A click shows all
// eight; the arrow keys step through them.
class FmEditor::AlgorithmView : public juce::Component,
                                public juce::SettableTooltipClient
{
public:
    explicit AlgorithmView (FmEditor& e)
        : editor (e),
          algorithm (getParameterOf (e.getDevice(), FmSynth::algorithm)),
          drawing (std::make_unique<FmSynth::Drawing>())
    {
        setTitle (getParameterName (FmSynth::algorithm));
        setWantsKeyboardFocus (true);

        parameters = getAllParameters (e.getDevice(), FmSynth::info);

        for (auto* step : { &previous, &next })
        {
            step->setWantsKeyboardFocus (false);
            addAndMakeVisible (*step);
        }

        previous.onClick = [this] { stepBy (-1); };
        next.onClick = [this] { stepBy (1); };
        refresh();
    }

    int getChosen() const { return devices::choice<int> (algorithm.getValue(), FmSynth::numAlgorithms); }

    juce::Button& getStep (bool forward) { return forward ? next : previous; }

    // The operator whose box is under the pointer, or -1.
    int getBoxUnderPointer() const noexcept { return boxUnderPointer; }

    void stepBy (int steps)
    {
        algorithm.setValue ((float) ((getChosen() + steps + FmSynth::numAlgorithms) % FmSynth::numAlgorithms));
        refresh();
    }

    void refresh()
    {
        // The operators' envelopes as the newest note plays them, in steps the eye sees, or at their peaks while none plays.
        auto* synth = editor.getDevice().getProcessor<FmSynth>();
        const auto playing = synth != nullptr && synth->getActiveVoices() > 0;
        std::array<float, FmSynth::numOperators> noteEnvelopes {};
        std::vector<float> values;
        values.reserve (parameters.size());

        for (const auto& each : parameters)
            values.push_back (each.getValue());

        auto numbers = values;

        for (size_t op = 0; op < noteEnvelopes.size(); ++op)
        {
            noteEnvelopes[op] = playing ? std::round (synth->getShown().envelopes[op].get() * 50.0f) / 50.0f : 1.0f;
            numbers.push_back (noteEnvelopes[op]);
        }

        numbers.push_back (hasKeyboardFocus (false) ? 1.0f : 0.0f);
        numbers.push_back ((float) editor.getHoveredOperator());
        numbers.push_back ((float) editor.getSelectedOperator());
        numbers.push_back (isMouseOver (true) ? 1.0f : 0.0f);

        if (! drawn.changed (std::move (numbers)))
            return;

        FmSynth::draw (values, noteEnvelopes, *drawing);
        lit = playing ? noteEnvelopes : std::array<float, FmSynth::numOperators> {};
        measureHarmonics();

        // What a screen reader reads of it: the algorithm it plays, and what it is good for.
        const auto chosen = getChosen();
        setDescription (words::fmEditor::algorithm::description (chosen + 1, getAlgorithmName (chosen), algorithmUses[chosen]));
        setTooltip (words::fmEditor::algorithm::tooltip (algorithmUses[chosen]));
        repaint();
    }

    // Each half harmonic's level in what is heard, over its two cycles (Goertzel's), against the loudest.
    void measureHarmonics()
    {
        std::array<double, shownHalves> levels {};
        auto loudest = 0.0;

        for (int half = 1; half <= shownHalves; ++half)
        {
            const auto coefficient = 2.0 * std::cos (juce::MathConstants<double>::twoPi * half / FmSynth::drawnLength);
            auto s1 = 0.0, s2 = 0.0;

            for (const auto sample : drawing->heard)
            {
                const auto s0 = (double) sample + coefficient * s1 - s2;
                s2 = s1;
                s1 = s0;
            }

            levels[(size_t) half - 1] = std::sqrt (std::max (0.0, s1 * s1 + s2 * s2 - coefficient * s1 * s2));
            loudest = std::max (loudest, levels[(size_t) half - 1]);
        }

        for (size_t half = 0; half < spectrum.size(); ++half)
            spectrum[half] = loudest > 1.0e-9 && levels[half] > 1.0e-12 ? (float) (20.0 * std::log10 (levels[half] / loudest)) : -200.0f;
    }

    void resized() override
    {
        auto row = getLocalBounds().removeFromTop (stepHeight);
        previous.setBounds (row.removeFromLeft (stepHeight));
        next.setBounds (row.removeFromRight (stepHeight));
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto chosen = getChosen();
        auto area = getLocalBounds().toFloat();
        const auto title = area.removeFromTop ((float) stepHeight).reduced ((float) stepHeight, 0.0f);

        g.setFont (juce::FontOptions (TextSize::small));
        g.setColour (isMouseOver (true) && ! previous.isMouseOver() && ! next.isMouseOver() ? p.textBright : p.text);
        g.drawText (getAlgorithmName (chosen), title, juce::Justification::centred, true);

        area.removeFromTop (2.0f);
        graph::paintBackground (g, p, getLook (*this), area);

        if (hasKeyboardFocus (false))
        {
            g.setColour (p.focus);
            g.drawRoundedRectangle (area.reduced (0.5f), getShapeCorner (*this, cornerRadius), 1.5f);
        }

        // The harmonics along the bottom, under what comes out of the picture: a bar for each up to the 16th, as high as it
        // is loud against the loudest, over 48 dB; the halves between them (an operator at half a ratio) narrower.
        const auto bars = area.removeFromBottom ((float) soundHeight).reduced (6.0f, 3.0f);
        const auto step = bars.getWidth() / (float) shownHalves;
        g.setColour (getDeviceTint (*this));

        for (size_t half = 0; half < spectrum.size(); ++half)
        {
            const auto whole = half % 2 == 1; // the bars go up in half harmonics, from the first half
            const auto height = std::clamp ((spectrum[half] + spectrumRange) / spectrumRange, 0.0f, 1.0f) * bars.getHeight();
            const auto width = whole ? step - 1.0f : std::max (1.0f, step * 0.5f);
            const auto x = bars.getX() + ((float) half + 0.5f) * step - width * 0.5f;

            if (height > 0.5f)
                g.fillRect (juce::Rectangle<float> (x, bars.getBottom() - height, width, height));
        }

        // The algorithm's picture over it.
        Looks looks;

        for (int op = 0; op < FmSynth::numOperators; ++op)
        {
            looks[(size_t) op].lit = lit[(size_t) op];
            looks[(size_t) op].on = devices::isOn (parameters[(size_t) FmSynth::getParameterIndex (op, Field::on)].getValue());
            looks[(size_t) op].feedback = parameters[(size_t) FmSynth::getParameterIndex (op, Field::feedback)].getValue();
            looks[(size_t) op].hovered = editor.getHoveredOperator() == op;
            looks[(size_t) op].selected = editor.getSelectedOperator() == op;
        }

        boxes = paintAlgorithm (g, *this, area.reduced (4.0f, 0.0f).withTrimmedTop (2.0f), chosen, looks, 20.0f);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto under = -1;

        for (int op = 0; op < FmSynth::numOperators; ++op)
            if (boxes[(size_t) op].expanded (2.0f).contains (e.position))
                under = op;

        if (under != boxUnderPointer)
        {
            boxUnderPointer = under;
            editor.refresh();
        }
    }

    // Its name lit while the pointer is over it (but for its arrows), as what a click opens.
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }

    void mouseExit (const juce::MouseEvent&) override
    {
        boxUnderPointer = -1;
        editor.refresh();
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        grabKeyboardFocus();
        editor.showAlgorithmGrid();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        const auto steps = key == juce::KeyPress::leftKey || key == juce::KeyPress::upKey      ? -1
                           : key == juce::KeyPress::rightKey || key == juce::KeyPress::downKey ? 1
                                                                                               : 0;

        if (steps == 0)
            return false;

        stepBy (steps);
        return true;
    }

    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

private:
    // An arrow beside the algorithm's name, which steps to the one before or after it.
    class StepButton : public juce::Button
    {
    public:
        explicit StepButton (bool forward)
            : juce::Button (forward ? words::fmEditor::texts::nextAlgorithm : words::fmEditor::texts::previousAlgorithm),
              right (forward)
        {
            setButtonIntent (*this, ButtonIntent::act);
            setTitle (getName());
            setTooltip (forward ? words::fmEditor::tooltips::playsTheNextAlgorithm : words::fmEditor::tooltips::playsTheAlgorithmBefore);
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto& p = getPalette (*this);
            const auto area = getLocalBounds().toFloat();

            if (over || down)
            {
                g.setColour (p.hover);
                g.fillRoundedRectangle (area, getShapeCorner (*this, cornerRadius));
            }

            const auto centre = area.getCentre();
            const auto size = 3.5f;
            juce::Path chevron;
            chevron.startNewSubPath (centre.x + (right ? -size * 0.5f : size * 0.5f), centre.y - size);
            chevron.lineTo (centre.x + (right ? size * 0.5f : -size * 0.5f), centre.y);
            chevron.lineTo (centre.x + (right ? -size * 0.5f : size * 0.5f), centre.y + size);
            g.setColour (over ? p.textBright : p.text);
            g.strokePath (chevron, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

    private:
        const bool right;
    };

    FmEditor& editor;
    ParameterHandle algorithm;
    std::vector<ParameterHandle> parameters;
    StepButton previous { false }, next { true };
    std::unique_ptr<FmSynth::Drawing> drawing;
    static constexpr int shownHalves = 32;        // the harmonics shown, in halves, up to the 16th
    static constexpr float spectrumRange = 48.0f; // decibels under the loudest
    std::array<float, shownHalves> spectrum {};   // each half harmonic's level, in decibels against the loudest
    std::array<float, FmSynth::numOperators> lit {};
    std::array<juce::Rectangle<float>, FmSynth::numOperators> boxes {};
    int boxUnderPointer = -1;
    DrawnNumbers drawn;
};

//==============================================================================
// All eight algorithms, in two rows of four over the window, each with its number, its name, its picture and what it is good
// for, the one played lit; a click plays one, as one undo step, and closes them.
class FmEditor::AlgorithmGrid : public juce::Component
{
public:
    static constexpr int cellWidth = 148, cellHeight = 164, columns = 4;

    explicit AlgorithmGrid (FmEditor& e)
        : editor (&e),
          algorithm (getParameterOf (e.getDevice(), FmSynth::algorithm))
    {
        setTitle (words::fmEditor::titles::algorithms);
        setDescription (words::fmEditor::descriptions::theEightAlgorithmsWhich);

        for (int op = 0; op < FmSynth::numOperators; ++op)
        {
            looks[(size_t) op].on = devices::isOn (getParameterOf (e.getDevice(), FmSynth::getParameterIndex (op, Field::on)).getValue());
            looks[(size_t) op].feedback = getParameterOf (e.getDevice(), FmSynth::getParameterIndex (op, Field::feedback)).getValue();
        }

        setSize (columns * cellWidth, (FmSynth::numAlgorithms / columns) * cellHeight);
    }

    juce::Rectangle<int> getCell (int index) const
    {
        return { (index % columns) * cellWidth, (index / columns) * cellHeight, cellWidth, cellHeight };
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto chosen = devices::choice<int> (algorithm.getValue());

        for (int index = 0; index < FmSynth::numAlgorithms; ++index)
        {
            const auto cell = getCell (index).toFloat().reduced (3.0f);

            if (index == chosen || index == hovered)
            {
                g.setColour (index == chosen ? p.selected : p.hover);
                g.fillRoundedRectangle (cell, getShapeCorner (*this, cornerRadius));
            }

            if (index == chosen)
            {
                g.setColour (getDeviceTint (*this));
                g.drawRoundedRectangle (cell.reduced (0.5f), getShapeCorner (*this, cornerRadius), 1.5f);
            }

            auto inside = cell.reduced (8.0f, 6.0f);
            const auto title = inside.removeFromTop (16.0f);
            g.setFont (juce::FontOptions (TextSize::small));
            g.setColour (p.textMuted);
            g.drawText (juce::String (index + 1), title, juce::Justification::centredLeft, false);
            g.setColour (index == chosen ? p.textBright : p.text);
            g.drawText (getAlgorithmName (index), title.withTrimmedLeft (14.0f), juce::Justification::centredLeft, true);

            const auto uses = inside.removeFromBottom (44.0f);
            g.setColour (p.textMuted);
            g.drawFittedText (algorithmUses[index], uses.toNearestInt(), juce::Justification::topLeft, 3, 1.0f);
            paintAlgorithm (g, *this, inside.reduced (10.0f, 2.0f), index, looks, 16.0f);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { setHovered (findCell (e.getPosition())); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto index = findCell (e.getPosition());

        if (index < 0 || e.mods.isPopupMenu())
            return;

        if (index != devices::choice<int> (algorithm.getValue()))
            algorithm.setValue ((float) index);

        if (editor != nullptr)
            editor->refresh();

        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

private:
    juce::Component::SafePointer<FmEditor> editor;
    ParameterHandle algorithm;
    Looks looks;
    int hovered = -1;

    int findCell (juce::Point<int> position) const
    {
        for (int index = 0; index < FmSynth::numAlgorithms; ++index)
            if (getCell (index).contains (position))
                return index;

        return -1;
    }

    void setHovered (int index)
    {
        if (index != hovered)
        {
            hovered = index;
            repaint();
        }
    }
};

//==============================================================================
// The algorithm's part: its name between its arrows, its picture with the harmonics under it, and Timbre at its foot.
class FmEditor::AlgorithmPart : public juce::Component
{
public:
    AlgorithmPart (AlgorithmView& shownView, ParameterControls& timbreControls)
        : view (shownView),
          timbre (timbreControls)
    {
        setTitle (getParameterName (FmSynth::algorithm));
        addAndMakeVisible (view);
        addAndMakeVisible (timbre);
    }

    int getLeastHeight() const { return stepHeight + 2 + leastPictureHeight + soundHeight + timbreGap + timbre.getPreferredHeight(); }
    int getPreferredHeight() const { return getLeastHeight() + leastPictureHeight; }

    void resized() override
    {
        auto area = getLocalBounds();
        const auto timbreHeight = timbre.getPreferredHeight();
        timbre.setBounds (area.removeFromBottom (timbreHeight).withSizeKeepingCentre (timbre.getPreferredWidth(), timbreHeight));
        area.removeFromBottom (timbreGap);
        view.setBounds (area);
    }

private:
    AlgorithmView& view;
    ParameterControls& timbre;
};

//==============================================================================
// An operator's head in the overview, at its row's left: its switch, which shows the head faint while it is off, then a button
// that selects it, its number on a badge in its role's colour and, where there is room, what it does in the algorithm ("Heard",
// "→ 1"); on the selection's wash while it is selected, its badge ringed while the pointer is over it, its row or its box.
class FmEditor::OperatorHead : public juce::Component
{
public:
    OperatorHead (FmEditor& e, int index)
        : op (index),
          button (*this)
    {
        powerSwitch = &e.makePartSwitch (FmSynth::getParameterIndex (op, Field::on), button);
        addAndMakeVisible (*powerSwitch);
        addAndMakeVisible (button);
        button.setTitle (words::fmEditor::operatorName (op + 1));
        button.onClick = [&e, this] { e.selectOperator (op); };
    }

    juce::Button& getButton() noexcept { return button; }

    // Its switch and its badge alone; and with what it does beside them, as wide as the longest that says in any algorithm.
    static int getNarrowWidth() { return SwitchTint::size + Space::xs + badgeWidth + Space::xs; }

    static int getWideWidth()
    {
        auto widest = 0;
        const auto font = juce::Font (juce::FontOptions (TextSize::small));

        for (int algorithm = 0; algorithm < FmSynth::numAlgorithms; ++algorithm)
            for (int each = 0; each < FmSynth::numOperators; ++each)
                widest = std::max (
                    widest, juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (font, getTargetsText (algorithm, each)))));

        return getNarrowWidth() + widest + Space::xs;
    }

    // Its role in the algorithm, whether it is selected, and whether it is lit; its role's words made again only as the
    // algorithm changes, and repainted only as one of them does.
    void show (int algorithm, bool isSelected, bool isLit)
    {
        if (algorithm == shownAlgorithm && isSelected == button.getToggleState() && isLit == lit)
            return;

        if (algorithm != shownAlgorithm)
        {
            shownAlgorithm = algorithm;
            role = getTargetsText (algorithm, op);
            carrier = FmSynth::isCarrier (algorithm, op);
        }

        lit = isLit;
        button.setToggleState (isSelected, juce::dontSendNotification);
        button.repaint();
    }

    // Its switch, a press on which switches the operator rather than selecting it.
    const juce::Component& getSwitch() const noexcept { return *powerSwitch; }

    void resized() override
    {
        auto area = getLocalBounds();
        powerSwitch->setBounds (area.removeFromLeft (SwitchTint::size).withSizeKeepingCentre (SwitchTint::size, SwitchTint::size));
        area.removeFromLeft (Space::xs);
        button.setBounds (area);
    }

private:
    class HeadButton : public juce::Button
    {
    public:
        explicit HeadButton (OperatorHead& owner)
            : juce::Button ({}),
              head (owner)
        {
            setButtonIntent (*this, ButtonIntent::pick);
            setWantsKeyboardFocus (true);
            setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were: Space still plays
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto& p = getPalette (*this);
            auto area = getLocalBounds().toFloat();
            const auto corner = getShapeCorner (*this, cornerRadius);

            if (getToggleState() || over || down)
            {
                g.setColour (getToggleState() ? p.selected : p.hover);
                g.fillRoundedRectangle (area, corner);
            }

            // Outlined in the focus colour while it has the keys, as Tab brings them.
            if (isDrawnFocused (*this))
            {
                g.setColour (p.focus);
                g.drawRoundedRectangle (area.reduced (0.5f), corner, 1.0f);
            }

            const auto badge = area.removeFromLeft ((float) badgeWidth + 2.0f).withSizeKeepingCentre ((float) badgeWidth, 16.0f);
            const auto colour = getRoleColour (*this, head.carrier);
            const auto fill = p.background.interpolatedWith (colour, 0.6f);
            g.setColour (fill);
            g.fillRoundedRectangle (badge, corner);

            if (head.lit)
            {
                g.setColour (p.focus);
                g.drawRoundedRectangle (badge.expanded (1.0f), corner + 1.0f, 1.5f);
            }

            g.setColour (getInkFor (fill));
            g.setFont (juce::Font (juce::FontOptions (TextSize::small)).boldened());
            g.drawText (juce::String (head.op + 1), badge, juce::Justification::centred, false);

            // What it does, where all of it fits beside the badge.
            area.removeFromLeft ((float) Space::xs);
            const auto font = juce::Font (juce::FontOptions (TextSize::small));

            if (juce::GlyphArrangement::getStringWidth (font, head.role) <= area.getWidth())
            {
                g.setColour (head.carrier ? p.text : p.textMuted);
                g.setFont (font);
                g.drawText (head.role, area, juce::Justification::centredLeft, false);
            }
        }

    private:
        OperatorHead& head;
    };

    const int op;
    HeadButton button;
    juce::Component* powerSwitch = nullptr;
    juce::String role;
    int shownAlgorithm = -1;
    bool carrier = false, lit = false;
};

//==============================================================================
// The overview: a table of value strips, an operator to a row, each headed by its head. Where it has its own width, the heads
// say what each operator does; narrower, they show their switches and badges alone, so that the strips keep their room.
class FmEditor::OverviewPart : public juce::Component
{
public:
    OverviewPart (ParameterControls& shownTable, std::vector<juce::Component*> rowHeads)
        : table (shownTable),
          heads (std::move (rowHeads))
    {
        setTitle (words::fmEditor::texts::operators);
        addAndMakeVisible (table);
        table.setRowHeads (heads, wideHead);
        preferredWidth = table.getPreferredWidth();
    }

    int getPreferredWidth() const noexcept { return preferredWidth; }
    int getPreferredHeight() const { return table.getPreferredHeight(); }

    int getLeastWidth() const { return narrowHead + Space::xs + 3 * ParameterControls::getCellWidth (ParameterControls::Size::strip); }

    void resized() override
    {
        const auto head = getWidth() >= preferredWidth ? wideHead : narrowHead;

        if (head != shownHead)
        {
            shownHead = head;
            table.setRowHeads (heads, head);
        }

        table.setBounds (getLocalBounds());
    }

private:
    ParameterControls& table;
    std::vector<juce::Component*> heads;
    const int wideHead = OperatorHead::getWideWidth(), narrowHead = OperatorHead::getNarrowWidth();
    int preferredWidth = 0, shownHead = wideHead;
};

//==============================================================================
// The selected operator's envelope: each operator's picture, whose points drag and whose stages bend, the selected one's
// showing.
class FmEditor::OperatorEnvelopes : public juce::Component
{
public:
    explicit OperatorEnvelopes (FmEditor& e)
    {
        const auto& handle = e.getDevice();

        for (int op = 0; op < FmSynth::numOperators; ++op)
        {
            const auto at = [&handle, op] (Field field) { return getParameterOf (handle, FmSynth::getParameterIndex (op, field)); };
            auto level = [&e, op]
            {
                auto* synth = e.getDevice().getProcessor<FmSynth>();
                return synth != nullptr ? synth->getShown().envelopes[(size_t) op].get() : 0.0f;
            };

            auto& view =
                *views.emplace_back (std::make_unique<EnvelopeView> (words::fmEditor::operatorEnvelope (op + 1), at (Field::attack),
                                                                     at (Field::decay), at (Field::sustain), at (Field::release), level));
            view.setCurves (at (Field::attackCurve), at (Field::decayCurve), at (Field::releaseCurve));
            addChildComponent (view);
        }

        show (0);
    }

    EnvelopeView& getView (int op) const { return *views[(size_t) op]; }

    void show (int op)
    {
        for (size_t each = 0; each < views.size(); ++each)
            views[each]->setVisible ((int) each == op);

        setTitle (views[(size_t) op]->getTitle());
    }

    void resized() override
    {
        for (auto& view : views)
            view->setBounds (getLocalBounds());
    }

private:
    std::vector<std::unique_ptr<EnvelopeView>> views;
};

//==============================================================================
// The row of the overview the pointer is over, whose operator is lit in the algorithm's picture, and the one a press is on,
// which it selects, from the table's mouse events and its controls'.
class FmEditor::RowWatcher : public juce::MouseListener
{
public:
    explicit RowWatcher (FmEditor& e)
        : editor (e)
    {
    }

    // A left press in a row selects its operator; not one on a head's switch, which switches it, nor a right-click, which
    // shows a menu.
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || ! e.mods.isLeftButtonDown() || isOnSwitch (e.eventComponent))
            return;

        if (const auto row = findRow (e); row >= 0)
            editor.selectOperator (row);
    }

    void mouseEnter (const juce::MouseEvent& e) override { setHovered (findRow (e)); }
    void mouseMove (const juce::MouseEvent& e) override { setHovered (findRow (e)); }

    void mouseExit (const juce::MouseEvent& e) override
    {
        // Out of a control into another of the table keeps its row.
        if (! editor.overview->getLocalBounds().contains (e.getEventRelativeTo (editor.overview).getPosition()))
            setHovered (-1);
    }

private:
    FmEditor& editor;

    bool isOnSwitch (const juce::Component* pressed) const
    {
        for (const auto* head : editor.heads)
            if (pressed == &head->getSwitch() || head->getSwitch().isParentOf (pressed))
                return true;

        return false;
    }

    int findRow (const juce::MouseEvent& e) const
    {
        const auto y = e.getEventRelativeTo (editor.overview).getPosition().y;

        for (int op = 0; op < numOperators; ++op)
        {
            const auto& head = *editor.heads[(size_t) op];

            if (y >= head.getY() - Space::xs / 2 && y < head.getBottom() + Space::xs / 2)
                return op;
        }

        return -1;
    }

    void setHovered (int row)
    {
        if (row != editor.hoveredRow)
        {
            editor.hoveredRow = row;
            editor.refresh();
        }
    }
};

//==============================================================================
// Over one of the selected operator's controls that is no grid's (its envelope's picture, its wave's buttons) while the
// operator is off, as a grid's still control is covered (ParameterControls): the control faint under it, its presses, drags
// and keys taken, the wheel let through to what is behind; a right-click shows the parameter's menu where the control has
// one, and the hint bar reads the control's tooltip there. Beside the control, in its parent, placed where it is.
class FmEditor::StillCover : public juce::Component,
                             public juce::TooltipClient,
                             private juce::ComponentListener
{
public:
    StillCover (juce::Component& coveredControl, ParameterHandle* menuHandle)
        : covered (coveredControl)
    {
        setWantsKeyboardFocus (false);

        if (menuHandle != nullptr)
            menuClicks = std::make_unique<ParameterMenuClicks> (*this, *menuHandle);

        if (auto* parent = covered.getParentComponent())
            parent->addChildComponent (*this);

        covered.addComponentListener (this);
    }

    ~StillCover() override { covered.removeComponentListener (this); }

    // The tooltip of what the pointer is over in the control (a wave's own button), else the control's.
    juce::String getTooltip() override
    {
        if (auto* under = covered.getComponentAt (pointer); under != nullptr && under != &covered)
            if (const auto tip = findTooltip (*under); tip.isNotEmpty())
                return tip;

        return findTooltip (covered);
    }

    void mouseEnter (const juce::MouseEvent& e) override { pointer = e.getPosition(); }
    void mouseMove (const juce::MouseEvent& e) override { pointer = e.getPosition(); }

    // Covering the control, or not: changed only as the answer does.
    void show (bool still)
    {
        if (still == isVisible())
            return;

        covered.setAlpha (still ? SwitchTint::partOff : 1.0f);

        if (still)
        {
            keptFocus.clear();
            collectFocus (covered);

            for (auto& [each, wanted] : keptFocus)
                if (each != nullptr)
                    each->setWantsKeyboardFocus (false);

            if (covered.hasKeyboardFocus (true))
                covered.giveAwayKeyboardFocus();

            setBounds (covered.getBounds());
            setVisible (true);
            toFront (false);
        }
        else
        {
            for (auto& [each, wanted] : keptFocus)
                if (each != nullptr)
                    each->setWantsKeyboardFocus (wanted);

            keptFocus.clear();
            setVisible (false);
        }
    }

private:
    juce::Component& covered;
    juce::Point<int> pointer; // where the pointer was over it last, in the control's place as in its own
    std::unique_ptr<ParameterMenuClicks> menuClicks;
    std::vector<std::pair<juce::Component::SafePointer<juce::Component>, bool>> keptFocus;

    // A control's tooltip, or its first part's that has one (a choice's buttons').
    static juce::String findTooltip (juce::Component& component)
    {
        if (auto* client = dynamic_cast<juce::TooltipClient*> (&component))
            if (const auto tip = client->getTooltip(); tip.isNotEmpty())
                return tip;

        for (auto* child : component.getChildren())
            if (const auto tip = findTooltip (*child); tip.isNotEmpty())
                return tip;

        return {};
    }

    void collectFocus (juce::Component& component)
    {
        keptFocus.emplace_back (&component, component.getWantsKeyboardFocus());

        for (auto* child : component.getChildren())
            collectFocus (*child);
    }

    void componentMovedOrResized (juce::Component&, bool, bool) override { setBounds (covered.getBounds()); }
};

//==============================================================================
namespace
{
    // The selected operator's parts in the Operators view's columns that name it: its envelope and its tone (then its pitch
    // over its scaling, and its stages' curves).
    constexpr int envelopeColumn = 2, toneColumn = 3;

    // Every part of the selected operator's, by its column and its place there: its envelope, its tone, its pitch over its
    // scaling, its curves.
    constexpr std::array<std::pair<int, int>, 5> panelTitles { { { 2, 0 }, { 3, 0 }, { 4, 0 }, { 4, 1 }, { 5, 0 } } };

    // The grid of controls a part shows: the part's content, or one of its children (a picture's part's).
    ParameterControls* findGrid (juce::Component* content)
    {
        if (auto* grid = dynamic_cast<ParameterControls*> (content))
            return grid;

        if (content != nullptr)
            for (auto* child : content->getChildren())
                if (auto* found = dynamic_cast<ParameterControls*> (child))
                    return found;

        jassertfalse; // a part without a grid
        return nullptr;
    }
} // namespace

FmEditor::FmEditor (const DeviceHandle& handle)
    : SynthEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    namespace said = words::fmEditor::texts;
    namespace stages = words::synthParts::texts;

    const auto shown = [this]() -> const FmSynth::Shown*
    {
        auto* synth = device.getProcessor<FmSynth>();
        return synth != nullptr ? &synth->getShown() : nullptr;
    };

    // Operators: the algorithm and Timbre.
    auto& view = keep (std::make_unique<AlgorithmView> (*this));
    algorithmView = &view;
    addControl (FmSynth::algorithm, view);
    auto& algorithmPart = keep (std::make_unique<AlgorithmPart> (view, makeControls ({ FmSynth::timbre }, 1)));
    const DeviceLayout::Part algorithm { .content = &algorithmPart,
                                         .width = algorithmWidth,
                                         .height = algorithmPart.getPreferredHeight(),
                                         .minimumHeight = algorithmPart.getLeastHeight(),
                                         .grows = true };

    // The overview: an operator to a row, its level, its ratio (its frequency while fixed) and its fine.
    std::vector<ParameterEntry> rows;

    for (int op = 0; op < numOperators; ++op)
    {
        const auto at = [op] (Field field) { return FmSynth::getParameterIndex (op, field); };
        const auto on = isOnIn (at (Field::on));
        const auto fixed = isOnIn (at (Field::fixed));
        operatorsOn.push_back (getParameterOf (device, at (Field::on)));
        rows.push_back (ParameterEntry (at (Field::level), said::level).doingSomethingWhile (on));
        rows.push_back (ParameterEntry (at (Field::ratio), said::ratio)
                            .doingSomethingWhile (on)
                            .swapsWith (ParameterEntry (at (Field::frequency)).doingSomethingWhile (on), fixed));
        rows.push_back (ParameterEntry (at (Field::fine), said::fine)
                            .doingSomethingWhile (bothOf (on, [fixed] (const std::vector<float>& values) { return ! fixed (values); })));
    }

    auto& table = makeControls (rows, 3, ParameterControls::Size::strip);
    overview = &table;
    std::vector<juce::Component*> rowHeads;

    for (int op = 0; op < numOperators; ++op)
    {
        heads[(size_t) op] = &keep (std::make_unique<OperatorHead> (*this, op));
        rowHeads.push_back (heads[(size_t) op]);
    }

    auto& overviewPart = keep (std::make_unique<OverviewPart> (table, rowHeads));
    // Shown alone (a third of the dock), the Overview names it, as the view it is in is the Operators.
    const DeviceLayout::Part operators { .name = words::fmEditor::parts::overview,
                                         .content = &overviewPart,
                                         .width = overviewPart.getPreferredWidth(),
                                         .height = overviewPart.getPreferredHeight(),
                                         .minimumHeight = overviewPart.getPreferredHeight(),
                                         .minimumWidth = overviewPart.getLeastWidth() };
    rowWatcher = std::make_unique<RowWatcher> (*this);
    table.addMouseListener (rowWatcher.get(), true);

    // The selected operator, the first at first: its envelope over its four stages; its tone, its wave's four pictures over
    // its feedback and where in its wave it starts each note (which means something only while the phases start again with
    // each note); its pitch over its scaling; its stages' curves.
    // Each is still while the operator is off, as its strips in the overview are.
    const auto first = [] (Field field) { return FmSynth::getParameterIndex (0, field); };
    const auto phasesReset = [] (const std::vector<float>& values)
    {
        const auto index = (size_t) FmSynth::phase;
        return index < values.size() && devices::choice<FmSynth::Phase> (values[index]) == FmSynth::Phase::reset;
    };
    const ParameterEntry::Test selectedOn = [this] (const std::vector<float>& values)
    {
        const auto index = (size_t) FmSynth::getParameterIndex (selected, Field::on).getIndex();
        return index < values.size() && devices::isOn (values[index]);
    };
    const auto own = [&first, &selectedOn] (Field field, const juce::String& name)
    { return ParameterEntry (first (field), name).doingSomethingWhile (selectedOn); };

    envelopes = &keep (std::make_unique<OperatorEnvelopes> (*this));
    auto envelope = makePicturePart (words::fmEditor::operatorParts::envelope (1), *envelopes, envelopeHeight, leastEnvelopeHeight,
                                     { own (Field::attack, stages::attack), own (Field::decay, stages::decay),
                                       own (Field::sustain, stages::sustain), own (Field::release, stages::release) },
                                     1, ParameterControls::Size::namedStrip);
    envelope.grows = false; // as tall as it is drawn at any size, the stages under it
    wave = &keep (std::make_unique<ChoiceButtons> (device, first (Field::wave), ChoiceButtons::Direction::across,
                                                   std::vector<juce::String> { said::sineThePureTone, said::triangleSofterAndHollow,
                                                                               said::sawEveryHarmonicBright, said::squareOddHarmonicsOnly },
                                                   std::vector<juce::String>(), makeWavePicture));

    for (int op = 0; op < numOperators; ++op)
        addControl (FmSynth::getParameterIndex (op, Field::wave), *wave); // the selected operator's

    auto tone = makePicturePart (
        words::fmEditor::operatorParts::tone (1), *wave, wave->getPreferredHeight(), wave->getPreferredHeight(),
        { own (Field::feedback, said::feedback),
          ParameterEntry (first (Field::startPhase), said::startPhase).doingSomethingWhile (bothOf (selectedOn, phasesReset)) },
        2);
    tone.grows = false;
    tone.takesWidth = false; // the envelope's picture takes the width to spare
    tone.width = std::max (tone.width, wave->getCompactWidth());
    const auto pitch = makeControlsPart (
        said::pitch,
        { ParameterEntry (first (Field::fixed), said::fixed, juce::String (said::playsTheOperatorAt)).doingSomethingWhile (selectedOn),
          own (Field::detune, said::detune) },
        2);
    const auto curves = makeControlsPart (said::curves,
                                          { own (Field::attackCurve, stages::attackCurve), own (Field::decayCurve, stages::decayCurve),
                                            own (Field::releaseCurve, stages::releaseCurve) },
                                          3);
    const auto scaling =
        makeControlsPart (said::scaling, { own (Field::velocity, said::velocity), own (Field::keyScale, said::keyScale) }, 2);

    panelGrids = { { findGrid (envelope.content), { Field::attack, Field::decay, Field::sustain, Field::release } },
                   { findGrid (tone.content), { Field::feedback, Field::startPhase } },
                   { findGrid (pitch.content), { Field::fixed, Field::detune } },
                   { findGrid (curves.content), { Field::attackCurve, Field::decayCurve, Field::releaseCurve } },
                   { findGrid (scaling.content), { Field::velocity, Field::keyScale } } };
    envelopeCover = std::make_unique<StillCover> (*envelopes, nullptr);
    waveCover = std::make_unique<StillCover> (*wave, &waveMenu);

    // Voice & Pitch Envelope: the pitch envelope; then the voices, with Key Time, which shortens every envelope up the keys,
    // and the level last, as every instrument has it.
    const auto pitchEnvelope =
        makeControlsPart (said::pitchEnvelope, { { FmSynth::pitchAmount, said::amount }, { FmSynth::pitchDecay, said::decay } }, 2);
    const auto voice = makeVoicePart (
        { .mode = FmSynth::voiceMode,
          .glide = FmSynth::glide,
          .bend = FmSynth::bendRange,
          .more = { { FmSynth::keyTime, said::keyTime }, { FmSynth::phase, said::phase }, { FmSynth::spread, said::spread } } });
    auto level = makeControlsPart ({}, { { FmSynth::outputLevel, said::level } }, 1).withName (words::fmEditor::parts::output);
    level.standsAtEnd = true;

    // Filter & LFO: the filter, switched on at its title; its envelope beside it, switched on at its own (faint while either
    // is off: refresh()), as the sampler's editor shows its own; and the LFO, switched on at its title.
    const FilterParameters filterParameters { .on = FmSynth::filterOn,
                                              .type = FmSynth::filterType,
                                              .cutoff = FmSynth::cutoff,
                                              .resonance = FmSynth::resonance,
                                              .keyTracking = FmSynth::keyTracking,
                                              .slope = FmSynth::filterSlope,
                                              .more = { { FmSynth::filterVelocity, said::velocity } } };
    auto& filterView = makeFilterView (filterParameters, FmSynth::info, FmSynth::getFilterMagnitude,
                                       [shown] { return shown() != nullptr ? shown()->cutoff.get() : 0.0f; });
    const auto filter = makeFilterPart (filterParameters, filterView);

    auto filterEnvelope = makeEnvelopePart ({ .title = said::filterEnvelope,
                                              .pictureTitle = said::filterEnvelopePicture,
                                              .attack = FmSynth::filterAttack,
                                              .decay = FmSynth::filterDecay,
                                              .sustain = FmSynth::filterSustain,
                                              .release = FmSynth::filterRelease,
                                              .attackCurve = FmSynth::filterAttackCurve,
                                              .decayCurve = FmSynth::filterDecayCurve,
                                              .releaseCurve = FmSynth::filterReleaseCurve,
                                              .level = [shown] { return shown() != nullptr ? shown()->filterEnvelope.get() : 0.0f; },
                                              .more = { { FmSynth::filterEnvelope, said::amount } } })
                              .part;
    filterEnvelopePart = filterEnvelope.content;
    filterEnvelope.titleSwitch = &makePartSwitch (FmSynth::filterEnvelopeOn, keep (std::make_unique<juce::Component>()));
    filterOn = getParameterOf (device, FmSynth::filterOn);
    filterEnvelopeOn = getParameterOf (device, FmSynth::filterEnvelopeOn);

    const auto lfo = makeLfoPart ({ .title = said::lfo,
                                    .pictureTitle = said::lfoWave,
                                    .shape = FmSynth::lfoShape,
                                    .rate = FmSynth::lfoRate,
                                    .phase = [shown] { return shown() != nullptr ? shown()->lfoPhase.get() : -1.0f; },
                                    .depth = FmSynth::lfoDepth,
                                    .more = { { FmSynth::lfoTarget, said::target } },
                                    .columns = 2,
                                    .partSwitch = FmSynth::lfoOn });

    setViews ({ { .name = words::fmEditor::views::operators,
                  .columns = { { algorithm }, { operators }, { envelope }, { tone }, { pitch, scaling }, { curves } } },
                { .name = words::fmEditor::views::voiceAndPitchEnvelope,
                  .columns = { { pitchEnvelope }, { voice, level } },
                  .spreadColumns = { 1 } },
                { .name = words::fmEditor::views::filterAndLfo, .columns = { { filter }, { filterEnvelope }, { lfo } } } });
    // Where the Voice and the Output show under tabs (a third of the dock), the Global names their page; and the Tracking
    // names that of an operator's Pitch and Scaling, how it follows the keys and how hard they are played.
    nameColumnOf (*voice.content, words::fmEditor::parts::global);
    nameColumnOf (*pitch.content, words::fmEditor::parts::tracking);
    showSelected();
}

FmEditor::~FmEditor()
{
    if (auto* box = gridBox.getComponent())
        box->dismiss();

    overview->removeMouseListener (rowWatcher.get());
}

juce::Component& FmEditor::getAlgorithmView() const
{
    return *algorithmView;
}

juce::Button& FmEditor::getAlgorithmStep (bool next) const
{
    return algorithmView->getStep (next);
}

juce::Component* FmEditor::getAlgorithmGrid() const
{
    auto* box = gridBox.getComponent();
    return box != nullptr && box->isVisible() ? box->getChildComponent (0) : nullptr;
}

void FmEditor::showAlgorithmGrid()
{
    // Its own again closes it, as a click on the picture closes it (the call-out, which takes the click, closes itself then).
    if (auto* open = gridBox.getComponent())
    {
        open->dismiss();
        gridBox = nullptr;
        return;
    }

    // Over the window, as its other pop-ups are (Popups.h), beside the picture.
    auto* window = getTopLevelComponent();
    const auto anchor = window->getLocalArea (algorithmView, algorithmView->getLocalBounds());
    auto& box = juce::CallOutBox::launchAsynchronously (std::make_unique<AlgorithmGrid> (*this), anchor, window);

    if (findWindowForPopups (*this) != nullptr)
        FrostedGlass::putBehind (box, FrostedGlass::Shape::outlined, false);

    gridBox = &box;
}

juce::Button& FmEditor::getOperatorHead (int op) const
{
    return heads[(size_t) std::clamp (op, 0, numOperators - 1)]->getButton();
}

juce::String FmEditor::getRoleText (int op) const
{
    return getTargetsText (algorithmView->getChosen(), std::clamp (op, 0, numOperators - 1));
}

void FmEditor::selectOperator (int op)
{
    op = std::clamp (op, 0, numOperators - 1);

    if (op == selected)
        return;

    selected = op;
    showSelected();
}

void FmEditor::showSelected()
{
    envelopes->show (selected);
    waveMenu = getParameterOf (device, FmSynth::getParameterIndex (selected, Field::wave));
    wave->showParameter (device, FmSynth::getParameterIndex (selected, Field::wave));

    for (const auto& grid : panelGrids)
    {
        std::vector<devices::DeviceParameter> parameters;

        for (const auto field : grid.fields)
            parameters.push_back (FmSynth::getParameterIndex (selected, (Field) field));

        grid.controls->showParameters (device, parameters);
    }

    auto& layout = getLayoutOfView (0);
    layout.setPartTitle (envelopeColumn, 0, words::fmEditor::operatorParts::envelope (selected + 1));
    layout.setPartTitle (toneColumn, 0, words::fmEditor::operatorParts::tone (selected + 1));
    describedAlgorithm = -1; // its controls' tips say what the operator selected does
    refresh();
    algorithmView->repaint();
}

void FmEditor::describe (int algorithm)
{
    namespace tips = words::fmEditor::operatorTips;
    describedAlgorithm = algorithm;

    // Each control's tooltip: what it does in the operator's role, then how to change it.
    const auto withDrag = [] (const juce::String& what) { return juce::String (tips::withDrag (what)); };
    const auto tip = [this] (int op, Field field, const juce::String& text)
    {
        if (auto* client = dynamic_cast<juce::SettableTooltipClient*> (findControl (FmSynth::getParameterIndex (op, field))))
            client->setTooltip (text);
    };

    for (int op = 0; op < numOperators; ++op)
    {
        const auto number = op + 1;
        const auto carrier = FmSynth::isCarrier (algorithm, op);
        const auto bends = carrier ? juce::String() : describeTargets (algorithm, op);
        heads[(size_t) op]->getButton().setTooltip (carrier ? juce::String (tips::carrier (number))
                                                            : juce::String (tips::modulator (number, bends)));
        tip (op, Field::level,
             withDrag (carrier ? juce::String (tips::carrierLevel (number)) : juce::String (tips::modulatorLevel (number, bends))));
        tip (op, Field::ratio,
             withDrag (carrier ? juce::String (tips::carrierRatio (number)) : juce::String (tips::modulatorRatio (number, bends))));
        tip (op, Field::fine, withDrag (tips::fine (number)));
        tip (op, Field::frequency, withDrag (tips::frequency (number)));
    }

    // The selected operator's own, in its parts.
    const auto number = selected + 1;
    const auto carrier = FmSynth::isCarrier (algorithm, selected);
    tip (selected, Field::feedback, withDrag (tips::feedback (number)));
    tip (selected, Field::startPhase, withDrag (tips::startPhase (number)));
    tip (selected, Field::detune, withDrag (tips::detune (number)));
    tip (selected, Field::fixed, words::fmEditor::texts::playsTheOperatorAt);
    tip (selected, Field::velocity,
         withDrag (carrier ? juce::String (tips::carrierVelocity (number)) : juce::String (tips::modulatorVelocity (number))));
    tip (selected, Field::keyScale, withDrag (tips::keyScale (number)));
    tip (selected, Field::attack, withDrag (tips::attack (number)));
    tip (selected, Field::decay, withDrag (tips::decay));
    tip (selected, Field::sustain, withDrag (tips::sustain));
    tip (selected, Field::release, withDrag (tips::release));

    for (const auto field : { Field::attackCurve, Field::decayCurve, Field::releaseCurve })
        tip (selected, field, withDrag (tips::bend));
}

void FmEditor::refresh()
{
    // The operator under the pointer: its box, or else its row.
    const auto box = algorithmView->getBoxUnderPointer();
    hovered = box >= 0 ? box : hoveredRow;

    const auto algorithm = algorithmView->getChosen();

    if (algorithm != describedAlgorithm)
        describe (algorithm);

    for (int op = 0; op < numOperators; ++op)
        heads[(size_t) op]->show (algorithm, op == selected, op == hovered);

    algorithmView->refresh();

    // The selected operator's parts while it is off: their titles faint, the picture and the wave's buttons covered (their
    // grids' controls are still by their entries' tests).
    const auto selectedOff = ! devices::isOn (operatorsOn[(size_t) selected].getValue());
    envelopeCover->show (selectedOff);
    waveCover->show (selectedOff);

    if (selectedOff != panelFaint)
    {
        panelFaint = selectedOff;
        auto& layout = getLayoutOfView (0);

        for (const auto& [column, part] : panelTitles)
            layout.setPartFaint (column, part, selectedOff);
    }

    // The filter's envelope does nothing while the filter or the envelope is off.
    if (filterEnvelopePart != nullptr)
        filterEnvelopePart->setAlpha (
            devices::isOn (filterOn.getValue()) && devices::isOn (filterEnvelopeOn.getValue()) ? 1.0f : SwitchTint::partOff);
}
} // namespace phazite::ui
