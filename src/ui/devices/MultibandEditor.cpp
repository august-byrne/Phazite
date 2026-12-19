// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MultibandEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "SidechainMenus.h"
#include "devices/core/Values.h"
#include "devices/dynamics/Multiband.h"
#include "text/Text.h"
#include "ui/components/Controls.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-devices.h>

#include <array>
#include <cmath>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Multiband;

    namespace bandWords = words::multibandEditor::bands;
    constexpr text::Text bandNames[] = { bandWords::low, bandWords::mid, bandWords::high, bandWords::master };
    constexpr text::Text bandNamesInSentence[] = { bandWords::lowInSentence, bandWords::midInSentence, bandWords::highInSentence,
                                                   bandWords::masterInSentence };
    constexpr int historySize = 1024; // the monitor's columns, at most

    // Its layout puts all of it on one page in the default dock's 552 by 268 pixels (the owner, 2026-11-10): the bands' part
    // and the band's side by side, their knobs in cells a little narrower than other editors', their rows of buttons a little
    // lower.
    constexpr int rowHeight = controlHeight - 6;                                  // 22: the band's tabs, its tools, mode and switches
    constexpr int cellLeast = compactKnobSize + 14;                               // 50: a compact knob, its name and value squeezed
    constexpr int gridLeast = 4 * cellLeast;                                      // 200: four cells across, the bands' and the band's
    constexpr int gridMost = 4 * (compactKnobSize + Space::xl - Space::xs);       // 224: four cells wide enough for the band's names
    constexpr int curveLeast = 116, curveMost = 240, curveWide = 160;             // the band's curve, square
    constexpr int monitorLeast = 220, monitorWidth = 300;                         // Monitor, where it shows beside the band's knobs
    constexpr int sidechainWidth = 3 * (compactKnobSize + Space::xl - Space::xs); // 168: the Sidechain part, where it shows beside them
    constexpr int bandsWidth = 300;                                               // the bands' part, where there is room
    constexpr int bandsGraphLeast = 94, bandsGraphHeight = 152;                   // its graph
    constexpr int slopeWidth = 44, slopeHeight = 20;                              // a crossover's slope, in the graph's top corner
    constexpr int columnGap = Space::m;                           // between the band's knobs, Monitor and the Sidechain part
    constexpr int leftRowsHeight = 4 * rowHeight + 3 * Space::xs; // the band's tools, mode (two rows) and switches
    constexpr int listenWidth = 64;

    juce::Colour getBandColour (int band)
    {
        return juce::Colour (partColours[(size_t) band]);
    }

    const devices::ParameterInfo& getInfo (devices::DeviceParameter parameter)
    {
        return Multiband::info.parameters[(size_t) parameter.getIndex()];
    }

    int getLabelHeight()
    {
        return juce::roundToInt (TextSize::small) + Space::xs; // a control's name, as ParameterControls shows it
    }

    // A control with its name under it, as a knob has: Peak or RMS.
    class NamedControl : public juce::Component
    {
    public:
        NamedControl (juce::Component& c, const juce::String& name)
            : content (c)
        {
            label.setText (name, juce::dontSendNotification);
            label.setFont (juce::FontOptions (TextSize::small));
            label.setJustificationType (juce::Justification::centred);
            label.setMinimumHorizontalScale (0.8f);
            label.setBorderSize ({ 1, Space::xs / 2, 1, Space::xs / 2 }); // as ParameterControls' names: half the gap at each side
            label.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (content);
            addAndMakeVisible (label);
        }

        void resized() override
        {
            auto area = getLocalBounds();
            label.setBounds (area.removeFromBottom (getLabelHeight()));
            area.removeFromBottom (Space::xs);
            content.setBounds (area.reduced (Space::xs, 0));
        }

    private:
        juce::Component& content;
        juce::Label label;
    };
} // namespace

//==============================================================================
// Monitor's picture, as Maximus's: the last seconds of the selected band, scrolling, paused by a click.
class MultibandEditor::Analysis : public juce::Component
{
public:
    explicit Analysis (MultibandEditor& e)
        : editor (e)
    {
        setTitle (words::multibandEditor::titles::monitor);
        setDescription (words::multibandEditor::descriptions::theLastSecondsOf);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);

        // Silence at first, so that a history that stays silent is the same all along and needn't repaint.
        columns.assign (historySize, getSilence());
        times.assign (historySize, 0.0);
    }

    // The traces Monitor shows, each by its switch.
    enum Trace
    {
        mainInput,
        bandInput,
        bandOutput,
        heard,
        gain,
        allGains,
        levels,
        numTraces
    };

    std::array<bool, numTraces> traces { true, false, true, true, true, false, true };
    bool paused = false;
    double pausedAt = -1.0, pausedFor = 0.0; // when the pause under way began (none: under 0), and how long it has been paused in all
    static constexpr float defaultSpeed = 0.5f;
    float speed = defaultSpeed; // from 0 (slowest) to 1

    // A column: each band's level in, out, heard and gain, then what came into the device, in decibels, each the most since the
    // column before (the meters' most since they were last read).
    using Column = std::array<float, 4 * Multiband::numBands + 1>;

    // A tick's column, taken at a moment (by juce::Time::getMillisecondCounterHiRes()): drawn across the time since the one
    // before, so that a tick that came late draws as wide as it lasted.
    void push (const Column& column, double milliseconds)
    {
        // While it is paused no time passes on the picture: its columns go on from where they stopped, the first one after as
        // wide as a tick, not as the pause was long (what the meters gave meanwhile is thrown away).
        if (paused)
        {
            if (pausedAt < 0.0)
                pausedAt = milliseconds;

            return;
        }

        if (pausedAt >= 0.0)
            pausedFor += milliseconds - std::exchange (pausedAt, -1.0);

        milliseconds -= pausedFor;

        // Repainted while what shows changes: a history all alike, silence, say, looks the same scrolled.
        sameInARow = column == columns[(size_t) newest] ? std::min (sameInARow + 1, historySize) : 0;
        newest = (newest + 1) % historySize;
        columns[(size_t) newest] = column;
        times[(size_t) newest] = milliseconds;

        if (sameInARow < historySize)
            repaint();
    }

    // The loudest of a value of the columns taken, each with a time.
    float getLoudest (size_t value) const
    {
        auto loudest = -120.0f;

        for (size_t i = 0; i < columns.size(); ++i)
            if (times[i] > 0.0)
                loudest = std::max (loudest, columns[i][value]);

        return loudest;
    }

    // Afresh: silence all along, no column with a time (its editor shown again), so that nothing is drawn across the time
    // nobody looked.
    void clear()
    {
        columns.assign (historySize, getSilence());
        times.assign (historySize, 0.0);
        sameInARow = historySize;
        repaint();
    }

    // How long a pixel across is, in milliseconds: a tick's time over as many pixels as the speed gives it.
    double getMillisecondsPerPixel() const { return 1000.0 / DisplayTicker::ticksPerSecond / (1.0 + 3.0 * (double) speed); }

    // Where a column is drawn across: from the column before it to its own moment, in its own coordinates; empty for one never
    // pushed.
    juce::Range<float> getColumnSpan (int ago) const
    {
        const auto at = (size_t) ((newest - ago + historySize) % historySize);
        const auto before = (size_t) ((newest - ago - 1 + 2 * historySize) % historySize);

        if (times[at] <= 0.0)
            return {};

        const auto xFor = [this] (double milliseconds)
        { return getArea().getRight() - (float) ((times[(size_t) newest] - milliseconds) / getMillisecondsPerPixel()); };
        return { xFor (times[before] > 0.0 ? times[before] : times[at]), xFor (times[at]) };
    }

    // The track the selected band hears through its Key, which its heard trace shows in its colour and names; none while it
    // hears itself (or what comes in, with no track picked).
    void setKey (const juce::String& name, TrackColourKey colour)
    {
        if (name == keyName && colour == keyColour)
            return;

        keyName = name;
        keyColour = colour;
        repaint();
    }

    juce::String getKeyName() const { return keyName; }

    juce::Rectangle<float> getArea() const { return getLocalBounds().toFloat().reduced (1.0f); }
    float yForDecibels (float decibels) const
    {
        return getArea().getBottom() - DynamicsCurve::getShareForDecibels (decibels) * getArea().getHeight();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());
        paintTraces (g, p);

        // The levels' scale down the right, as on the curve: a line every 6 dB, the 0 dB line stronger, numbered every 12.
        const auto area = getArea();
        g.setFont (juce::FontOptions (TextSize::small));

        for (auto decibels = -42.0f; decibels < 12.0f; decibels += DynamicsCurve::gridDecibels)
        {
            const auto y = yForDecibels (decibels);
            const auto isZero = std::abs (decibels) < 1.0f;
            g.setColour (p.text.withAlpha (isZero ? GraphTint::zeroLine : GraphTint::grid));
            g.drawHorizontalLine (juce::roundToInt (y), area.getX(), area.getRight());

            if (std::abs (std::remainder (decibels, DynamicsCurve::numberedDecibels)) < 1.0f)
            {
                g.setColour (p.textMuted);
                g.drawText (juce::String ((int) decibels), juce::Rectangle<float> (area.getRight() - 28.0f, y - 7.0f, 24.0f, 14.0f),
                            juce::Justification::centredRight);
            }
        }
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        paused = ! paused; // a click pauses it, another goes on
        repaint();
    }

private:
    MultibandEditor& editor;
    std::vector<Column> columns;
    std::vector<double> times;                // each column's moment, 0 for none
    int newest = 0, sameInARow = historySize; // how many columns in a row came in alike: at first, all of them
    juce::String keyName;
    TrackColourKey keyColour {};

    static Column getSilence()
    {
        Column silence {};
        silence.fill (-120.0f);

        for (int band = 0; band < Multiband::numBands; ++band)
            silence[(size_t) band * 4 + 3] = 0.0f; // no reduction

        return silence;
    }

    void paintTraces (juce::Graphics& g, const Palette& p)
    {
        const auto area = getArea();
        const auto band = editor.selectedBand;
        const auto colour = getBandColour (band);

        // A trace's path, newest at the right, each column across the time it covers at its value, as far back as it shows.
        const auto trace = [&] (auto valueOf, bool filled)
        {
            juce::Path path;
            auto started = false;
            auto leftmost = area.getRight();

            for (int i = 0; i < historySize; ++i)
            {
                const auto span = getColumnSpan (i);

                if (span.isEmpty() && i > 0)
                    break;

                const auto& column = columns[(size_t) ((newest - i + historySize) % historySize)];
                const auto y = yForDecibels (valueOf (column));
                const auto right = span.isEmpty() ? area.getRight() : span.getEnd();
                const auto left = std::max (area.getX(), span.isEmpty() ? right : span.getStart());

                if (! started)
                    path.startNewSubPath (right, filled ? area.getBottom() : y);

                started = true;
                path.lineTo (right, y);
                path.lineTo (left, y);
                leftmost = left;

                if (left <= area.getX())
                    break;
            }

            if (filled && started)
            {
                path.lineTo (leftmost, area.getBottom());
                path.closeSubPath();
            }

            return path;
        };

        const auto b = (size_t) band * 4;

        if (traces[mainInput])
        {
            g.setColour (p.text.withAlpha (GraphTint::spectrumFill));
            g.fillPath (trace ([] (const Column& c) { return c.back(); }, true));
        }

        if (traces[bandInput])
        {
            g.setColour (colour.withAlpha (GraphTint::spectrumFill));
            g.fillPath (trace ([b] (const Column& c) { return c[b]; }, true));
        }

        if (traces[bandOutput])
        {
            g.setColour (colour.withAlpha (GraphTint::partCurve * 2.0f));
            g.fillPath (trace ([b] (const Column& c) { return c[b + 1]; }, true));
        }

        // What its compressor hears: the key, in its track's colour and named, while it hears one.
        if (traces[heard])
        {
            const auto heardOf = [b] (const Column& c) { return c[b + 2]; };

            if (keyName.isNotEmpty())
            {
                const auto hue = getTrackHue (keyColour, *this);
                g.setColour (hue.withAlpha (GraphTint::partCurve));
                g.fillPath (trace (heardOf, true));
                g.setColour (hue);
                g.strokePath (trace (heardOf, false), juce::PathStrokeType (1.5f));
                g.setFont (juce::FontOptions (TextSize::small));
                g.drawText (keyName, area.reduced ((float) Space::xs).toNearestInt(), juce::Justification::bottomLeft, true);
            }
            else
            {
                g.setColour (p.modulation);
                g.strokePath (trace (heardOf, false), juce::PathStrokeType (1.5f));
            }
        }

        if (traces[allGains])
        {
            for (int other = 0; other < Multiband::numBands; ++other)
            {
                const auto o = (size_t) other * 4;
                g.setColour (getBandColour (other));
                g.strokePath (trace ([o] (const Column& c) { return -c[o + 3]; }, false), juce::PathStrokeType (1.0f));
            }
        }

        if (traces[gain])
        {
            g.setColour (p.text);
            g.strokePath (trace ([b] (const Column& c) { return -c[b + 3]; }, false), juce::PathStrokeType (1.5f));
        }

        // The band's pre and post gains, as level marks.
        if (traces[levels])
        {
            const auto pre = editor.values[(size_t) Multiband::getBandParameter (band, Multiband::pre)];
            const auto post = editor.values[(size_t) Multiband::getBandParameter (band, Multiband::post)];
            g.setColour (getBandColour (6)); // purple
            g.drawHorizontalLine (juce::roundToInt (yForDecibels (pre)), area.getX(), area.getRight());
            g.setColour (getBandColour (5)); // blue
            g.drawHorizontalLine (juce::roundToInt (yForDecibels (post)), area.getX(), area.getRight());
        }

        if (paused)
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::small));
            g.drawText (words::multibandEditor::texts::paused, area.reduced (Space::s).toNearestInt(), juce::Justification::topLeft);
        }
    }
};

//==============================================================================
namespace
{
    // The traces Monitor shows, each switched in its menu, in Analysis::Trace's order.
    namespace traceWords = words::multibandEditor::traces;
    constexpr text::Text traceNames[] = {
        traceWords::in,       traceWords::bandIn,          traceWords::out, traceWords::heard, traceWords::gain,
        traceWords::allGains, traceWords::inputOutputGains
    };
} // namespace

// Monitor, over its tools: the menu of its traces, and its speed.
class MultibandEditor::MonitorPart : public juce::Component
{
public:
    explicit MonitorPart (MultibandEditor& e)
        : editor (e)
    {
        setTitle (words::multibandEditor::titles::monitor);
        addAndMakeVisible (*editor.analysis);

        setButtonIntent (tracesButton, ButtonIntent::toggle);
        tracesButton.setTooltip (words::multibandEditor::tooltips::whichTracesMonitorShows);
        tracesButton.onClick = [this]
        { editor.getTracesMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tracesButton)); };
        addAndMakeVisible (tracesButton);

        speed.setRange (0.0, 1.0);
        speed.setValue (editor.analysis->speed, juce::dontSendNotification);
        speed.setTooltip (words::multibandEditor::tooltips::howFastMonitorScrolls);
        speed.onValueChange = [this] { editor.analysis->speed = (float) speed.getValue(); };
        addAndMakeVisible (speed);
        speedName.setFont (juce::FontOptions (TextSize::small));
        speedName.setJustificationType (juce::Justification::centredRight);
        speedName.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (speedName);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto tools = area.removeFromBottom (rowHeight);
        area.removeFromBottom (Space::xs);
        editor.analysis->setBounds (area);

        tracesButton.setBounds (tools.removeFromLeft (std::min (tools.getWidth() / 2, tracesWidth)));
        tools.removeFromLeft (Space::s);

        // The speed in what is left, named where there is room.
        const auto nameWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (speedName.getFont(), speedName.getText()));
        speedName.setVisible (tools.getWidth() >= nameWidth + Space::s + minimumSpeedWidth);

        if (speedName.isVisible())
            speedName.setBounds (tools.removeFromLeft (nameWidth + Space::s));

        speed.setBounds (tools.reduced (Space::xs, 0));
    }

private:
    static constexpr int tracesWidth = 72, minimumSpeedWidth = 48;

    MultibandEditor& editor;
    juce::TextButton tracesButton { words::multibandEditor::texts::traces };
    // A base control, as every slider is: the wheel turns it only in a turn of the wheel begun on it (WheelLatch), never as
    // the view it is in scrolls it under the pointer, and a double-click puts the speed back.
    ValueSlider speed { juce::Slider::LinearHorizontal, words::multibandEditor::titles::speed, Analysis::defaultSpeed };
    juce::Label speedName { {}, words::multibandEditor::texts::speed };
};

//==============================================================================
// The bands across the spectrum, as Maximus's Bands view and FabFilter Pro-MB's display show them: each as high as its level
// (its Output), between the crossovers, with the spectrum of what the multiband plays over them and the low cut's edge at the
// left; the crossovers' slopes in the top corners. A crossover or the low cut's edge drags left or right, a band up or down
// for its level, each one undo step; a click on a band shows it, a double-click puts what is under the pointer back where it
// started. Under the pointer, what a drag moves lights up, the pointer shows which way it goes, and the tooltip, which the hint
// bar shows, says what it does (the owner, 2026-11-10: "it should be obvious that you are able to do this gesture").
class MultibandEditor::BandsGraph : public juce::Component,
                                    public juce::TooltipClient
{
public:
    BandsGraph (MultibandEditor& e, ChoiceButtons& low, ChoiceButtons& high)
        : editor (e),
          lowSlope (low),
          highSlope (high)
    {
        setTitle (words::multibandEditor::titles::bands);
        setDescription (words::multibandEditor::descriptions::theLowMidAnd);
        addAndMakeVisible (lowSlope);
        addAndMakeVisible (highSlope);

        const auto& post = getInfo (Multiband::getBandParameter (Multiband::low, Multiband::post));
        lowestLevel = post.minimum;
        highestLevel = post.maximum;

        // Escape: as it was, and a click no more (it shows no band as the mouse goes up).
        drag.onCancelled = [this]
        {
            moved = false;
            editor.refresh();
            repaint();
        };

        // What each target moves, for every graph's grammar: a double-click puts it back, a right-click shows its menu.
        for (const auto target : allTargets)
            handles[(size_t) indexOf (target)] = getParameterOf (editor.device, getParameter (target));

        drag.makeHandles = [this] { return makeHandles(); };
    }

    // The editor's values read: where they moved the crossovers, the low cut or a band's level, their handles with them.
    void valuesRead()
    {
        std::array<float, allTargets.size()> now {};

        for (const auto target : allTargets)
            now[(size_t) indexOf (target)] = valueOf (getParameter (target));

        if (now != placed)
        {
            placed = now;
            drag.handlesChanged();
        }
    }

    graph::SpectrumTrace spectrum;

    juce::Rectangle<float> getArea() const { return getLocalBounds().toFloat().reduced (1.0f); }
    graph::FrequencyAxis getFrequencies() const { return { getArea() }; }

    // A band's level, from the lowest at the bottom to the highest at the top, 0 dB in the middle.
    float yForLevel (float decibels) const
    {
        const auto area = getArea();
        return area.getBottom() - juce::jlimit (0.0f, 1.0f, (decibels - lowestLevel) / (highestLevel - lowestLevel)) * area.getHeight();
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    void resized() override
    {
        // The low crossover's slope at the left, the high one's at the right.
        const auto area = getArea().toNearestInt().reduced (Space::xs);
        lowSlope.setBounds (area.getX(), area.getY(), slopeWidth, slopeHeight);
        highSlope.setBounds (area.getRight() - slopeWidth, area.getY(), slopeWidth, slopeHeight);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto area = getArea();
        const auto axis = getFrequencies();
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

        // The levels' lines: 0 dB, and every 12 dB.
        for (auto level = lowestLevel + 12.0f; level < highestLevel; level += 12.0f)
        {
            g.setColour (p.text.withAlpha (juce::approximatelyEqual (level, 0.0f) ? GraphTint::zeroLine : GraphTint::grid));
            g.drawHorizontalLine (juce::roundToInt (yForLevel (level)), area.getX(), area.getRight());
        }

        graph::paintFrequencyGrid (g, p, axis, true);

        // What the low cut takes away, faint, from the left.
        const auto cutX = getLowCutX();

        if (cutX > area.getX())
        {
            g.setColour (p.text.withAlpha (GraphTint::grid));
            g.fillRect (area.withRight (cutX));
        }

        // Each band as high as its level, in its colour, the band shown stronger and one that doesn't sound (muted, off, or
        // soloed out) faint; its top, which a drag moves, lit under the pointer, as wide as a lit line in the text colour.
        auto soloed = false;

        for (int band = Multiband::low; band <= Multiband::high; ++band)
            soloed = soloed || (devices::isOn (valueOf (Multiband::getSoloParameter (band))) && ! isOff (band));

        for (int band = Multiband::low; band <= Multiband::high; ++band)
        {
            const auto [left, right] = getSpan (band);
            const auto mode = devices::choice<Multiband::Mode> (valueOf (Multiband::getBandParameter (band, Multiband::mode)));
            const auto silent = mode == Multiband::Mode::muted || isOff (band)
                                || (soloed && ! devices::isOn (valueOf (Multiband::getSoloParameter (band))));
            const auto top = yForLevel (valueOf (Multiband::getBandParameter (band, Multiband::post)));
            const auto colour = getBandColour (band);
            g.setColour (colour.withAlpha (silent                        ? GraphTint::spectrumFill
                                           : band == editor.selectedBand ? GraphTint::partCurve * 1.6f
                                                                         : GraphTint::partCurve));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (left, top, right, area.getBottom()));

            const auto lit = isHot ({ Target::Kind::level, band });
            const auto thickness = lit ? GraphTint::litWidth : GraphTint::handleOutline;
            g.setColour (lit ? p.text : silent ? colour.withAlpha (GraphTint::partOff) : colour);
            g.fillRect (juce::Rectangle<float> (left, top - thickness / 2.0f, right - left, thickness));
        }

        // What it plays, over them.
        spectrum.paint (g, axis, graph::SpectrumTrace::getLevels (area), p.text.withAlpha (GraphTint::spectrumFill),
                        p.text.withAlpha (GraphTint::spectrumLine));

        // The low cut's edge and the crossovers, which drags move: lit under the pointer, as wide as a lit line in the text
        // colour.
        const auto paintEdge = [&] (float x, bool lit)
        {
            const auto width = lit ? GraphTint::litWidth : 1.0f;
            g.setColour (lit ? p.text : p.text.withAlpha (GraphTint::marker));
            g.fillRect (juce::Rectangle<float> (x - width / 2.0f, area.getY(), width, area.getHeight()));
        };

        const auto lowCutHot = isHot ({ Target::Kind::lowCut, 0 });

        if (cutX > area.getX() + 0.5f || lowCutHot)
            paintEdge (cutX, lowCutHot);

        paintEdge (getSpan (Multiband::low).second, isHot ({ Target::Kind::crossover, 0 }));
        paintEdge (getSpan (Multiband::mid).second, isHot ({ Target::Kind::crossover, 1 }));

        // What the pointer is over, or is dragged, between the slopes: the graph's own words for it.
        if (const auto lit = drag.getLit())
            graph::paintReadout (
                g, p, area.withTrimmedLeft ((float) (slopeWidth + Space::xs)).withTrimmedRight ((float) (slopeWidth + Space::xs)),
                describe (allTargets[(size_t) *lit]), juce::Justification::centredTop);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        moved = false;

        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
            drag.take (*handle); // from its value set by hand
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        // A press becomes a drag once it moves a little, so that a click shows its band and changes nothing.
        const auto dragged = getDragged();

        if (! dragged.has_value() || ! drag.isTaken() || ! e.mouseWasDraggedSinceMouseDown())
            return;

        moved = true;
        const auto& info = getInfo (getParameter (*dragged));

        if (dragged->kind == Target::Kind::level)
        {
            // Up or down from where it was, as far as the pointer moved.
            const auto perPixel = (highestLevel - lowestLevel) / std::max (1.0f, getArea().getHeight());
            drag.set (0, devices::constrain (info, drag.getStart (0) - drag.getMoved (e).y * perPixel));
        }
        else
        {
            // Sideways from where it was, as far as the pointer moved: an edge taken a little off it doesn't jump to the pointer.
            drag.moveAlong (
                0, drag.getMoved (e).x, [this] (float hertz) { return getFrequencies().xFor (hertz); },
                [this, &info] (float x) { return devices::constrain (info, (float) getFrequencies().frequencyAt (x)); });
        }

        editor.refresh();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        const auto target = getDragged();
        drag.end();

        // A click on a band shows its curve and controls.
        if (target.has_value() && target->kind == Target::Kind::level && ! moved)
            editor.selectBand (target->index);

        moved = false;
    }

private:
    // What a press takes: the low cut's edge, a crossover (0, the low one) or a band's level.
    struct Target
    {
        enum class Kind
        {
            lowCut,
            crossover,
            level
        };

        Kind kind = Kind::level;
        int index = 0;

        bool operator== (const Target&) const = default;
    };

    // The low cut, the two crossovers, then the three bands' levels, in indexOf()'s order.
    static constexpr std::array<Target, 6> allTargets { Target { Target::Kind::lowCut, 0 },
                                                        Target { Target::Kind::crossover, 0 },
                                                        Target { Target::Kind::crossover, 1 },
                                                        Target { Target::Kind::level, Multiband::low },
                                                        Target { Target::Kind::level, Multiband::mid },
                                                        Target { Target::Kind::level, Multiband::high } };

    MultibandEditor& editor;
    ChoiceButtons &lowSlope, &highSlope;
    float lowestLevel = -24.0f, highestLevel = 24.0f;
    std::array<ParameterHandle, allTargets.size()> handles; // what each target moves, by indexOf()
    graph::HandleDrag drag { *this };                       // after them
    std::array<float, allTargets.size()> placed {};         // their values, as their handles were placed by them
    bool moved = false;                                     // the press has become a drag

    float valueOf (int index) const { return editor.values[(size_t) index]; }

    bool isOff (int band) const
    {
        return devices::choice<Multiband::Mode> (valueOf (Multiband::getBandParameter (band, Multiband::mode))) == Multiband::Mode::off;
    }

    devices::DeviceParameter getParameter (Target target) const
    {
        switch (target.kind)
        {
            case Target::Kind::lowCut:
                return Multiband::lowCut;

            case Target::Kind::crossover:
                return target.index == 0 ? Multiband::lowFrequency : Multiband::highFrequency;

            case Target::Kind::level:
                break;
        }

        return Multiband::getBandParameter (target.index, Multiband::post);
    }

    // The low cut, the two crossovers, then the three bands' levels.
    static int indexOf (Target target)
    {
        switch (target.kind)
        {
            case Target::Kind::lowCut:
                return 0;

            case Target::Kind::crossover:
                return 1 + target.index;

            case Target::Kind::level:
                break;
        }

        return 3 + target.index;
    }

    bool isHot (Target target) const { return drag.isLit (indexOf (target)); }

    std::optional<Target> getDragged() const
    {
        const auto id = drag.getDragged();
        return id.has_value() ? std::optional<Target> (allTargets[(size_t) *id]) : std::nullopt;
    }

    // A band's edges, at the crossovers, the high one never left of the low one, as the multiband splits them.
    std::pair<float, float> getSpan (int band) const
    {
        const auto area = getArea();
        const auto axis = getFrequencies();
        const auto within = [&area] (float x) { return juce::jlimit (area.getX(), area.getRight(), x); };
        const auto low = within (axis.xFor (valueOf (Multiband::lowFrequency)));
        const auto high = std::max (low, within (axis.xFor (valueOf (Multiband::highFrequency))));

        if (band == Multiband::low)
            return { area.getX(), low };

        return band == Multiband::mid ? std::pair { low, high } : std::pair { high, area.getRight() };
    }

    float getLowCutX() const
    {
        return juce::jlimit (getArea().getX(), getArea().getRight(), getFrequencies().xFor (valueOf (Multiband::lowCut)));
    }

    // Under the pointer, within the bands: a crossover's line near it, the nearest (of two as near, the high one); then the low
    // cut's edge; else the band it is over (on a crossover, the band below it). The pointer shows which way a drag there goes,
    // what is under it lights up, and the tooltip, which the hint bar shows, says what it is and what it does.
    std::vector<graph::Handle> makeHandles()
    {
        const auto area = getArea();
        const auto handleOf = [this, area] (Target target)
        {
            return graph::Handle { .id = indexOf (target),
                                   .parameters = { &handles[(size_t) indexOf (target)] },
                                   .within = area,
                                   .cursor = juce::MouseCursor::LeftRightResizeCursor,
                                   .tooltip = [this, target] { return describeGesture (target); } };
        };

        std::vector<graph::Handle> shown;
        shown.reserve (allTargets.size());

        for (const auto band : { Multiband::high, Multiband::mid, Multiband::low })
        {
            const auto [left, right] = getSpan (band);
            auto level = handleOf ({ Target::Kind::level, band });
            level.shape = graph::Handle::Shape::area;
            level.across = { left, right };
            level.cursor = juce::MouseCursor::UpDownResizeCursor;
            level.fieldAtPointer = true; // a value typed opens where the band was taken
            shown.push_back (std::move (level));
        }

        auto lowCut = handleOf ({ Target::Kind::lowCut, 0 });
        lowCut.shape = graph::Handle::Shape::verticalLine;
        lowCut.at.x = getLowCutX();
        lowCut.reach = GraphTint::grabDistance * 0.5f; // a line's, as every graph's: half a dot's
        lowCut.rank = 1;
        shown.push_back (std::move (lowCut));

        for (int crossover = 0; crossover < 2; ++crossover)
        {
            auto line = handleOf ({ Target::Kind::crossover, crossover });
            line.shape = graph::Handle::Shape::verticalLine;
            line.at.x = getSpan (crossover).second;
            line.reach = GraphTint::grabDistance * 0.5f;
            line.rank = 2;
            shown.push_back (std::move (line));
        }

        return shown;
    }

    // What a target is and what a drag of it does.
    juce::String describeGesture (Target target) const
    {
        const auto value = valueOf (getParameter (target));

        switch (target.kind)
        {
            case Target::Kind::lowCut:
                return words::multibandEditor::gestures::lowCut (graph::formatFrequency (value));

            case Target::Kind::crossover:
                return target.index == 0 ? words::multibandEditor::gestures::lowCrossover (graph::formatFrequency (value))
                                         : words::multibandEditor::gestures::highCrossover (graph::formatFrequency (value));

            case Target::Kind::level:
                break;
        }

        return words::multibandEditor::gestures::level (bandNamesInSentence[target.index], graph::formatDecibels (value));
    }

    // What the pointer is over, with its value: "Low/Mid 120 Hz", "Mid +2.0 dB".
    juce::String describe (Target target) const
    {
        const auto value = valueOf (getParameter (target));

        switch (target.kind)
        {
            case Target::Kind::lowCut:
                return words::multibandEditor::readouts::lowCut (graph::formatFrequency (value));

            case Target::Kind::crossover:
                return target.index == 0 ? words::multibandEditor::readouts::lowCrossover (graph::formatFrequency (value))
                                         : words::multibandEditor::readouts::highCrossover (graph::formatFrequency (value));

            case Target::Kind::level:
                break;
        }

        return words::multibandEditor::readouts::level (bandNames[target.index], graph::formatDecibels (value));
    }
};

//==============================================================================
// The bands' part: the graph, over its knobs, always together.
class MultibandEditor::BandsPart : public juce::Component
{
public:
    BandsPart (BandsGraph& g, ParameterControls& k)
        : picture (g),
          knobs (k)
    {
        addAndMakeVisible (picture);
        addAndMakeVisible (knobs);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        knobs.setBounds (area.removeFromBottom (knobs.getPreferredHeight()));
        area.removeFromBottom (Space::xs);
        picture.setBounds (area);
    }

private:
    BandsGraph& picture;
    ParameterControls& knobs;
};

//==============================================================================
// The Sidechain part: the key's picker at its top (with a project's context), its cuts and Listen, and which bands hear it.
// Listen plays the key, as the bands hear it through its cuts, instead of the sound, while it is on and shows
// (Multiband::listenToKey(), which the refresh asks for again and again), as the compressor's does.
class MultibandEditor::SidechainPart : public juce::Component
{
public:
    SidechainPart (MultibandEditor& editor, ParameterControls& c, ProjectContext* context, DeviceID id)
        : cuts (c)
    {
        setTitle (words::multibandEditor::titles::sidechain);

        if (context != nullptr && id.isValid())
        {
            picker = std::make_unique<SidechainButton> (*context, id);
            picker->onChange = [&editor] { editor.refresh(); };
            addAndMakeVisible (*picker);
        }

        setButtonIntent (listen, ButtonIntent::toggle);
        listen.setTitle (words::multibandEditor::titles::listen);
        listen.setTooltip (words::multibandEditor::tooltips::playsTheSidechainAs);
        listen.setClickingTogglesState (true);
        addAndMakeVisible (cuts);
        addAndMakeVisible (listen);

        listeners.setFont (juce::FontOptions (TextSize::small));
        listeners.setJustificationType (juce::Justification::topLeft);
        listeners.setInterceptsMouseClicks (false, false);
        setThemeColour (listeners, juce::Label::textColourId, &Palette::textMuted);
        addAndMakeVisible (listeners);
    }

    void showSource (const SidechainChoice& source)
    {
        if (picker != nullptr)
            picker->show (source);
    }

    void showListeners (const juce::String& text) { listeners.setText (text, juce::dontSendNotification); }

    void resized() override
    {
        auto area = getLocalBounds();

        if (picker != nullptr)
        {
            picker->setBounds (area.removeFromTop (controlHeight));
            area.removeFromTop (Space::xs);
        }

        // Listen beside the cuts where there is room, else under them.
        const auto cutsWidth = cuts.getPreferredWidth(), cutsHeight = cuts.getPreferredHeight();

        if (area.getWidth() >= cutsWidth + Space::s + listenWidth)
        {
            auto row = area.removeFromTop (cutsHeight);
            cuts.setBounds (row.removeFromLeft (cutsWidth));
            row.removeFromLeft (Space::s);
            listen.setBounds (row.removeFromLeft (listenWidth).withSizeKeepingCentre (listenWidth, controlHeight));
        }
        else
        {
            cuts.setBounds (area.removeFromTop (cutsHeight).withSizeKeepingCentre (std::min (area.getWidth(), cutsWidth), cutsHeight));
            area.removeFromTop (Space::xs);
            listen.setBounds (area.removeFromTop (controlHeight));
        }

        area.removeFromTop (Space::xs);
        listeners.setBounds (area.removeFromTop (std::min (area.getHeight(), 3 * getLabelHeight())));
    }

    std::unique_ptr<SidechainButton> picker;
    juce::TextButton listen { words::multibandEditor::texts::listen };

private:
    ParameterControls& cuts;
    juce::Label listeners;
};

//==============================================================================
// The band's part: the band tabs (and the Sidechain's, where that part doesn't show beside); down its left, the band's curve,
// square, under its tools (and Monitor's switch, where Monitor doesn't show beside), then its mode and its switches; its knobs
// beside them, or Monitor in their place while its switch is on; Monitor beside them where there is room, then the Sidechain
// part. Only the selected band's controls show.
class MultibandEditor::BandPanel : public juce::Component
{
public:
    // A band's controls.
    struct Band
    {
        ChoiceButtons* mode = nullptr;
        std::array<juce::TextButton*, 2> switches {}; // Solo and Key; the master's Key and Hears Mid
        ParameterControls* knobs = nullptr;           // Input, Width, Drive and Ceiling; Attack, Release, Hold and Slow Release
        ParameterControls* boxes = nullptr;           // the curve boxes
        juce::Component* detection = nullptr;         // Peak or RMS, named
        ParameterControls* post = nullptr;            // the master's

        std::vector<juce::Component*> getAll() const
        {
            std::vector<juce::Component*> all { mode, switches[0], switches[1], knobs, boxes, detection };

            if (post != nullptr)
                all.push_back (post);

            return all;
        }
    };

    // Its widths: the least, the dock's; and where there is room, Monitor and the Sidechain part beside the band.
    static constexpr int leastWidth = curveLeast + Space::s + gridLeast;
    static constexpr int preferredWidth = curveWide + Space::s + gridMost + columnGap + monitorWidth + columnGap + sidechainWidth;

    static int getPreferredHeight()
    {
        return rowHeight + Space::xs + 3 * ParameterControls::getCellHeight (ParameterControls::Size::compact);
    }

    BandPanel (MultibandEditor& e, DynamicsCurve& c, MonitorPart& m, SidechainPart& s)
        : editor (e),
          curve (c),
          tools (c),
          monitor (m),
          sidechain (s)
    {
        setTitle (words::multibandEditor::titles::band);

        for (int band = 0; band < Multiband::numBands; ++band)
        {
            auto& tab = *tabs.add (std::make_unique<juce::TextButton> (bandNames[band]));
            tab.setClickingTogglesState (true);
            tab.setRadioGroupId (tabGroup);
            tab.setColour (juce::TextButton::buttonOnColourId, getBandColour (band)); // its line's, in front
            setButtonRole (tab, ButtonRole::tab);                                     // it shows a band's controls
            tab.setTooltip (band == Multiband::master ? juce::String (words::multibandEditor::tabTips::master)
                                                      : juce::String (words::multibandEditor::tabTips::ofBand (bandNames[band])));
            tab.onClick = [this, band] { editor.selectBand (band); };
            addAndMakeVisible (tab);
        }

        sidechainTab.setClickingTogglesState (true);
        sidechainTab.setRadioGroupId (tabGroup);
        setButtonRole (sidechainTab, ButtonRole::tab);
        sidechainTab.setTooltip (words::multibandEditor::tooltips::showsTheSidechainPart);
        sidechainTab.onClick = [this] { showSidechain (true); };
        addChildComponent (sidechainTab);

        setButtonIntent (monitorButton, ButtonIntent::toggle);
        monitorButton.setClickingTogglesState (true);
        monitorButton.setTooltip (words::multibandEditor::tooltips::monitorShowsTheBands);
        monitorButton.onClick = [this] { showMonitor (monitorButton.getToggleState()); };
        addChildComponent (monitorButton);

        addAndMakeVisible (curve);
        addAndMakeVisible (tools);
        addChildComponent (monitor);
        addChildComponent (sidechain);
    }

    void addBand (int band, const Band& added)
    {
        bands[(size_t) band] = added;

        for (auto* control : added.getAll())
            addChildComponent (control);
    }

    void show (int band)
    {
        selected = band;
        showingSidechain = false;
        resized();
    }

    void showSidechain (bool shown)
    {
        showingSidechain = shown;
        resized();
    }

    void showMonitor (bool shown)
    {
        showingMonitor = shown;
        monitorButton.setToggleState (shown, juce::dontSendNotification);
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        monitorBeside = area.getWidth() >= leastWidth + columnGap + monitorLeast;
        sidechainBeside = area.getWidth() >= leastWidth + columnGap + monitorLeast + columnGap + sidechainWidth;
        const auto sidechainShown = sidechainBeside || showingSidechain;
        const auto bandShown = sidechainBeside || ! showingSidechain;

        layOutTabs (area.removeFromTop (rowHeight));
        area.removeFromTop (Space::xs);

        // The Sidechain part, at the right where there is room, else in the band's place by its tab.
        sidechain.setVisible (sidechainShown);

        if (sidechainBeside)
        {
            sidechain.setBounds (area.removeFromRight (sidechainWidth));
            area.removeFromRight (columnGap);
        }
        else if (sidechainShown)
        {
            sidechain.setBounds (area);
        }

        // The curve as large as the height and the width leave it, narrowed first, then the knobs, to their least.
        const auto besideWidth = monitorBeside ? columnGap + monitorLeast : 0;
        auto curveSide = juce::jlimit (curveLeast, curveMost, area.getHeight() - leftRowsHeight);
        auto gridWidth = gridMost;
        auto over = curveSide + Space::s + gridWidth + besideWidth - area.getWidth();

        if (over > 0)
        {
            const auto fromCurve = std::min (over, curveSide - curveLeast);
            curveSide -= fromCurve;
            over -= fromCurve;
        }

        if (over > 0)
            gridWidth = std::max (gridLeast, gridWidth - over);

        if (! monitorBeside)
            gridWidth = std::max (0, area.getWidth() - curveSide - Space::s); // the knobs, or Monitor, take the rest

        auto left = area.removeFromLeft (curveSide);
        area.removeFromLeft (Space::s);
        auto gridArea = area.removeFromLeft (gridWidth);
        area.removeFromLeft (columnGap);

        // The curve's tools, and Monitor's switch where Monitor can't show beside the knobs (Freeze and Snap then in the
        // curve's menu).
        auto toolbar = left.removeFromTop (rowHeight);
        left.removeFromTop (Space::xs);
        tools.setCompact (! monitorBeside);
        tools.setBounds (toolbar.removeFromLeft (std::min (toolbar.getWidth(), tools.getPreferredWidth())));
        monitorButton.setVisible (bandShown && ! monitorBeside);

        if (! monitorBeside)
        {
            toolbar.removeFromLeft (Space::xs);
            monitorButton.setBounds (
                toolbar.removeFromRight (std::min (toolbar.getWidth(), monitorButton.getBestWidthForHeight (rowHeight))));
        }

        curve.setBounds (left.removeFromTop (curveSide)); // square
        left.removeFromTop (Space::xs);
        const auto modeArea = left.removeFromTop (2 * rowHeight);
        left.removeFromTop (Space::xs);
        const auto switchesArea = left.removeFromTop (rowHeight);
        curve.setVisible (bandShown);
        tools.setVisible (bandShown);

        // Monitor beside the knobs, or in their place while its switch is on.
        const auto monitorShown = bandShown && (monitorBeside || showingMonitor);
        const auto gridShown = bandShown && (monitorBeside || ! showingMonitor);
        monitor.setVisible (monitorShown);
        monitor.setBounds (monitorBeside ? area : gridArea);

        for (int b = 0; b < Multiband::numBands; ++b)
        {
            const auto& band = bands[(size_t) b];

            if (band.mode == nullptr) // not added yet
                continue;

            const auto isSelected = b == selected;

            for (auto* control : band.getAll())
                control->setVisible (bandShown && isSelected);

            for (auto* control : std::initializer_list<juce::Component*> { band.knobs, band.boxes, band.detection, band.post })
                if (control != nullptr)
                    control->setVisible (gridShown && isSelected);

            if (! isSelected)
                continue;

            band.mode->setBounds (modeArea);
            layOutSwitches (switchesArea, band.switches);

            // The knobs in two rows, then the curve boxes, Peak or RMS and the master's Output.
            const auto cellHeight = ParameterControls::getCellHeight (ParameterControls::Size::compact);
            const auto cell = gridArea.getWidth() / 4;
            auto rows = gridArea;
            band.knobs->setBounds (rows.removeFromTop (2 * cellHeight));
            auto last = rows.removeFromTop (cellHeight);
            band.boxes->setBounds (last.removeFromLeft (2 * cell));
            band.detection->setBounds (last.removeFromLeft (cell));

            if (band.post != nullptr)
                band.post->setBounds (last.removeFromLeft (cell));
        }
    }

    juce::OwnedArray<juce::TextButton> tabs;
    juce::TextButton sidechainTab { words::multibandEditor::texts::sidechain }, monitorButton { words::multibandEditor::texts::monitor };

private:
    static constexpr int tabGroup = 1;

    MultibandEditor& editor;
    DynamicsCurve& curve;
    DynamicsCurveTools tools;
    MonitorPart& monitor;
    SidechainPart& sidechain;
    std::array<Band, Multiband::numBands> bands {};
    int selected = Multiband::master;
    bool showingSidechain = false, showingMonitor = false; // by their tab and switch, where they don't show beside
    bool sidechainBeside = false, monitorBeside = false;

    // The band tabs, page tabs (paintTab()), each as wide as its name, then the Sidechain's after a gap where it has one: all
    // narrowed alike where the row is narrower.
    void layOutTabs (juce::Rectangle<int> row)
    {
        sidechainTab.setVisible (! sidechainBeside);
        std::vector<juce::TextButton*> shown (tabs.begin(), tabs.end());

        if (! sidechainBeside)
            shown.push_back (&sidechainTab);

        std::vector<int> widths;
        auto total = 0;

        for (auto* tab : shown)
        {
            widths.push_back (tab->getBestWidthForHeight (row.getHeight()));
            total += widths.back();
        }

        const auto gap = sidechainBeside ? 0 : Space::s;
        const auto room = std::max (1, row.getWidth() - gap);

        for (size_t i = 0; i < shown.size(); ++i)
        {
            if (shown[i] == &sidechainTab)
                row.removeFromLeft (gap);

            shown[i]->setBounds (row.removeFromLeft (total > room ? widths[i] * room / total : widths[i]));
        }

        const auto sidechainTabOn = showingSidechain && ! sidechainBeside;

        for (int band = 0; band < tabs.size(); ++band)
            tabs[band]->setToggleState (! sidechainTabOn && band == selected, juce::dontSendNotification);

        sidechainTab.setToggleState (sidechainTabOn, juce::dontSendNotification);
    }

    // A band's two switches, sharing the row as their texts' widths do.
    static void layOutSwitches (juce::Rectangle<int> row, const std::array<juce::TextButton*, 2>& switches)
    {
        const auto first = switches[0]->getBestWidthForHeight (row.getHeight());
        const auto second = switches[1]->getBestWidthForHeight (row.getHeight());
        const auto room = row.getWidth() - Space::xs;
        switches[0]->setBounds (row.removeFromLeft (room * first / std::max (1, first + second)));
        row.removeFromLeft (Space::xs);
        switches[1]->setBounds (row);
    }
};

//==============================================================================
MultibandEditor::MultibandEditor (const DeviceHandle& handle, ProjectContext* context, DeviceID id)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    parameters = getAllParameters (device, Multiband::info);
    values = getDefaultValues (Multiband::info);
    ui::readValues (parameters, values);

    constexpr auto compact = ParameterControls::Size::compact;

    auto& shownCurve = keep (std::make_unique<DynamicsCurve> (device, values));
    curve = &shownCurve;
    curve->setCurve (Multiband::getBandParameter (selectedBand, Multiband::points), getBandColour (selectedBand));
    curve->onEdit = [this] { refresh(); };
    analysis = &keep (std::make_unique<Analysis> (*this));
    auto& monitorPart = keep (std::make_unique<MonitorPart> (*this));

    // The bands' part: the graph, the crossovers' slopes in its top corners, over its knobs: the low cut, the crossovers and
    // the look-ahead; the bands' levels and their mix.
    const auto makeSlope = [this] (Multiband::Global slopeParameter, const juce::String& gentler,
                                   const juce::String& steeper) -> ChoiceButtons&
    {
        auto& slope = keep (std::make_unique<ChoiceButtons> (device, slopeParameter, ChoiceButtons::Direction::across,
                                                             std::vector<juce::String> { gentler, steeper },
                                                             std::vector<juce::String> { "12", "24" }));
        addControl (slopeParameter, slope);
        return slope;
    };

    auto& shownGraph = keep (std::make_unique<BandsGraph> (
        *this, makeSlope (Multiband::lowSlope, words::multibandEditor::slopes::low12, words::multibandEditor::slopes::low24),
        makeSlope (Multiband::highSlope, words::multibandEditor::slopes::high12, words::multibandEditor::slopes::high24)));
    bandsGraph = &shownGraph;
    auto& bandKnobs =
        makeControls ({ { Multiband::lowCut, words::multibandEditor::texts::lowCut },
                        { Multiband::lowFrequency, words::multibandEditor::texts::lowFreq },
                        { Multiband::highFrequency, words::multibandEditor::texts::highFreq },
                        { Multiband::lmhDelay, words::multibandEditor::texts::lookAhead },
                        { Multiband::getBandParameter (Multiband::low, Multiband::post), words::multibandEditor::texts::low },
                        { Multiband::getBandParameter (Multiband::mid, Multiband::post), words::multibandEditor::texts::mid },
                        { Multiband::getBandParameter (Multiband::high, Multiband::post), words::multibandEditor::texts::high },
                        { Multiband::lmhMix, words::multibandEditor::texts::bandMix } },
                      4);
    auto& bandsPart = keep (std::make_unique<BandsPart> (shownGraph, bandKnobs));

    // The Sidechain part.
    auto& cuts = makeControls ({ { Multiband::keyLowCut, words::multibandEditor::texts::lowCut },
                                 { Multiband::keyHighCut, words::multibandEditor::texts::highCut } },
                               2, compact, getSidechainLabel());
    sidechain = &keep (std::make_unique<SidechainPart> (*this, cuts, context, id));

    // The band's part, and each band's controls in it, by their parameters.
    auto& panel = keep (std::make_unique<BandPanel> (*this, shownCurve, monitorPart, *sidechain));
    bandPanel = &panel;

    const auto makeSwitch = [this] (devices::DeviceParameter parameter, const juce::String& text,
                                    const juce::String& tooltip) -> juce::TextButton&
    {
        auto& made = keep (std::make_unique<ParameterSwitch> (device, parameter, text, tooltip));
        addControl (parameter, made);
        return made;
    };

    const juce::String keyTip (words::multibandEditor::texts::sidechainTheBandsCompressor);

    for (int band = 0; band < Multiband::numBands; ++band)
    {
        BandPanel::Band shown;
        const auto field = [band] (Multiband::BandField f) { return Multiband::getBandParameter (band, f); };
        auto& mode = keep (std::make_unique<ChoiceButtons> (device, field (Multiband::mode), ChoiceButtons::Direction::twoAcross,
                                                            std::vector<juce::String> {
                                                                words::multibandEditor::texts::theBandIsOn,
                                                                words::multibandEditor::texts::theBandsCompressorIs,
                                                                words::multibandEditor::texts::theBandIsSilent,
                                                                band == Multiband::mid || band == Multiband::master
                                                                    ? words::multibandEditor::texts::theBandPassesAs
                                                                    : words::multibandEditor::texts::theBandIsOff,
                                                            }));
        addControl (field (Multiband::mode), mode);
        shown.mode = &mode;

        if (band == Multiband::master)
            shown.switches = { &makeSwitch (field (Multiband::key), getSidechainLabel(), keyTip),
                               &makeSwitch (Multiband::midDrivesMaster, words::multibandEditor::texts::hearsMid,
                                            words::multibandEditor::texts::hearsMidTheMasters) };
        else
            shown.switches = { &makeSwitch (Multiband::getSoloParameter (band), words::multibandEditor::texts::solo,
                                            words::multibandEditor::texts::soloOnlyTheSoloed),
                               &makeSwitch (field (Multiband::key), getSidechainLabel(), keyTip) };

        shown.knobs = &makeControls ({ { field (Multiband::pre), words::multibandEditor::texts::input },
                                       { field (Multiband::stereo), words::multibandEditor::texts::width },
                                       { field (Multiband::saturation), words::multibandEditor::texts::drive },
                                       { field (Multiband::ceiling), words::multibandEditor::texts::ceiling },
                                       { field (Multiband::attack), words::multibandEditor::texts::attack },
                                       { field (Multiband::release), words::multibandEditor::texts::release },
                                       { field (Multiband::sustain), words::multibandEditor::texts::hold },
                                       { field (Multiband::release2), words::multibandEditor::texts::slowRelease } },
                                     4);
        shown.boxes = &makeControls ({ { field (Multiband::curve), words::multibandEditor::texts::curve },
                                       { field (Multiband::releaseCurve), words::multibandEditor::texts::releaseCurve } },
                                     2);

        auto& detection =
            keep (std::make_unique<ChoiceButtons> (device, field (Multiband::detection), ChoiceButtons::Direction::down,
                                                   std::vector<juce::String> { words::multibandEditor::texts::peakTheCompressorHears,
                                                                               words::multibandEditor::texts::rmsTheCompressorHears }));
        addControl (field (Multiband::detection), detection);
        shown.detection = &keep (std::make_unique<NamedControl> (detection, words::multibandEditor::texts::detection));

        if (band == Multiband::master)
            shown.post = &makeControls ({ { field (Multiband::post), words::multibandEditor::texts::output } }, 1);

        panel.addBand (band, shown);
    }

    // The two parts side by side, each whole: in the default dock as narrow as they go, the bands' graph 200 pixels wide and
    // the band's curve 116; wider, the graph and the curve grow, and Monitor and the Sidechain part come beside the band.
    const auto knobsHeight = bandKnobs.getPreferredHeight();
    const DeviceLayout::Part bands { .title = words::multibandEditor::texts::bands,
                                     .content = &bandsPart,
                                     .width = bandsWidth,
                                     .height = bandsGraphHeight + Space::xs + knobsHeight,
                                     .minimumHeight = bandsGraphLeast + Space::xs + knobsHeight,
                                     .grows = true,
                                     .minimumWidth = gridLeast };
    const DeviceLayout::Part band { .title = words::multibandEditor::texts::band,
                                    .content = &panel,
                                    .width = BandPanel::preferredWidth,
                                    .height = BandPanel::getPreferredHeight(),
                                    .minimumHeight = BandPanel::getPreferredHeight(),
                                    .grows = true,
                                    .minimumWidth = BandPanel::leastWidth };
    setParts ({ { bands }, { band } });
    selectBand (selectedBand);

    // The meters' first readings would show what played before the editor opened.
    shownAgain();
}

void MultibandEditor::shownAgain()
{
    // What played while nobody looked isn't shown: the meters and the spectrum start from now, Monitor from its next column.
    if (auto* multiband = device.getProcessor<Multiband>())
    {
        for (int band = 0; band < Multiband::numBands; ++band)
        {
            multiband->getInputMeter (band).take();
            multiband->getOutputMeter (band).take();
            multiband->getHeardMeter (band).take();
            multiband->getReductionMeter (band).take();
        }

        multiband->getMainInputMeter().take();
    }

    if (auto* scope = device.getScope())
        scope->drain();

    shownHeard.fill (-120.0f);
    analysis->clear();
    bandsGraph->spectrum.clear();
    bandsGraph->repaint();
}

float MultibandEditor::getMonitorLoudest() const
{
    return analysis->getLoudest ((size_t) selectedBand * 4);
}

MultibandEditor::~MultibandEditor()
{
    if (auto* scope = device.getScope())
        scope->setListening (false);
}

juce::PopupMenu MultibandEditor::getTracesMenu()
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<MultibandEditor> safeThis (this);

    for (int i = 0; i < Analysis::numTraces; ++i)
        menu.addItem (traceNames[i], true, analysis->traces[(size_t) i],
                      [safeThis, i]
                      {
                          if (safeThis != nullptr)
                          {
                              auto& shown = safeThis->analysis->traces[(size_t) i];
                              shown = ! shown;
                              safeThis->analysis->repaint();
                          }
                      });

    return menu;
}

void MultibandEditor::selectBand (int band)
{
    selectedBand = juce::jlimit (0, Multiband::numBands - 1, band);
    bandPanel->show (selectedBand);
    curve->setCurve (Multiband::getBandParameter (selectedBand, Multiband::points), getBandColour (selectedBand));
    analysis->repaint();
    bandsGraph->repaint();
}

juce::Button& MultibandEditor::getBandButton (int band)
{
    return *bandPanel->tabs[band];
}

DynamicsCurve& MultibandEditor::getCurve() const noexcept
{
    return *curve;
}

juce::Component& MultibandEditor::getBandsGraph() const noexcept
{
    return *bandsGraph;
}

float MultibandEditor::getBandsX (double frequency) const
{
    return bandsGraph->getFrequencies().xFor (frequency);
}

float MultibandEditor::getBandsY (float decibels) const
{
    return bandsGraph->yForLevel (decibels);
}

juce::Component& MultibandEditor::getMonitor() const noexcept
{
    return *analysis;
}

juce::Button& MultibandEditor::getMonitorButton()
{
    return bandPanel->monitorButton;
}

bool MultibandEditor::isMonitorShowing() const
{
    return analysis->isShowing();
}

juce::String MultibandEditor::getMonitorKeyName() const
{
    return analysis->getKeyName();
}

juce::Component& MultibandEditor::getSidechainPart() const noexcept
{
    return *sidechain;
}

juce::Button& MultibandEditor::getSidechainTab()
{
    return bandPanel->sidechainTab;
}

bool MultibandEditor::isSidechainShowing() const
{
    return sidechain->isShowing();
}

SidechainButton* MultibandEditor::getSidechainButton() const noexcept
{
    return sidechain->picker.get();
}

juce::Button& MultibandEditor::getListenButton()
{
    return sidechain->listen;
}

juce::String MultibandEditor::describeListeners() const
{
    juce::StringArray bands;

    for (int band = 0; band < Multiband::numBands; ++band)
        if (devices::isOn (values, Multiband::getBandParameter (band, Multiband::key)))
            bands.add (bandNamesInSentence[band]);

    if (bands.isEmpty())
        return words::multibandEditor::texts::noBandHearsIt;

    if (bands.size() == 1)
        return words::multibandEditor::heardBy::one (bands[0]);

    return words::multibandEditor::heardBy::several (text::joinList (bands));
}

void MultibandEditor::refresh()
{
    ui::readValues (parameters, values);
    bandsGraph->valuesRead();
    curve->valuesRead();

    // The meters into Monitor's newest column, and what the curve's light reaches; Listen, while it is on and shows.
    if (auto* multiband = device.getProcessor<Multiband>())
    {
        Analysis::Column column {};

        for (int band = 0; band < Multiband::numBands; ++band)
        {
            const auto b = (size_t) band * 4;
            column[b] = multiband->getInputMeter (band).take();
            column[b + 1] = multiband->getOutputMeter (band).take();
            column[b + 2] = multiband->getHeardMeter (band).take();
            const auto reduction = multiband->getReductionMeter (band).take();
            column[b + 3] = reduction <= -120.0f ? 0.0f : reduction;
            shownHeard[(size_t) band] = column[b + 2];
        }

        column.back() = multiband->getMainInputMeter().take();
        analysis->push (column, juce::Time::getMillisecondCounterHiRes());

        if (sidechain->listen.getToggleState() && sidechain->listen.isShowing())
            multiband->listenToKey();
    }

    // The spectrum of what it plays, over the bands.
    if (auto* scope = device.getScope())
    {
        scope->setListening (true);
        bandsGraph->spectrum.setSampleRate (scope->getSampleRate());

        if (auto* output = scope->getOutput())
            bandsGraph->spectrum.pull (*output);

        if (bandsGraph->spectrum.update())
            bandsGraph->repaint();
    }

    // The key's track, on its picker, and in Monitor while the selected band hears it; which bands hear it.
    const auto source = device.getSidechainSource();

    if (source.track != shownSource.track || source.name != shownSource.name || source.colour != shownSource.colour)
    {
        shownSource = source;
        sidechain->showSource (source);
    }

    sidechain->showListeners (describeListeners());
    const auto hearsKey = devices::isOn (values, Multiband::getBandParameter (selectedBand, Multiband::key));
    analysis->setKey (hearsKey && source.track.isValid() ? source.name : juce::String(), source.colour);

    // The curve, lit up to the level heard, the bands and Monitor's level marks, repainted when they move.
    curve->setHeardLevel (shownHeard[(size_t) selectedBand]);
    auto numbers = values;
    numbers.push_back (shownHeard[(size_t) selectedBand]);

    if (drawnValues.changed (std::move (numbers)))
    {
        curve->repaint();
        bandsGraph->repaint();
        analysis->repaint();
    }
}
} // namespace phazite::ui
