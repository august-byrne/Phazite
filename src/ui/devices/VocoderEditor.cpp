// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VocoderEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "SidechainMenus.h"
#include "devices/core/Values.h"
#include "devices/vocoder/Vocoder.h"
#include "model/base/Numbers.h"
#include "model/project/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Vocoder;

    constexpr float quietest = -60.0f;  // the bottom of a column, in decibels
    constexpr float lightHeight = 4.0f; // each light in a column, and the gap above it
    constexpr float lightGap = 2.0f;
    constexpr float markHeight = 8.0f; // where a band listens, along the bottom over the frequencies' numbers
    constexpr float lightFall = 0.8f;  // of a column's height, kept per refresh, so that it falls smoothly
    constexpr int buzzNote = 48;       // C3 (middle C is C4, as the piano roll names it): the buzz at no pitch
    constexpr float consonantRadius = 5.0f;
    constexpr float carrierBarWidth = 64.0f; // how loud the carrier plays, under its name
    constexpr float carrierBarHeight = 3.0f;
    constexpr int trackPickerWidth = 112; // the carrier track's picker, in the header after the carrier's buttons
    constexpr float bandFloor = -30.0f;   // the foot of a band drawn at rest, in decibels below its centre, on the lights' scale
    constexpr float levelStep = 12.0f;    // the lights' scale's lines and numbers, every so many decibels
} // namespace

class VocoderEditor::Bands : public juce::Component,
                             public juce::SettableTooltipClient,
                             public graph::AxisLabels,
                             private DisplayTicker::Display
{
public:
    explicit Bands (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          formant (getParameterOf (device, Vocoder::formant))
    {
        setTitle (words::vocoderEditor::titles::vocoderBands);
        setDescription (words::vocoderEditor::descriptions::theVoicesLevelIn);

        // The whole picture moves the carrier's bands: a left-and-right arrow over it, and the hint bar says so.
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        setTooltip (words::vocoderEditor::tooltips::dragSidewaysToMove);

        parameters = getAllParameters (device, Vocoder::info);
        values = getDefaultValues (Vocoder::info);

        readValues();
        readTexts();

        drag.onCancelled = [this]
        {
            readValues();
            repaint();
        };

        // One handle, all of it: the Formant.
        drag.makeHandles = [this]
        {
            return std::vector<graph::Handle> { { .parameters = { &formant },
                                                  .shape = graph::Handle::Shape::area,
                                                  .fieldAtPointer = true,
                                                  .cursor = juce::MouseCursor::LeftRightResizeCursor } };
        };
    }

    float getShownLevel (int band) const { return shown[(size_t) band]; }
    float getShownConsonant() const { return consonant; }

    // What the corner says of the carrier, beside the header that names it: the Buzz's note ("Buzz C3"), or, while Track has
    // no track to play, that it needs one; nothing otherwise (the header's buttons and the picker say the rest).
    const juce::String& getCornerText() const noexcept { return cornerText; }

    // Under the pointer, or dragged: the lines from the marks to the columns, which a drag leans, light up.
    bool isLit() const { return drag.getLit().has_value(); }

    bool needsTrack() const
    {
        return devices::choice<Vocoder::Carrier> (values, Vocoder::carrier) == Vocoder::Carrier::track
               && ! device.getSidechainSource().track.isValid();
    }

    graph::FrequencyAxis getFrequencies() const { return { getLocalBounds().toFloat().reduced (1.0f) }; }

    // The lights' scale, the graph's one: from the quietest at the columns' foot to 0 dB at the top of their lights, every
    // light lit. The bands at rest are drawn on it too.
    graph::LevelAxis getLevels() const
    {
        const auto columns = getColumnArea();
        return { columns.withTop (columns.getBottom() - (float) getNumLights() * (lightHeight + lightGap)), quietest, 0.0f };
    }

    void resized() override
    {
        readTexts();
        readBandShapes();
        placeLabels();
    }

    void lookAndFeelChanged() override { placeLabels(); }

    // Whether the corner says the bands and their range: wherever it fits beside what it says of the carrier.
    bool saysRange() const { return rangeFits; }

    // Each band as drawn at rest (for tests): its outline, where it plays the carrier, as wide as Band Width makes it.
    const std::vector<juce::Path>& getBandShapes() const noexcept { return bandShapes; }
    VocoderEditor::BandWork getBandWork() const noexcept { return bandWork; }

    juce::Point<float> getColumnPosition (int band) const
    {
        const auto area = getColumnArea();
        return { getFrequencies().xFor (Vocoder::getCarrierBandFrequency (values, band, getSampleRate())), area.getBottom() };
    }

    // Where a band's light is drawn, counted from its column's foot (for tests: paint() places each so).
    juce::Rectangle<float> getLight (int band, int light) const
    {
        const auto columns = getColumnArea();
        return placeLight (columns, getColumnPosition (band).x, getColumnWidth (columns), light);
    }

    int getNumLights() const { return std::max (1, (int) (getColumnArea().getHeight() / (lightHeight + lightGap))); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const auto frequencies = getFrequencies();
        graph::paintBackground (g, p, getLook (*this), area);
        graph::paintFrequencyGrid (g, p, frequencies);
        graph::paintLevelLines (g, p, getLevels(), levelStep);

        const auto count = Vocoder::getNumBands (values);
        const auto columns = getColumnArea();
        const auto marks = getMarkArea();
        const auto spacing = columns.getWidth() / (float) std::max (1, count);
        const auto columnWidth = getColumnWidth (columns);
        const auto numLights = getNumLights();

        // The bands, at rest: under all of them one faint wash, as high as the highest there (so that where they overlap
        // it stays as faint); over it each band's outline, where it plays the carrier and how wide, where the bands stand far
        // enough apart for their outlines to read rather than fill; under its lights.
        g.setColour (tint.withAlpha (GraphTint::bandWash));
        g.fillPath (bandsWash);

        if (spacing >= (float) Space::s)
        {
            g.setColour (tint.withAlpha (GraphTint::bandLine));

            for (const auto& shape : bandShapes)
                g.strokePath (shape, juce::PathStrokeType (GraphTint::guideWidth));
        }

        for (int band = 0; band < count; ++band)
        {
            const auto x = getColumnPosition (band).x;
            const auto listensAt = frequencies.xFor (Vocoder::getBandFrequency (values, band));

            // Where it listens, and the lean from there to where it plays: lit while a drag would lean it.
            g.setColour (isLit() ? p.text : p.textMuted.withAlpha (GraphTint::marker));
            g.drawLine (listensAt, marks.getBottom() - 1.0f, x, columns.getBottom() + 1.0f, isLit() ? 1.5f : 1.0f);

            // Its column: the lights the voice reaches, lit.
            const auto decibels = juce::Decibels::gainToDecibels (shown[(size_t) band], quietest);
            const auto lit =
                roundToNearestInt ((decibels - quietest) / -quietest * (float) numLights); // a plug-in's sound may be no number

            g.setColour (tint);

            for (int light = 0; light < std::min (lit, numLights); ++light)
                g.fillRect (placeLight (columns, x, columnWidth, light));
        }

        paintAxisLabels (g, p); // over the bands and their lights

        // What it says: of the carrier, at the right, in the warning colour when it needs a track; and at the left the bands
        // and their range, which More sets, wherever it fits (the Formant's knob is always beside it, which says that).
        if (needsTrack())
        {
            g.setColour (p.warning);
            g.setFont (juce::FontOptions (TextSize::small));
            g.drawText (cornerText, area.reduced ((float) Space::xs), juce::Justification::topRight, true);
        }
        else
        {
            graph::paintReadout (g, p, area, cornerText, juce::Justification::topRight);
        }

        if (saysRange())
            graph::paintReadout (g, p, area, rangeText, juce::Justification::topLeft);

        // How loud the carrier plays, under what the corner says of it: nothing while it is silent.
        const auto bar =
            juce::Rectangle<float> (area.getRight() - (float) Space::xs - carrierBarWidth,
                                    area.getY() + (float) Space::xs + TextSize::small + 1.0f, carrierBarWidth, carrierBarHeight);
        const auto carrierDecibels = juce::Decibels::gainToDecibels (carrierLevel, quietest);
        g.setColour (tint.withAlpha (GraphTint::grid * 1.2f));
        g.fillRect (bar);
        g.setColour (tint);
        g.fillRect (bar.withWidth (bar.getWidth() * (carrierDecibels - quietest) / -quietest));

        const auto light = juce::Rectangle<float> (2.0f * consonantRadius, 2.0f * consonantRadius)
                               .withCentre ({ area.getRight() - (float) Space::s - consonantRadius,
                                              area.getY() + (float) Space::xs + TextSize::small + (float) Space::s + 4.0f });
        g.setColour (tint.withAlpha (GraphTint::grid + (1.0f - GraphTint::grid) * consonant));
        g.fillEllipse (light);
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (words::vocoderEditor::texts::consonant,
                    light.withRightX (light.getX() - (float) Space::xs).withLeft (area.getX()).expanded (0.0f, 4.0f),
                    juce::Justification::centredRight, true);
    }

    // A drag sideways moves the carrier's bands by as far as the pointer goes, in semitones, as one undo step.
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto* handle = drag.findAt (e.position);

        if (handle == nullptr || e.mods.isPopupMenu())
            return;

        drag.take (*handle); // from its value set by hand (graph::HandleDrag)
        startHertz = getFrequencies().frequencyAt (e.position.x);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto semitones = 12.0 * std::log2 (getFrequencies().frequencyAt (e.mouseDownPosition.x + drag.getMoved (e).x) / startHertz);
        drag.set (0, drag.getStart (0) + (float) semitones);
        readValues();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

private:
    DeviceHandle device;
    ParameterHandle formant;
    std::vector<ParameterHandle> parameters; // every parameter, in the vocoder's order
    std::vector<float> values;
    std::array<float, Vocoder::maxBands> shown {};
    float consonant = 0.0f, carrierLevel = 0.0f;
    DrawnNumbers drawn;
    graph::HandleDrag drag { *this }; // after the handle it moves
    double startHertz = 1000.0;
    std::array<float, 7> textsReadFor {};   // what the corner's texts were made for
    std::array<float, 10> shapesReadFor {}; // and the bands' shapes
    std::vector<juce::Path> bandShapes;
    juce::Path bandsWash;
    VocoderEditor::BandWork bandWork;           // done to make them last
    std::vector<float> leftLevels, rightLevels; // a band's levels out from its centre, a pixel at a time
    juce::String cornerText, rangeText;
    bool rangeFits = false;

    // The columns, under the corner's words and the consonant's mark and over the marks' strip, which stands over the
    // frequencies' numbers, clear of them (as Motion's reach does), so that lit lights and the bands' outlines leave the
    // numbers to read.
    juce::Rectangle<float> getColumnArea() const
    {
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        area.removeFromTop (TextSize::small + 2.0f * (float) Space::xs + 2.0f * consonantRadius + (float) Space::s + 4.0f);
        return area.withBottom (std::max (area.getY(), getMarkArea().getY()));
    }

    // Where each band listens, a strip along the bottom just over the frequencies' numbers.
    juce::Rectangle<float> getMarkArea() const
    {
        const auto bottom = graph::getFrequencyNumbersRow (getFrequencies()).getY() - (float) Space::xs;
        return getFrequencies().area.withBottom (bottom).withTop (bottom - markHeight);
    }

    // A column as wide as its bands' spacing leaves room for, within bounds; and a light in it, counted from its foot.
    float getColumnWidth (juce::Rectangle<float> columns) const
    {
        return juce::jlimit (3.0f, 12.0f, columns.getWidth() / (float) std::max (1, Vocoder::getNumBands (values)) * 0.6f);
    }

    static juce::Rectangle<float> placeLight (juce::Rectangle<float> columns, float x, float columnWidth, int light)
    {
        const auto y = columns.getBottom() - (float) (light + 1) * (lightHeight + lightGap) + lightGap;
        return { x - columnWidth * 0.5f, y, columnWidth, lightHeight };
    }

    // Its numbers, the lights' every 12 dB and the frequencies' (graph::placeAxisLabels()), under the row its bands' range is
    // said in at its left (and what it says of the carrier at its right).
    void placeLabels()
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        placeAxisLabels (getFrequencies(), getLevels(), levelStep, area, area.withBottom (graph::getReadoutRow (area).getBottom()));
    }

    double getSampleRate() const
    {
        auto* scope = findScope (device);
        return scope != nullptr ? scope->getSampleRate() : 48000.0;
    }

    void readValues() { ui::readValues (parameters, values); }

    // The bands' shapes at rest, from Bands, Low, High, Band Width and Formant (Vocoder::getBandShape()), each from its foot
    // to its foot on the lights' scale (getLevels()), its centre at 0 dB, at their top, and its foot at bandFloor, half-way
    // down, so that nothing on the graph reads against a scale it isn't drawn to: made again only when those or the room
    // changed, with each band's sections designed once and its level worked out once a pixel.
    void readBandShapes()
    {
        const auto columns = getColumnArea();
        const auto rate = getSampleRate();
        const std::array<float, 10> now { values[Vocoder::bands],
                                          values[Vocoder::lowFrequency],
                                          values[Vocoder::highFrequency],
                                          values[Vocoder::bandWidth],
                                          values[Vocoder::formant],
                                          (float) rate,
                                          columns.getX(),
                                          columns.getY(),
                                          columns.getWidth(),
                                          columns.getHeight() };

        if (std::equal (now.begin(), now.end(), shapesReadFor.begin(), [] (float a, float b) { return juce::exactlyEqual (a, b); }))
            return;

        shapesReadFor = now;
        bandShapes.clear();
        bandsWash.clear();
        bandWork = {};

        if (columns.isEmpty())
            return;

        const auto frequencies = getFrequencies();
        const auto levels = getLevels();
        const auto foot = levels.yFor (bandFloor);
        const auto count = Vocoder::getNumBands (values);
        const auto left = std::floor (columns.getX());
        std::vector<float> highest ((size_t) std::ceil (columns.getWidth()) + 2, foot); // a pixel at a time

        for (int band = 0; band < count; ++band)
        {
            const auto response = Vocoder::getBandShape (values, band, rate);
            ++bandWork.sections;

            const auto levelAt = [&] (float x)
            {
                ++bandWork.levels;
                return (float) juce::Decibels::gainToDecibels (response.getMagnitude (frequencies.frequencyAt (x), rate),
                                                               (double) bandFloor - 1.0);
            };

            // From the centre out each way to where it is under the foot, a pixel at a time, keeping each level: the
            // left's from the centre down, the right's from the centre up.
            const auto centre = frequencies.xFor (Vocoder::getCarrierBandFrequency (values, band, rate));
            leftLevels.assign (1, levelAt (centre));
            rightLevels.assign (1, leftLevels.front());
            auto from = centre, to = centre;

            while (from > columns.getX() && leftLevels.back() > bandFloor)
            {
                from -= 1.0f;
                leftLevels.push_back (levelAt (from));
            }

            while (to < columns.getRight() && rightLevels.back() > bandFloor)
            {
                to += 1.0f;
                rightLevels.push_back (levelAt (to));
            }

            juce::Path shape;
            shape.startNewSubPath (from, foot);
            auto x = from; // a pixel's step from the foot goes back the way the walk came, to the same places

            const auto drawTo = [&] (float level)
            {
                const auto y = std::min (foot, levels.yFor (level));
                shape.lineTo (x, y);
                auto& top = highest[(size_t) juce::jlimit (0, (int) highest.size() - 1, juce::roundToInt (x - left))];
                top = std::min (top, y);
                x += 1.0f;
            };

            for (auto step = leftLevels.size() - 1; step > 0; --step)
                drawTo (leftLevels[step]);

            for (const auto level : rightLevels)
                drawTo (level);

            shape.lineTo (to, foot);
            bandShapes.push_back (std::move (shape));
        }

        bandsWash.startNewSubPath (left, foot);

        for (size_t place = 0; place < highest.size(); ++place)
            bandsWash.lineTo (left + (float) place, highest[place]);

        bandsWash.lineTo (left + (float) (highest.size() - 1), foot);
        bandsWash.closeSubPath();
    }

    // The corner's texts, and whether the range fits beside what it says of the carrier and its level's bar, made again only when what they say
    // or the room for them changed: never as it paints.
    void readTexts()
    {
        const auto count = Vocoder::getNumBands (values);
        const auto carrier = devices::choice<Vocoder::Carrier> (values, Vocoder::carrier, (int) Vocoder::Carrier::track + 1);
        std::array<float, 7> now { (float) count,
                                   values[Vocoder::lowFrequency],
                                   values[Vocoder::highFrequency],
                                   (float) carrier,
                                   (float) juce::roundToInt (values[Vocoder::pitch]),
                                   needsTrack() ? 1.0f : 0.0f,
                                   (float) getWidth() };

        if (std::equal (now.begin(), now.end(), textsReadFor.begin(), [] (float a, float b) { return juce::exactlyEqual (a, b); }))
            return;

        textsReadFor = now;
        namespace said = words::vocoderEditor;
        cornerText = carrier == Vocoder::Carrier::buzz ? juce::String (said::carriers::buzz (juce::MidiMessage::getMidiNoteName (
                                                             buzzNote + juce::roundToInt (values[Vocoder::pitch]), true, true, 4)))
                     : needsTrack()                    ? juce::String (said::carriers::noTrack)
                                                       : juce::String();
        rangeText = said::readouts::bands (count, graph::formatFrequency (values[Vocoder::lowFrequency]),
                                           graph::formatFrequency (values[Vocoder::highFrequency]));
        const juce::Font font { juce::FontOptions (TextSize::small) };
        // The carrier's corner is as wide as what it says or, saying nothing, as its level's bar under that.
        const auto corner = std::max (carrierBarWidth, juce::GlyphArrangement::getStringWidth (font, cornerText));
        const auto both = juce::GlyphArrangement::getStringWidth (font, rangeText) + (float) Space::m + corner;
        rangeFits = both <= getLocalBounds().toFloat().reduced (1.0f + (float) Space::xs).getWidth();
    }

    void tick() override
    {
        readValues();

        if (auto* vocoder = findProcessor<Vocoder> (device))
        {
            // Each column rises at once and falls smoothly, until it is out.
            const auto fall = [] (float now, float before)
            {
                const auto level = std::max (now, before * lightFall);
                return level < 1.0e-4f ? 0.0f : level;
            };

            for (int band = 0; band < Vocoder::maxBands; ++band)
                shown[(size_t) band] = fall (vocoder->getBandLevel (band).get(), shown[(size_t) band]);

            consonant = fall (vocoder->getConsonant().get(), consonant);
            carrierLevel = fall (vocoder->getCarrierLevel().get(), carrierLevel);
        }

        readTexts();
        readBandShapes();
        auto numbers = values;
        numbers.insert (numbers.end(), shown.begin(), shown.end());
        numbers.insert (numbers.end(),
                        { consonant, carrierLevel, (float) getSampleRate(), needsTrack() ? 1.0f : 0.0f, saysRange() ? 1.0f : 0.0f });

        if (drawn.changed (std::move (numbers)))
            repaint();
    }
};

//==============================================================================
//==============================================================================
// The track that carries (the vocoder's sidechain), in the header after the carrier's buttons, given the project: faint while
// the carrier isn't Track, as a control is that does nothing as the device is set now, but its menu still opens and its
// tooltip still shows, as picking a track makes Track the carrier in the same undo step (model/mixer/MixerModel.h:
// setSidechainSource()). It shows the track again as the song changes (an undo, a track renamed).
class VocoderEditor::TrackPicker : public SidechainButton,
                                   private DisplayTicker::Display
{
public:
    TrackPicker (ProjectContext& projectContext, DeviceID id, const DeviceHandle& d)
        : SidechainButton (projectContext, id),
          DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          context (projectContext),
          device (d),
          carrier (getParameterOf (device, Vocoder::carrier))
    {
        setTitle (words::vocoderEditor::titles::carrierTrack);
        setNoneMeaning ({});
        showFaint();
    }

    bool isFaint() const noexcept { return faint; }

private:
    ProjectContext& context;
    DeviceHandle device;
    ParameterHandle carrier;
    int shownSongVersion = -1;
    bool faint = false;

    void showFaint()
    {
        const auto now =
            devices::choice<Vocoder::Carrier> (carrier.getValue(), (int) Vocoder::Carrier::track + 1) != Vocoder::Carrier::track;

        if (std::exchange (faint, now) != now || shownSongVersion < 0)
            setAlpha (now ? SwitchTint::partOff : 1.0f);
    }

    void tick() override
    {
        showFaint();

        if (context.getSongVersion() == shownSongVersion)
            return;

        shownSongVersion = context.getSongVersion();
        show (device.getSidechainSource());
    }
};

//==============================================================================
namespace
{
    // The carrier's Pitch, compact, then Formant and Unvoiced, large, their names' lines level: what the carrier plays, then
    // how the voice shapes it; and under them at the right end, the Output. Narrower than that (a third of the dock), the
    // Pitch and the Output in a row, at its ends, over Formant and Unvoiced, wrapping where they don't fit side by side: one
    // part, under no tabs.
    class VoiceRow : public juce::Component
    {
    public:
        VoiceRow (ParameterControls& pitchControls, ParameterControls& voiceControls, ParameterControls& outputControls)
            : pitch (pitchControls),
              voice (voiceControls),
              output (outputControls)
        {
            voice.wrapWhereNarrow();
            addAndMakeVisible (pitch);
            addAndMakeVisible (voice);
            addAndMakeVisible (output);
        }

        int getPreferredWidth() const { return pitch.getPreferredWidth() + Space::m + voice.getPreferredWidth(); }
        int getPreferredHeight() const { return getTopHeight() + Space::s + output.getPreferredHeight(); }

        // Its heights at a width: as above where that fits it, else the Pitch and the Output over Formant and Unvoiced.
        DeviceLayout::Part::Heights getHeightsAt (int width) const
        {
            if (width >= getPreferredWidth())
                return { .height = getPreferredHeight(), .minimum = getPreferredHeight(), .whole = getPreferredHeight() };

            const auto over = getNarrowTopHeight() + Space::xs;
            const auto whole = voice.getPreferredHeightForWidth (width) + over;
            return { .height = whole, .minimum = voice.getHeightForWidth (width) + over, .whole = whole };
        }

        void resized() override
        {
            auto area = getLocalBounds();

            if (area.getWidth() < getPreferredWidth())
            {
                const auto top = area.removeFromTop (getNarrowTopHeight());
                pitch.setBounds (top.withWidth (std::min (top.getWidth(), pitch.getPreferredWidth())));
                output.setBounds (top.withLeft (std::max (top.getX(), top.getRight() - output.getPreferredWidth())));
                voice.setBounds (area.withTrimmedTop (Space::xs));
                return;
            }

            const auto row = area.removeFromTop (getTopHeight());
            pitch.setBounds (row.withWidth (pitch.getPreferredWidth()).withTrimmedTop (getTopHeight() - pitch.getPreferredHeight()));
            const auto voiceArea = row.withTrimmedLeft (pitch.getPreferredWidth() + Space::m)
                                       .withWidth (voice.getPreferredWidth())
                                       .withTrimmedTop (getTopHeight() - voice.getPreferredHeight());
            voice.setBounds (voiceArea);
            area.removeFromTop (Space::s);
            output.setBounds (area.withHeight (output.getPreferredHeight())
                                  .withLeft (voiceArea.getRight() - output.getPreferredWidth())
                                  .withWidth (output.getPreferredWidth()));
        }

    private:
        ParameterControls& pitch;  // the editor's
        ParameterControls& voice;  // the editor's
        ParameterControls& output; // the editor's

        int getTopHeight() const { return std::max (pitch.getPreferredHeight(), voice.getPreferredHeight()); }
        int getNarrowTopHeight() const { return std::max (pitch.getPreferredHeight(), output.getPreferredHeight()); }
    };
} // namespace

//==============================================================================
VocoderEditor::VocoderEditor (const DeviceHandle& handle, ProjectContext* context, DeviceID id)
    : DeviceEditorBase (handle)
{
    namespace texts = words::vocoderEditor::texts;
    namespace tooltips = words::vocoderEditor::tooltips;

    // The header: the carrier, its four buttons, and given the project, the track that carries after them.
    addHeaderChoice (Vocoder::carrier, { tooltips::buzz, tooltips::noise, tooltips::voice, tooltips::track });

    if (context != nullptr)
    {
        auto& picker = keep (std::make_unique<TrackPicker> (*context, id, device));
        trackPicker = &picker;
        addToHeader (picker, trackPickerWidth, SidechainButton::minimumWidth);
    }

    // The bands first, taking the width, untitled, as their readout names them.
    auto& shown = keep (std::make_unique<Bands> (device));
    bands = &shown;

    // Then one part: the carrier's Pitch, faint and still but for the Buzz, which it tunes; Formant and Unvoiced, large; and
    // at the right end, under them, Output.
    const auto buzzes = [] (const std::vector<float>& values)
    {
        return devices::choice<Vocoder::Carrier> (values[(size_t) Vocoder::carrier], (int) Vocoder::Carrier::track + 1)
               == Vocoder::Carrier::buzz;
    };
    auto& pitchControls = makeControls ({ ParameterEntry (Vocoder::pitch, texts::pitch).doingSomethingWhile (buzzes) }, 1);
    auto& voiceControls = makeControls ({ Vocoder::formant, Vocoder::unvoiced }, 2, ParameterControls::Size::large);
    auto& outputControls = makeControls ({ { Vocoder::output, texts::output } }, 1);
    auto& row = keep (std::make_unique<VoiceRow> (pitchControls, voiceControls, outputControls));
    // On a page of its own (a third of the dock), the Controls names it, beside the Bands' page: a word none of its knobs,
    // nor a carrier, says.
    const DeviceLayout::Part voice { .title = {},
                                     .name = words::vocoderEditor::parts::controls,
                                     .content = &row,
                                     .width = row.getPreferredWidth(),
                                     .height = row.getPreferredHeight(),
                                     .minimumHeight = row.getPreferredHeight(),
                                     .grows = false,
                                     .minimumWidth = 0,
                                     .titleSwitch = nullptr,
                                     .heightsAt = [kept = &row] (int rowWidth) { return kept->getHeightsAt (rowWidth); },
                                     .takesWidth = false };
    const DeviceLayout::Part bandsPart { .title = {},
                                         .name = words::vocoderEditor::parts::bands,
                                         .content = &shown,
                                         .width = 340,
                                         .height = voice.height,
                                         .minimumHeight = 120,
                                         .grows = true,
                                         .minimumWidth = GraphTint::minimumWidth,
                                         .titleSwitch = nullptr,
                                         .heightsAt = nullptr,
                                         .takesWidth = true };

    // More: the bands' range and their response.
    const auto range = makeControlsPart (texts::range,
                                         { { Vocoder::bands, texts::bands },
                                           { Vocoder::lowFrequency, texts::low },
                                           { Vocoder::highFrequency, texts::high },
                                           { Vocoder::bandWidth, texts::bandWidth } },
                                         4);
    const auto response = makeControlsPart (texts::response,
                                            { { Vocoder::attack, texts::attack },
                                              { Vocoder::release, texts::release },
                                              { Vocoder::brightness, texts::brightness },
                                              { Vocoder::stereo, texts::width } },
                                            4);
    setParts ({ { bandsPart }, { voice } }, { { range, response } });
}

VocoderEditor::~VocoderEditor() = default;

juce::Component& VocoderEditor::getBands() const noexcept
{
    return *bands;
}

SidechainButton* VocoderEditor::getTrackPicker() const noexcept
{
    return trackPicker;
}

bool VocoderEditor::isTrackPickerFaint() const
{
    return trackPicker != nullptr && trackPicker->isFaint();
}

bool VocoderEditor::doBandsSayTheirRange() const
{
    return bands->saysRange();
}

const std::vector<juce::Path>& VocoderEditor::getBandShapes() const
{
    return bands->getBandShapes();
}

VocoderEditor::BandWork VocoderEditor::getBandWork() const
{
    return bands->getBandWork();
}

bool VocoderEditor::isBandsLit() const
{
    return bands->isLit();
}

float VocoderEditor::getShownLevel (int band) const
{
    return bands->getShownLevel (band);
}

float VocoderEditor::getShownConsonant() const
{
    return bands->getShownConsonant();
}

juce::String VocoderEditor::getCornerText() const
{
    return bands->getCornerText();
}

juce::Point<float> VocoderEditor::getColumnPosition (int band) const
{
    return bands->getColumnPosition (band);
}

graph::LevelAxis VocoderEditor::getLevels() const
{
    return bands->getLevels();
}

graph::FrequencyAxis VocoderEditor::getFrequencies() const
{
    return bands->getFrequencies();
}

juce::Rectangle<float> VocoderEditor::getLight (int band, int light) const
{
    return bands->getLight (band, light);
}

int VocoderEditor::getNumLights() const
{
    return bands->getNumLights();
}
} // namespace phazite::ui
