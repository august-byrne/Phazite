// SPDX-License-Identifier: AGPL-3.0-or-later
// The top bar (src/ui/shell/TopBar.h), driven with the mouse: its tempo field and time signature show the open
// project's, and change them; what an AI edits shows beside A/B, with its Stop.
#include "EditorScreens.h"
#include "EnginePlayback.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/AssistantEdits.h"
#include "model/transport/TempoModel.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/transport/internal/CountIn.h"
#include "player/transport/internal/Recording.h"
#include "ui/components/TypedField.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/ComputerKeyboard.h"
#include "ui/shell/TopBar.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/timeline/SongPlaceText.h"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
// A top bar in a window, over a project with one track. A window taller than the bar has room for what shows under it.
struct TopBarScreen
{
    explicit TopBarScreen (int height = 40)
        : windowHeight (height)
    {
        setSong (context, song.get());
        phazite::addMetronomeCommands (registry, getSelection (context), phazite::getAudioIO (phazite::test::getEngineContext()));
        song->getHistory().clear();

        // The bar shows the project at its next update.
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return getTempoField().isEnabled(); }));
    }

    ~TopBarScreen() { setSong (context, nullptr); }

    phazite::ui::NumberField& getTempoField()
    {
        auto* field = dynamic_cast<phazite::ui::NumberField*> (phazite::test::findComponentWithTitle (topBar, "Tempo"));
        REQUIRE (field != nullptr);
        return *field;
    }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge bridge { registry };
    phazite::ui::ComputerKeyboard keyboard { [] (const juce::MidiMessage&) {}, phazite::ui::getUsLayout() };
    phazite::ui::TopBar topBar { bridge, keyboard, context };
    const int windowHeight;
    phazite::test::TestWindow window { topBar, 1200, windowHeight };
};
} // namespace

TEST_CASE ("While the tempo changes, the top bar shows what it stretches, with a switch for samples and one for patterns")
{
    TopBarScreen screen (300);
    phazite::addTempoCommands (screen.registry, getSelection (screen.context));
    phazite::test::HeldClock clock; // which the panel goes by, and which moves only as the test says

    // A loop that follows the tempo, a sound that doesn't, and a pattern on a track of its own.
    phazite::test::TemporaryFolder temp;
    auto& song = *screen.song;
    const auto track = phazite::getTrackIDs (song).front();
    REQUIRE (phazite::importFile (song, track, phazite::test::writeSound (temp.folder.getChildFile ("Loop 120 BPM.wav"), 4.0),
                                  phazite::BeatPosition())
                 .isValid());
    REQUIRE (phazite::importFile (song, track, phazite::test::writeSound (temp.folder.getChildFile ("One-second hit.wav"), 1.0),
                                  phazite::BeatPosition::fromBeats (10.0))
                 .isValid());
    const auto other = phazite::insertTrack (song, track, nullptr);
    REQUIRE (other.isValid());
    REQUIRE (phazite::insertMidiClip (song, other, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) }, nullptr).isValid());
    screen.song->getHistory().clear();

    // Nothing shows until the tempo is dragged.
    auto* window = screen.topBar.getTopLevelComponent();
    REQUIRE (window != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*window, "Changing the tempo stretches") == nullptr);

    auto& field = screen.getTempoField();
    phazite::test::Mouse mouse (field);
    const auto centre = field.getLocalBounds().getCentre();
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -4));
    mouse.release();

    auto* panel = phazite::test::findComponentWithTitle (*window, "Changing the tempo stretches");
    REQUIRE (panel != nullptr);
    CHECK (panel->isShowing());
    CHECK (panel->getY() >= screen.topBar.getLocalArea (&field, field.getLocalBounds()).getBottom()); // under the field

    auto* samples = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*panel, "Samples follow the tempo"));
    auto* patterns = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*panel, "Patterns follow the tempo"));
    REQUIRE (samples != nullptr);
    REQUIRE (patterns != nullptr);
    CHECK_FALSE (samples->getToggleState());
    CHECK (samples->getDescription() == juce::String ("1 of 2 follow the tempo"));
    CHECK (patterns->getToggleState());
    CHECK (patterns->getDescription() == juce::String ("It follows the tempo"));

    // Samples: now all of them follow it, as one undo step.
    phazite::test::Mouse samplesMouse (*samples);
    samplesMouse.click (samples->getLocalBounds().getCentre());
    CHECK (samples->getToggleState());
    CHECK (samples->getDescription() == juce::String ("All 2 follow the tempo"));
    CHECK (screen.song->getHistory().getUndoName() == juce::String ("Samples Follow Tempo"));

    // Patterns: now they keep their speed.
    phazite::test::Mouse patternsMouse (*patterns);
    patternsMouse.click (patterns->getLocalBounds().getCentre());
    CHECK_FALSE (patterns->getToggleState());
    CHECK (patterns->getDescription() == juce::String ("It keeps its speed"));
    CHECK_FALSE (phazite::doPatternsFollowTempo (*screen.song));

    // A press anywhere else hides it at once, as a popup goes.
    phazite::test::Mouse barMouse (screen.topBar);
    const juce::Point<int> elsewhere (screen.topBar.getWidth() / 2, 2);
    barMouse.click (elsewhere);
    CHECK_FALSE (panel->isShowing());

    // A click on the field, to type a tempo, shows it too; a press elsewhere hides it although the field keeps the keys.
    mouse.click (centre);
    phazite::test::dispatchPendingMessages();
    CHECK (panel->isShowing());
    barMouse.click (elsewhere);
    CHECK_FALSE (panel->isShowing());

    // Shown by a drag, it goes by itself once the tempo has stayed as it is for four seconds.
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -4));
    mouse.release();
    barMouse.moveTo (elsewhere);
    clock.advance (3999.0);
    screen.topBar.tickNow();
    CHECK (panel->isShowing());
    clock.advance (2.0);
    screen.topBar.tickNow();
    CHECK_FALSE (panel->isShowing());
}

TEST_CASE ("The top bar's tempo field shows the song's tempo, and a drag on it is one undo step")
{
    TopBarScreen screen;
    auto& field = screen.getTempoField();
    CHECK (field.getValue() == doctest::Approx (120.0));
    CHECK (field.getTextFromValue (field.getValue()) == juce::String ("120 BPM"));

    // Dragged up 20 pixels, a step every 2, over several moves.
    const auto centre = field.getLocalBounds().getCentre();
    phazite::test::Mouse mouse (field);
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -10));
    mouse.dragTo (centre.translated (0, -20));
    mouse.release();
    CHECK (phazite::getTempo (*screen.song) == doctest::Approx (130.0));
    CHECK (screen.song->getHistory().getUndoName() == juce::String ("Change Tempo"));

    phazite::undo (*screen.song);
    CHECK (phazite::getTempo (*screen.song) == doctest::Approx (120.0)); // the whole drag
    CHECK_FALSE (screen.song->getHistory().canUndo());

    // A change made elsewhere shows there.
    phazite::setTempo (*screen.song, 95.5);
    CHECK (phazite::test::dispatchMessagesUntil ([&field] { return juce::approximatelyEqual (field.getValue(), 95.5); }));
}

TEST_CASE ("Escape in the middle of a drag of the tempo, the playhead's position or its time puts back what was there")
{
    // The fields put their own value back, while the tempo stayed where it was dragged, its step kept, and the playhead where
    // the drag took it (a reviewer, 2026-11-14).
    TopBarScreen screen;
    auto& tempo = screen.getTempoField();
    const auto escape = juce::KeyPress (juce::KeyPress::escapeKey);

    const auto dragThenEscape = [&screen, &escape] (juce::Component& field, const std::function<bool()>& moved)
    {
        const auto centre = field.getLocalBounds().getCentre();
        phazite::test::Mouse mouse (field);
        mouse.press (centre);
        mouse.dragTo (centre.translated (0, -10));
        mouse.dragTo (centre.translated (0, -20));
        CHECK (moved());
        screen.window.pressKey (escape);
        mouse.dragTo (centre.translated (0, -40)); // nothing more until the mouse goes up
        mouse.release();
        mouse.pause();
    };

    dragThenEscape (tempo, [&screen] { return phazite::getTempo (*screen.song) > 121.0; });
    CHECK (phazite::getTempo (*screen.song) == doctest::Approx (120.0));
    CHECK (tempo.getValue() == doctest::Approx (120.0));
    CHECK_FALSE (screen.song->getHistory().canUndo());
    CHECK_FALSE (screen.song->getHistory().canRedo());

    phazite::movePlayhead (*screen.song, phazite::BeatPosition::fromBeats (8.0));
    phazite::test::dispatchPendingMessages();

    for (const auto* title : { "Playhead position", "Playhead time" })
    {
        auto* field = phazite::test::findComponentWithTitle (screen.topBar, title);
        REQUIRE (field != nullptr);
        dragThenEscape (*field, [&screen] { return ! juce::approximatelyEqual (phazite::getPlayheadBeat (*screen.song).inBeats(), 8.0); });
        CHECK (phazite::getPlayheadBeat (*screen.song).inBeats() == doctest::Approx (8.0));
        CHECK (phazite::getPlayStartBeat (*screen.song).inBeats() == doctest::Approx (8.0));
    }
}

TEST_CASE ("The top bar's controls are drawn along its top, all as tall, the tempo field's box too")
{
    // The owner, 2026-11-07: the tempo field looked shorter than the buttons beside it (JUCE kept a pixel around a bar slider's
    // box for a border that Phazite doesn't draw), and the bar had more room above its controls than below them.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    TopBarScreen screen (phazite::ui::Shell::transportBarHeight);
    auto* play = phazite::test::findComponentWithTitle (screen.topBar, "Play");
    auto* timeSignature = phazite::test::findComponentWithTitle (screen.topBar, "Time signature");
    REQUIRE (play != nullptr);
    REQUIRE (timeSignature != nullptr);

    // Each one's outline: the first and the last rows of its middle column drawn in anything but the bar's colour. The bar
    // fills the window.
    const auto image = screen.window.paintEverything();
    const auto bar = phazite::ui::getPalette (screen.topBar).surface;

    for (auto* control : { play, static_cast<juce::Component*> (&screen.getTempoField()), timeSignature })
    {
        CAPTURE (control->getTitle());
        const auto x = screen.topBar.getLocalArea (control, control->getLocalBounds()).getCentreX();
        auto first = -1, last = -1;

        for (int y = 0; y < image.getHeight(); ++y)
        {
            if (image.getPixelAt (x, y) != bar)
            {
                first = first < 0 ? y : first;
                last = y;
            }
        }

        CHECK (first == 0);
        CHECK (last == phazite::ui::controlHeight - 1);
    }
}

TEST_CASE ("The tempo, the time signature and where the playhead is are one display: one box spans them, none draws its own, a "
           "tempo typed still sets it, and the keyboard's focus still shows")
{
    // 2026-12-12: readouts of one display, not four fields of a form. In the app's font, so that what is measured below is
    // Inter's Medium.
    const phazite::test::AppFontLook look;
    auto& lookAndFeel = look.get();
    TopBarScreen screen (phazite::ui::Shell::transportBarHeight);
    auto& tempo = screen.getTempoField();
    auto* timeSignature = dynamic_cast<juce::TextButton*> (phazite::test::findComponentWithTitle (screen.topBar, "Time signature"));
    auto* bars = dynamic_cast<phazite::ui::NumberField*> (phazite::test::findComponentWithTitle (screen.topBar, "Playhead position"));
    auto* time = dynamic_cast<phazite::ui::NumberField*> (phazite::test::findComponentWithTitle (screen.topBar, "Playhead time"));
    REQUIRE (timeSignature != nullptr);
    REQUIRE (bars != nullptr);
    REQUIRE (time != nullptr);
    REQUIRE (time->isVisible());

    for (auto* readout : std::initializer_list<juce::Component*> { &tempo, timeSignature, bars, time })
    {
        CAPTURE (readout->getTitle());
        CHECK (phazite::ui::isDisplayPart (*readout));
    }

    CHECK_FALSE (phazite::ui::isDisplayPart (*phazite::test::findComponentWithTitle (screen.topBar, "Play")));

    // Its box from the tempo to the time, as tall as the bar's controls; a 1 px line in the border colour between neighbours.
    const auto box = screen.topBar.getDisplayArea();
    CHECK (box == tempo.getBounds().getUnion (time->getBounds()));
    CHECK (box.getHeight() == phazite::ui::controlHeight);
    const auto image = screen.window.paintEverything();
    const auto& p = phazite::ui::getPalette (screen.topBar);
    CHECK (image.getPixelAt (box.getX(), box.getCentreY()) == p.controlBorder);
    CHECK (image.getPixelAt (box.getRight() - 1, box.getCentreY()) == p.controlBorder);
    CHECK (image.getPixelAt (box.getCentreX(), box.getY()) == p.controlBorder);

    for (const auto& [left, right] : { std::pair<juce::Component*, juce::Component*> { &tempo, timeSignature },
                                       std::pair<juce::Component*, juce::Component*> { timeSignature, bars },
                                       std::pair<juce::Component*, juce::Component*> { bars, time } })
    {
        CAPTURE (right->getTitle());
        const auto x = (left->getRight() + right->getX()) / 2;
        CHECK (image.getPixelAt (x, box.getCentreY()) == p.border);
        CHECK (image.getPixelAt (x, box.getY() + phazite::ui::Shell::displayDividerInset - 1) != p.border); // inset from its edges
    }

    // A readout alone draws nothing of its own but its text, where a number field elsewhere draws its box; the time
    // signature only its hover veil under the pointer.
    const auto drawnAlone = [] (juce::Component& readout, auto draw)
    {
        juce::Image picture (juce::Image::ARGB, readout.getWidth(), readout.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (picture);
            draw (g);
        }

        for (int y = 0; y < picture.getHeight(); ++y)
            for (int x = 0; x < picture.getWidth(); ++x)
                if (picture.getPixelAt (x, y).getAlpha() != 0)
                    return true;

        return false;
    };
    const auto fieldDraws = [&] (phazite::ui::NumberField& field)
    {
        return drawnAlone (field,
                           [&field, &lookAndFeel] (juce::Graphics& g)
                           {
                               lookAndFeel.drawLinearSlider (g, 0, 0, field.getWidth(), field.getHeight(), 0.0f, 0.0f, 0.0f,
                                                             juce::Slider::LinearBar, field);
                           });
    };
    const auto buttonDraws = [&] (bool highlighted)
    {
        return drawnAlone (*timeSignature, [&] (juce::Graphics& g)
                           { lookAndFeel.drawButtonBackground (g, *timeSignature, juce::Colours::transparentBlack, highlighted, false); });
    };

    phazite::ui::NumberField elsewhere ("Elsewhere", 0.0, 10.0, 1.0, 0.0);
    elsewhere.setSize (tempo.getWidth(), tempo.getHeight());
    CHECK (fieldDraws (elsewhere));
    CHECK_FALSE (fieldDraws (tempo));
    CHECK_FALSE (fieldDraws (*time));
    CHECK_FALSE (buttonDraws (false));
    CHECK (buttonDraws (true));

    // Their digits at the title size, in Inter's Medium with fixed-width figures; the widest each shows fits inside the room
    // its text is drawn in, unsqueezed: a field's text box less its label's border, the button less drawButtonText()'s margins.
    // The typeface each font draws with, as JUCE finds it (through its cache), which is what is measured.
    const auto typefaceOf = [] (const juce::Font& font)
    {
        const auto typeface = font.getTypefacePtr();
        return typeface != nullptr ? typeface->getName() + " " + typeface->getStyle() : juce::String();
    };
    const auto isInterMedium = [&typefaceOf] (const juce::Font& font)
    { return typefaceOf (font).startsWith ("Inter") && typefaceOf (font).contains ("Medium"); };
    const auto font = phazite::ui::LookAndFeel::getDisplayFont();
    CHECK (font.getHeight() == doctest::Approx (phazite::ui::TextSize::title));
    CHECK_MESSAGE (isInterMedium (font), typefaceOf (font));
    const auto buttonFont = lookAndFeel.getTextButtonFont (*timeSignature, timeSignature->getHeight());
    CHECK (buttonFont.getHeight() == doctest::Approx (phazite::ui::TextSize::title));
    CHECK_MESSAGE (isInterMedium (buttonFont), typefaceOf (buttonFont));

    // The time signatures a song can hold, from a file or an import as well as from the menu: every numerator and note value
    // the schema's description allows (schema::numerator, schema::denominator).
    const auto& numerators = phazite::schema::numerator.getRange();
    const auto& denominators = phazite::schema::denominator.getRange();
    REQUIRE (numerators.has_value());
    REQUIRE (denominators.has_value());
    REQUIRE (denominators->powersOfTwo);

    // The widest place: the last beat of the widest numerator, the last sixteenth of the longest beat (x/2's eight), in bar
    // 999, whole; past bar 999 (or 99 minutes), squeezed as a label squeezes what doesn't fit, never cut. Inter's figures are
    // all one width, so nines are as wide as any.
    const auto placeIn = [&] (int bar)
    {
        const auto sixteenths = (int) (4.0 / denominators->low / phazite::ui::sixteenthBeats);
        return juce::String (bar) + "." + juce::String ((int) numerators->high) + "." + juce::String (sixteenths);
    };
    const auto squeezed = juce::Font::getDefaultMinimumHorizontalScaleFactor();

    for (const auto& [field, whole, squeezedAtMost] :
         { std::tuple<phazite::ui::NumberField*, juce::String, juce::String> { &tempo, "999.99 BPM", "999.99 BPM" },
           std::tuple<phazite::ui::NumberField*, juce::String, juce::String> { bars, placeIn (999), placeIn (9999) },
           std::tuple<phazite::ui::NumberField*, juce::String, juce::String> { time, "99:59.9", "999:59.9" } })
    {
        CAPTURE (whole);
        const auto labels = phazite::test::findAll<juce::Label> (*field);
        REQUIRE (labels.size() == 1);
        const auto* label = labels.getFirst();
        CHECK_MESSAGE (isInterMedium (label->getFont()), typefaceOf (label->getFont()));
        CHECK (juce::exactlyEqual (label->getMinimumHorizontalScale(), 0.0f)); // JUCE's least squeeze, below
        const auto room = (float) label->getBorderSize().subtractedFrom (label->getLocalBounds()).getWidth();
        CHECK (juce::GlyphArrangement::getStringWidth (label->getFont(), whole) <= room);
        CHECK (juce::GlyphArrangement::getStringWidth (label->getFont(), squeezedAtMost) * squeezed <= room);
    }

    // The button's: the widest time signature. drawButtonText()'s margins: the smaller of 60 % of the font's height and 2 px
    // and a quarter of the button's height, at each side.
    juce::String widestSignature;
    float widestWidth = 0.0f;

    for (auto numerator = (int) numerators->low; numerator <= (int) numerators->high; ++numerator)
        for (auto denominator = 1; denominator <= (int) denominators->high; denominator *= 2)
            if (denominator >= (int) denominators->low)
            {
                const auto shown = phazite::ui::formatTimeSignature ({ numerator, denominator });
                const auto width = juce::GlyphArrangement::getStringWidth (buttonFont, shown);

                if (width > widestWidth)
                    std::tie (widestSignature, widestWidth) = std::tuple (shown, width);
            }

    CAPTURE (widestSignature);
    CAPTURE (widestWidth);
    const auto corner = juce::jmin (timeSignature->getHeight(), timeSignature->getWidth()) / 2;
    const auto margin = juce::jmin (juce::roundToInt (buttonFont.getHeight() * 0.6f), 2 + corner / 2);
    CHECK (widestWidth <= (float) (timeSignature->getWidth() - 2 * margin));

    // Typed: the song's tempo.
    tempo.showTextBox();
    const auto editors = phazite::test::findAll<juce::TextEditor> (tempo);
    REQUIRE (editors.size() == 1);
    auto* editor = editors.getFirst();
    editor->setText ("98");
    tempo.hideTextBox (false);
    CHECK (phazite::getTempo (*screen.song) == doctest::Approx (98.0));
    CHECK (tempo.getTextFromValue (tempo.getValue()) == juce::String ("98 BPM"));

    // With the keyboard's focus, a readout is outlined in the focus colour, inside the display's box.
    phazite::ui::setShownFocused (tempo);
    const auto focused = screen.window.paintEverything();
    CHECK (focused.getPixelAt (tempo.getX(), tempo.getBounds().getCentreY()) == p.focus);
    CHECK (focused.getPixelAt (tempo.getRight() - 1, tempo.getBounds().getCentreY()) == p.focus);
    CHECK (focused.getPixelAt (box.getRight() - 1, box.getCentreY()) == p.controlBorder); // the box's edge elsewhere as it was

    // A/B coming takes the room of the time in a bar as wide as it was: the whole display is drawn again, not the time's place
    // alone, which would leave the box's edge and its last divider where the time was.
    auto* compare = phazite::test::findComponentWithTitle (screen.topBar, "A/B");
    REQUIRE (compare != nullptr);
    REQUIRE_FALSE (compare->isVisible());
    bool found = false;

    for (int width = 1200; width > 500 && ! found; width -= 4)
    {
        screen.window.setSize (width, screen.windowHeight);

        if (! time->isVisible())
            break;

        const auto before = screen.topBar.getDisplayArea();
        screen.window.takeRepaintedArea();
        compare->setVisible (true);
        screen.topBar.resized(); // as the bar's tick lays it out when A/B shows

        if (! time->isVisible() && bars->isVisible())
        {
            found = true;
            CHECK (screen.topBar.getDisplayArea() != before);
            CHECK (screen.window.takeRepaintedArea().containsRectangle (before + screen.topBar.getPosition()));
        }

        compare->setVisible (false);
        screen.topBar.resized();
    }

    CHECK (found);
}

TEST_CASE ("The top bar shows the song's time signature")
{
    TopBarScreen screen;
    auto* button = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.topBar, "Time signature"));
    REQUIRE (button != nullptr);
    CHECK (button->getButtonText() == juce::String ("4/4"));

    phazite::setTimeSignature (*screen.song, { 6, 8 });
    CHECK (phazite::test::dispatchMessagesUntil ([button] { return button->getButtonText() == "6/8"; }));
}

TEST_CASE ("The top bar shows where the playhead is, in bars and in time, and a place typed in either takes the playhead there")
{
    // The owner's UX audit, 2026-11-12: the playhead's place showed nowhere, where every DAW checked has a readout.
    TopBarScreen screen;
    auto* bars = dynamic_cast<phazite::ui::NumberField*> (phazite::test::findComponentWithTitle (screen.topBar, "Playhead position"));
    auto* time = dynamic_cast<phazite::ui::NumberField*> (phazite::test::findComponentWithTitle (screen.topBar, "Playhead time"));
    REQUIRE (bars != nullptr);
    REQUIRE (time != nullptr);
    CHECK (bars->isVisible());
    CHECK (time->isVisible());
    const auto shown = [] (phazite::ui::NumberField& field) { return field.getTextFromValue (field.getValue()); };
    CHECK (shown (*bars) == juce::String ("1.1.1"));
    CHECK (shown (*time) == juce::String ("0:00.0"));

    // Moved elsewhere: at 120 BPM in 4/4, beat 9.5 is bar 3, its second beat and that beat's third sixteenth, 4.75 seconds in
    // (a clock's tenths, rounded down).
    phazite::movePlayhead (*screen.song, phazite::BeatPosition::fromBeats (9.5));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return shown (*bars) == "3.2.3"; }));
    CHECK (shown (*time) == juce::String ("0:04.7"));

    // Typed: bar 5's third beat; a minute in; and text that names no place changes nothing.
    bars->setValue (bars->getValueFromText ("5.3"), juce::sendNotificationSync);
    CHECK (phazite::getPlayheadBeat (*screen.song).inBeats() == doctest::Approx (18.0));
    time->setValue (time->getValueFromText ("1:00"), juce::sendNotificationSync);
    CHECK (phazite::getPlayheadBeat (*screen.song).inBeats() == doctest::Approx (120.0));
    CHECK (bars->getValueFromText ("no place") == doctest::Approx (bars->getValue()));
    CHECK (time->getValueFromText ("1:2:3:4") == doctest::Approx (time->getValue()));

    // In 6/8 a beat is an eighth note: beat 3.5 (in quarter notes) is bar 2, its second eighth.
    phazite::setTimeSignature (*screen.song, { 6, 8 });
    phazite::movePlayhead (*screen.song, phazite::BeatPosition::fromBeats (3.5));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return shown (*bars) == "2.2.1"; }));

    // A narrower bar: the time goes first, then the bars, as the rest of the bar needs its room.
    auto barsAlone = false;

    for (auto width = screen.topBar.getWidth(); width >= 600; width -= 4)
    {
        CAPTURE (width);
        screen.topBar.setSize (width, screen.topBar.getHeight());
        CHECK ((bars->isVisible() || ! time->isVisible()));
        barsAlone = barsAlone || (bars->isVisible() && ! time->isVisible());
    }

    CHECK (barsAlone);
    CHECK_FALSE (bars->isVisible());
}

TEST_CASE ("The transport bar's controls are in groups, one gap within a group and a larger one between groups, a button and its "
           "arrow one control")
{
    // The owner, 2026-11-19: "the spacing between the button strip (play, record, etc) is not great. uneven and some have no
    // spacing". The groups: play, record and capture; the loop and the metronome; the tempo and the time signature; where the
    // playhead is; and at the right the master's level and volume; the computer keyboard.
    using phazite::ui::Shell::transportGap;
    using phazite::ui::Shell::transportGroupGap;
    TopBarScreen screen;
    auto& bar = screen.topBar;

    const auto boundsOf = [&bar] (const char* title)
    {
        auto* control = phazite::test::findComponentWithTitle (bar, title);
        REQUIRE (control != nullptr);
        CHECK (control->isVisible());
        return bar.getLocalArea (control, control->getLocalBounds());
    };

    const auto gap = [&boundsOf] (const char* left, const char* right)
    {
        CAPTURE (left);
        CAPTURE (right);
        return boundsOf (right).getX() - boundsOf (left).getRight();
    };

    // Within a group.
    CHECK (gap ("Play", "Record") == transportGap);
    CHECK (gap ("Record options", "Capture") == transportGap);
    CHECK (gap ("Loop", "Metronome") == transportGap);
    CHECK (gap ("Tempo", "Time signature") == transportGap);
    CHECK (gap ("Playhead position", "Playhead time") == transportGap);
    CHECK (gap ("Master level", "Master volume") == transportGap);

    // A button and its options arrow: one control.
    CHECK (gap ("Record", "Record options") == 0);
    CHECK (gap ("Metronome", "Metronome options") == 0);

    // Between groups: all the same, and more than within one.
    CHECK (transportGroupGap > transportGap);
    CHECK (gap ("Capture", "Loop") == transportGroupGap);
    CHECK (gap ("Metronome options", "Tempo") == transportGroupGap);
    CHECK (gap ("Time signature", "Playhead position") == transportGroupGap);
    CHECK (gap ("Master volume", "Computer keyboard") == transportGroupGap);

    // The buttons with an icon alone, all as wide.
    for (const auto* title : { "Record", "Capture", "Loop", "Metronome" })
        CHECK (boundsOf (title).getWidth() == boundsOf ("Play").getWidth());

    // Nothing that can't be used: Low Latency is the status bar's, and A/B shows only while there is a version to compare with
    // (ActivityBarTests.cpp).
    CHECK (phazite::test::findComponentWithTitle (bar, "Low latency") == nullptr);
    auto* compare = phazite::test::findComponentWithTitle (bar, "A/B");
    REQUIRE (compare != nullptr);
    CHECK_FALSE (compare->isVisible());

    // No two controls touch but a button and its arrow.
    std::vector<juce::Component*> shown;

    for (auto* child : bar.getChildren())
        if (child->isVisible())
            shown.push_back (child);

    std::sort (shown.begin(), shown.end(), [] (auto* a, auto* b) { return a->getX() < b->getX(); });

    for (size_t i = 1; i < shown.size(); ++i)
    {
        CAPTURE (shown[i - 1]->getTitle());
        CAPTURE (shown[i]->getTitle());
        const auto between = shown[i]->getX() - shown[i - 1]->getRight();

        if (shown[i]->getTitle().endsWith (" options"))
            CHECK (between == 0);
        else
            CHECK (between >= transportGap);
    }
}

TEST_CASE ("A right-click on the master volume shows its menu at the pointer, not under the whole fader")
{
    // The owner, 2026-11-19: a right-click's menu "appears way off target from where it should be (near your pointer/the element
    // it is referencing). for instance master volume".
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    TopBarScreen screen (300);
    phazite::ui::setPopupsInside (screen.window); // as in the main window, on frosted glass
    auto* volume = phazite::test::findComponentWithTitle (screen.topBar, "Master volume");
    REQUIRE (volume != nullptr);

    // Low on it, near its right end.
    const juce::Point<int> at (volume->getWidth() * 3 / 4, volume->getHeight() - 3);
    phazite::test::Mouse mouse (*volume);
    mouse.press (at, juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::test::isMenuShownAt (volume->localPointToGlobal (at)));
    juce::PopupMenu::dismissAllActiveMenus();
    mouse.release();
    phazite::test::dispatchPendingMessages();
}

TEST_CASE ("While recording, a drag of the playhead's place takes the playhead only where it is let go, and Escape leaves it")
{
    // Known bug 38: each step of the drag took the playhead there, which ended the take and started another, a take at every
    // step; the ruler's drag takes the playhead no further than its press while recording.
    TopBarScreen screen;
    phazite::test::EnginePlayback playback;
    auto& song = *screen.song;
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    const auto countIn = phazite::isCountInOn (audio);
    phazite::setCountInOn (audio, false);
    const juce::ScopeGuard countInBack { [&audio, countIn] { phazite::setCountInOn (audio, countIn); } }; // the app's setting
    phazite::test::setOwnInstrument (song, phazite::getTrackIDs (song).front(), "phaziteSynth");
    phazite::routeLiveMidiInput (song);
    playback.play (0.01);
    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));
    playback.play (0.25); // to half a beat

    for (const auto* title : { "Playhead position", "Playhead time" })
    {
        CAPTURE (title);
        const auto before = phazite::getPlayheadBeat (song).inBeats();
        auto* field = dynamic_cast<phazite::ui::NumberField*> (phazite::test::findComponentWithTitle (screen.topBar, title));
        REQUIRE (field != nullptr);
        const auto centre = field->getLocalBounds().getCentre();
        phazite::test::Mouse mouse (*field);

        // Escape: the playhead never moved, and recording goes on.
        mouse.press (centre);
        mouse.dragTo (centre.translated (0, -10));
        mouse.dragTo (centre.translated (0, -20));
        CHECK (std::abs (phazite::getPlayheadBeat (song).inBeats() - before) < 0.05); // within the block played last
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        mouse.release();
        mouse.pause();
        CHECK (std::abs (phazite::getPlayheadBeat (song).inBeats() - before) < 0.05); // within the block played last
        CHECK (phazite::isRecording (song));

        // Let go: the playhead where the drag took it, once; recording goes on from there. At 120 BPM, two beats a second.
        mouse.press (centre);
        const auto pressed = field->getValue();
        mouse.dragTo (centre.translated (0, -10));
        mouse.dragTo (centre.translated (0, -20));
        CHECK (field->getValue() > pressed);
        CHECK (std::abs (phazite::getPlayheadBeat (song).inBeats() - before) < 0.05); // within the block played last
        mouse.release();
        mouse.pause();
        const auto shown = juce::String (title) == "Playhead position" ? field->getValue() : field->getValue() * 2.0;
        CHECK (phazite::getPlayheadBeat (song).inBeats() == doctest::Approx (shown));
        CHECK (phazite::isRecording (song));
        playback.play (0.1);
    }

    phazite::stopRecording (song);
}

TEST_CASE ("Record and the metronome have their options on an arrow joined to each, as a split button")
{
    // The owner's UX audit, 2026-11-12: only a right-click opened them, and nothing showed they were there.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    TopBarScreen screen (300);

    for (const auto& [name, options] : { std::pair { "Record", "Record options" }, std::pair { "Metronome", "Metronome options" } })
    {
        CAPTURE (name);
        auto* button = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.topBar, name));
        auto* arrow = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.topBar, options));
        REQUIRE (button != nullptr);
        REQUIRE (arrow != nullptr);
        CHECK (arrow->isShowing());
        CHECK (arrow->isEnabled());
        CHECK (arrow->getX() == button->getRight());
        CHECK (arrow->getY() == button->getY());
        CHECK (arrow->getHeight() == button->getHeight());
        CHECK (button->isConnectedOnRight());
        CHECK (arrow->isConnectedOnLeft());
        CHECK (arrow->getTooltip().isNotEmpty());

        // A click opens the menu that a right-click on the button opens.
        phazite::test::Mouse mouse (*arrow);
        mouse.click (arrow->getLocalBounds().getCentre());
        CHECK (phazite::test::isMenuShown());
        juce::PopupMenu::dismissAllActiveMenus();
        phazite::test::dispatchPendingMessages();
    }
}

TEST_CASE ("While an AI edits, the transport bar says so beside A/B, its tooltip naming the AI's branch; its Stop stops every "
           "AI app, which the bar says until Continue")
{
    phazite::test::TestSong s;
    phazite::ui::CommandBridge bridge { s.commands };
    phazite::ui::ComputerKeyboard keyboard { [] (const juce::MidiMessage&) {}, phazite::ui::getUsLayout() };
    phazite::ui::TopBar topBar { bridge, keyboard, s.context };
    phazite::test::TestWindow window { topBar, 1200, 40 };

    auto* label = dynamic_cast<juce::Label*> (phazite::test::findComponentWithTitle (topBar, "AI editing"));
    REQUIRE (label != nullptr);
    const auto findButton = [&topBar] (const char* text) -> juce::TextButton*
    {
        for (auto* button : phazite::test::findAll<juce::TextButton> (topBar))
            if (button->getTitle() == text && button->getButtonText() == text)
                return button;

        return nullptr;
    };
    auto* stop = findButton ("Stop");
    auto* letContinue = findButton ("Continue");
    REQUIRE (stop != nullptr);
    REQUIRE (letContinue != nullptr);
    CHECK_FALSE (label->isVisible());
    CHECK_FALSE (stop->isVisible());
    CHECK_FALSE (letContinue->isVisible());

    // An AI's first change: its branch made, the bar says so.
    const phazite::AssistantClient client { "0123456789abcdef0123456789abcdef", "LM Studio", "0.3.31" };
    auto value = phazite::CommandValue::makeRecord();
    value.set ("name", "Pads");
    std::optional<phazite::CommandResult> result;
    phazite::runForAssistant (s.context, s.commands, client, "track.insert", value,
                              [&result] (phazite::CommandResult r) { result = std::move (r); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&result] { return result.has_value(); }));
    REQUIRE (result->ok);

    const auto branch = phazite::getAssistantEditing (s.context)->branch;
    CHECK (label->isShowing());
    CHECK (stop->isShowing());
    CHECK (label->getText() == "LM Studio is editing");
    CHECK (label->getTooltip() == "Its changes go on the branch " + phazite::getCurrentBranch (s.context)->name + ".");
    CHECK_FALSE (label->getBounds().isEmpty());
    CHECK (stop->getX() >= label->getRight());

    // Its branch renamed: the tooltip names it.
    REQUIRE (phazite::renameBranch (s.context, branch, "Ideas"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([label] { return label->getTooltip() == "Its changes go on the branch Ideas."; }));

    // Stop: the bar says that AI apps are stopped, with Continue in Stop's place.
    phazite::test::Mouse mouse (*stop);
    mouse.click (stop->getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([letContinue, stop] { return letContinue->isShowing() && ! stop->isVisible(); }));
    CHECK_FALSE (phazite::getAssistantEditing (s.context).has_value());
    CHECK (label->isShowing());
    CHECK (label->getText() == "AI apps stopped");
    CHECK (letContinue->getX() >= label->getRight());

    // The second click of a double-click on Stop isn't one on Continue, which came under it: here in a time that no machine
    // is too busy for.
    const juce::ScopeGuard usualTime { [time = juce::MouseEvent::getDoubleClickTimeout()]
                                       { juce::MouseEvent::setDoubleClickTimeout (time); } };
    juce::MouseEvent::setDoubleClickTimeout (phazite::test::hangTimeout);
    phazite::test::Mouse next (*letContinue);
    next.click (letContinue->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::areAssistantAppsStopped (s.context));

    // Once it has shown for longer, Continue lets them go on, and the bar says no more of them.
    juce::MouseEvent::setDoubleClickTimeout (0);
    next.click (letContinue->getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([label, letContinue] { return ! label->isVisible() && ! letContinue->isVisible(); }));
    CHECK_FALSE (phazite::areAssistantAppsStopped (s.context));
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
}

TEST_CASE ("The top bar shows the time signature where the playhead is; its menu changes that one, or adds one from the playhead's bar on")
{
    using phazite::test::beatAt;
    TopBarScreen screen;
    auto& context = screen.context;
    phazite::addTempoCommands (screen.registry, getSelection (context));
    auto* button = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.topBar, "Time signature"));
    REQUIRE (button != nullptr);
    const auto shownAt = [&] (double beat)
    {
        phazite::movePlayhead (context, beatAt (beat));
        screen.topBar.tickNow();
        return button->getButtonText();
    };
    const auto song = [&context]
    {
        juce::StringArray all;

        for (const auto& change : phazite::getTimeSignatureChanges (context))
            all.add (juce::String (change.beat.inBeats()) + ":" + phazite::ui::formatTimeSignature (change.signature));

        return all.joinIntoString (" ");
    };

    // In one time signature: the song's, with no name over the list, and from bar 5 on where the playhead is there.
    CHECK (shownAt (0.0) == juce::String ("4/4"));
    auto menu = screen.topBar.getTimeSignatureMenu();
    CHECK (phazite::test::findMenuItem (menu, { "4/4" })->isTicked);
    CHECK (phazite::test::findMenuItem (menu, { "Delete All Time Signature Changes" }) == nullptr);

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
    {
        CHECK_FALSE (item.getItem().isSectionHeader);
        CHECK (item.getItem().subMenu == nullptr); // at the song's start, from there on is all of it
    }

    REQUIRE (phazite::test::runMenuItem (menu, { "3/4" }));
    CHECK (song() == juce::String ("0:3/4"));
    CHECK (shownAt (0.0) == juce::String ("3/4"));
    CHECK (screen.song->getHistory().getUndoName() == juce::String ("Change Time Signature"));
    shownAt (13.0);
    REQUIRE (phazite::test::runMenuItem (screen.topBar.getTimeSignatureMenu(), { "From Bar 5 On", "6/8" }));
    CHECK (song() == juce::String ("0:3/4 12:6/8"));
    CHECK (screen.song->getHistory().getUndoName() == juce::String ("Add Time Signature Change"));

    // The one where the playhead is, from its beat on.
    CHECK (shownAt (11.9) == juce::String ("3/4"));
    CHECK (shownAt (12.0) == juce::String ("6/8"));
    menu = screen.topBar.getTimeSignatureMenu();
    REQUIRE (phazite::test::findMenuItem (menu, { "6/8 from bar 5" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "6/8 from bar 5" })->isSectionHeader);
    CHECK (phazite::test::findMenuItem (menu, { "From Bar 5 On", "3/4" }) == nullptr); // it starts there already
    REQUIRE (phazite::test::runMenuItem (menu, { "7/8" }));
    CHECK (song() == juce::String ("0:3/4 12:7/8"));
    shownAt (16.0);
    REQUIRE (phazite::test::findMenuItem (screen.topBar.getTimeSignatureMenu(), { "From Bar 6 On", "4/4" }) != nullptr);

    // One typed, over the button.
    REQUIRE (phazite::test::runMenuItem (screen.topBar.getTimeSignatureMenu(), { "From Bar 6 On", "Other..." }));
    auto* field = screen.topBar.getTimeSignatureField().get();
    REQUIRE (field != nullptr);
    CHECK (screen.topBar.getLocalArea (field, field->getLocalBounds()).contains (button->getBounds().getCentre()));
    field->setText ("5/4", juce::dontSendNotification);
    field->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.topBar.getTimeSignatureField().get() == nullptr);
    CHECK (song() == juce::String ("0:3/4 12:7/8 15.5:5/4"));

    // Undone, it shows what is there again.
    CHECK (shownAt (16.0) == juce::String ("5/4"));
    phazite::undo (*screen.song);
    screen.topBar.tickNow();
    CHECK (button->getButtonText() == juce::String ("7/8"));
}
