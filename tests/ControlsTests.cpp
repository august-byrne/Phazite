// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "devices/filter/FilterEffect.h"
#include "engine/nodes/LevelMeter.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/mixer/internal/LevelSource.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/InputMeter.h"
#include "ui/components/PeakBar.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/ScrollBarFade.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/ValueText.h"
#include "ui/components/WheelLatch.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

TEST_CASE ("A slider linked to a track's volume sets it, one undo step per change")
{
    juce::Slider slider;
    phazite::ui::ParameterAttachment attachment (slider);
    CHECK_FALSE (slider.isEnabled()); // nothing to control yet

    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    phazite::setSong (context, song.get());
    const auto track = phazite::getTrackIDs (*song)[0];
    const auto volume = [&song, track] { return phazite::getChannelVolume (*song, track); };

    attachment.setParameter (phazite::getVolume (context, track));
    CHECK (slider.isEnabled());
    CHECK (slider.getValue() == doctest::Approx (phazite::decibelsToFaderPosition (volume())));

    // Moving the slider sets the volume, as a named undo step.
    const auto before = volume();
    slider.setValue (phazite::decibelsToFaderPosition (-12.0f), juce::sendNotificationSync);
    CHECK (volume() == doctest::Approx (-12.0f).epsilon (0.01));
    CHECK (song->getHistory().getUndoName() == juce::String ("Change Volume"));

    // Undo (as the app's commands do it) puts the old volume back.
    phazite::undo (*song);
    CHECK (volume() == doctest::Approx (before).epsilon (0.01));

    phazite::redo (*song);
    CHECK (volume() == doctest::Approx (-12.0f).epsilon (0.01));
    phazite::undo (*song);

    // A change made elsewhere shows on the slider.
    phazite::setChannelVolume (*song, track, -3.0f);
    attachment.update();
    CHECK (phazite::faderPositionToDecibels ((float) slider.getValue()) == doctest::Approx (-3.0f).epsilon (0.01));

    // A drag is one step, even when the strip hands the slider a handle of the same parameter meanwhile.
    song->getHistory().clear();
    slider.onDragStart();
    slider.setValue (phazite::decibelsToFaderPosition (-6.0f), juce::sendNotificationSync);
    attachment.setParameter (phazite::getVolume (context, track));
    slider.setValue (phazite::decibelsToFaderPosition (-9.0f), juce::sendNotificationSync);
    slider.onDragEnd();
    CHECK (volume() == doctest::Approx (-9.0f).epsilon (0.01));
    phazite::undo (*song);
    CHECK (volume() == doctest::Approx (-3.0f).epsilon (0.01));
    CHECK_FALSE (song->getHistory().canUndo());

    // The master volume's parameter has its own ID.
    attachment.setParameter (phazite::getMasterVolume (context));
    CHECK (slider.isEnabled());

    // When the project closes, the slider turns off instead of reaching for a deleted song.
    phazite::setSong (context, nullptr);
    song = nullptr;
    attachment.update();
    CHECK_FALSE (slider.isEnabled());
}

TEST_CASE ("A level source follows what it measures, and outlives it")
{
    auto measured = std::make_unique<phazite::engine::LevelMeter>();
    phazite::engine::LevelMeter* found = measured.get();
    auto source = phazite::makeLevelSource ([&found] { return found; });
    CHECK (source.isMeasuring());

    // Deleted while the source still reads it. Mustn't be touched: AddressSanitizer (the linux-asan preset) would report it.
    measured = nullptr;
    found = nullptr;
    CHECK_FALSE (source.isMeasuring());
    CHECK (source.getAndClearLevel (0) == doctest::Approx (phazite::LevelSource::silenceDb));

    // What it measures can come and go: a folder that becomes a bus, playback that is set up again.
    phazite::engine::LevelMeter another;
    found = &another;
    source.refresh();
    CHECK (source.isMeasuring());
    found = nullptr;
    source.refresh();
    CHECK_FALSE (source.isMeasuring());

    // The highest level is of all that was measured, read meanwhile or not, on either channel; forgotten, of what comes next.
    found = &another;
    source.refresh();
    juce::AudioBuffer<float> sound (2, 32);
    const auto measure = [&another, &sound] (float left, float right)
    {
        juce::FloatVectorOperations::fill (sound.getWritePointer (0), left, 32);
        juce::FloatVectorOperations::fill (sound.getWritePointer (1), right, 32);
        another.measure (sound.getArrayOfReadPointers(), 2, 32);
    };
    CHECK (source.getHighestLevel() == doctest::Approx (phazite::LevelSource::silenceDb));
    measure (0.1f, -0.5f);
    source.getAndClearLevel (1);
    measure (0.25f, 0.0f);
    CHECK (source.getHighestLevel() == doctest::Approx (juce::Decibels::gainToDecibels (0.5f)));
    source.forgetHighestLevel();
    CHECK (source.getHighestLevel() == doctest::Approx (phazite::LevelSource::silenceDb));
    measure (0.25f, 0.0f);
    CHECK (source.getHighestLevel() == doctest::Approx (juce::Decibels::gainToDecibels (0.25f)));

    // A meter lets go of what it shows when it gets another source.
    phazite::ui::LevelMeter meter ("Level");
    meter.setSource (std::move (source));
    meter.setSource ({});
}

namespace
{
// A block of one sample on one channel.
void measureSample (phazite::engine::LevelMeter& meter, float sample)
{
    const float* channels[] = { &sample };
    meter.measure (channels, 1, 1);
}
} // namespace

TEST_CASE ("A level source of two meters has one on each side, and as its highest the louder's; of one alone, that one's channels")
{
    phazite::engine::LevelMeter left, right;
    phazite::LevelMeterPair found { &left, &right };
    auto source = phazite::makePairLevelSource ([&found] { return found; });
    const auto inDecibels = [] (float gain)
    { return doctest::Approx (juce::Decibels::gainToDecibels (gain, phazite::LevelSource::silenceDb)); };

    measureSample (left, 0.5f);
    measureSample (right, -0.25f);
    CHECK (source.isMeasuring());
    CHECK (source.getNumChannels() == 2);
    CHECK (source.getAndClearLevel (0) == inDecibels (0.5f));
    CHECK (source.getAndClearLevel (1) == inDecibels (0.25f));
    CHECK (source.getAndClearLevel (0) == inDecibels (0.0f)); // nothing since
    CHECK (source.getAndClearLevel (1) == inDecibels (0.0f));
    CHECK (source.getHighestLevel() == inDecibels (0.5f));
    measureSample (right, 0.75f);
    CHECK (source.getHighestLevel() == inDecibels (0.75f));
    source.forgetHighestLevel();
    CHECK (source.getHighestLevel() == inDecibels (0.0f));

    // The first alone; then the other in its place, read from its own start.
    found = { &left, nullptr };
    measureSample (left, 0.125f);
    CHECK (source.getNumChannels() == 1);
    CHECK (source.getAndClearLevel (0) == inDecibels (0.125f));
    CHECK (source.getHighestLevel() == inDecibels (0.125f));
    found = { &right, nullptr };
    CHECK (source.getAndClearLevel (0) == inDecibels (0.75f));

    // And none.
    found = {};
    CHECK_FALSE (source.isMeasuring());
    CHECK (source.getNumChannels() == 0);
    CHECK (source.getAndClearLevel (0) == inDecibels (0.0f));
    CHECK (source.getHighestLevel() == inDecibels (0.0f));
    source.forgetHighestLevel();
}

TEST_CASE ("An input's meter lights a dot once the input reaches 0 dB, until a click anywhere on the meter or the song's start puts it out")
{
    phazite::engine::LevelMeter measured;
    phazite::ui::InputMeter meter;
    phazite::test::TestWindow window (meter, 64, 15);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    auto& light = meter.getClipLight();
    const auto measure = [&measured, &ticker] (float sample)
    {
        measureSample (measured, sample);
        ticker->tickNow();
    };
    const auto isDotDrawn = [&meter]
    {
        const auto image = meter.createComponentSnapshot (meter.getLocalBounds(), true, 1.0f, juce::SoftwareImageType());
        const juce::Point<int> middle (meter.getWidth() - 4, meter.getHeight() / 2);
        return image.getPixelAt (middle.x, middle.y) == phazite::ui::getPalette (meter).danger;
    };

    // Nothing to measure, then what a converter has room for: no light, and clicks go through to what the meter is on.
    ticker->tickNow();
    CHECK_FALSE (light.isVisible());
    meter.setSource (phazite::makeLevelSource ([&measured] { return &measured; }));
    measure (0.999f);
    CHECK_FALSE (light.isVisible());
    CHECK_FALSE (isDotDrawn());
    CHECK (meter.getComponentAt (10, 7) == nullptr);
    CHECK (meter.getComponentAt (60, 7) == nullptr);

    // The loudest sample of 16 bits, upwards and downwards: on, and on through silence, until it is clicked, over the bars too.
    for (const auto loudest : { 32767.0f / 32768.0f, -1.0f })
    {
        CAPTURE (loudest);
        measure (loudest);
        CHECK (light.isVisible());
        CHECK (isDotDrawn());
        auto staysOn = true;

        for (int i = 0; i < 10 * phazite::ui::DisplayTicker::ticksPerSecond; ++i)
        {
            measure (0.0f);
            staysOn = staysOn && light.isVisible();
        }

        CHECK (staysOn);
        CHECK (meter.getComponentAt (10, 7) == &light);
        phazite::test::Mouse (light).click ({ 10, 7 });
        CHECK_FALSE (light.isVisible());
        CHECK (juce::exactlyEqual (measured.getHighestPeak(), 0.0f));
        ticker->tickNow();
        CHECK_FALSE (light.isVisible());
    }

    // The song starting to play puts it out too: the engine forgets the highest then.
    measure (2.0f); // past it, from an interface that sends what it mixes
    CHECK (light.isVisible());
    measured.forgetHighestPeak();
    ticker->tickNow();
    CHECK_FALSE (light.isVisible());

    // The right button's click is for the menu of what the meter is on, and leaves it on; the left one's says that it is out.
    int menus = 0, putOut = 0;
    meter.onContextMenu = [&menus] { ++menus; };
    meter.onPutOut = [&putOut] { ++putOut; };
    measure (1.0f);
    phazite::test::Mouse mouse (light);
    mouse.click ({ 10, 7 }, juce::ModifierKeys::rightButtonModifier);
    CHECK (light.isVisible());
    CHECK (menus == 1);
    CHECK (putOut == 0);
    mouse.click ({ 10, 7 });
    CHECK_FALSE (light.isVisible());
    CHECK (menus == 1);
    CHECK (putOut == 1);

    // Hidden while the song starts, it is out as it shows again, before any tick.
    measure (1.0f);
    CHECK (light.isVisible());
    meter.setVisible (false);
    measured.forgetHighestPeak();
    meter.setVisible (true);
    CHECK_FALSE (light.isVisible());
}

TEST_CASE ("A level meter shown again starts from what comes in then, not from what did while nobody looked, nor from where it was")
{
    phazite::engine::LevelMeter measured;
    phazite::ui::LevelMeter meter ("Level");
    meter.setSource (phazite::makeLevelSource ([&measured] { return &measured; }));
    phazite::test::TestWindow window (meter, 12, 120);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    const auto handler = meter.createAccessibilityHandler(); // reads the meter's peak
    const auto shown = [&handler] { return handler->getValueInterface()->getCurrentValueAsString(); };
    ticker->tickNow();
    const auto silent = shown();
    measureSample (measured, 0.5f);
    ticker->tickNow();
    const auto loud = shown();
    CHECK (loud != silent);

    for (const auto isLoudMeanwhile : { false, true })
    {
        CAPTURE (isLoudMeanwhile);
        meter.setVisible (false);
        ticker->tickNow();

        if (isLoudMeanwhile)
            measureSample (measured, 1.0f);

        meter.setVisible (true);
        ticker->tickNow();
        CHECK (shown() == silent);
        measureSample (measured, 0.5f);
        ticker->tickNow();
        CHECK (shown() == loud);
    }
}

TEST_CASE ("A level meter repaints only while what it shows moves: a silent one never does")
{
    phazite::engine::LevelMeter measured;
    phazite::ui::LevelMeter meter ("Level");
    meter.setSource (phazite::makeLevelSource ([&measured] { return &measured; }));
    phazite::test::TestWindow window (meter, 12, 120);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    phazite::test::HeldClock clock; // the peak's hold is by the clock, which moves here only as the test says
    const auto tick = [&ticker] (int times)
    {
        for (int i = 0; i < times; ++i)
            ticker->tickNow();
    };

    // Silence, however long it shows (it once repainted 30 times a second).
    window.takeRepaintedArea();
    tick (90);
    CHECK (window.takeRepaintedArea().isEmpty());

    // A sound: the bars jump up, then fall back 30 dB a second, repainting as they go.
    juce::AudioBuffer<float> sound (2, 480);

    for (int channel = 0; channel < 2; ++channel)
        juce::FloatVectorOperations::fill (sound.getWritePointer (channel), 0.5f, 480);

    measured.measure (sound.getArrayOfReadPointers(), 2, 480);
    tick (1);
    CHECK (window.takeRepaintedArea().containsRectangle (meter.getBounds()));
    tick (5);
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());

    // Below the meter's range, the bars rest, and only the peak's line waits to be let go, a second after it came.
    tick (60);
    window.takeRepaintedArea();
    tick (10);
    CHECK (window.takeRepaintedArea().isEmpty());
    clock.advance (999.0);
    tick (1);
    CHECK (window.takeRepaintedArea().isEmpty());
    clock.advance (2.0);
    tick (1);
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());
    tick (30);
    CHECK (window.takeRepaintedArea().isEmpty());
}

namespace
{
// A display that counts its ticks, and the times it was shown again.
struct CountedDisplay final : public juce::Component,
                              public phazite::ui::DisplayTicker::Display
{
    explicit CountedDisplay (double timesPerSecond)
        : Display (static_cast<juce::Component&> (*this), timesPerSecond)
    {
    }

    void tick() override { ++ticks; }
    void shownAgain() override { ++shownAgainCount; }
    void tickAt (double timesPerSecond) { setTimesPerSecond (timesPerSecond); }

    int ticks = 0, shownAgainCount = 0;
};

// A display that does something at each of its ticks: removes another, adds one.
struct ActingDisplay final : public juce::Component,
                             public phazite::ui::DisplayTicker::Display
{
    ActingDisplay()
        : Display (static_cast<juce::Component&> (*this))
    {
    }

    void tick() override
    {
        ++ticks;

        if (onTick != nullptr)
            std::exchange (onTick, nullptr)(); // once
    }

    std::function<void()> onTick;
    int ticks = 0;
};

// A display that removes itself at its tick, as a part of an editor that rebuilds itself can.
struct SelfRemovingDisplay final : public juce::Component,
                                   public phazite::ui::DisplayTicker::Display
{
    explicit SelfRemovingDisplay (std::unique_ptr<SelfRemovingDisplay>& heldBy)
        : Display (static_cast<juce::Component&> (*this)),
          owner (heldBy)
    {
    }

    void tick() override { owner.reset(); } // nothing of it is touched after

    std::unique_ptr<SelfRemovingDisplay>& owner;
};
} // namespace

TEST_CASE ("The displays' ticker ticks each display at the rate it asks for, those at one rate together, and none that is hidden")
{
    using phazite::ui::DisplayTicker;

    // The whole number of ticks apart whose rate is nearest to the one asked for; a rate of none is a mistake.
    CHECK (DisplayTicker::getTicksApart (30.0) == 1);
    CHECK (DisplayTicker::getTicksApart (60.0) == 1);
    CHECK (DisplayTicker::getTicksApart (15.0) == 2);
    CHECK (DisplayTicker::getTicksApart (10.0) == 3);
    CHECK (DisplayTicker::getTicksApart (8.0) == 4); // 7.5 a second, nearer than 10
    CHECK (DisplayTicker::getTicksApart (5.0) == 6);
    CHECK (DisplayTicker::getTicksApart (4.0) == 8); // 3.75 a second, nearer than 4.29
    CHECK (DisplayTicker::getTicksApart (1.0) == 30);
    CHECK (DisplayTicker::getTicksApart (1.0 / 60.0) == 1800);

    {
        const phazite::test::ExpectedAssertion noRate ("DisplayTicker.cpp");
        CHECK (DisplayTicker::getTicksApart (0.0) == std::numeric_limits<int>::max());
    }

    juce::Component holder;
    CountedDisplay every (30.0), half (15.0), slow (4.0), minute (1.0 / 60.0);

    for (auto* display : std::initializer_list<juce::Component*> { &every, &half, &slow, &minute })
        holder.addAndMakeVisible (display);

    phazite::test::TestWindow window (holder, 100, 100);
    juce::SharedResourcePointer<DisplayTicker> ticker;

    // Each at its own rate, through a minute of the timer's ticks: every 4-a-second display's tick a tick of the others too.
    auto slowTicksAlone = 0;

    for (int i = 0; i < 60 * DisplayTicker::ticksPerSecond; ++i)
    {
        const auto before = std::tuple (every.ticks, half.ticks, slow.ticks);
        ticker->tickOnce();

        if (slow.ticks != std::get<2> (before) && (every.ticks == std::get<0> (before) || half.ticks == std::get<1> (before)))
            ++slowTicksAlone;
    }

    CHECK (every.ticks == 1800);
    CHECK (half.ticks == 900);
    CHECK (slow.ticks == 225);
    CHECK (minute.ticks == 1);
    CHECK (slowTicksAlone == 0);

    for (auto* display : { &every, &half, &slow, &minute })
        CHECK (display->shownAgainCount == 1); // as it first showed

    // Looking again now, for a test: each once, whatever its rate.
    const auto counts = std::tuple (every.ticks, half.ticks, slow.ticks, minute.ticks);
    ticker->tickNow();
    CHECK (std::tuple (every.ticks, half.ticks, slow.ticks, minute.ticks)
           == std::tuple (std::get<0> (counts) + 1, std::get<1> (counts) + 1, std::get<2> (counts) + 1, std::get<3> (counts) + 1));

    // Hidden: not ticked, nor asked whether it shows but at its turns. Shown again: afresh at its next turn, once.
    slow.setVisible (false);
    const auto ticksHidden = slow.ticks;

    for (int i = 0; i < 80; ++i)
        ticker->tickOnce();

    ticker->tickNow();
    CHECK (slow.ticks == ticksHidden);
    slow.setVisible (true);

    for (int i = 0; i < 8; ++i)
        ticker->tickOnce();

    CHECK (slow.ticks == ticksHidden + 1);
    CHECK (slow.shownAgainCount == 2);

    // At another rate from the next tick on: every tick.
    slow.tickAt (DisplayTicker::ticksPerSecond);
    const auto ticksBefore = slow.ticks;
    ticker->tickOnce();
    ticker->tickOnce();
    CHECK (slow.ticks == ticksBefore + 2);
}

TEST_CASE ("A display removed or added during a tick of the displays' ticker, by another or by itself, is safe")
{
    juce::Component holder;
    phazite::test::TestWindow window (holder, 100, 100);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    // In the order they tick: the first removes the third, the second removes itself, the fourth adds a fifth.
    std::unique_ptr<SelfRemovingDisplay> second;
    auto first = std::make_unique<ActingDisplay>();
    second = std::make_unique<SelfRemovingDisplay> (second);
    auto third = std::make_unique<ActingDisplay>();
    auto fourth = std::make_unique<ActingDisplay>();
    std::unique_ptr<ActingDisplay> fifth;

    for (auto* display : std::initializer_list<juce::Component*> { first.get(), second.get(), third.get(), fourth.get() })
        holder.addAndMakeVisible (display);

    first->onTick = [&third] { third = nullptr; };
    fourth->onTick = [&fifth, &holder]
    {
        fifth = std::make_unique<ActingDisplay>();
        holder.addAndMakeVisible (*fifth);
    };

    // The removed ones aren't reached, and the one added waits for the next tick.
    ticker->tickNow();
    CHECK (third == nullptr);
    CHECK (second == nullptr);
    REQUIRE (fifth != nullptr);
    CHECK (first->ticks == 1);
    CHECK (fourth->ticks == 1);
    CHECK (fifth->ticks == 0);

    // The next tick reaches those that are left, the one added among them, in their order.
    ticker->tickOnce();
    CHECK (first->ticks == 2);
    CHECK (fourth->ticks == 2);
    CHECK (fifth->ticks == 1);

    // And one removed outside a tick goes at once.
    first = nullptr;
    ticker->tickNow();
    CHECK (fourth->ticks == 3);
    CHECK (fifth->ticks == 2);
}

TEST_CASE ("A meter beside a fader shows each level where the fader's scale marks it")
{
    // The owner read a limiter's -12 dB ceiling as 0 dB (2026-11-12): the meter spread -60 to +6 dB over its own length,
    // and the decibels beside it are the fader's.
    phazite::engine::LevelMeter measured;
    juce::Component strip;
    phazite::ui::Fader volume (phazite::ui::Fader::Direction::vertical, "Volume", phazite::decibelsToFaderPosition (0.0f));
    volume.setRange (0.0, 1.0); // a volume's positions, as its parameter's attachment sets them
    phazite::ui::LevelMeter meter ("Level", volume);
    strip.addAndMakeVisible (volume);
    strip.addAndMakeVisible (meter);
    volume.setBounds (0, 0, 56, 160);
    meter.setBounds (56, 0, 10, 160);
    meter.setSource (phazite::makeLevelSource ([&measured] { return &measured; }));
    phazite::test::TestWindow window (strip, 66, 160);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    // The top of the left bar, in the window: its first row that isn't the meter's background, from above the loudest level
    // checked (0 dB, three quarters of the way up).
    const auto barTop = [&]
    {
        const auto image = window.paintEverything (juce::SoftwareImageType());
        const auto x = meter.getX() + 3;
        const auto background = image.getPixelAt (x, meter.getY() + 8);

        for (int y = meter.getY() + 8; y < meter.getBottom(); ++y)
            if (image.getPixelAt (x, y) != background)
                return y;

        return meter.getBottom();
    };

    // Where the fader's scale marks a level (ui::FaderScale).
    const auto markY = [&volume] (float decibels)
    { return (int) std::floor (volume.getPositionOfValue (phazite::decibelsToFaderPosition (decibels))) + volume.getY(); };

    ticker->tickNow(); // shown: what comes in from here on

    for (const auto decibels : { -24.0f, -12.0f, -6.0f, 0.0f })
    {
        juce::AudioBuffer<float> sound (2, 480);

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill (sound.getWritePointer (channel), juce::Decibels::decibelsToGain (decibels), 480);

        measured.measure (sound.getArrayOfReadPointers(), 2, 480);
        ticker->tickNow();
        CAPTURE (decibels);
        CHECK (std::abs (barTop() - markY (decibels)) <= 2); // the peak's line, a pixel above the level, and the scale's tick
    }
}

TEST_CASE ("A track's peak bar shows its louder channel at once, falls 20 dB in half a second, and lights a clip for two seconds")
{
    phazite::engine::LevelMeter measured;
    phazite::ui::PeakBar bar;
    bar.setSource (phazite::makeLevelSource ([&measured] { return &measured; }));
    phazite::test::TestWindow window (bar, phazite::ui::PeakBarTint::width, 60);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    const auto tick = [&ticker] (int times)
    {
        for (int i = 0; i < times; ++i)
            ticker->tickNow();
    };

    const auto play = [&measured] (float left, float right)
    {
        juce::AudioBuffer<float> sound (2, 480);
        juce::FloatVectorOperations::fill (sound.getWritePointer (0), left, 480);
        juce::FloatVectorOperations::fill (sound.getWritePointer (1), right, 480);
        measured.measure (sound.getArrayOfReadPointers(), 2, 480);
    };

    // Silence, however long it shows: nothing repaints. It never takes a click: the header has them.
    tick (1);
    window.takeRepaintedArea();
    tick (30);
    CHECK (window.takeRepaintedArea().isEmpty());
    CHECK_FALSE (bar.hitTest (2, 30));

    // A sound: the louder channel shows at once, then falls 20 dB in half a second, repainting as it goes.
    play (0.5f, 0.1f);
    tick (1);
    CHECK (bar.getLevel() == doctest::Approx (juce::Decibels::gainToDecibels (0.5f)).epsilon (0.01));
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());
    tick (phazite::ui::DisplayTicker::ticksPerSecond / 2);
    CHECK (bar.getLevel() == doctest::Approx (juce::Decibels::gainToDecibels (0.5f) - 20.0f).epsilon (0.02));

    // Over 0 dB: its top lights, for two seconds from the last clip, and goes out by itself.
    play (1.5f, 0.0f);
    tick (1);
    CHECK (bar.isClipLit());
    tick (2 * phazite::ui::DisplayTicker::ticksPerSecond - 2);
    CHECK (bar.isClipLit());
    tick (2);
    CHECK_FALSE (bar.isClipLit());
    CHECK_FALSE (bar.hitTest (2, 1));
}

TEST_CASE ("A track's one switch mutes it with a click and solos it with a right-click, each leaving the other as it is")
{
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 2);
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    phazite::setSong (context, song.get());
    const auto isMuted = [&song] (phazite::TrackID track) { return phazite::isTrackMuted (*song, track, false); };
    const auto isSoloed = [&song] (phazite::TrackID track) { return phazite::isTrackSoloed (*song, track); };

    phazite::ui::TrackSwitch trackSwitch (context);
    phazite::test::TestWindow window (trackSwitch, 20, 20);
    trackSwitch.setTrack (tracks[0]);
    phazite::test::Mouse mouse (trackSwitch);
    const juce::Point<int> centre (10, 10);
    const auto rightButton = juce::ModifierKeys::rightButtonModifier;
    CHECK (trackSwitch.getStateText() == "Playing");

    mouse.click (centre);
    CHECK (isMuted (tracks[0]));
    CHECK (trackSwitch.getStateText() == "Muted");
    mouse.click (centre);
    CHECK_FALSE (isMuted (tracks[0]));

    // A right-click solos the track alone, as in FL Studio, and again unsolos it; with Ctrl, along with the others soloed.
    phazite::setTrackSoloed (*song, tracks[1], true);
    trackSwitch.update();
    CHECK (trackSwitch.getStateText() == "Silent while other tracks are soloed");

    mouse.click (centre, rightButton);
    CHECK (isSoloed (tracks[0]));
    CHECK_FALSE (isSoloed (tracks[1]));
    CHECK (trackSwitch.getStateText() == "Soloed");
    mouse.click (centre, rightButton);
    CHECK_FALSE (isSoloed (tracks[0]));

    phazite::setTrackSoloed (*song, tracks[1], true);
    mouse.click (centre, rightButton | juce::ModifierKeys::commandModifier);
    CHECK (isSoloed (tracks[0]));
    CHECK (isSoloed (tracks[1]));

    // Soloing never touched the mute switch, nor muting the solo.
    CHECK_FALSE (isMuted (tracks[0]));
    mouse.click (centre);
    CHECK (isSoloed (tracks[0]));
    CHECK (trackSwitch.getStateText() == "Muted and soloed");
}

TEST_CASE ("A number field moves in steps when dragged or stepped, takes any value typed, and says it with its units")
{
    phazite::ui::NumberField field ("Tempo", 20.0, 300.0, 1.0, 120.0);
    field.textFromValueFunction = [] (double bpm) { return phazite::ui::formatTempo (bpm); };
    phazite::test::TestWindow window (field, 96, 24);

    int changes = 0, drags = 0;
    field.onValueChange = [&changes] { ++changes; };
    field.onDragStart = [&drags] { ++drags; };

    // Two pixels a step, up for more.
    phazite::test::Mouse mouse (field);
    mouse.press ({ 48, 12 });
    mouse.dragTo ({ 48, -8 });
    mouse.release();
    CHECK (field.getValue() == doctest::Approx (130.0));
    CHECK (drags == 1);
    CHECK (changes > 0);

    // The drag gave it the keyboard: the arrow keys step it.
    window.pressKey (juce::KeyPress (juce::KeyPress::upKey));
    CHECK (field.getValue() == doctest::Approx (131.0));
    window.pressKey (juce::KeyPress (juce::KeyPress::leftKey));
    window.pressKey (juce::KeyPress (juce::KeyPress::leftKey));
    CHECK (field.getValue() == doctest::Approx (129.0));

    // A typed value can fall between the steps, to a hundredth of one.
    field.setValue (128.374, juce::sendNotificationSync);
    CHECK (field.getValue() == doctest::Approx (128.37));
    CHECK (field.getTextFromValue (field.getValue()) == juce::String ("128.37 BPM"));

    // Screen readers hear the units, and step it as the keys do.
    const auto handler = field.createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    auto* value = handler->getValueInterface();
    REQUIRE (value != nullptr);
    CHECK (value->getCurrentValueAsString() == juce::String ("128.37 BPM"));
    CHECK (value->getRange().getInterval() == doctest::Approx (1.0));
    value->setValue (140.0);
    CHECK (field.getValue() == doctest::Approx (140.0));
}

TEST_CASE ("A knob takes a value typed: a number typed while it has the keys opens a field with it, and Enter sets it as one undo step")
{
    // The owner, 2026-11-09: "i need a way to type in exact values ... rather than move my mouse to an exact infentesimal
    // position".
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    phazite::setSong (context, song.get());
    const auto track = phazite::getTrackIDs (*song)[0];
    const auto pan = [&song, track] { return phazite::getChannelPan (*song, track); };

    // A knob, and another control that takes the keys, side by side in a window.
    juce::Component holder;
    phazite::ui::Knob knob ("Pan", 0.0);
    phazite::ui::showAsPan (knob);
    phazite::ui::ParameterAttachment attachment (knob);
    attachment.setParameter (phazite::getPan (context, track));
    juce::Component other;
    other.setWantsKeyboardFocus (true);
    holder.addAndMakeVisible (knob);
    holder.addAndMakeVisible (other);
    knob.setBounds (80, 40, 40, 40);
    other.setBounds (150, 40, 40, 40);
    phazite::test::TestWindow window (holder, 200, 120);
    song->getHistory().clear();

    // Clicked, it has the keys, and nothing changed. A number typed opens its field, over it, with what was typed and the keys.
    phazite::test::Mouse mouse (holder);
    mouse.click (knob.getBounds().getCentre());
    REQUIRE (knob.hasKeyboardFocus (false));
    CHECK_FALSE (song->getHistory().canUndo());
    window.pressKey (juce::KeyPress ('3', {}, '3'));
    auto* field = knob.getValueField();
    REQUIRE (field != nullptr);
    CHECK (field->isShowing());
    CHECK (field->hasKeyboardFocus (false));
    CHECK (field->getText() == juce::String ("3"));
    CHECK (field->getBounds().getCentre() == knob.getBounds().getCentre());
    CHECK (field->getWidth() > knob.getWidth()); // room for its text
    CHECK (window.getLocalBounds().contains (field->getBounds()));

    // What is typed next goes into it; Enter sets 30% left as one undo step, and the knob has the keys again.
    window.pressKey (juce::KeyPress ('0', {}, '0'));
    window.pressKey (juce::KeyPress ('L', {}, 'L'));
    CHECK (field->getText() == juce::String ("30L"));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (pan() == doctest::Approx (-0.3f));
    CHECK (knob.getValue() == doctest::Approx (-0.3));
    CHECK (song->getHistory().getUndoName() == juce::String ("Change Pan"));
    CHECK (knob.getValueField() == nullptr);
    CHECK (knob.hasKeyboardFocus (false));
    phazite::test::dispatchPendingMessages(); // the field goes, a message after it closed
    CHECK (phazite::test::findAll<juce::TextEditor> (window).isEmpty());

    // One undo puts it back.
    phazite::undo (*song);
    CHECK (pan() == doctest::Approx (0.0f));
    attachment.update();
    song->getHistory().clear();

    // Enter alone opens nothing: it keeps its meaning where the knob is (a window's default button, the piano roll's Apply).
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (knob.getValueField() == nullptr);

    // Its menu's Type a Value... opens the field with the value, all of it selected, so that what is typed replaces it; Esc
    // leaves the value as it was.
    auto menu = attachment.getMenu();
    REQUIRE (phazite::test::runMenuItem (menu, { "Type a Value..." }));
    field = knob.getValueField();
    REQUIRE (field != nullptr);
    CHECK (field->getText() == juce::String ("Center"));
    CHECK (field->getHighlightedRegion().getLength() == 6);
    window.pressKey (juce::KeyPress ('5', {}, '5'));
    CHECK (field->getText() == juce::String ("5"));
    window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (pan() == doctest::Approx (0.0f));
    CHECK (knob.getValueField() == nullptr);
    CHECK (knob.hasKeyboardFocus (false));
    phazite::test::dispatchPendingMessages();

    // Its value set again unchanged, or text it can't read, changes nothing either.
    for (const auto* text : { "", "loud" })
    {
        REQUIRE (phazite::test::runMenuItem (menu, { "Type a Value..." }));
        REQUIRE (knob.getValueField() != nullptr);

        if (juce::String (text).isNotEmpty())
            knob.getValueField()->setText (text, false);

        window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
        phazite::test::dispatchPendingMessages();
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (song->getHistory().canUndo());
    }

    // The keys going elsewhere set what it says, as a click elsewhere does: "-50" is half left.
    for (const auto typed : { '-', '5', '0' })
        window.pressKey (juce::KeyPress (typed, {}, (juce::juce_wchar) typed));

    other.grabKeyboardFocus();
    CHECK (pan() == doctest::Approx (-0.5f));
    CHECK (knob.getValueField() == nullptr);
    phazite::test::dispatchPendingMessages();

    // A number typed reaches only the control that has the keys, and not with Ctrl, which makes a key a shortcut's.
    window.pressKey (juce::KeyPress ('7', {}, '7'));
    CHECK (knob.getValueField() == nullptr);
    knob.grabKeyboardFocus();
    window.pressKey (juce::KeyPress ('1', juce::ModifierKeys::ctrlModifier, '1'));
    CHECK (knob.getValueField() == nullptr);

    // Off, as it is without a parameter, it types nothing.
    phazite::setSong (context, nullptr);
    song = nullptr;
    attachment.update();
    CHECK_FALSE (knob.isEnabled());
    knob.showValueField ("4");
    CHECK (knob.getValueField() == nullptr);
}

TEST_CASE ("The field a value is typed in hides what it is over, in every theme")
{
    // Porcelain and Slate draw a field as a shade of what it sits on, see-through: a knob, a fader's thumb and the switch beside
    // them showed among the digits typed over them (2026-12-22).
    struct Ground : public juce::Component
    {
        void paint (juce::Graphics& g) override { g.fillAll (colour); }

        juce::Colour colour;
    };

    for (const auto theme : phazite::ui::everyTheme)
    {
        CAPTURE (static_cast<int> (theme));
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        Ground ground;
        phazite::ui::Knob knob ("Cutoff", 0.5);
        ground.addAndMakeVisible (knob);
        knob.setBounds (40, 40, 48, 48);
        phazite::test::TestWindow window (ground, 140, 140);
        window.setLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard noLook { [&window] { window.setLookAndFeel (nullptr); } };
        knob.showValueField();
        auto* field = knob.getValueField();
        REQUIRE (field != nullptr);

        // The same over red as over green, but for its round corners.
        const auto paintOver = [&] (juce::Colour colour)
        {
            ground.colour = colour;
            return window.createComponentSnapshot (field->getBounds());
        };
        const auto overRed = paintOver (juce::Colours::red), overGreen = paintOver (juce::Colours::lime);
        const auto inside = overRed.getBounds().reduced (overRed.getHeight() / 2, 1);
        REQUIRE_FALSE (inside.isEmpty());
        auto differing = 0;

        for (int y = inside.getY(); y < inside.getBottom(); ++y)
            for (int x = inside.getX(); x < inside.getRight(); ++x)
                differing += overRed.getPixelAt (x, y) != overGreen.getPixelAt (x, y) ? 1 : 0;

        CHECK (differing == 0);
    }
}

TEST_CASE ("A knob's readout opens the field over it, a pitch drags in whole semitones, and a number field types in its own box")
{
    // A knob with its value under it, as a device's editor shows one, for a pitch of up to two octaves either way.
    using phazite::devices::Unit;
    const phazite::devices::ParameterInfo pitch { .id = "p",
                                                  .name = "Pitch",
                                                  .minimum = -24.0f,
                                                  .maximum = 24.0f,
                                                  .unit = Unit::semitones };
    juce::Component holder;
    phazite::ui::Knob knob ("Pitch", 0.0);
    knob.setRange (-24.0, 24.0);
    phazite::ui::showAsParameter (knob, pitch);
    juce::Label readout;
    knob.setValueReadout (&readout);
    CHECK (knob.getValueReadout() == &readout);
    holder.addAndMakeVisible (knob);
    holder.addAndMakeVisible (readout);
    knob.setBounds (60, 10, 40, 40);
    readout.setBounds (52, 52, 56, 16);
    phazite::test::TestWindow window (holder, 240, 120);
    int drags = 0;
    knob.onDragStart = [&drags] { ++drags; };

    // A click on the readout opens the field over it, the value selected; 7 and Enter set it exactly, as one drag's start and
    // end, which an attachment makes one undo step. The pointer over the readout is a text cursor.
    CHECK (readout.getMouseCursor() == juce::MouseCursor::IBeamCursor);
    phazite::test::Mouse mouse (holder);
    mouse.click (readout.getBounds().getCentre());
    auto* field = knob.getValueField();
    REQUIRE (field != nullptr);
    CHECK (field->getBounds().getCentre() == readout.getBounds().getCentre());
    CHECK (field->getText() == juce::String ("0 st"));
    window.pressKey (juce::KeyPress ('7', {}, '7'));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (juce::exactlyEqual (knob.getValue(), 7.0));
    CHECK (drags == 1);
    CHECK (knob.getTextFromValue (knob.getValue()) == juce::String ("+7 st"));
    phazite::test::dispatchPendingMessages();

    // Dragged, it moves in whole semitones: 13 pixels of 200 for 48 semitones are 3.
    const auto isWhole = [&knob] { return std::abs (knob.getValue() - std::round (knob.getValue())) < 1.0e-9; };
    const auto centre = knob.getBounds().getCentre();
    mouse.pause();
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (0, -13));
    mouse.release();
    CHECK (knob.getValue() == doctest::Approx (10.0));
    CHECK (isWhole());

    // With Shift, between them, a fifth as far: 0.62 of one.
    mouse.pause();
    mouse.press (centre, juce::ModifierKeys::shiftModifier);
    mouse.dragTo (centre + juce::Point<int> (0, -13));
    mouse.release();
    CHECK (knob.getValue() == doctest::Approx (10.624).epsilon (0.001));
    CHECK_FALSE (isWhole());
    CHECK (knob.getTextFromValue (knob.getValue()) == juce::String ("+10.62 st")); // not "+11 st"
    phazite::test::dispatchPendingMessages();

    // A range of two values (a chain's keys) types nothing.
    phazite::ui::ValueSlider keys (juce::Slider::TwoValueHorizontal, "Keys", 0.0);
    holder.addAndMakeVisible (keys);
    keys.setBounds (10, 80, 100, 20);
    keys.grabKeyboardFocus();
    window.pressKey (juce::KeyPress ('5', {}, '5'));
    CHECK (keys.getValueField() == nullptr);

    // A number field has a text box of its own, which a number typed opens with it, as a knob's field.
    phazite::ui::NumberField tempo ("Tempo", 20.0, 300.0, 1.0, 120.0);
    holder.addAndMakeVisible (tempo);
    tempo.setBounds (130, 80, 96, 24);
    tempo.grabKeyboardFocus();
    window.pressKey (juce::KeyPress ('9', {}, '9'));
    auto editors = phazite::test::findAll<juce::TextEditor> (tempo);
    REQUIRE (editors.size() == 1);
    CHECK (editors[0]->getText() == juce::String ("9"));
    window.pressKey (juce::KeyPress ('5', {}, '5'));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (tempo.getValue() == doctest::Approx (95.0));

    // In a call-out that holds the keys while it is up (a modulator's editor), the field is in the call-out, where the keys
    // reach it: outside, they would go to the call-out instead.
    juce::Component callOut;
    phazite::ui::Knob rate ("Rate", 0.0);
    rate.setRange (0.0, 100.0);
    callOut.addAndMakeVisible (rate);
    rate.setBounds (10, 10, 40, 40);
    holder.addAndMakeVisible (callOut);
    callOut.setBounds (120, 0, 110, 70);
    callOut.enterModalState (false);
    rate.grabKeyboardFocus();
    window.pressKey (juce::KeyPress ('2', {}, '2'));
    REQUIRE (rate.getValueField() != nullptr);
    CHECK (rate.getValueField()->getParentComponent() == &callOut);
    window.pressKey (juce::KeyPress ('5', {}, '5'));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (rate.getValue() == doctest::Approx (25.0));
    callOut.exitModalState (0);
    phazite::test::dispatchPendingMessages();
}

TEST_CASE ("Shift pressed or let go in the middle of a drag changes its speed from where the value is, without a jump, on every control; "
           "a drag far past an end moves the value back at once")
{
    // The way a drag has gone: each step of the pointer at the speed of the moment it is made.
    const auto at = [] (juce::Point<float> point, float x, float y)
    { return point.x == doctest::Approx (x) && point.y == doctest::Approx (y); };
    phazite::ui::FineDrag drag;
    drag.start ({ 10.0f, 100.0f });
    CHECK (at (drag.follow ({ 10.0f, 90.0f }, false), 10.0f, 90.0f));
    CHECK (at (drag.follow ({ 10.0f, 90.0f }, true), 10.0f, 90.0f)); // Shift down, the pointer still: where it was
    CHECK (at (drag.follow ({ 20.0f, 80.0f }, true), 12.0f, 88.0f)); // a fifth as far
    CHECK (at (drag.follow ({ 20.0f, 80.0f }, false), 12.0f, 88.0f));
    CHECK (at (drag.follow ({ 30.0f, 70.0f }, false), 22.0f, 78.0f)); // all the way again

    // Each control dragged up 20 pixels, then with Shift 1 and 20 more, then without it 1 and 20 more: the value just after the
    // key as just before it (give or take the pixel moved, and a number field's step), then a fifth as fast, then as fast again.
    juce::Component holder;
    phazite::ui::Knob knob ("Knob", 0.2);
    phazite::ui::Fader fader (phazite::ui::Fader::Direction::vertical, "Fader", 0.2);
    phazite::ui::NumberField field ("Field", 0.0, 100.0, 1.0, 20.0);
    phazite::ui::Knob ringed ("Ringed", 0.5);
    knob.setRange (0.0, 1.0);
    knob.setValue (0.2, juce::dontSendNotification);
    fader.setRange (0.0, 1.0);
    fader.setValue (0.2, juce::dontSendNotification);
    ringed.setRange (0.0, 1.0);
    ringed.setValue (0.5, juce::dontSendNotification);

    for (auto* control : std::initializer_list<juce::Component*> { &knob, &fader, &field, &ringed })
        holder.addAndMakeVisible (control);

    knob.setBounds (20, 200, 48, 48);
    fader.setBounds (100, 100, 30, 240);
    field.setBounds (160, 200, 60, 24);
    ringed.setBounds (240, 200, 48, 48);
    phazite::test::TestWindow window (holder, 320, 400);

    // The ring's drag changes its modulation's amount: what it was told last.
    auto ringChange = 0.0f;
    ringed.setModulation (phazite::ModulationRange { .low = 0.4f, .high = 0.6f, .now = 0.5f, .isOn = true });
    ringed.onModulationDragStart = [] { return true; };
    ringed.onModulationDrag = [&ringChange] (float change)
    {
        ringChange = juce::jlimit (-1.0f, 1.0f, change); // an amount from 0, kept from -1 to 1
        return ringChange;
    };

    const auto check =
        [&holder] (juce::Component& control, juce::Point<int> press, std::function<double()> read, double perPixel, double tolerance)
    {
        CAPTURE (control.getTitle());
        phazite::test::Mouse mouse (holder);
        const auto from = holder.getLocalPoint (&control, press);
        const auto dragTo = [&] (int up)
        {
            mouse.dragTo (from - juce::Point<int> (0, up));
            return read();
        };

        const auto start = read();
        mouse.press (from);
        const auto full = dragTo (20);
        CHECK (std::abs ((full - start) - 20.0 * perPixel) <= tolerance + 1.0e-9);
        mouse.holdKeys (juce::ModifierKeys::shiftModifier);
        const auto afterShift = dragTo (21);
        CHECK (std::abs (afterShift - full) <= 0.2 * perPixel + tolerance);
        const auto fine = dragTo (41);
        CHECK (std::abs ((fine - afterShift) - 4.0 * perPixel) <= tolerance + 1.0e-9);
        mouse.holdKeys ({});
        const auto afterLetGo = dragTo (42);
        CHECK (std::abs (afterLetGo - fine) <= perPixel + tolerance);
        const auto again = dragTo (62);
        CHECK (std::abs ((again - afterLetGo) - 20.0 * perPixel) <= tolerance + 1.0e-9);
        mouse.release();
        mouse.pause();
    };

    const auto perPixel = [] (const juce::Slider& slider)
    { return (slider.getMaximum() - slider.getMinimum()) / slider.getMouseDragSensitivity(); };
    check (knob, knob.getLocalBounds().getCentre(), [&knob] { return knob.getValue(); }, perPixel (knob), 1.0e-6);
    check (fader, fader.getLocalBounds().getCentre(), [&fader] { return fader.getValue(); }, perPixel (fader), 1.0e-6);
    check (field, field.getLocalBounds().getCentre(), [&field] { return field.getValue(); }, perPixel (field), field.getStep());
    check (ringed, { ringed.getWidth() / 2, 3 }, [&ringChange] { return (double) ringChange; }, 1.0 / 200.0, 1.0e-6);
    CHECK (juce::exactlyEqual (ringed.getValue(), 0.5)); // the ring's drag left the value

    // Dragged far past the end of its range (the pointer hidden, nothing stops it) and turned back a little: the value moves
    // at once, from that end, on a knob, a number field and the ring.
    const auto pastTheEnd =
        [&holder] (juce::Component& control, juce::Point<int> press, std::function<double()> read, double end, double eachPixel)
    {
        CAPTURE (control.getTitle());
        phazite::test::Mouse mouse (holder);
        const auto from = holder.getLocalPoint (&control, press);
        mouse.press (from);
        mouse.dragTo (from - juce::Point<int> (0, 600));
        CHECK (std::abs (read() - end) <= 1.0e-6);
        mouse.dragTo (from - juce::Point<int> (0, 590));
        CHECK (std::abs (read() - (end - 10.0 * eachPixel)) <= 1.0e-6);
        mouse.release();
        mouse.pause();
    };

    knob.setValue (0.9, juce::dontSendNotification);
    field.setValue (90.0, juce::dontSendNotification);
    pastTheEnd (knob, knob.getLocalBounds().getCentre(), [&knob] { return knob.getValue(); }, 1.0, perPixel (knob));
    pastTheEnd (field, field.getLocalBounds().getCentre(), [&field] { return field.getValue(); }, 100.0, perPixel (field));
    pastTheEnd (ringed, { ringed.getWidth() / 2, 3 }, [&ringChange] { return (double) ringChange; }, 1.0, 1.0 / 200.0);
}

TEST_CASE ("A volume fader's scale marks the decibels where the fader puts them, 0 dB in the text colour")
{
    // The owner, 2026-11-07: the mixer's faders had no scale, which consoles print and Pro Tools draws beside its faders.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    // A strip's fader with its scale left of it, as the mixer lays them out.
    struct FaderWithScale : public juce::Component
    {
        FaderWithScale()
        {
            phazite::ui::showAsDecibels (fader);
            addAndMakeVisible (fader);
            addAndMakeVisible (scale);
        }

        void resized() override
        {
            auto area = getLocalBounds();
            scale.setBounds (area.removeFromLeft (phazite::ui::FaderScaleTint::width));
            fader.setBounds (area);
        }

        phazite::ui::Fader fader { phazite::ui::Fader::Direction::vertical, "Volume", phazite::decibelsToFaderPosition (0.0f) };
        phazite::ui::FaderScale scale { fader };
    } shown;

    phazite::test::TestWindow window (shown, phazite::ui::FaderScaleTint::width + 46, 160);

    // A slider shown in decibels holds a fader's position, from 0 to 1, whatever range it had before: the browser's preview
    // volume kept JUCE's, 0 to 10, which put 0 dB a tenth of the way along.
    CHECK (shown.fader.getMinimum() == 0.0);
    CHECK (shown.fader.getMaximum() == 1.0);

    // Each tick at the scale's right edge, on the row of the fader's thumb at its level.
    const auto image = window.paintEverything();
    const auto& palette = phazite::ui::getPalette (shown);
    const auto tickAt = [&] (float decibels)
    {
        const auto y = (int) std::floor (shown.fader.getPositionOfValue (phazite::decibelsToFaderPosition (decibels)));
        return image.getPixelAt (shown.scale.getRight() - 1, y);
    };

    CHECK (tickAt (0.0f) == palette.text);
    CHECK (tickAt (-12.0f) == palette.textMuted);
    CHECK (tickAt (6.0f) == palette.textMuted);
    CHECK (shown.scale.getTitle().isEmpty()); // only for the eye: screen readers read the fader
}

TEST_CASE ("An overlay scroll bar shows while the pointer is over its editor, and fades a moment after it leaves, still taking clicks")
{
    // The owner, 2026-11-07: the playlist's should "fade away when the cursor is not hovering on the playlist for a while".
    struct Editor : public juce::Component
    {
        Editor()
        {
            bar.setRangeLimits (0.0, 100.0);
            bar.setCurrentRange (0.0, 10.0);
            addAndMakeVisible (bar);
        }

        void resized() override { bar.setBounds (getLocalBounds().removeFromRight (phazite::ui::ScrollTint::overlayWidth)); }

        juce::ScrollBar bar { true };
        phazite::ui::ScrollBarFade fade { bar, *this };
    } editor;

    phazite::test::TestWindow window (editor, 200, 200);

    // The pointer away from the editor to start with. Without a display (Linux's CI) JUCE knows only where the tests' pointer
    // last was, which an earlier test may have left over this window; JUCE then moves it over the editor of its own accord
    // a moment later, which showed the bar while the test waited for nothing to repaint.
    phazite::test::Mouse (editor).moveTo ({ -100, -100 });

    // Faded out until it is wanted, though its range was set (the editor scrolling itself doesn't show it), and then nothing
    // repaints.
    const auto rests = [&window]
    {
        phazite::test::dispatchPendingMessages();
        window.takeRepaintedArea();
        phazite::test::dispatchMessagesUntil ([] { return false; }, 100); // an absence: a repaint would come at the timers' first tick
        return window.takeRepaintedArea().isEmpty();
    };

    CHECK (juce::exactlyEqual (editor.bar.getAlpha(), 0.0f));
    CHECK_FALSE (editor.fade.isShown());
    CHECK (rests());

    // The pointer over its editor shows it at once, while it keeps moving too, more often than a frame: each move doesn't put
    // the fade off (it did until the fade's timer ran on rather than start again at each).
    phazite::test::Mouse mouse (editor);
    mouse.moveTo ({ 50, 50 });
    CHECK (editor.fade.isShown());
    const auto until = juce::Time::getMillisecondCounterHiRes() + phazite::test::hangTimeout; // a fade lasts a fraction of a second

    for (int i = 0; ! juce::exactlyEqual (editor.bar.getAlpha(), 1.0f) && juce::Time::getMillisecondCounterHiRes() < until; ++i)
    {
        mouse.moveTo ({ 50 + i % 2, 50 });
        phazite::test::dispatchMessagesUntil ([] { return false; }, 4);
    }

    CHECK (juce::exactlyEqual (editor.bar.getAlpha(), 1.0f));

    // Gone from the editor, it fades out a moment later; faded, it still takes clicks where it is, and rests.
    mouse.moveTo ({ -20, -20 });
    CHECK (phazite::test::dispatchMessagesUntil ([&editor] { return juce::exactlyEqual (editor.bar.getAlpha(), 0.0f); }));
    CHECK_FALSE (editor.fade.isShown());
    CHECK (editor.getComponentAt (editor.bar.getBounds().getCentre()) == &editor.bar);
    CHECK (rests());
}

TEST_CASE ("Where the system shows less motion, an overlay scroll bar shows and goes at once, without fading")
{
    phazite::ui::LookAndFeel lookAndFeel;
    lookAndFeel.setMotionReduced (true);

    struct Editor : public juce::Component
    {
        Editor()
        {
            bar.setRangeLimits (0.0, 100.0);
            bar.setCurrentRange (0.0, 10.0);
            addAndMakeVisible (bar);
        }

        void resized() override { bar.setBounds (getLocalBounds().removeFromRight (phazite::ui::ScrollTint::overlayWidth)); }

        juce::ScrollBar bar { true };
        phazite::ui::ScrollBarFade fade { bar, *this };
    } editor;

    editor.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&editor] { editor.setLookAndFeel (nullptr); } };
    phazite::test::TestWindow window (editor, 200, 200);
    phazite::test::Mouse (editor).moveTo ({ -100, -100 });
    CHECK (juce::exactlyEqual (editor.bar.getAlpha(), 0.0f));

    // The pointer over its editor: shown at once.
    phazite::test::Mouse mouse (editor);
    mouse.moveTo ({ 50, 50 });
    CHECK (juce::exactlyEqual (editor.bar.getAlpha(), 1.0f));

    // Gone from the editor: still shown a moment, then gone at once, never between.
    mouse.moveTo ({ -20, -20 });
    CHECK (phazite::test::dispatchMessagesUntil ([&editor] { return editor.bar.getAlpha() < 1.0f; }));
    CHECK (juce::exactlyEqual (editor.bar.getAlpha(), 0.0f));
    CHECK_FALSE (editor.fade.isShown());
}

TEST_CASE ("A frequency's knob turns along its logarithmic travel: a cutoff at 632 Hz sits halfway round")
{
    // Roadmap S4.7: a frequency's knob goes through as many octaves in each part of its turn, as its automation and
    // modulation do (devices::getTravel()); the slider takes the travel's own mapping, not a skew that would bend it.
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());
    const auto track = phazite::getTrackIDs (*song)[0];

    for (const auto& type : phazite::getDeviceTypes (context))
        if (type.identity.identifier == juce::String (phazite::devices::FilterEffect::typeID))
            phazite::addEffect (context, track, type);

    const auto effects = phazite::getEffects (context, track);
    REQUIRE (effects.size() == 1);
    auto cutoff = phazite::getParameter (context, { effects[0].id, "cutoff" });
    REQUIRE (cutoff.exists());
    cutoff.setValue (632.456f);

    phazite::ui::Knob knob ("Cutoff", 0.0);
    phazite::ui::ParameterAttachment attachment (knob);
    attachment.setParameter (phazite::getParameter (context, { effects[0].id, "cutoff" }));
    attachment.update();
    CHECK (knob.getValue() == doctest::Approx (632.456).epsilon (0.0001));
    CHECK (knob.valueToProportionOfLength (knob.getValue()) == doctest::Approx (0.5).epsilon (0.0001));

    const auto travel = phazite::devices::getTravel (*cutoff.getInfo());

    for (const auto position : { 0.0, 0.1, 0.25, 0.5, 0.75, 0.9, 1.0 })
    {
        CAPTURE (position);
        CHECK (knob.proportionOfLengthToValue (position) == doctest::Approx (travel.fromPosition ((float) position)).epsilon (0.0001));
        CHECK (knob.proportionOfLengthToValue (position) == doctest::Approx (20.0 * std::pow (1000.0, position)).epsilon (0.0001));
    }

    phazite::setSong (context, nullptr);
}

TEST_CASE ("A burst of the wheel on a knob or a fader is one undo step, which a press, a key, a turn elsewhere, hiding and destroying "
           "end at once")
{
    // Known bug 201: each notch was an undo step of its own, and a plan where a device's latency follows the value.
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());
    const auto track = phazite::getTrackIDs (*song)[0];
    const auto pan = [&song, track] { return phazite::getChannelPan (*song, track); };
    const auto volume = [&song, track] { return phazite::getChannelVolume (*song, track); };
    const auto inGesture = [&song] { return phazite::Gesture::isInProgress (*song); };

    // A pan knob and a volume fader, as a strip has them, and another control that takes the keys.
    struct PanKnob
    {
        phazite::ui::Knob knob { "Pan", 0.0 };
        phazite::ui::ParameterAttachment attachment { knob };
    };

    juce::Component holder;
    auto panKnob = std::make_unique<PanKnob>();
    phazite::ui::showAsPan (panKnob->knob);
    panKnob->attachment.setParameter (phazite::getPan (context, track));
    phazite::ui::Fader fader (phazite::ui::Fader::Direction::vertical, "Volume", phazite::decibelsToFaderPosition (0.0f));
    phazite::ui::showAsDecibels (fader);
    phazite::ui::ParameterAttachment faderAttachment (fader);
    faderAttachment.setParameter (phazite::getVolume (context, track));
    juce::Component other;
    other.setWantsKeyboardFocus (true);
    holder.addAndMakeVisible (panKnob->knob);
    holder.addAndMakeVisible (fader);
    holder.addAndMakeVisible (other);
    panKnob->knob.setBounds (20, 40, 40, 40);
    fader.setBounds (90, 10, 30, 120);
    other.setBounds (150, 40, 40, 40);
    phazite::test::TestWindow window (holder, 200, 140);
    phazite::test::Mouse mouse (holder);
    auto& knob = panKnob->knob;

    const auto notch = [&mouse] (const juce::Component& control, float notches = 1.0f)
    { mouse.wheel (control.getBounds().getCentre(), notches * (float) phazite::ui::wheelNotch); };

    const auto restart = [&]
    {
        phazite::ui::WheelBurst::endAll();
        phazite::setChannelPan (*song, track, 0.0f);
        phazite::setChannelVolume (*song, track, 0.0f);
        panKnob->attachment.update();
        faderAttachment.update();
        song->getHistory().clear();
    };

    restart();

    SUBCASE ("Three notches: the value follows each, one step, which Undo takes back whole and Redo puts back")
    {
        auto last = pan();

        for (int i = 0; i < 3; ++i)
        {
            notch (knob);
            CHECK (pan() > last);
            CHECK (knob.getValue() == doctest::Approx (pan()).epsilon (0.001)); // the song keeps a pan to four places
            CHECK (inGesture());
            last = pan();
        }

        phazite::ui::WheelBurst::endAll();
        CHECK_FALSE (inGesture());
        CHECK_FALSE (phazite::ui::WheelBurst::isAnyOpen());
        CHECK (song->getHistory().getUndoName() == juce::String ("Change Pan"));
        phazite::undo (*song);
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (song->getHistory().canUndo());
        phazite::redo (*song);
        CHECK (pan() == doctest::Approx (last));
    }

    SUBCASE ("A notch moves the knob as JUCE's own wheel does: 0.15 of its travel for Windows' notch, back the same way down")
    {
        notch (knob);
        const auto expected = knob.getNormalisableRange().snapToLegalValue (knob.proportionOfLengthToValue (0.5 + 0.15 * 60.0 / 256.0));
        CHECK (expected > 0.05);
        CHECK (knob.getValue() == doctest::Approx (expected));
        notch (knob, -1.0f);
        CHECK (knob.getValue() == doctest::Approx (0.0).epsilon (1.0e-6));
    }

    SUBCASE ("A press anywhere ends it")
    {
        notch (knob);
        notch (knob);
        REQUIRE (inGesture());
        mouse.click (other.getBounds().getCentre());
        CHECK_FALSE (inGesture());
        CHECK_FALSE (phazite::ui::WheelBurst::isAnyOpen());
    }

    SUBCASE ("A key it hears ends it, and the key's step is one of its own")
    {
        knob.grabKeyboardFocus();
        notch (knob);
        const auto turned = pan();
        REQUIRE (inGesture());
        window.pressKey (juce::KeyPress (juce::KeyPress::upKey));
        CHECK_FALSE (inGesture());
        CHECK (pan() > turned);
        phazite::undo (*song);
        CHECK (pan() == doctest::Approx (turned));
        phazite::undo (*song);
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (song->getHistory().canUndo());
    }

    SUBCASE ("Its keyboard focus going ends it")
    {
        knob.grabKeyboardFocus();
        notch (knob);
        REQUIRE (inGesture());
        other.grabKeyboardFocus();
        CHECK_FALSE (inGesture());
    }

    SUBCASE ("A turn on another control ends it: two steps, each named for its control")
    {
        notch (knob);
        notch (fader);
        CHECK (pan() > 0.0f);
        CHECK (volume() > 0.0f);
        phazite::ui::WheelBurst::endAll();
        CHECK (song->getHistory().getUndoName() == juce::String ("Change Volume"));
        phazite::undo (*song);
        CHECK (volume() == doctest::Approx (0.0f));
        CHECK (song->getHistory().getUndoName() == juce::String ("Change Pan"));
        phazite::undo (*song);
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (song->getHistory().canUndo());
    }

    SUBCASE ("A mixer's fader: a burst is one step")
    {
        for (int i = 0; i < 4; ++i)
            notch (fader, -1.0f);

        CHECK (volume() < -1.0f);
        CHECK (inGesture());
        phazite::ui::WheelBurst::endAll();
        CHECK_FALSE (inGesture());
        phazite::undo (*song);
        CHECK (volume() == doctest::Approx (0.0f));
        CHECK_FALSE (song->getHistory().canUndo());
    }

    SUBCASE ("Hidden, it ends")
    {
        notch (knob);
        REQUIRE (inGesture());
        knob.setVisible (false);
        CHECK_FALSE (inGesture());
        knob.setVisible (true);
    }

    SUBCASE ("Destroyed with its attachment, as an editor's knob is, it ends")
    {
        notch (knob);
        REQUIRE (inGesture());
        panKnob = nullptr;
        CHECK_FALSE (inGesture());
        CHECK_FALSE (phazite::ui::WheelBurst::isAnyOpen());
        CHECK (song->getHistory().getUndoName() == juce::String ("Change Pan"));
    }

    SUBCASE ("A drag begun on it ends it, and is a step of its own")
    {
        notch (knob);
        const auto turned = pan();
        mouse.press (knob.getBounds().getCentre());
        CHECK (pan() == doctest::Approx (turned));
        mouse.dragTo (knob.getBounds().getCentre() - juce::Point<int> (0, 30));
        mouse.release();
        CHECK (pan() > turned);
        CHECK_FALSE (inGesture());
        phazite::undo (*song);
        CHECK (pan() == doctest::Approx (turned));
        phazite::undo (*song);
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (song->getHistory().canUndo());
    }

    SUBCASE ("Turned off, or with the wheel off, it does nothing")
    {
        knob.setEnabled (false);
        notch (knob);
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (phazite::ui::WheelBurst::isAnyOpen());
        knob.setEnabled (true);

        knob.setScrollWheelEnabled (false);
        notch (knob);
        CHECK (pan() == doctest::Approx (0.0f));
        CHECK_FALSE (phazite::ui::WheelBurst::isAnyOpen());
        CHECK_FALSE (song->getHistory().canUndo());
    }

    phazite::ui::WheelBurst::endAll();
    phazite::setSong (context, nullptr);
}

TEST_CASE ("A turn of the wheel stays with what its first notch moved: a knob or a number field that a list scrolls under a still "
           "pointer changes nothing, and the list goes on scrolling")
{
    // A list the wheel scrolls up and down, with a knob in it and a number field at its foot, below what shows.
    juce::Component content;
    phazite::ui::Knob knob { "Pan", 0.0 };
    knob.setRange (-1.0, 1.0);
    knob.setValue (0.0); // in the middle, free to turn either way
    phazite::ui::showAsPan (knob);
    phazite::ui::NumberField field { "Tempo", 20.0, 300.0, 1.0, 120.0 };
    content.addAndMakeVisible (knob);
    content.addAndMakeVisible (field);
    knob.setBounds (40, 200, 120, 160);
    field.setBounds (40, 560, 120, 140);
    content.setSize (200, 700);
    juce::Viewport view;
    view.setViewedComponent (&content, false);
    phazite::test::TestWindow window (view, 200, 100);
    phazite::test::Mouse mouse (view);
    const juce::Point<int> pointer (100, 50);
    const auto down = -(float) phazite::ui::wheelNotch;

    // A notch, and what the app does before the next: JUCE's moves as the list slides under the pointer.
    const auto turn = [&mouse] (juce::Point<int> at, float delta)
    {
        mouse.wheel (at, delta);
        phazite::test::dispatchPendingMessages();
    };
    const auto isOver = [&view, &pointer] (const juce::Component& control)
    {
        auto* under = view.getComponentAt (pointer);
        return under == &control || control.isParentOf (under);
    };

    field.grabKeyboardFocus(); // as a number field the wheel steps while it has the keys
    phazite::ui::WheelBurst::endAll();

    SUBCASE ("A turn begun on the list passes over the knob and the field, and past the list's end")
    {
        auto overKnob = 0, overField = 0;

        for (int notch = 0; notch < 16; ++notch)
        {
            const auto before = view.getViewPositionY();
            overKnob += isOver (knob) ? 1 : 0;
            overField += isOver (field) ? 1 : 0;
            turn (pointer, down);
            CHECK ((view.getViewPositionY() > before || before == content.getHeight() - view.getViewHeight()));
        }

        CHECK (overKnob >= 2);
        CHECK (overField >= 2);
        CHECK (knob.getValue() == 0.0);
        CHECK (field.getValue() == 120.0);

        // Rested, the next turn is the field's, under the pointer now: it steps, and the list stays.
        phazite::ui::WheelBurst::endAll();
        turn (pointer, down);
        CHECK (field.getValue() == 119.0);
    }

    SUBCASE ("A nudge of the mouse keeps the turn; a move after a tenth of a second ends it, and the next notch turns the knob")
    {
        while (! isOver (knob))
            turn (pointer, down);

        const auto nudged = pointer + juce::Point<int> (1, 0);
        mouse.moveTo (nudged);
        const auto before = view.getViewPositionY();
        turn (nudged, down);
        CHECK (view.getViewPositionY() > before);
        CHECK (knob.getValue() == 0.0);
        REQUIRE (isOver (knob));

        mouse.setEventInterval (phazite::ui::WheelLatch::nudgeMilliseconds + 20);
        mouse.moveTo (pointer);
        mouse.setEventInterval (20);
        const auto still = view.getViewPositionY();
        turn (pointer, down);
        CHECK (knob.getValue() < 0.0);
        CHECK (view.getViewPositionY() == still);
    }

    SUBCASE ("A turn begun on the knob keeps turning it, past its end, and never scrolls the list")
    {
        view.setViewPosition (0, 200);
        REQUIRE (isOver (knob));
        auto last = knob.getValue();

        for (int notch = 0; notch < 40; ++notch)
        {
            turn (pointer, -down);
            CHECK ((knob.getValue() > last || juce::exactlyEqual (knob.getValue(), knob.getMaximum())));
            last = knob.getValue();
            CHECK (view.getViewPositionY() == 200);
        }

        CHECK (knob.getValue() == knob.getMaximum());
    }

    SUBCASE ("A trackpad's momentum over the knob, with no turn open, scrolls the list")
    {
        view.setViewPosition (0, 200);
        REQUIRE (isOver (knob));
        mouse.scroll (pointer, 0.0f, down, {}, true);
        phazite::test::dispatchPendingMessages();
        CHECK (knob.getValue() == 0.0);
        CHECK (view.getViewPositionY() > 200);
    }

    phazite::ui::WheelBurst::endAll();
}

TEST_CASE ("A knob's lanes, from its middle out, never overlap at the sizes knobs are drawn at, the ring's dot reaching its bounds")
{
    using namespace phazite::ui;

    // The pointer, the inner disc (with the device's own modulation on its rim where the knob can show it), the groove, the
    // value's arc, a gap and the modulation ring: each inside the next, at every size a knob is drawn at (the Synth's matrix
    // amounts' 22, a send's 26, a chain's 32, the editors' 40 and 64, a pan's 44) and between them, for a knob that can show
    // the device's own modulation and one that can't. A compact knob's own modulation shares the ring's lane either way, its
    // groove is the focus line, and its pointer runs from the centre.
    for (const auto size : { 20.0f, 22.0f, 24.0f, 26.0f, 28.0f, 30.0f, 32.0f, 36.0f, 40.0f, 44.0f, 48.0f, 56.0f, 64.0f, 72.0f })
    {
        for (const auto canShowOwn : { true, false })
        {
            CAPTURE (size);
            CAPTURE (canShowOwn);
            const auto lanes = getKnobLanes ({ 10.0f, 20.0f, size, size }, canShowOwn);
            const auto dot = ModulationRing::dotSize;
            CHECK (lanes.centre == juce::Point<float> (10.0f + size / 2.0f, 20.0f + size / 2.0f));
            CHECK (lanes.compact == (size < KnobLane::compactBelow));
            CHECK (lanes.ownLane == (canShowOwn && ! lanes.compact));

            CHECK (lanes.pointerFrom < lanes.pointerTo);
            CHECK (lanes.pointerTo < lanes.disc); // the pointer short of the disc's rim
            CHECK (lanes.pointerWidth >= KnobLane::pointerThinnest);
            CHECK (lanes.pointerWidth < lanes.line);
            CHECK (lanes.disc < lanes.arc - lanes.line / 2.0f); // a groove between the disc and the arc
            CHECK (lanes.getFocusRadius() - lanes.getFocusWidth() / 2.0f >= lanes.disc - 1.0e-4f);
            CHECK (lanes.getFocusRadius() + lanes.getFocusWidth() / 2.0f <= lanes.arc - lanes.line / 2.0f + 1.0e-4f);

            if (lanes.compact)
            {
                CHECK (lanes.pointerFrom == 0.0f);
                CHECK (lanes.pointerTo == doctest::Approx (lanes.disc - KnobLane::pointerRimShort));
                CHECK (lanes.arc - lanes.line / 2.0f - lanes.disc == doctest::Approx (KnobLane::compactGroove));
                CHECK (lanes.own == lanes.ring); // the one modulation lane, shared
            }
            else if (lanes.ownLane)
            {
                CHECK (lanes.pointerFrom > 0.0f);
                CHECK (lanes.own + dot / 2.0f <= lanes.disc + 1.0e-4f); // the own ring's dot on the disc's rim, inside it
                CHECK (lanes.own - dot / 2.0f > lanes.pointerFrom);
                CHECK (lanes.pointerTo + KnobLane::pointerClear
                       <= lanes.own - ModulationRing::width / 2.0f + 1.0e-4f); // clear of the own arc
                CHECK (lanes.pointerTo + KnobLane::pointerClear
                       <= lanes.own - dot / 2.0f + 1.0e-4f); // and of its dot, where it sits at the knob's value
            }
            else
            {
                // Nothing inside the disc but the pointer, from where the other kind's starts to a pixel short of the rim; the
                // groove and everything outside it the other kind's.
                const auto withOwn = getKnobLanes ({ 10.0f, 20.0f, size, size }, true);
                CHECK (lanes.pointerFrom == doctest::Approx (withOwn.pointerFrom));
                CHECK (lanes.pointerTo == doctest::Approx (lanes.disc - KnobLane::pointerRimShort));
                CHECK (lanes.pointerTo > withOwn.pointerTo);
                CHECK (lanes.own == lanes.ring); // were it given the device's own modulation, the ring's lane
                CHECK (lanes.pointerWidth == doctest::Approx (withOwn.pointerWidth));
                CHECK (lanes.disc == doctest::Approx (withOwn.disc));
                CHECK (lanes.line == doctest::Approx (withOwn.line));
                CHECK (lanes.arc == doctest::Approx (withOwn.arc));
                CHECK (lanes.ring == doctest::Approx (withOwn.ring));
                CHECK (lanes.ringFrom == doctest::Approx (withOwn.ringFrom));
            }

            // A gap of at least a pixel between the arc and the ring's widest mark (its dot, or the wider ring while a modulator
            // is dropped), with where a drag takes the ring in its middle.
            const auto ringInside = lanes.ring - std::max (dot, ModulationRing::dropWidth) / 2.0f;
            CHECK (ringInside - (lanes.arc + lanes.line / 2.0f) >= KnobLane::gapLeast - 1.0e-4f);
            CHECK (lanes.ringFrom > lanes.arc + lanes.line / 2.0f);
            CHECK (lanes.ringFrom < ringInside);

            // The ring's dot reaches the knob's bounds and no further.
            CHECK (lanes.ring + dot / 2.0f == doctest::Approx (size / 2.0f));
        }
    }

    // A send's knob, compact: its pointer still a line, as long as before the lanes (about 5 pixels).
    const auto send = getKnobLanes ({ 0.0f, 0.0f, 26.0f, 26.0f }, false);
    CHECK (send.pointerTo - send.pointerFrom >= 4.5f);

    // The pointers' lengths, for the record: printed with -s.
    for (const auto size : { 32.0f, 40.0f, 48.0f, 64.0f })
        for (const auto canShowOwn : { true, false })
        {
            const auto lanes = getKnobLanes ({ 0.0f, 0.0f, size, size }, canShowOwn);
            MESSAGE (size << " px, " << std::string (canShowOwn ? "with" : "without") << " the own lane: pointer " << lanes.pointerFrom
                          << " to " << lanes.pointerTo << ", " << lanes.pointerTo - lanes.pointerFrom << " long");
        }
}

TEST_CASE ("Only a knob its editor marks as able to show the device's own modulation keeps a lane for it, a fixed property")
{
    phazite::ui::Knob knob ("Cutoff", 0.5);
    CHECK_FALSE (knob.canShowOwnModulation());
    knob.setCanShowOwnModulation (true);
    CHECK (knob.canShowOwnModulation());
    CHECK (phazite::ui::hasOwnModulationLane (knob));
    knob.setBounds (0, 0, 48, 48);
    CHECK (phazite::ui::getKnobLanes (knob.getLocalBounds().toFloat(), knob.canShowOwnModulation()).ownLane);

    // Whether a route reaches it doesn't change it.
    knob.setOwnModulation (phazite::ModulationRange { .low = 0.2f, .high = 0.4f, .now = 0.3f, .isOn = false });
    knob.setOwnModulation (std::nullopt);
    CHECK (knob.canShowOwnModulation());
}

TEST_CASE ("A compact knob draws the device's own modulation in its one modulation lane, the ring's, under its modulators' ring, "
           "each with its dot")
{
    // The Synth's matrix's Amount knobs, 22 pixels: the device's own modulation outside the value's arc, not in the middle.
    juce::Component holder;
    phazite::ui::Knob knob ("Amount", 0.5);
    knob.setCanShowOwnModulation (true); // as the Synth marks every knob
    knob.setRange (0.0, 1.0);
    knob.setValue (0.5, juce::dontSendNotification);
    holder.addAndMakeVisible (knob);
    knob.setBounds (20, 20, 22, 22);
    phazite::test::TestWindow window (holder, 80, 80);
    const auto lanes = phazite::ui::getKnobLanes (knob.getLocalBounds().toFloat(), knob.canShowOwnModulation());
    REQUIRE (lanes.compact);
    const auto ring = phazite::ui::getPalette (knob).modulation;
    const auto isRing = [&ring] (juce::Colour pixel)
    {
        return pixel.getAlpha() > 200 && std::abs (pixel.getHue() - ring.getHue()) < 0.02f
               && pixel.getSaturation() > 0.5f * ring.getSaturation();
    };

    // The pixels in the modulation colour, and the nearest to the middle.
    const auto paint = [&knob] { return knob.createComponentSnapshot (knob.getLocalBounds()); };
    const auto nearestRingPixel = [&isRing, &lanes] (const juce::Image& image)
    {
        auto nearest = std::numeric_limits<float>::max();

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                if (isRing (image.getPixelAt (x, y)))
                    nearest = std::min (nearest, juce::Point<float> ((float) x + 0.5f, (float) y + 0.5f).getDistanceFrom (lanes.centre));

        return nearest;
    };

    knob.setOwnModulation (phazite::ModulationRange { .low = 0.0f, .high = 0.3f, .now = 0.1f, .isOn = true });
    const auto own = paint();
    CHECK (nearestRingPixel (own) < std::numeric_limits<float>::max()); // drawn
    CHECK (nearestRingPixel (own) >= lanes.arc + lanes.line / 2.0f);    // in the ring's lane, outside the arcs

    // Both: each arc in the one lane, each with its dot where it plays now.
    const auto rotary = knob.getRotaryParameters();
    const auto dotAt = [&lanes, &rotary] (float proportion)
    {
        const auto angle = rotary.startAngleRadians + proportion * (rotary.endAngleRadians - rotary.startAngleRadians);
        return lanes.centre.getPointOnCircumference (lanes.ring, angle).toInt();
    };

    knob.setModulation (phazite::ModulationRange { .low = 0.6f, .high = 0.9f, .now = 0.8f, .isOn = true });
    const auto both = paint();
    CHECK (isRing (both.getPixelAt (dotAt (0.1f).x, dotAt (0.1f).y)));
    CHECK (isRing (both.getPixelAt (dotAt (0.8f).x, dotAt (0.8f).y)));
    CHECK (nearestRingPixel (both) >= lanes.arc + lanes.line / 2.0f);

    // Without the device's own, its dot goes: it was the device's own that drew there.
    knob.setOwnModulation (std::nullopt);
    const auto modulatorsAlone = paint();
    CHECK_FALSE (isRing (modulatorsAlone.getPixelAt (dotAt (0.1f).x, dotAt (0.1f).y)));
    CHECK (isRing (modulatorsAlone.getPixelAt (dotAt (0.8f).x, dotAt (0.8f).y)));
}

TEST_CASE ("A value strip draws the device's own modulation along its top and its modulators' along its foot, each with "
           "its dot")
{
    // The Synth's oscillators' Pitch and Warp, strips its matrix moves.
    juce::Component holder;
    phazite::ui::ValueStrip strip ("Pitch", 0.5);
    strip.setCanShowOwnModulation (true); // as the Synth marks every knob
    strip.setRange (0.0, 1.0);
    strip.setValue (0.0, juce::dontSendNotification);
    holder.addAndMakeVisible (strip);
    strip.setBounds (10, 10, 120, phazite::ui::valueStripHeight);
    phazite::test::TestWindow window (holder, 140, 50);
    const auto ring = phazite::ui::getPalette (strip).modulation;
    const auto isRing = [&ring] (juce::Colour pixel)
    {
        return pixel.getAlpha() > 200 && std::abs (pixel.getHue() - ring.getHue()) < 0.02f
               && pixel.getSaturation() > 0.5f * ring.getSaturation();
    };

    // Whether a line in the modulation colour runs a row from one proportion of the strip's line to another, and its dot.
    const auto paint = [&strip] { return strip.createComponentSnapshot (strip.getLocalBounds()); };
    const auto inset = phazite::ui::ValueStripTint::lineInset;
    const auto xOf = [&] (float proportion)
    { return juce::roundToInt (0.5f + inset + proportion * ((float) strip.getWidth() - 1.0f - 2.0f * inset)); };
    const auto top = (int) (0.5f + inset), foot = (int) ((float) strip.getHeight() - 0.5f - inset); // the rows the lines cross
    const auto isLine = [&] (const juce::Image& image, int y, float from, float to)
    {
        for (auto x = xOf (from) + 1; x < xOf (to); ++x)
            if (! isRing (image.getPixelAt (x, y)))
                return false;

        return ! isRing (image.getPixelAt (xOf (to) + 4, y));
    };

    strip.setOwnModulation (phazite::ModulationRange { .low = 0.2f, .high = 0.6f, .now = 0.4f, .isOn = true });
    const auto own = paint();
    CHECK (isLine (own, top, 0.2f, 0.6f));
    CHECK_FALSE (isRing (own.getPixelAt (xOf (0.4f), foot)));

    // Both: each in its place.
    strip.setModulation (phazite::ModulationRange { .low = 0.1f, .high = 0.3f, .now = 0.2f, .isOn = true });
    const auto both = paint();
    CHECK (isLine (both, top, 0.2f, 0.6f));
    CHECK (isLine (both, foot, 0.1f, 0.3f));

    // Without the device's own, its line goes.
    strip.setOwnModulation (std::nullopt);
    const auto modulatorsAlone = paint();
    CHECK_FALSE (isRing (modulatorsAlone.getPixelAt (xOf (0.4f), top)));
    CHECK (isLine (modulatorsAlone, foot, 0.1f, 0.3f));
}

TEST_CASE ("A knob's ring takes a drag where the ring is drawn, and its value's arc turns the knob, a compact knob's too, in "
           "every look")
{
    // In Classic and in Porcelain, whose knob has a body (ui/theme/Materials.h): the ring drawn where it takes the drag.
    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::porcelainDark, phazite::ui::ThemeName::porcelainLight })
        for (const auto size : { 48, 26 }) // an editor's knob, and a send's, compact
        {
            CAPTURE (static_cast<int> (theme));
            CAPTURE (size);
            phazite::ui::LookAndFeel lookAndFeel;
            lookAndFeel.setTheme (theme);
            juce::Component holder;
            holder.setLookAndFeel (&lookAndFeel);
            const juce::ScopeGuard noLook { [&holder] { holder.setLookAndFeel (nullptr); } };
            phazite::ui::Knob knob ("Cutoff", 0.5);
            knob.setRange (0.0, 1.0);
            knob.setValue (0.5, juce::dontSendNotification);
            holder.addAndMakeVisible (knob);
            knob.setBounds (40, 40, size, size);
            phazite::test::TestWindow window (holder, 140, 140);

            auto ringDrags = 0;
            knob.setModulation (phazite::ModulationRange { .low = 0.4f, .high = 0.6f, .now = 0.5f, .isOn = true });
            knob.onModulationDragStart = [&ringDrags]
            {
                ++ringDrags;
                return true;
            };
            knob.onModulationDrag = [] (float change) { return change; };

            const auto lanes = phazite::ui::getKnobLanes (knob.getLocalBounds().toFloat(), knob.canShowOwnModulation());
            const auto at = [&lanes] (float radius)
            { return juce::Point<int> ((int) lanes.centre.x, juce::roundToInt (lanes.centre.y - radius)); };
            const auto onRing = at (lanes.ring);
            const auto onArc = at (lanes.arc);
            REQUIRE (onRing.toFloat().getDistanceFrom (lanes.centre) >= lanes.ringFrom);
            REQUIRE (onRing.toFloat().getDistanceFrom (lanes.centre) <= lanes.ring + phazite::ui::ModulationRing::dotSize / 2.0f);
            REQUIRE (onArc.toFloat().getDistanceFrom (lanes.centre) < lanes.ringFrom);

            // The ring drawn there, in the modulation colour.
            const auto ring = lookAndFeel.getPalette().modulation;
            const auto drawn = knob.createComponentSnapshot (knob.getLocalBounds()).getPixelAt (onRing.x, onRing.y);
            CHECK (drawn.getAlpha() > 200);
            CHECK (std::abs (drawn.getHue() - ring.getHue()) < 0.02f);

            // A press on the ring as drawn: the ring's drag, the knob where it was.
            phazite::test::Mouse mouse (knob);
            mouse.press (onRing);
            mouse.dragTo (onRing - juce::Point<int> (0, 30));
            mouse.release();
            CHECK (ringDrags == 1);
            CHECK (knob.getValue() == doctest::Approx (0.5));
            mouse.pause();

            // A press on the value's arc: the knob turns, the ring stays.
            mouse.press (onArc);
            mouse.dragTo (onArc - juce::Point<int> (0, 30));
            mouse.release();
            CHECK (ringDrags == 1);
            CHECK (knob.getValue() > 0.5);
        }
}

TEST_CASE ("A knob shows a device's own modulation as a solid ring on its inner disc's rim, inside its modulators' ring, which a drag "
           "doesn't take")
{
    // A knob in a window, with nothing modulating it: neither ring. A device's own range set: a ring on the inner disc's rim
    // alone, in the modulation colour; Phazite's modulators' ring is the outermost.
    juce::Component holder;
    phazite::ui::Knob knob ("Cutoff", 0.5);
    knob.setCanShowOwnModulation (true); // as the Synth marks every knob
    knob.setRange (0.0, 1.0);
    knob.setValue (0.5, juce::dontSendNotification);
    holder.addAndMakeVisible (knob);
    knob.setBounds (40, 40, 48, 48);
    phazite::test::TestWindow window (holder, 140, 140);
    CHECK_FALSE (knob.getModulation().has_value());
    CHECK_FALSE (knob.getOwnModulation().has_value());
    const auto lanes = phazite::ui::getKnobLanes (knob.getLocalBounds().toFloat(), knob.canShowOwnModulation());

    // The modulation colour's pixels: how many, and how near and far from the middle.
    struct Coloured
    {
        int count = 0;
        float nearest = std::numeric_limits<float>::max(), farthest = 0.0f;
    };

    const auto colouredOnRing = [&knob, &lanes]
    {
        const auto image = knob.createComponentSnapshot (knob.getLocalBounds());
        const auto ring = phazite::ui::getPalette (knob).modulation;
        Coloured found;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                if (const auto pixel = image.getPixelAt (x, y); pixel.getAlpha() > 200 && std::abs (pixel.getHue() - ring.getHue()) < 0.02f
                                                                && pixel.getSaturation() > 0.5f * ring.getSaturation())
                {
                    const auto distance = juce::Point<float> ((float) x + 0.5f, (float) y + 0.5f).getDistanceFrom (lanes.centre);
                    ++found.count;
                    found.nearest = std::min (found.nearest, distance);
                    found.farthest = std::max (found.farthest, distance);
                }

        return found;
    };

    const auto plain = colouredOnRing();
    knob.setOwnModulation (phazite::ModulationRange { .low = 0.5f, .high = 1.0f, .now = 0.75f, .isOn = true });
    REQUIRE (knob.getOwnModulation().has_value());
    CHECK (knob.getOwnModulation()->high == doctest::Approx (1.0f));
    CHECK_FALSE (knob.getModulation().has_value());
    const auto own = colouredOnRing();
    CHECK (own.count > plain.count);
    CHECK (own.farthest <= lanes.disc + 0.5f); // on the inner disc, inside the value's arc

    // Phazite's modulators' ring: outside the value's arc, as far as the knob's bounds.
    knob.setOwnModulation (std::nullopt);
    knob.setModulation (phazite::ModulationRange { .low = 0.5f, .high = 1.0f, .now = 0.75f, .isOn = true });
    const auto outer = colouredOnRing();
    CHECK (outer.count > own.count);
    CHECK (outer.nearest >= lanes.arc + lanes.line / 2.0f);

    // A drag across the knob's edge with only the device's ring turns the knob, not a ring: it has no modulator to change.
    knob.setModulation (std::nullopt);
    knob.setOwnModulation (phazite::ModulationRange { .low = 0.0f, .high = 1.0f, .now = 0.0f, .isOn = false });
    phazite::test::Mouse mouse (knob);
    mouse.press ({ knob.getWidth() / 2, 3 });
    mouse.dragTo ({ knob.getWidth() / 2, -40 });
    mouse.release();
    CHECK (knob.getValue() > 0.5);
}

TEST_CASE ("A control marked to show the keyboard focus draws its outline in the focus colour without it, as the gallery shows it")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    const auto countFocusPixels = [] (juce::Component& control)
    {
        const auto image = control.createComponentSnapshot (control.getLocalBounds());
        const auto focus = phazite::ui::getPalette (control).focus;
        auto count = 0;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                count += image.getPixelAt (x, y) == focus ? 1 : 0;

        return count;
    };

    juce::TextButton button ("Bounce");
    juce::ComboBox list ("Shape");
    phazite::ui::Knob knob ("Cutoff", 0.5);
    phazite::ui::NumberField field ("Tempo", 20.0, 300.0, 1.0, 120.0);
    phazite::ui::PowerSwitch powerSwitch ("LFO on");
    phazite::ui::SearchField search;
    const std::pair<juce::Component*, juce::Rectangle<int>> controls[] = { { &button, { 96, 24 } },      { &list, { 96, 24 } },
                                                                           { &knob, { 40, 40 } },        { &field, { 96, 24 } },
                                                                           { &powerSwitch, { 24, 24 } }, { &search, { 120, 24 } } };

    for (const auto& [control, size] : controls)
    {
        CAPTURE (control->getName());
        phazite::test::TestWindow window (*control, size.getWidth(), size.getHeight());
        CHECK_FALSE (phazite::ui::isDrawnFocused (*control));
        CHECK (countFocusPixels (*control) == 0);

        phazite::ui::setShownFocused (*control);
        CHECK (phazite::ui::isDrawnFocused (*control));
        CHECK_FALSE (control->hasKeyboardFocus (true)); // shown, not given
        CHECK (countFocusPixels (*control) > 0);
    }
}

TEST_CASE ("Tick boxes and radios share one border in every theme: at rest the same edge and fill, a chosen radio's edge an "
           "unchosen one's, and disabled the same control at half alpha")
{
    // A tick box and a radio 24 pixels high: the box 18 across from x 1, its edge in the pixel column x = 1 (the straight side
    // of the tick box, the leftmost point of the radio, beside row 12 where the radio is widest), its fill at x = 4, clear of
    // a chosen radio's dot.
    const auto paint = [] (phazite::ui::LookAndFeel& lookAndFeel, bool radio, bool on, bool enabled)
    {
        juce::ToggleButton button;
        button.setLookAndFeel (&lookAndFeel);
        button.setRadioGroupId (radio ? 1 : 0);
        button.setToggleState (on, juce::dontSendNotification);
        button.setEnabled (enabled);
        button.setSize (24, 24);
        juce::Image image (juce::Image::ARGB, 24, 24, true, juce::SoftwareImageType());

        {
            juce::Graphics g (image);
            button.paintEntireComponent (g, false);
        }

        button.setLookAndFeel (nullptr);
        return image;
    };

    const auto isWithin = [] (juce::Colour a, juce::Colour b, int most)
    {
        return std::abs (a.getRed() - b.getRed()) <= most && std::abs (a.getGreen() - b.getGreen()) <= most
               && std::abs (a.getBlue() - b.getBlue()) <= most && std::abs (a.getAlpha() - b.getAlpha()) <= most;
    };

    for (const auto theme : phazite::ui::everyTheme)
    {
        INFO ("theme " << static_cast<int> (theme));
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();

        const auto tickBox = paint (lookAndFeel, false, false, true);
        const auto radio = paint (lookAndFeel, true, false, true);
        const auto chosen = paint (lookAndFeel, true, true, true);

        // At rest: the tick box's edge and fill exactly the palette's (in Porcelain the fill a field's inset shade, a small
        // field); the radio's the same (its edge as near as a circle's pixel beside its widest row comes, a few hundredths of
        // the pixel short).
        const auto fill = phazite::ui::getLook (theme) == phazite::ui::Look::porcelain
                              ? juce::Colours::black.withAlpha (phazite::ui::isLightTheme (theme) ? phazite::ui::Porcelain::fieldLight
                                                                                                  : phazite::ui::Porcelain::fieldDark)
                              : p.checkbox;
        CHECK (tickBox.getPixelAt (1, 11) == p.checkboxBorder);
        CHECK (isWithin (tickBox.getPixelAt (4, 11), fill, 2));
        CHECK (isWithin (radio.getPixelAt (4, 11), fill, 2));
        CHECK (isWithin (radio.getPixelAt (1, 11), p.checkboxBorder, 16));

        // Chosen, a radio shows by its dot alone: its edge the same as an unchosen one's, its dot in the accent.
        CHECK (chosen.getPixelAt (1, 11) == radio.getPixelAt (1, 11));
        CHECK (chosen.getPixelAt (4, 11) == radio.getPixelAt (4, 11));
        CHECK (isWithin (chosen.getPixelAt (9, 11), p.accent, 2));

        // Disabled: each pixel the enabled control's, half as opaque, for the tick box, the radio and the chosen radio.
        for (const auto& [enabledImage, isRadio, isOn] :
             { std::tuple { tickBox, false, false }, std::tuple { radio, true, false }, std::tuple { chosen, true, true } })
        {
            const auto disabled = paint (lookAndFeel, isRadio, isOn, false);
            auto differing = 0;

            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x)
                {
                    const auto full = enabledImage.getPixelAt (x, y);
                    const auto half = disabled.getPixelAt (x, y);
                    const auto alphaRight = std::abs ((int) half.getAlpha() - (int) full.getAlpha() / 2) <= 2;
                    const auto colourRight = full.getAlpha() < 128 || isWithin (half.withAlpha (full.getAlpha()), full, 4);
                    differing += alphaRight && colourRight ? 0 : 1;
                }

            CHECK (differing == 0);
        }
    }
}
