// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MultibandEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "ParameterControls.h"
#include "ParameterMuteSolo.h"
#include "SidechainMenus.h"
#include "devices/core/Values.h"
#include "devices/dynamics/Multiband.h"
#include "player/devices/PlayedDevice.h"
#include "text/Text.h"
#include "ui/components/Controls.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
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

    constexpr int rowHeight = controlHeight - 6;     // 22: Monitor's tools
    constexpr int slopeWidth = 44, slopeHeight = 20; // a crossover's slope, in the picture's top corner
    constexpr float levelStep = 12.0f;               // the bands' levels' lines and numbers, every so many decibels
    constexpr int listenWidth = 64;

    // The pictures' sizes, and the least each goes. Main's, the device's most important (the owner, 2026-12-20): the band's
    // curve, square over its tools (as wide as the height its row has makes it), and Monitor beside it, taking the width to
    // spare, both over the table and taking the height it leaves. More's: the bands' picture at its right end, as wide as its
    // slopes and three bands read, taking none of the width to spare.
    // Narrower than their own widths (a third of the dock), each takes a page of its own rather than squeezing the table's
    // names: their least is then a curve 96 pixels square over its tools.
    constexpr int curveWidth = 200, narrowestCurve = 120;
    constexpr int curveHeight = 228, lowestCurve = 80, lowestNarrowCurve = 96 + rowHeight + Space::xs;
    constexpr int monitorWidth = 300, narrowestMonitor = 140;
    constexpr int smallestCurveOverTable = 150; // a side, under which Main shows the curve beside the table
    // The bands' picture narrows below the other graphs' least (GraphTint::minimumWidth) to stand beside the band in the
    // default dock.
    constexpr int bandsWidth = 240, narrowestBands = 160, bandsHeight = 160, lowestBands = 80;
    // More's band, in two rows: as low as the default dock, as narrow as fits beside the bands' picture there.
    constexpr int bandColumns = 5;

    // How far a band's reduction falls back at each refresh, as the compressor's meter does: 15 dB a second.
    constexpr float reductionFall = 0.5f;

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
        return juce::roundToInt (TextSize::small) + Space::xs; // a line of small text
    }

    // Whether the master's compressor can hear the mid band (Hears Mid): only while the master compresses and doesn't hear the
    // key, as Multiband plays it.
    bool canMasterHearMid (const std::vector<float>& values)
    {
        const auto master = [] (Multiband::BandField field) { return Multiband::getBandParameter (Multiband::master, field); };
        return devices::choice<Multiband::Mode> (values, master (Multiband::mode)) == Multiband::Mode::on
               && ! devices::isOn (values, master (Multiband::key));
    }

    // What each of a band's modes does, as its button's tooltip says: the low and high bands' Bypass adds them into the mid
    // band, which works on them with its own settings; the mid band's passes it and them as they come, the master's it.
    std::vector<juce::String> getModeTips (int band)
    {
        namespace texts = words::multibandEditor::texts;
        return { texts::theBandIsCompressed, texts::theBandsCompressorIs,
                 band == Multiband::mid      ? texts::theMidBandPasses
                 : band == Multiband::master ? texts::theBandPassesAs
                                             : texts::theBandIsOff };
    }

    // A band's name as a button, in its colour's line, lit while its band is selected: at the head of its row in Main's
    // table, and among More's tabs.
    void makeBandButton (juce::TextButton& button, int band)
    {
        button.setButtonText (bandNames[band]);
        button.setColour (juce::TextButton::buttonOnColourId, getBandColour (band)); // its line's, in front
        setButtonRole (button, ButtonRole::tab);                                     // it shows a band's controls
        button.setTooltip (band == Multiband::master ? juce::String (words::multibandEditor::tabTips::master)
                                                     : juce::String (words::multibandEditor::tabTips::ofBand (bandNames[band])));
    }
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

        // The levels' scale down the right, as on the curve: a line every 6 dB, the 0 dB line stronger, numbered every 12, over
        // the traces' lines too, which run through every level and would strike the numbers out.
        const auto area = getArea();
        const juce::Font font { juce::FontOptions (TextSize::small) };
        std::vector<graph::PlacedText> numbers;

        for (auto decibels = -42.0f; decibels < 12.0f; decibels += DynamicsCurve::gridDecibels)
        {
            const auto y = yForDecibels (decibels);
            const auto isZero = std::abs (decibels) < 1.0f;
            g.setColour (p.text.withAlpha (isZero ? GraphTint::zeroLine : GraphTint::grid));
            g.drawHorizontalLine (juce::roundToInt (y), area.getX(), area.getRight());

            if (std::abs (std::remainder (decibels, DynamicsCurve::numberedDecibels)) < 1.0f)
            {
                // On its line, at the right edge, each as wide as it is.
                const juce::String text ((int) decibels);
                const auto width = std::ceil (juce::GlyphArrangement::getStringWidth (font, text)) + 1.0f;
                graph::placeLabel (numbers, font, text, { area.getRight() - (float) Space::xs - width, y - font.getHeight() * 0.5f }, area);
            }
        }

        graph::paintLabels (g, p, numbers);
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

    // Its title's row its own, its title's words then Traces and Speed, where it stands under the table beside the curve,
    // so that the row its tools took goes to its plot; else its tools under its plot, the layout drawing its title.
    void setOwnTitleRow (bool own)
    {
        if (ownTitleRow == own)
            return;

        ownTitleRow = own;
        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        if (titleArea.isEmpty())
            return;

        g.setFont (DeviceLayout::getTitleFont());
        g.setColour (getPalette (*this).text);
        g.drawText (getTitle(), titleArea, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        juce::Rectangle<int> tools;
        titleArea = {};

        if (ownTitleRow)
        {
            tools = area.removeFromTop (rowHeight);
            const auto words =
                juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (DeviceLayout::getTitleFont(), getTitle())));
            titleArea = tools.removeFromLeft (words);
            tools.removeFromLeft (Space::s);
            area.removeFromTop (Space::xs);
        }
        else
        {
            tools = area.removeFromBottom (rowHeight);
            area.removeFromBottom (Space::xs);
        }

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
    bool ownTitleRow = false;
    juce::Rectangle<int> titleArea; // where it draws its title, in its own title's row
    juce::TextButton tracesButton { words::multibandEditor::texts::traces };
    // A base control, as every slider is: the wheel turns it only in a turn of the wheel begun on it (WheelLatch), never as
    // the view it is in scrolls it under the pointer, and a double-click puts the speed back.
    ValueSlider speed { juce::Slider::LinearHorizontal, words::multibandEditor::titles::speed, Analysis::defaultSpeed };
    juce::Label speedName { {}, words::multibandEditor::texts::speed };
};

//==============================================================================
// The bands across the spectrum, as Maximus's Bands view and FabFilter Pro-MB's display show them: each as high as its level
// (its Output), between the crossovers, how far its compressor turns it down hanging from its level in the warning colour (up
// from it in its own where it turns it up), with the spectrum of what the multiband plays over them and the low cut's edge at
// the left; the crossovers' slopes in the top corners. A crossover or the low cut's edge drags left or right, a band up or
// down for its level, each one undo step; a click on a band selects it, a double-click puts what is under the pointer back
// where it started. Under the pointer, what a drag moves lights up, the pointer shows which way it goes, and the tooltip,
// which the hint bar shows, says what it does (the owner, 2026-11-10: "it should be obvious that you are able to do this gesture").
class MultibandEditor::BandsGraph : public juce::Component,
                                    public juce::TooltipClient,
                                    public graph::AxisLabels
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
    graph::LevelAxis getLevels() const { return { getArea(), lowestLevel, highestLevel }; }

    // A band's level, from the lowest at the bottom to the highest at the top, 0 dB in the middle.
    float yForLevel (float decibels) const
    {
        const auto area = getArea();
        return area.getBottom() - juce::jlimit (0.0f, 1.0f, (decibels - lowestLevel) / (highestLevel - lowestLevel)) * area.getHeight();
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    void resized() override
    {
        // The low crossover's slope at the left, the high one's at the right, each as wide as keeps its numbers whole.
        const auto area = getArea().toNearestInt().reduced (Space::xs);
        lowSlope.setBounds (area.getX(), area.getY(), getSlopeWidth(), slopeHeight);
        highSlope.setBounds (area.getRight() - getSlopeWidth(), area.getY(), getSlopeWidth(), slopeHeight);
        placeLabels();
    }

    void lookAndFeelChanged() override { placeLabels(); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto area = getArea();
        const auto axis = getFrequencies();
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

        // The levels' lines, every 12 dB, 0 brighter, and the frequencies': the bands' levels (one scale: the spectrum over them
        // has none).
        graph::paintLevelLines (g, p, getLevels(), levelStep);
        graph::paintFrequencyGrid (g, p, axis);

        // What the low cut takes away, faint, from the left.
        const auto cutX = getLowCutX();

        if (cutX > area.getX())
        {
            g.setColour (p.text.withAlpha (GraphTint::grid));
            g.fillRect (area.withRight (cutX));
        }

        // Each band as high as its level, in its colour, the band shown stronger and one that doesn't sound (muted,
        // off, or soloed out, by the solos of the bands that play alone: every one but a low or high band on Bypass)
        // faint; its top, which a drag moves, lit under the pointer, as wide as a lit line in the text colour.
        auto soloed = false;

        for (int band = Multiband::low; band <= Multiband::high; ++band)
            soloed = soloed || (devices::isOn (valueOf (Multiband::getSoloParameter (band))) && (band == Multiband::mid || ! isOff (band)));

        for (int band = Multiband::low; band <= Multiband::high; ++band)
        {
            const auto [left, right] = getSpan (band);
            const auto silent = devices::isOn (valueOf (Multiband::getMuteParameter (band))) || isOff (band)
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

            // How far its compressor turns it down, from its level down, or up, from its level up, on the levels' scale.
            const auto level = valueOf (Multiband::getBandParameter (band, Multiband::post));
            const auto reduction = editor.shownReduction[(size_t) band], boost = editor.shownBoost[(size_t) band];

            if (reduction > 0.0f)
            {
                g.setColour (p.warning.withAlpha (GraphTint::heardWash));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (left, top, right, yForLevel (level - reduction)));
            }

            if (boost > 0.0f)
            {
                g.setColour (colour.withAlpha (GraphTint::heardWash));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (left, yForLevel (level + boost), right, top));
            }
        }

        // What it plays, over them.
        spectrum.paint (g, axis, graph::SpectrumTrace::getLevels (area), p.text.withAlpha (GraphTint::spectrumFill),
                        p.text.withAlpha (GraphTint::spectrumLine));
        paintAxisLabels (g, p);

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
                g, p, area.withTrimmedLeft ((float) (getSlopeWidth() + Space::xs)).withTrimmedRight ((float) (getSlopeWidth() + Space::xs)),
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

        // A click on a band selects it: its curve and Monitor, its row in the table and its controls in More; the picture
        // stays, so that a double-click's second press lands on it too and puts the band's level back.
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

    int getSlopeWidth() const { return std::max ({ slopeWidth, lowSlope.getCompactWidth(), highSlope.getCompactWidth() }); }

    // Its numbers under the slopes' row and the readout's between them (graph::placeAxisLabels()).
    void placeLabels()
    {
        const auto area = getArea();
        const auto top = std::max ((float) lowSlope.getBottom(), graph::getReadoutRow (area).getBottom());
        placeAxisLabels (getFrequencies(), getLevels(), levelStep, area, area.withBottom (top));
    }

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
// The Sidechain part: the key's picker at its top (with a project's context), its cuts and Listen, and which bands hear it.
// Listen plays the key, as the bands hear it through its cuts, instead of the sound, while it is on and shows
// (Multiband::listenToKey(), which the refresh asks for again and again), as the compressor's does.
class MultibandEditor::SidechainPart : public juce::Component
{
public:
    SidechainPart (MultibandEditor& editor, ParameterControls& c, ParameterControls& hears, ProjectContext* context, DeviceID id)
        : cuts (c),
          hearsMid (hears)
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
        addAndMakeVisible (hearsMid);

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

    // Its picker over its cuts, Listen and the master's Hears Mid beside them, and two lines of which bands hear the key.
    int getPreferredWidth() const { return cuts.getPreferredWidth() + Space::s + listenWidth + Space::s + hearsMid.getPreferredWidth(); }
    int getPreferredHeight() const
    {
        return (picker != nullptr ? controlHeight + Space::xs : 0) + cuts.getPreferredHeight() + Space::xs + 2 * getLabelHeight();
    }

    void resized() override
    {
        auto area = getLocalBounds();

        if (picker != nullptr)
        {
            picker->setBounds (area.removeFromTop (controlHeight));
            area.removeFromTop (Space::xs);
        }

        // Listen and Hears Mid in a row beside the cuts where there is room, else under them; Hears Mid's switch is at the top
        // of its controls, its name's line under it, so its top is Listen's.
        const auto cutsWidth = cuts.getPreferredWidth(), cutsHeight = cuts.getPreferredHeight();
        const auto hearsWidth = hearsMid.getPreferredWidth(), hearsHeight = hearsMid.getPreferredHeight();
        juce::Rectangle<int> row;

        if (area.getWidth() >= getPreferredWidth())
        {
            row = area.removeFromTop (cutsHeight);
            cuts.setBounds (row.removeFromLeft (cutsWidth));
            row.removeFromLeft (Space::s);
            row = row.withSizeKeepingCentre (row.getWidth(), controlHeight).withHeight (hearsHeight);
        }
        else
        {
            cuts.setBounds (area.removeFromTop (cutsHeight).withSizeKeepingCentre (std::min (area.getWidth(), cutsWidth), cutsHeight));
            area.removeFromTop (Space::xs);
            row = area.removeFromTop (std::max (controlHeight, hearsHeight));
        }

        listen.setBounds (row.removeFromLeft (std::min (row.getWidth(), listenWidth)).withHeight (controlHeight));
        row.removeFromLeft (Space::s);
        hearsMid.setBounds (row.withWidth (std::min (row.getWidth(), hearsWidth)));

        area.removeFromTop (Space::xs);
        listeners.setBounds (area);
    }

    std::unique_ptr<SidechainButton> picker;
    juce::TextButton listen { words::multibandEditor::texts::listen };

private:
    ParameterControls &cuts, &hearsMid;
    juce::Label listeners;
};

//==============================================================================
// The band tabs: Low, Mid, High and Master, each as wide as its name, in its colour's line, the one selected lit, a click picking
// its band: in More's band part's title row, and over Main's table where it shows a band at a time.
class MultibandEditor::BandTabs : public juce::Component
{
public:
    explicit BandTabs (MultibandEditor& editor)
    {
        setTitle (words::multibandEditor::titles::band);

        for (int band = 0; band < Multiband::numBands; ++band)
        {
            auto& tab = tabs[(size_t) band];
            makeBandButton (tab, band);
            tab.setClickingTogglesState (true);
            tab.setRadioGroupId (tabGroup);
            tab.onClick = [&editor, band] { editor.selectBand (band); };
            addAndMakeVisible (tab);
        }
    }

    int getPreferredWidth()
    {
        auto total = 0;

        for (auto& tab : tabs)
            total += tab.getBestWidthForHeight (DeviceLayout::titleHeight);

        return total;
    }

    void showSelected (int band)
    {
        for (int b = 0; b < Multiband::numBands; ++b)
            tabs[(size_t) b].setToggleState (b == band, juce::dontSendNotification);
    }

    juce::Button& getTab (int band) { return tabs[(size_t) band]; }

    // Each as wide as its name, all narrowed alike where the row is narrower.
    void resized() override
    {
        auto row = getLocalBounds();
        std::array<int, Multiband::numBands> widths {};
        auto total = 0;

        for (size_t i = 0; i < tabs.size(); ++i)
        {
            widths[i] = tabs[i].getBestWidthForHeight (row.getHeight());
            total += widths[i];
        }

        const auto room = std::max (1, row.getWidth());

        for (size_t i = 0; i < tabs.size(); ++i)
            tabs[i].setBounds (row.removeFromLeft (total > room ? widths[i] * room / total : widths[i]));
    }

private:
    static constexpr int tabGroup = 1;
    std::array<juce::TextButton, Multiband::numBands> tabs;
};

//==============================================================================
// Main's table: a row for each of the low, mid and high bands, under its columns' names, each row headed by its band's name,
// which a click selects, in place; then the Master's row, its strips named on them, headed by its name likewise. The low, mid
// and high bands' grid and the Master's are the frame's (ParameterControls' strips), their heads in one column. Narrower than
// its columns (a third of the dock), it shows a band at a time, each strip named, under the band tabs, which pick the band
// as More's do.
class MultibandEditor::BandsTable : public juce::Component
{
public:
    BandsTable (MultibandEditor& editor, ParameterControls& bandRows, ParameterControls& masterRow)
        : bands (bandRows),
          master (masterRow),
          tabs (editor)
    {
        setTitle (words::multibandEditor::titles::controls);
        auto nameWidth = 0;
        const auto solos = std::vector<devices::DeviceParameter> { Multiband::getSoloParameter (Multiband::low),
                                                                   Multiband::getSoloParameter (Multiband::mid),
                                                                   Multiband::getSoloParameter (Multiband::high) };

        // A low or high band on Bypass plays nothing alone, its room played by the mid band: its key does nothing heard, and
        // its solo silences no other band. The mid band plays its own sound in every mode.
        auto modes = std::make_shared<std::array<ParameterHandle, 3>>();

        for (int band = Multiband::low; band <= Multiband::high; ++band)
            (*modes)[(size_t) band] = getParameterOf (editor.device, Multiband::getBandParameter (band, Multiband::mode));

        const auto playsAlone = [modes] (size_t band)
        { return band == (size_t) Multiband::mid || devices::choice<Multiband::Mode> ((*modes)[band].getValue()) != Multiband::Mode::off; };

        for (int band = 0; band < Multiband::numBands; ++band)
        {
            auto& head = heads[(size_t) band];
            makeBandButton (head.name, band);
            head.name.setClickingTogglesState (false);
            head.name.onClick = [this, &editor, band]
            {
                if (band != Multiband::master && headMenus[(size_t) band]->isMenuClick())
                    return; // a right-click showed its key's Mute and Solo

                editor.selectBand (band);
            };
            nameWidth = std::max (nameWidth, head.name.getBestWidthForHeight (valueStripHeight));

            // The low, mid and high bands' keys, in their heads and, shown a band at a time, after the band tabs.
            if (band != Multiband::master)
            {
                for (auto* place : { &head.key, &aloneKeys[(size_t) band] })
                {
                    *place = std::make_unique<ParameterMuteSolo> (editor.device, ParameterMuteSolo::Kind::band);
                    (*place)->setParameters (Multiband::getMuteParameter (band), Multiband::getSoloParameter (band), solos,
                                             juce::String (bandNames[band]));
                    (*place)->setPlaysAlone (playsAlone, words::multibandEditor::texts::playedInTheMidBand,
                                             words::multibandEditor::texts::theKeyDoesNothingOnBypass);
                }

                head.addAndMakeVisible (*head.key);
                addChildComponent (*aloneKeys[(size_t) band]);
            }
        }

        // A right-click on a band's name, in its head and in its tab over the table, shows its key's Mute and Solo menus, to
        // automate or MIDI-learn them, as the key's own right-click solos (a right-click on a tab picks its band too).
        for (int band = Multiband::low; band <= Multiband::high; ++band)
        {
            const auto b = (size_t) band;
            headMenus[b] =
                std::make_unique<ParameterMenuClicks> (heads[b].name, [key = heads[b].key.get()] { return key->getParametersMenu(); });
            tabMenus[b] =
                std::make_unique<ParameterMenuClicks> (tabs.getTab (band), [key = aloneKeys[b].get()] { return key->getParametersMenu(); });
        }

        const auto headWidth = BandHead::keyWidth + Space::xs + nameWidth;
        bands.setRowHeads ({ &heads[Multiband::low], &heads[Multiband::mid], &heads[Multiband::high] }, headWidth);
        master.setRowHeads ({ &heads[Multiband::master] }, headWidth);
        addAndMakeVisible (bands);
        addAndMakeVisible (master);
        addChildComponent (tabs);
    }

    // The keys showing their bands' mute and solo as they are now.
    void updateKeys()
    {
        for (auto& head : heads)
            if (head.key != nullptr)
                head.key->update();

        for (auto& key : aloneKeys)
            if (key != nullptr && key->isVisible())
                key->update();
    }

    int getPreferredWidth() const { return std::max (bands.getPreferredWidth(), master.getPreferredWidth()); }

    // Showing a band at a time: as wide as its tabs and the band's key at their row's end.
    int getAloneWidth() { return tabs.getPreferredWidth() + Space::xs + BandHead::keyWidth; }
    int getPreferredHeight() const { return bands.getPreferredHeight() + Space::xs + master.getPreferredHeight(); }

    // The same, never less than whole: the curve and Monitor, which share Main with it, give way first.
    DeviceLayout::Part::Heights getWholeHeightsAt (int width) const
    {
        const auto heights = getHeightsAt (width);
        return { .height = heights.height, .minimum = heights.height, .whole = heights.whole };
    }

    // Its heights at a width: a band at a time where it is narrower than its columns, as tall as the tallest band's strips
    // with every name whole, and the least.
    DeviceLayout::Part::Heights getHeightsAt (int width) const
    {
        if (width >= getPreferredWidth())
            return { .height = getPreferredHeight(), .minimum = getPreferredHeight() };

        const auto tabsHeight = DeviceLayout::titleHeight + Space::xs;
        const auto whole = tabsHeight + std::max (bands.getRowAloneHeightForWidth (width), master.getRowAloneHeightForWidth (width));
        const auto least =
            tabsHeight + std::max (bands.getRowAloneMinimumHeightForWidth (width), master.getRowAloneMinimumHeightForWidth (width));
        return { .height = whole, .minimum = least, .whole = whole };
    }

    // A band's strips in its colour, as its curve and its name's line are.
    void tint (int band, juce::Colour colour)
    {
        if (band == Multiband::master)
        {
            applyPartTint (master, colour);
            return;
        }

        for (const auto field : { Multiband::pre, Multiband::attack, Multiband::release, Multiband::post })
            if (auto* strip = bands.findControl (Multiband::getBandParameter (band, field)))
                applyPartTint (*strip, colour);
    }

    // The selected band's name lit, and where it shows a band at a time, that band.
    void showSelected (int band)
    {
        shown = band;

        for (int b = 0; b < Multiband::numBands; ++b)
            heads[(size_t) b].name.setToggleState (b == band, juce::dontSendNotification);

        tabs.showSelected (band);
        resized();
    }

    juce::Button& getHead (int band) { return heads[(size_t) band].name; }
    MuteSoloSwitch* getKey (int band) { return heads[(size_t) band].key.get(); }
    MuteSoloSwitch* getAloneKey (int band) { return band <= Multiband::high ? aloneKeys[(size_t) band].get() : nullptr; }
    juce::Button& getTab (int band) { return tabs.getTab (band); }

    void resized() override
    {
        auto area = getLocalBounds();
        const auto alone = area.getWidth() < getPreferredWidth();
        tabs.setVisible (alone);

        for (size_t band = 0; band < aloneKeys.size(); ++band)
            if (aloneKeys[band] != nullptr)
                aloneKeys[band]->setVisible (alone && (int) band == shown);

        if (alone)
        {
            // The tabs, and the shown band's key at their row's right end, as a part's switch under tabs is
            // (DeviceLayout::placeTabs()), a gap at least between.
            auto tabRow = area.removeFromTop (DeviceLayout::titleHeight);

            if (shown != Multiband::master)
            {
                aloneKeys[(size_t) shown]->setBounds (tabRow.removeFromRight (BandHead::keyWidth));
                tabRow.removeFromRight (Space::xs);
            }

            tabs.setBounds (tabRow.removeFromLeft (std::min (tabRow.getWidth(), tabs.getPreferredWidth())));

            area.removeFromTop (Space::xs);
            const auto isMaster = shown == Multiband::master;
            bands.setVisible (! isMaster);
            master.setVisible (isMaster);
            bands.showRowAlone (isMaster ? Multiband::low : shown);
            master.showRowAlone (0);
            bands.setBounds (area);
            master.setBounds (area);
            return;
        }

        bands.showRowAlone (std::nullopt);
        master.showRowAlone (std::nullopt);
        bands.setVisible (true);
        master.setVisible (true);
        bands.setBounds (area.removeFromTop (bands.getPreferredHeight()));
        area.removeFromTop (Space::xs);
        master.setBounds (area.removeFromTop (master.getPreferredHeight()));
    }

private:
    // A row's head: the band's name, then its key for mute and solo at the head's right end, where every element's switch is,
    // the heads' keys in one column (none for the master, whose name is as wide as theirs).
    struct BandHead : public juce::Component
    {
        static constexpr int keyWidth = SwitchTint::trackHitSize;

        BandHead() { addAndMakeVisible (name); }

        void resized() override
        {
            auto area = getLocalBounds();
            const auto keyArea = area.removeFromRight (keyWidth);

            if (key != nullptr)
                key->setBounds (keyArea);

            area.removeFromRight (Space::xs);
            name.setBounds (area);
        }

        juce::TextButton name;
        std::unique_ptr<ParameterMuteSolo> key;
    };

    ParameterControls &bands, &master;
    std::array<BandHead, Multiband::numBands> heads;
    std::array<std::unique_ptr<ParameterMuteSolo>, Multiband::high + 1> aloneKeys;
    BandTabs tabs;
    int shown = Multiband::master;
    std::array<std::unique_ptr<ParameterMenuClicks>, Multiband::high + 1> headMenus, tabMenus; // over the names, after them
};

//==============================================================================
// More's band, as its tabs pick it: its mode as three buttons (a list where they don't fit), over every one of its controls
// in the order the sound goes, each band's the frame's own grids (ParameterControls), only the selected band's showing. Beside
// Main, whose table shows the low, mid and high bands' modes, their Sidechain alone in the modes' place.
class MultibandEditor::BandDetail : public juce::Component
{
public:
    BandDetail() { setTitle (words::multibandEditor::titles::band); }

    // A band's mode row (its mode's buttons), the same as a list where those don't fit, the row without its mode (none for the
    // master, whose mode is here alone), and the rest of its controls.
    void addBand (int band, ParameterControls& modeRow, ParameterControls& narrowModeRow, ParameterControls* keyRow,
                  ParameterControls& grid)
    {
        rows[(size_t) band] = { &modeRow, &narrowModeRow, keyRow, &grid };

        for (auto* each : { &modeRow, &narrowModeRow, keyRow, &grid })
            if (each != nullptr)
                addChildComponent (*each);
    }

    // A band's controls in its colour, as its curve and its name's line are.
    void tint (int band, juce::Colour colour)
    {
        const auto& row = rows[(size_t) band];

        for (auto* each : { row.modes, row.narrowModes, row.key, row.grid })
            if (each != nullptr)
                applyPartTint (*each, colour);
    }

    void setBesideMain (bool isBeside)
    {
        if (std::exchange (besideMain, isBeside) != isBeside)
            resized();
    }

    int getPreferredWidth() const
    {
        auto widest = 0;

        for (const auto& row : rows)
            if (row.modes != nullptr)
                widest = std::max ({ widest, row.modes->getPreferredWidth(), row.grid->getPreferredWidth() });

        return widest;
    }

    int getPreferredHeight() const
    {
        auto tallest = 0;

        for (const auto& row : rows)
            if (row.modes != nullptr)
                tallest = std::max (tallest, row.modes->getPreferredHeight() + Space::s + row.grid->getPreferredHeight());

        return tallest;
    }

    void show (int band)
    {
        shown = band;
        resized();
    }

    void resized() override
    {
        for (int b = 0; b < Multiband::numBands; ++b)
        {
            const auto& row = rows[(size_t) b];

            if (row.modes == nullptr)
                continue;

            const auto isShown = b == shown, asList = getWidth() < row.modes->getPreferredWidth();
            auto& modes = besideMain && row.key != nullptr ? *row.key : asList ? *row.narrowModes : *row.modes;

            for (auto* each : { row.modes, row.narrowModes, row.key })
                if (each != nullptr)
                    each->setVisible (isShown && each == &modes);

            row.grid->setVisible (isShown);

            if (! isShown)
                continue;

            auto area = getLocalBounds();
            modes.setBounds (
                area.removeFromTop (modes.getPreferredHeight()).withWidth (std::min (area.getWidth(), modes.getPreferredWidth())));
            area.removeFromTop (Space::s); // between the mode and how it works
            row.grid->setBounds (area.removeFromTop (row.grid->getPreferredHeight()));
        }
    }

private:
    struct Row
    {
        ParameterControls *modes = nullptr, *narrowModes = nullptr, *key = nullptr, *grid = nullptr;
    };

    std::array<Row, Multiband::numBands> rows {};
    int shown = Multiband::master;
    bool besideMain = false;
};

//==============================================================================
// The selected band's curve, square, over its tools, the two in the middle of its width; where it is too narrow for the tools,
// they are the menu alone, with Freeze and Snap in it.
class MultibandEditor::CurvePart : public juce::Component
{
public:
    CurvePart (MultibandEditor& editor, const DeviceHandle& device, std::vector<float>& values)
        : curve (device, values),
          tools (curve)
    {
        setTitle (words::multibandEditor::titles::compression);
        curve.onEdit = [&editor] { editor.refresh(); };
        addAndMakeVisible (curve);
        addAndMakeVisible (tools);
    }

    // The width it takes at a height: its curve's side there, and no less than its tools whole.
    static int getWidthAt (int height) { return std::max (DynamicsCurveTools::getWholeWidth(), height - rowHeight - Space::xs); }

    void resized() override
    {
        tools.setCompact (getWidth() < DynamicsCurveTools::getWholeWidth());
        auto area = getLocalBounds();
        const auto side = std::max (0, std::min (area.getWidth(), area.getHeight() - rowHeight - Space::xs));
        const auto toolsWidth = std::min (area.getWidth(), tools.getPreferredWidth());
        auto block = area.withSizeKeepingCentre (std::max (side, toolsWidth), area.getHeight());
        curve.setBounds (block.removeFromTop (side).withSizeKeepingCentre (side, side));
        block.removeFromTop (Space::xs);
        tools.setBounds (block.removeFromTop (rowHeight).withWidth (toolsWidth));
    }

    DynamicsCurve curve;
    DynamicsCurveTools tools;
};

//==============================================================================
MultibandEditor::MultibandEditor (const DeviceHandle& handle, ProjectContext* context, DeviceID id)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    parameters = getAllParameters (device, Multiband::info);
    values = getDefaultValues (Multiband::info);
    ui::readValues (parameters, values);

    namespace texts = words::multibandEditor::texts;
    using Size = ParameterControls::Size;
    using Shown = ParameterEntry::Shown;

    // The header: the low cut and the two crossovers, the values the picture's edges drag, each a strip with its name on it.
    for (const auto& [parameter, name] : { std::pair { Multiband::lowCut, juce::String (texts::lowCut) },
                                           std::pair { Multiband::lowFrequency, juce::String (texts::lowMid) },
                                           std::pair { Multiband::highFrequency, juce::String (texts::midHigh) } })
    {
        auto& strip = makeControls ({ { parameter, name } }, 1, Size::namedStrip);
        addToHeader (strip, strip.getPreferredWidth(), strip.getPreferredWidth());
    }

    // More: the bands' picture, the crossovers' slopes in its top corners.
    const auto makeSlope = [this] (Multiband::Global slopeParameter, const juce::String& gentler,
                                   const juce::String& steeper) -> ChoiceButtons&
    {
        auto& slope = keep (std::make_unique<ChoiceButtons> (device, slopeParameter, ChoiceButtons::Direction::across,
                                                             std::vector<juce::String> { gentler, steeper },
                                                             std::vector<juce::String> { "12", "24" }));
        addControl (slopeParameter, slope);
        return slope;
    };

    bandsGraph = &keep (std::make_unique<BandsGraph> (
        *this, makeSlope (Multiband::lowSlope, words::multibandEditor::slopes::low12, words::multibandEditor::slopes::low24),
        makeSlope (Multiband::highSlope, words::multibandEditor::slopes::high12, words::multibandEditor::slopes::high24)));

    // The table: the low, mid and high bands' rows, in the order the sound goes, each headed by its key for mute and
    // solo and its name, each column named once above them; the Mode a list there, its names too long for a column. A
    // band's Drive is More's, beside the Ceiling it drives into: with it, the table is wider than the default dock.
    std::vector<ParameterEntry> rows;

    for (int band = Multiband::low; band <= Multiband::high; ++band)
    {
        const auto field = [band] (Multiband::BandField f) { return Multiband::getBandParameter (band, f); };
        rows.push_back (ParameterEntry (field (Multiband::mode), texts::mode).showAs (Shown::list));
        rows.push_back ({ field (Multiband::pre), texts::input });
        rows.push_back ({ field (Multiband::attack), texts::attack });
        rows.push_back ({ field (Multiband::release), texts::release });
        rows.push_back ({ field (Multiband::post), texts::output });
    }

    auto& bandRows = makeControls (rows, 5, Size::strip);
    const auto masterField = [] (Multiband::BandField f) { return Multiband::getBandParameter (Multiband::master, f); };
    // The Master's row, with how much of the low, mid and high bands goes on (Band Mix).
    auto& masterRow = makeControls ({ { masterField (Multiband::pre), texts::input },
                                      { masterField (Multiband::ceiling), texts::ceiling },
                                      { masterField (Multiband::post), texts::output },
                                      { Multiband::lmhMix, texts::bandMix } },
                                    4, Size::namedStrip);
    table = &keep (std::make_unique<BandsTable> (*this, bandRows, masterRow));

    // The low, mid and high bands' keys, found by their mutes and solos.
    for (int band = Multiband::low; band <= Multiband::high; ++band)
    {
        setControlParameters (*table->getKey (band), { Multiband::getMuteParameter (band), Multiband::getSoloParameter (band) });
        setControlParameters (*table->getAloneKey (band), { Multiband::getMuteParameter (band), Multiband::getSoloParameter (band) });
    }

    // More: the band, picked by its tabs; its mode's three buttons, each with what it does, and its Sidechain, over the rest of
    // its controls in the order the sound goes: the stereo width, what the compressor hears and how it moves (the master's
    // attack and release among them, which Main hasn't), and its saturation, Drive beside the Ceiling it drives into. What
    // Main's table shows of a band is there alone, one place for each parameter, so that Main and More fit side by side.
    bandTabs = &keep (std::make_unique<BandTabs> (*this));
    detail = &keep (std::make_unique<BandDetail>());
    const juce::String keyTip (texts::sidechainTheBandsCompressor);

    for (int band = 0; band < Multiband::numBands; ++band)
    {
        const auto field = [band] (Multiband::BandField f) { return Multiband::getBandParameter (band, f); };
        const auto isMaster = band == Multiband::master;

        // Its mode, its three buttons' words saying what it is (a name would read as the title of the row under it), beside
        // whether its compressor hears the key (Sidechain). Where the buttons don't fit (a third of the dock), the mode as a
        // list, named, with Sidechain under it.
        const std::vector<ParameterEntry> modeRow {
            ParameterEntry (field (Multiband::mode), texts::mode).showAs (Shown::buttonsByText).withoutName(),
            { field (Multiband::key), getSidechainLabel(), keyTip }
        };
        auto& modes = makeControls (modeRow, 0, Size::namedStrip);
        auto& narrowModes = makeControls ({ ParameterEntry (field (Multiband::mode), texts::mode).showAs (Shown::list),
                                            { field (Multiband::key), getSidechainLabel(), keyTip } },
                                          1, Size::namedStrip);
        auto* keyAlone =
            isMaster ? nullptr : &makeControls ({ { field (Multiband::key), getSidechainLabel(), keyTip } }, 0, Size::namedStrip);

        if (auto* buttons = dynamic_cast<ChoiceButtons*> (modes.findControl (field (Multiband::mode))))
        {
            const auto tips = getModeTips (band);

            for (int i = 0; i < buttons->getNumButtons() && i < (int) tips.size(); ++i)
                buttons->getButton (i).setTooltip (tips[(size_t) i]);
        }

        std::vector<ParameterEntry> bandControls { { field (Multiband::stereo), texts::width },
                                                   { field (Multiband::detection), texts::detection } };

        // The master's: how far ahead the low, mid and high bands' compressors hear, one time for the three, which its help
        // says (Main's Master row has no room for it in the default dock).
        if (isMaster)
            bandControls.push_back ({ Multiband::lmhDelay, texts::lookAhead });

        bandControls.push_back ({ field (Multiband::sustain), texts::hold });

        if (isMaster)
        {
            bandControls.push_back ({ field (Multiband::attack), texts::attack });
            bandControls.push_back ({ field (Multiband::release), texts::release });
        }

        bandControls.push_back ({ field (Multiband::release2), texts::slowRelease });
        bandControls.push_back (ParameterEntry (field (Multiband::curve), texts::curve));
        bandControls.push_back (ParameterEntry (field (Multiband::releaseCurve), texts::releaseCurve));
        bandControls.push_back ({ field (Multiband::saturation), texts::drive });

        if (! isMaster)
            bandControls.push_back ({ field (Multiband::ceiling), texts::ceiling });

        auto& grid = makeControls (bandControls, bandColumns);

        if (auto* detection = dynamic_cast<ChoiceButtons*> (grid.findControl (field (Multiband::detection))))
        {
            detection->getButton (0).setTooltip (texts::peakTheCompressorHears);
            detection->getButton (1).setTooltip (texts::rmsTheCompressorHears);
        }

        detail->addBand (band, modes, narrowModes, keyAlone, grid);
    }

    curvePart = &keep (std::make_unique<CurvePart> (*this, device, values));
    analysis = &keep (std::make_unique<Analysis> (*this));
    monitorPart = &keep (std::make_unique<MonitorPart> (*this));
    auto& cuts = makeControls ({ { Multiband::keyLowCut, texts::lowCut }, { Multiband::keyHighCut, texts::highCut } }, 2, Size::compact,
                               getSidechainLabel());
    // The master's Hears Mid, its compressor's other key, beside the key's: in More's band, the master's controls would be
    // wider than fits beside the bands' picture in the default dock.
    auto& hearsMid = makeControls ({ ParameterEntry (Multiband::midDrivesMaster, texts::hearsMid, juce::String (texts::hearsMidTheMasters))
                                         .doingSomethingWhile (canMasterHearMid) },
                                   1, Size::compact);
    sidechain = &keep (std::make_unique<SidechainPart> (*this, cuts, hearsMid, context, id));

    // Main: the band's curve and Monitor side by side, over the table, taking the height it leaves: the curve as wide as its
    // height makes it, Monitor the width to spare (the owner, 2026-12-20: "Prioritize the compressor graph and the monitor
    // graph"). More: the band over the Sidechain part (under tabs where the height doesn't take both), and the bands' picture
    // at the right end, at its own width. Main then More where they show side by side: the curve and Monitor at the left, the
    // bands' picture at the right end.
    const auto tableWidth = table->getPreferredWidth(), tableHeight = table->getPreferredHeight();
    const auto heightsOf = [] (int ownWidth, int titleHeight)
    {
        return [ownWidth, titleHeight] (int width) -> DeviceLayout::Part::Heights
        { return { .height = curveHeight - titleHeight, .minimum = (width < ownWidth ? lowestNarrowCurve : lowestCurve) - titleHeight }; };
    };
    const DeviceLayout::Part curve { .content = curvePart,
                                     .width = curveWidth,
                                     .height = curveHeight,
                                     .minimumHeight = lowestCurve,
                                     .grows = true,
                                     .minimumWidth = narrowestCurve,
                                     .heightsAt = heightsOf (curveWidth, 0),
                                     .widthAt = [] (int height) { return CurvePart::getWidthAt (height); } };
    const DeviceLayout::Part monitor { .title = texts::monitor,
                                       .content = monitorPart,
                                       .width = monitorWidth,
                                       .height = curveHeight - DeviceLayout::titleHeight,
                                       .minimumHeight = lowestCurve - DeviceLayout::titleHeight,
                                       .grows = true,
                                       .minimumWidth = narrowestMonitor,
                                       .heightsAt = heightsOf (monitorWidth, DeviceLayout::titleHeight),
                                       .takesWidth = true };
    const DeviceLayout::Part tablePart { .content = table,
                                         .width = tableWidth,
                                         .height = tableHeight,
                                         .minimumHeight = tableHeight,
                                         .heightsAt = [kept = table] (int width) { return kept->getWholeHeightsAt (width); } };
    const DeviceLayout::Part bandPart { .title = texts::band,
                                        .content = detail,
                                        .width = detail->getPreferredWidth(),
                                        .height = detail->getPreferredHeight(),
                                        .minimumHeight = detail->getPreferredHeight(),
                                        .titleControl = bandTabs,
                                        .titleControlWidth = bandTabs->getPreferredWidth() };
    const auto sidechainHeight = sidechain->getPreferredHeight();
    const DeviceLayout::Part sidechainPart { .title = texts::sidechain,
                                             .content = sidechain,
                                             .width = sidechain->getPreferredWidth(),
                                             .height = sidechainHeight,
                                             .minimumHeight = sidechainHeight };
    const DeviceLayout::Part picture { .content = bandsGraph,
                                       .width = bandsWidth,
                                       .height = bandsHeight,
                                       .minimumHeight = lowestBands,
                                       .grows = true,
                                       .minimumWidth = narrowestBands };
    setParts ({ { curve }, { monitor }, { tablePart } }, { { bandPart, sidechainPart }, { picture } }, { 2 });

    // Where the whole table under them leaves the curve less than smallestCurveOverTable square (the default dock), Main shows
    // the curve beside the table instead, a band at a time, over Monitor: the curve as tall as Main, the table and Monitor
    // the width it leaves, Monitor the height the band's row leaves.
    const auto aloneWidth = table->getAloneWidth();
    const DeviceLayout::Part tableBeside { .content = table,
                                           .width = aloneWidth,
                                           .height = table->getHeightsAt (aloneWidth).height,
                                           .minimumHeight = table->getHeightsAt (aloneWidth).height,
                                           .heightsAt = [kept = table] (int width) { return kept->getWholeHeightsAt (width); },
                                           .takesWidth = true };
    const DeviceLayout::Part monitorUnder { .name = texts::monitor,
                                            .content = monitorPart,
                                            .width = std::max (aloneWidth, narrowestMonitor),
                                            .height = curveHeight,
                                            .minimumHeight = lowestCurve,
                                            .grows = true,
                                            .minimumWidth = narrowestMonitor,
                                            .takesWidth = true };
    setOtherMain ({ { curve }, { tableBeside, monitorUnder } }, { 0 },
                  [this] { return curvePart->isVisible() && getCurve().getWidth() < smallestCurveOverTable; });
    // Where More's band and Sidechain show under tabs on a page (a third of the dock), the Dynamics names the page, a word
    // none of their tabs says.
    nameColumnOf (*bandPart.content, words::multibandEditor::parts::dynamics);
    tintBands();
    selectBand (selectedBand);

    // The meters' first readings would show what played before the editor opened.
    shownAgain();
}

void MultibandEditor::resized()
{
    DeviceEditorBase::resized();
    showWhatPicksTheBand();
}

void MultibandEditor::lookAndFeelChanged()
{
    DeviceEditorBase::lookAndFeelChanged();
    tintBands();
}

void MultibandEditor::tintBands()
{
    if (detail == nullptr || table == nullptr)
        return;

    for (int band = 0; band < Multiband::numBands; ++band)
    {
        detail->tint (band, getBandColour (band));
        table->tint (band, getBandColour (band));
    }
}

void MultibandEditor::showWhatPicksTheBand()
{
    // Beside Main, whose table picks the band and shows its mode, More offers neither again: its band's name is its title. Not
    // where the dock is so low that Main shows in pages, whose first is the curve's: the table may be out of sight there.
    if (detail == nullptr || getNumViews() < 2)
        return;

    const auto beside = areViewsSideBySide() && ! getViewLayout (0).usesPages();
    auto& more = getLayoutOfView (1);
    more.setTitleControl (0, 0, beside ? nullptr : bandTabs, beside ? 0 : bandTabs->getPreferredWidth());
    detail->setBesideMain (beside);
    more.setPartTitle (0, 0,
                       beside ? juce::String (words::multibandEditor::texts::bandShown (bandNames[selectedBand]))
                              : juce::String (words::multibandEditor::texts::band));
}

void MultibandEditor::mainFormChosen (bool other)
{
    if (monitorPart != nullptr)
        monitorPart->setOwnTitleRow (other);
}

void MultibandEditor::shownAgain()
{
    // What played while nobody looked isn't shown: the meters and the spectrum start from now, Monitor from its next column.
    if (auto* multiband = findProcessor<Multiband> (device))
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

    if (auto* scope = findScope (device))
        scope->drain();

    shownHeard.fill (-120.0f);
    shownReduction.fill (0.0f);
    shownBoost.fill (0.0f);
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
    if (auto* scope = findScope (device))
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
    detail->show (selectedBand);
    bandTabs->showSelected (selectedBand);
    showWhatPicksTheBand();
    table->showSelected (selectedBand);
    curvePart->curve.setCurve (Multiband::getBandParameter (selectedBand, Multiband::points), getBandColour (selectedBand));
    analysis->repaint();
    bandsGraph->repaint();
}

juce::Button& MultibandEditor::getTableTab (int band)
{
    return table->getTab (band);
}

juce::Button& MultibandEditor::getBandButton (int band)
{
    return bandTabs->getTab (band);
}

juce::Button& MultibandEditor::getBandRowButton (int band)
{
    return table->getHead (band);
}

juce::Button& MultibandEditor::getBandKey (int band)
{
    jassert (band >= Multiband::low && band <= Multiband::high); // the master has none
    return *table->getKey (band);
}

DynamicsCurve& MultibandEditor::getCurve() const noexcept
{
    return curvePart->curve;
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

float MultibandEditor::getShownReduction (int band) const noexcept
{
    const auto b = (size_t) juce::jlimit (0, Multiband::numBands - 1, band);
    return shownBoost[b] > shownReduction[b] ? -shownBoost[b] : shownReduction[b];
}

juce::Component& MultibandEditor::getMonitor() const noexcept
{
    return *analysis;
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

    const juce::String heard = bands.isEmpty()     ? juce::String (words::multibandEditor::texts::noBandHearsIt)
                               : bands.size() == 1 ? juce::String (words::multibandEditor::heardBy::one (bands[0]))
                                                   : juce::String (words::multibandEditor::heardBy::several (text::joinList (bands)));

    // Under it, while the master's compressor hears the mid band.
    if (devices::isOn (values, Multiband::midDrivesMaster) && canMasterHearMid (values))
        return heard + '\n' + juce::String (words::multibandEditor::texts::theMasterHearsTheMid);

    return heard;
}

void MultibandEditor::refresh()
{
    ui::readValues (parameters, values);
    refreshControls (values);
    table->updateKeys();
    bandsGraph->valuesRead();
    curvePart->curve.valuesRead();

    // The meters into Monitor's newest column, the picture's reductions, and what the curve's light reaches; Listen, while
    // it is on and shows.
    if (auto* multiband = findProcessor<Multiband> (device))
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
            shownReduction[(size_t) band] = std::max (std::max (0.0f, column[b + 3]), shownReduction[(size_t) band] - reductionFall);
            shownBoost[(size_t) band] = std::max (std::max (0.0f, -column[b + 3]), shownBoost[(size_t) band] - reductionFall);
        }

        column.back() = multiband->getMainInputMeter().take();
        analysis->push (column, juce::Time::getMillisecondCounterHiRes());

        if (sidechain->listen.getToggleState() && sidechain->listen.isShowing())
            multiband->listenToKey();
    }

    // The spectrum of what it plays, over the bands.
    if (auto* scope = findScope (device))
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

    // The curve, lit up to the level heard, the bands with their reductions and Monitor's level marks, repainted when they
    // move.
    curvePart->curve.setHeardLevel (shownHeard[(size_t) selectedBand]);
    auto numbers = values;
    numbers.push_back (shownHeard[(size_t) selectedBand]);
    numbers.insert (numbers.end(), shownReduction.begin(), shownReduction.end());
    numbers.insert (numbers.end(), shownBoost.begin(), shownBoost.end());

    if (drawnValues.changed (std::move (numbers)))
    {
        curvePart->curve.repaint();
        bandsGraph->repaint();
        analysis->repaint();
    }
}
} // namespace phazite::ui
