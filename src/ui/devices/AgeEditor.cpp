// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AgeEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphDot.h"
#include "devices/age/Age.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/ValueText.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Age;

    constexpr float twoPi = juce::MathConstants<float>::twoPi;
    constexpr int historyLength = 300;    // the pitch's readings shown: three seconds of them
    constexpr int mostSpecks = 48;        // crackles shown on the record at once
    constexpr double speckSeconds = 1.8;  // how long one shows, fading
    constexpr int mostSpecksATick = 6;    // of the crackles that came since the last refresh, at most so many specks
    constexpr float stylusAngle = -0.55f; // where the stylus rests on the record, in radians from the right, up being negative
    constexpr float stylusReach = 0.72f;  // and how far out, as a part of the record's radius
    constexpr float labelSize = 0.34f, innerGroove = 0.42f, outerGroove = 0.97f;   // as parts of the record's radius
    constexpr float grooveSpacing = 3.0f, grooveLine = 0.6f, spindleRadius = 2.0f; // in pixels
    constexpr float mostWobble = 0.08f; // how far off its centre the deepest wow draws the record, as a part of its radius
    constexpr float wheelStep = 0.04f;  // of the rate's travel a notch of the wheel turns it
    constexpr float speckSize = 2.2f;   // the largest crackle's speck's radius is 1.6 times this
    constexpr float litFall = 0.75f;    // of the stylus's light, kept per refresh
    constexpr float hubSize = 0.3f, spokes = 3.0f, flange = 0.92f, spokeReach = 0.8f; // as parts of a reel's radius; its spokes
    constexpr float reelsWide = 0.25f, reelsTall = 0.36f; // a reel's radius, at most, as parts of the picture's width and height
    constexpr float headBelow = 1.6f;                     // how far under a reel's middle the head is, as a part of its radius
    constexpr float headWidth = 2.0f * GraphTint::handleRadius, headHeight = (float) Space::xs + GraphTint::curveWidth; // its head
    constexpr float brokenFall = 0.8f;                      // of a dropout's break in the tape's line, kept per refresh
    constexpr float gapWidth = 2.0f * GraphTint::dotRadius; // the break's width, at its widest
    constexpr float reelsAspect = 1.4f;                     // the tape's reels side by side: their area's width to its height
    constexpr int pitchStripHeight = 48;                    // the pitch's strip under the record or the reels, at least,
    constexpr int pitchBesideWidth = 160;                   // and beside them, where the picture is as much wider than tall
    constexpr int pictureWidth = 240, pictureLeast = 120;   // the picture's width, and the least it narrows to

    // What a press takes: the wow, or nothing.
    constexpr int wowTarget = -1, nothing = -2;

    const juce::String recordAbout (words::ageEditor::texts::theRecordTurningAt);
    const juce::String tapeAbout (words::ageEditor::texts::theTapesTwoReels);

    // Each medium's page: what the tab says it is.
    const std::vector<juce::String> mediumTips {
        words::ageEditor::texts::recordATurntablesWarp,
        words::ageEditor::texts::tapeATapeMachines,
    };

    // What the hint bar says of what a press takes.
    juce::String describe (int target, bool tape)
    {
        if (target == wowTarget)
            return tape ? words::ageEditor::texts::dragTapeWow : words::ageEditor::texts::dragRecordWow;

        return tape ? tapeAbout : recordAbout;
    }

    const devices::ParameterInfo& getInfo (devices::DeviceParameter parameter)
    {
        return Age::info.parameters[(size_t) parameter.getIndex()];
    }

    // "+3.2 ct", "-12 ct", "0 ct".
    juce::String formatCents (float cents)
    {
        return formatParameterValue (getInfo (Age::wow), cents);
    }

    juce::Rectangle<float> circle (juce::Point<float> at, float radius)
    {
        return juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (at);
    }
} // namespace

//==============================================================================
class AgeEditor::Picture : public juce::Component,
                           public juce::TooltipClient,
                           private DisplayTicker::Display
{
public:
    explicit Picture (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          wow (getParameterOf (device, Age::wow)),
          rate (getParameterOf (device, Age::wowRate)),
          history (historyLength, 0.0f),
          pulled (512)
    {
        parameters = getAllParameters (device, Age::info);
        values = getDefaultValues (Age::info);
        readValues();
        showMedium();

        // Named after the device, as its tabs name the medium it draws: one name in both media, which names its page where the
        // editor shows pages.
        setTitle (words::ageEditor::titles::age);

        drag.onCancelled = [this]
        {
            readValues();
            repaint();
        };

        drag.makeHandles = [this] { return makeHandles(); };

        // What came before the editor opened isn't shown.
        if (auto* age = findProcessor<Age> (device))
        {
            age->getSurfaceNoise().takeClicks();
            age->getSurfaceNoise().getLargest().take();
            age->getTapeWear().takeDropouts();
        }
    }

    ~Picture() override
    {
        if (auto* age = findProcessor<Age> (device))
            age->getPitchTap().setListening (false);
    }

    float getTurn() const noexcept { return shownTurn; }
    float getPitch() const noexcept { return shownPitch; }
    int getNumReadings() const noexcept { return readingsTaken; }
    int getNumSpecks() const noexcept { return (int) specks.size(); }
    bool isBroken() const noexcept { return broken > 0.0f; }
    bool showsTape() const noexcept { return Age::getMedium (values) == Age::Medium::tape; }

    // The record (or the reels) at the top, as large as the width lets them be over the pitch's strip at its least, and the
    // pitch's strip under them, as tall as is left; or, where the picture is wide enough (taking the width of a wider editor),
    // the record at the left, as tall as the picture, and the pitch beside it.
    bool showsPitchBeside() const
    {
        return (float) getWidth() - (float) getHeight() * getAspect() - (float) Space::xs >= (float) pitchBesideWidth;
    }

    juce::Rectangle<float> getMediumArea() const
    {
        const auto area = getLocalBounds().toFloat();

        if (showsPitchBeside())
            return area.withWidth (std::min (area.getHeight() * getAspect(), area.getWidth() * 0.5f));

        const auto height = std::min (area.getWidth() / getAspect(), area.getHeight() - (float) (pitchStripHeight + Space::xs));
        return area.withHeight (std::max (1.0f, height));
    }

    juce::Rectangle<float> getPitchArea() const
    {
        const auto area = getLocalBounds().toFloat();
        const auto medium = getMediumArea();
        return showsPitchBeside() ? area.withTrimmedLeft (medium.getWidth() + (float) Space::xs)
                                  : area.withTrimmedTop (medium.getHeight() + (float) Space::xs);
    }

    // The record's middle as it is drawn now, off the area's middle by its wow, and its radius.
    std::pair<juce::Point<float>, float> getDisc() const
    {
        const auto area = getMediumArea().reduced ((float) Space::xs);
        const auto radius = std::max (1.0f, std::min (area.getWidth(), area.getHeight()) * 0.5f);
        const auto off = radius * mostWobble * std::sqrt (juce::jlimit (0.0f, 1.0f, values[Age::wow] / getInfo (Age::wow).maximum));
        const auto angle = twoPi * shownTurn;
        return { area.getCentre() + juce::Point<float> (std::cos (angle), std::sin (angle)) * off, radius };
    }

    // The tape's two reels: their middles and their radius.
    struct Reels
    {
        juce::Point<float> left, right;
        float radius;
    };

    Reels getReels() const
    {
        const auto area = getMediumArea().reduced ((float) Space::xs);
        const auto radius = std::max (1.0f, std::min (area.getWidth() * reelsWide, area.getHeight() * reelsTall));
        const auto y = area.getY() + radius;
        return { { area.getX() + radius, y }, { area.getRight() - radius, y }, radius };
    }

    juce::Point<float> getCentre() const
    {
        if (! showsTape())
            return getDisc().first;

        const auto reels = getReels();
        return (reels.left + reels.right) * 0.5f;
    }

    void resized() override { drag.handlesChanged(); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);

        if (showsTape())
            paintTape (g, p, tint);
        else
            paintRecord (g, p, tint);

        paintPitch (g, p, tint);
    }

    // On the record, the reels or the pitch, a drag up or down is the wow, as one undo step.
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        // Each from its value set by hand, the press changing nothing (graph::HandleDrag).
        const auto* handle = drag.findAt (e.position);

        if (handle != nullptr)
            drag.take (*handle);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto range = wow.getRange();
        const auto moved = -drag.getMoved (e).y / std::max (1.0f, (float) getHeight()) * (range.end - range.start);
        drag.set (0, drag.getStart (0) + moved);
        readValues();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

    juce::String getTooltip() override { return drag.getTooltip(); }

    // The wheel turns the wow's rate: the record's speed, or the tape's drift's (in finer steps with Shift).
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& details) override
    {
        if (const auto* handle = drag.findAt (e.position); handle == nullptr || handle->wheel == nullptr)
        {
            drag.passWheelOn (e, details);
            return;
        }

        if (! wheelGesture.takes (e, details) || juce::approximatelyEqual (details.deltaY, 0.0f))
            return;

        const auto range = rate.getRange();
        const auto step = (details.deltaY > 0.0f ? wheelStep : -wheelStep) * graph::getFineFactor (e.mods);
        const auto along = range.convertTo0to1 (rate.getBaseValue()) + step;
        wheelGesture.turn (rate, range.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, along)));
        readValues();
        repaint();
    }

private:
    struct Speck
    {
        float angle; // on the record, from where it turns from
        float reach; // as a part of its radius
        float size;  // 0 to 1
        double age;  // seconds
    };

    DeviceHandle device;
    std::vector<ParameterHandle> parameters; // every parameter, in Age's order
    std::vector<float> values;
    ParameterHandle wow, rate;
    graph::HandleDrag drag { *this };          // after the handles it moves
    graph::WheelGesture wheelGesture { drag }; // and turns
    graph::LevelHistory history;               // the pitch's readings, in cents, oldest first
    std::vector<float> pulled;
    std::vector<Speck> specks;
    int readingsTaken = 0, specksMade = 0;
    float shownTurn = 0.0f, shownPitch = 0.0f, lit = 0.0f, broken = 0.0f;
    DrawnNumbers drawn;

    // The values as they play.
    void readValues() { ui::readValues (parameters, values); }

    // The record's area is square; the reels' wider than tall.
    float getAspect() const { return showsTape() ? reelsAspect : 1.0f; }

    // Its hint for the medium it draws, and what the hint bar says of what a press takes.
    void showMedium()
    {
        drag.handlesChanged();
        drag.describeElsewhere (describe (nothing, showsTape()));
    }

    // The medium and its pitch, the whole picture: the wow, the wheel turning its rate. The pointer moves up and down over it,
    // and the record or the reels light up. A value typed opens at the pointer's height.
    std::vector<graph::Handle> makeHandles()
    {
        const auto tape = showsTape();
        return { { .id = wowTarget,
                   .parameters = { &wow },
                   .wheel = &rate,
                   .shape = graph::Handle::Shape::area,
                   .fieldAtPointer = true,
                   .cursor = juce::MouseCursor::UpDownResizeCursor,
                   .about = [tape] { return describe (wowTarget, tape); } } };
    }

    // The pitch's scale, either way from the middle: a little more than the wow and the flutter reach, 5 cents at least.
    float getPitchScale() const
    {
        const auto reach = 1.25f * values[Age::wow] + 2.5f * values[Age::flutter];
        return std::max (5.0f, std::ceil (reach * 1.2f));
    }

    void tick() override
    {
        const auto wasTape = showsTape();
        readValues();

        if (showsTape() != wasTape)
            showMedium();

        if (auto* age = findProcessor<Age> (device))
        {
            auto& tap = age->getPitchTap();
            tap.setListening (true);

            for (int n; (n = tap.pull (pulled.data(), (int) pulled.size())) > 0;)
            {
                for (int i = 0; i < n; ++i)
                    history.push (pulled[(size_t) i]);

                readingsTaken = std::min (historyLength, readingsTaken + n);
            }

            shownTurn = age->getTurn().get();
            shownPitch = age->getPitch().get();

            // A speck for each crackle that came, under the stylus, at most a few a refresh: the largest as large as it was.
            auto& noise = age->getSurfaceNoise();
            const auto clicks = noise.takeClicks();
            const auto largest = noise.getLargest().take();

            for (int i = 0; i < std::min (clicks, mostSpecksATick); ++i)
            {
                ++specksMade;
                const auto reach = stylusReach + 0.05f * std::sin ((float) specksMade * 2.3999632f);
                specks.push_back ({ stylusAngle - twoPi * shownTurn, reach, i == 0 ? largest : 0.3f * largest, 0.0 });
            }

            lit = clicks > 0 ? 1.0f : lit * litFall;
            lit = lit < 0.01f ? 0.0f : lit;

            // The tape's line breaks as a dropout comes, as deep as it dips now, and closes again.
            auto& wear = age->getTapeWear();
            const auto dropouts = wear.takeDropouts();
            broken = std::max ({ dropouts > 0 ? 0.5f : 0.0f, wear.getDip().get(), broken * brokenFall });
            broken = broken < 0.02f ? 0.0f : broken;
        }

        for (auto& speck : specks)
            speck.age += 1.0 / DisplayTicker::ticksPerSecond;

        specks.erase (std::remove_if (specks.begin(), specks.end(), [] (const Speck& s) { return s.age >= speckSeconds; }), specks.end());

        if (specks.size() > (size_t) mostSpecks)
            specks.erase (specks.begin(), specks.begin() + (std::ptrdiff_t) (specks.size() - (size_t) mostSpecks));

        auto numbers = values;
        numbers.insert (numbers.end(), { shownTurn, shownPitch, lit, broken, (float) specks.size() });
        history.appendTo (numbers);

        for (const auto& speck : specks)
            numbers.insert (numbers.end(), { speck.angle, speck.reach, speck.size, (float) speck.age });

        if (drawn.changed (std::move (numbers)))
            repaint();
    }

    void paintRecord (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getMediumArea();
        graph::paintBackground (g, p, getLook (*this), area);
        const auto [centre, radius] = getDisc();
        const auto angle = twoPi * shownTurn; // clockwise, as a record turns seen from above

        // The record, its grooves, its label with a mark that turns with it, and the spindle's hole.
        g.setColour (p.surfaceRaised);
        g.fillEllipse (circle (centre, radius));
        g.setColour (p.text.withAlpha (GraphTint::grid));

        for (auto r = innerGroove * radius; r < outerGroove * radius; r += grooveSpacing)
            g.drawEllipse (circle (centre, r), grooveLine);

        g.setColour (tint.withAlpha (GraphTint::partCurve));
        g.fillEllipse (circle (centre, labelSize * radius));
        g.setColour (tint);
        g.drawLine ({ centre, centre + juce::Point<float> (std::cos (angle), std::sin (angle)) * (labelSize * radius) },
                    GraphTint::curveWidth);
        g.setColour (p.background);
        g.fillEllipse (circle (centre, spindleRadius));

        // Ringed while a drag would change its wow.
        if (drag.isLit (wowTarget))
            paintLitRing (g, p, centre, radius);

        // The crackles' specks, turning away with the record and fading.
        for (const auto& speck : specks)
        {
            const auto at =
                centre + juce::Point<float> (std::cos (angle + speck.angle), std::sin (angle + speck.angle)) * (speck.reach * radius);
            const auto fade = (float) (1.0 - speck.age / speckSeconds);
            g.setColour (p.text.withAlpha (juce::jlimit (0.0f, 1.0f, fade)));
            g.fillEllipse (circle (at, speckSize * (0.6f + speck.size)));
        }

        // The arm, from beyond the record's top right to the stylus, which stays where it is as the record swings under it; lit as
        // a crackle comes.
        const auto still = getMediumArea().reduced ((float) Space::xs).getCentre();
        const auto stylus = still + juce::Point<float> (std::cos (stylusAngle), std::sin (stylusAngle)) * (stylusReach * radius);
        const juce::Point<float> pivot { std::min (area.getRight() - (float) Space::s, still.x + radius), area.getY() + (float) Space::s };
        g.setColour (p.textMuted);
        g.drawLine ({ pivot, stylus }, GraphTint::curveWidth);
        g.setColour (lit > 0.0f ? tint.interpolatedWith (p.text, 0.5f * lit) : tint);
        g.fillEllipse (circle (stylus, GraphTint::handleRadius));

        graph::paintReadout (g, p, area, units::turnsPerMinute (juce::roundToInt (values[Age::wowRate] * 60.0f)),
                             juce::Justification::bottomLeft);
    }

    // A reel: its flange, its hub, and its spokes, turned as far as the tape has run.
    static void paintReel (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Point<float> centre, float radius, float angle)
    {
        g.setColour (p.surfaceRaised);
        g.fillEllipse (circle (centre, radius));
        g.setColour (p.text.withAlpha (GraphTint::grid));
        g.drawEllipse (circle (centre, radius * flange), grooveLine);
        g.setColour (tint.withAlpha (GraphTint::partCurve));
        g.fillEllipse (circle (centre, hubSize * radius));

        g.setColour (tint);

        for (int spoke = 0; spoke < (int) spokes; ++spoke)
        {
            const auto at = angle + twoPi * (float) spoke / spokes;
            const auto towards = juce::Point<float> (std::cos (at), std::sin (at));
            g.drawLine ({ centre + towards * (hubSize * radius), centre + towards * (spokeReach * radius) }, GraphTint::curveWidth);
        }

        g.setColour (p.background);
        g.fillEllipse (circle (centre, spindleRadius));
    }

    void paintTape (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getMediumArea();
        graph::paintBackground (g, p, getLook (*this), area);
        const auto reels = getReels();
        const auto angle = twoPi * shownTurn; // both reels turn as the tape runs from the left one to the right one

        paintReel (g, p, tint, reels.left, reels.radius, angle);
        paintReel (g, p, tint, reels.right, reels.radius, angle);

        // The tape: from under the left reel down to the head, over it, and up to the right reel; broken at the head for a
        // moment as a dropout comes, the gap as wide as it dips.
        const auto inner = area.reduced ((float) Space::xs);
        const juce::Point<float> head { inner.getCentreX(),
                                        std::min (inner.getBottom() - headHeight, reels.left.y + reels.radius * headBelow) };
        const juce::Point<float> fromLeft { reels.left.x, reels.left.y + reels.radius },
            toRight { reels.right.x, reels.right.y + reels.radius };
        const auto gap = broken * gapWidth;
        g.setColour (tint);

        if (gap > 0.0f)
        {
            const auto beforeHead = head.translated (-0.5f * gap, 0.0f), afterHead = head.translated (0.5f * gap, 0.0f);
            g.drawLine ({ fromLeft, beforeHead }, GraphTint::curveWidth);
            g.drawLine ({ afterHead, toRight }, GraphTint::curveWidth);
        }
        else
        {
            g.drawLine ({ fromLeft, head }, GraphTint::curveWidth);
            g.drawLine ({ head, toRight }, GraphTint::curveWidth);
        }

        // The head, under the tape.
        g.setColour (p.textMuted);
        g.fillRect (juce::Rectangle<float> (headWidth, headHeight)
                        .withCentre (head.translated (0.0f, 0.5f * (headHeight + GraphTint::curveWidth))));

        // Ringed while a drag would change its wow.
        if (drag.isLit (wowTarget))
        {
            paintLitRing (g, p, reels.left, reels.radius);
            paintLitRing (g, p, reels.right, reels.radius);
        }

        graph::paintReadout (g, p, area, formatParameterValue (getInfo (Age::wowRate), values[Age::wowRate]),
                             juce::Justification::bottomLeft);
    }

    void paintPitch (juce::Graphics& g, const Palette& p, juce::Colour tint)
    {
        const auto area = getPitchArea();

        if (area.getWidth() < 4.0f)
            return;

        graph::paintBackground (g, p, getLook (*this), area);
        const auto inner = area.reduced ((float) Space::xs, (float) Space::s);
        const auto scale = getPitchScale();
        const auto yFor = [inner, scale] (float cents)
        { return inner.getCentreY() - juce::jlimit (-1.0f, 1.0f, cents / scale) * inner.getHeight() * 0.5f; };

        g.setColour (p.text.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (yFor (0.0f)), inner.getX(), inner.getRight());
        g.setColour (p.text.withAlpha (GraphTint::grid));

        for (const auto edge : { -scale, scale })
            g.drawHorizontalLine (juce::roundToInt (yFor (edge)), inner.getX(), inner.getRight());

        g.setColour (tint);
        g.strokePath (history.makeLine (inner, yFor), juce::PathStrokeType (GraphTint::curveWidth));

        graph::paintReadouts (g, p, area, words::ageEditor::readouts::pitch (formatCents (shownPitch)),
                              units::plusOrMinus (formatCents (scale).trimCharactersAtStart ("+")));
    }
};

//==============================================================================
AgeEditor::AgeEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    auto& shown = keep (std::make_unique<Picture> (device));
    picture = &shown;

    // A part with its switch at its title's right end.
    const auto switched = [this] (DeviceLayout::Part part, devices::DeviceParameter partSwitch)
    {
        part.titleSwitch = &makePartSwitch (partSwitch, *part.content);
        return part;
    };

    // The picture, untitled, as the tabs over it name its medium, taking the width a wider editor has to spare; then the parts
    // in the order the sound goes through them (Age.cpp's process): down the columns, Wobble and Drive, Noise and Stereo, and
    // the Tone last. The picture, the Wobble, the Stereo and the Tone are the same components in both media. Shown alone (a
    // third of the dock), the Deck names the picture, the turntable's or the tape machine's, the Machine the page of the
    // Wobble and the Drive (the deck's speed and its circuit), and the Artifacts that of the Noise and the Stereo (what the
    // medium leaves on the sound), where they show under tabs on a shorter dock.
    const DeviceLayout::Part picturePart { .name = words::ageEditor::parts::deck,
                                           .content = &shown,
                                           .width = pictureWidth,
                                           .height = 196,
                                           .minimumHeight = 136,
                                           .grows = true,
                                           .minimumWidth = pictureLeast,
                                           .titleSwitch = nullptr,
                                           .heightsAt = nullptr,
                                           .takesWidth = true };
    const auto wobblePart =
        switched (makeControlsPart (words::ageEditor::texts::wobble, { Age::wow, Age::wowRate, Age::flutter }, 3), Age::wobble);
    const auto stereoPart = switched (makeControlsPart (words::ageEditor::texts::stereo, { Age::width, Age::bassMono }, 2), Age::stereo);
    const auto tonePart = switched (makeControlsPart (words::ageEditor::texts::tone, { Age::lowCut, Age::highCut }, 1), Age::band);

    // The record: the groove's distortion, and its crackle.
    const auto recordDrive = switched (
        makeControlsPart (words::ageEditor::texts::drive, { { Age::distortion, words::ageEditor::texts::drive } }, 1), Age::drive);
    const auto recordNoise =
        switched (makeControlsPart (words::ageEditor::texts::noise, { Age::hiss, Age::crackle, Age::density }, 3), Age::noise);

    // The tape: its saturation and its head bump, and its dropouts.
    const auto tapeDrive = switched (
        makeControlsPart (words::ageEditor::texts::drive, { { Age::distortion, words::ageEditor::texts::drive }, Age::headBump }, 2),
        Age::drive);
    const auto tapeNoise = switched (makeControlsPart (words::ageEditor::texts::noise, { Age::hiss, Age::dropouts }, 2), Age::noise);

    setModes (Age::medium,
              { { { picturePart }, { wobblePart, recordDrive }, { recordNoise, stereoPart }, { tonePart } },
                { { picturePart }, { wobblePart, tapeDrive }, { tapeNoise, stereoPart }, { tonePart } } },
              mediumTips);
    nameColumnOf (*wobblePart.content, words::ageEditor::parts::machine);
    nameColumnOf (*stereoPart.content, words::ageEditor::parts::artifacts);
}

AgeEditor::~AgeEditor() = default;

juce::Component& AgeEditor::getRecord() const noexcept
{
    return *picture;
}

juce::Point<float> AgeEditor::getRecordCentre() const
{
    return picture->getCentre();
}

juce::Rectangle<int> AgeEditor::getPitchArea() const
{
    return picture->getPitchArea().toNearestInt();
}

float AgeEditor::getShownTurn() const
{
    return picture->getTurn();
}

float AgeEditor::getShownPitch() const
{
    return picture->getPitch();
}

int AgeEditor::getNumReadings() const
{
    return picture->getNumReadings();
}

int AgeEditor::getNumSpecks() const
{
    return picture->getNumSpecks();
}

bool AgeEditor::isTapeBroken() const
{
    return picture->isBroken();
}

bool AgeEditor::showsTape() const
{
    return picture->showsTape();
}
} // namespace phazite::ui
