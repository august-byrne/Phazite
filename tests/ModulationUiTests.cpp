// SPDX-License-Identifier: AGPL-3.0-or-later
// Modulation in the window (roadmap step 2.3), driven with the mouse as the user would: the ring around a modulated knob
// and dragging it, a modulator dropped on a knob, and a modulator's editor: its parameters as a device's are, and a step
// sequencer's steps. The track's modulators show in the Devices view (DevicesViewTests.cpp).
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/modulation/ModulationModel.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/theme/DesignTokens.h"

#include <PhaziteText/units.h>

namespace
{
using phazite::ModulatorType;
using phazite::ParameterRef;

// An open song with two tracks, A (with a compressor) and B.
struct Song
{
    Song()
    {
        const auto tracks = phazite::ensureTracks (*song, 2);
        a = tracks[0];
        b = tracks[1];
        setSong (context, song.get());

        for (const auto& each : phazite::getDeviceTypes (context))
            if (each.identity.identifier == juce::String ("phaziteCompressor"))
                phazite::addEffect (context, a, each);

        song->getHistory().clear();
    }

    ~Song() { setSong (context, nullptr); }

    ParameterRef makeup() const { return { phazite::getEffects (context, a)[0].id, "makeup" }; }
    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::TrackID a, b;
};

// A knob attached to a parameter, in a window.
struct KnobScreen
{
    explicit KnobScreen (Song& s, const ParameterRef& parameter)
        : song (s)
    {
        attachment.setParameter (phazite::getParameter (song.context, parameter));
        attachment.update();
    }

    Song& song;
    phazite::ui::Knob knob { "Makeup", 0.0 };
    phazite::ui::ParameterAttachment attachment { knob };
    phazite::test::TestWindow window { knob, 64, 64 };
};

// A drop of a modulator, as JUCE delivers one.
juce::DragAndDropTarget::SourceDetails dragOf (phazite::ModulatorID modulator, juce::Component& source)
{
    return { phazite::ui::makeModulatorDrag (modulator), &source, {} };
}
} // namespace

TEST_CASE ("A modulated knob shows a ring, which a drag on it changes as one undo step")
{
    Song song;
    KnobScreen screen (song, song.makeup());
    CHECK_FALSE (screen.knob.getModulation().has_value());

    auto handle = phazite::getParameter (song.context, song.makeup());
    handle.setValue (6.0f); // the middle
    const auto lfo = phazite::modulateWithNew (handle, ModulatorType::lfo, 0.25f);
    REQUIRE (lfo.isValid());
    screen.attachment.update();
    REQUIRE (screen.knob.getModulation().has_value());
    CHECK (screen.knob.getModulation()->low == doctest::Approx (0.25f));
    CHECK (screen.knob.getModulation()->high == doctest::Approx (0.75f));

    // Up from the ring's top edge: more modulation.
    phazite::test::Mouse mouse (screen.knob);
    const juce::Point<int> ring (32, 2);
    mouse.press (ring);
    mouse.dragTo (ring - juce::Point<int> (0, 20));
    mouse.dragTo (ring - juce::Point<int> (0, 40));
    mouse.release();
    mouse.pause();

    const auto modulations = phazite::getModulations (handle);
    REQUIRE (modulations.size() == 1);
    CHECK (modulations[0].amount == doctest::Approx (0.45f).epsilon (0.02));
    CHECK (song.describeUndo() == juce::String ("Undo Change Modulation"));
    CHECK (handle.getValue() == doctest::Approx (6.0f).epsilon (0.5)); // the knob's own value stays

    // In the middle, a drag still turns the knob.
    mouse.press ({ 32, 32 });
    mouse.dragTo ({ 32, 12 });
    mouse.release();
    CHECK (handle.getBaseValue() > -30.0f);

    // Its LFO switched off: the ring stays, faint, where it would move it.
    phazite::setModulatorOn (song.context, lfo, false);
    screen.attachment.update();
    REQUIRE (screen.knob.getModulation().has_value());
    CHECK_FALSE (screen.knob.getModulation()->isOn);
}

TEST_CASE ("A modulator dropped on a knob of its track modulates it; one of another track's isn't taken")
{
    Song song;
    KnobScreen screen (song, song.makeup());
    const auto lfo = phazite::addModulator (song.context, song.a, ModulatorType::lfo);
    const auto elsewhere = phazite::addModulator (song.context, song.b, ModulatorType::random);
    juce::Component source;

    CHECK_FALSE (screen.knob.isInterestedInDragSource (dragOf (elsewhere, source)));
    REQUIRE (screen.knob.isInterestedInDragSource (dragOf (lfo, source)));
    screen.knob.itemDropped (dragOf (lfo, source));

    const auto modulations = phazite::getModulations (song.context, song.makeup());
    REQUIRE (modulations.size() == 1);
    CHECK (modulations[0].modulator == lfo);
    CHECK (modulations[0].amount == doctest::Approx (phazite::defaultModulationAmount));
    CHECK (song.describeUndo() == juce::String ("Undo Modulate Output"));

    // Dropped again, it keeps its amount.
    phazite::modulate (song.context, lfo, song.makeup(), 0.6f);
    screen.knob.itemDropped (dragOf (lfo, source));
    CHECK (phazite::getModulations (song.context, song.makeup())[0].amount == doctest::Approx (0.6f));
}

TEST_CASE ("A modulator's editor shows its parameters as a device's editor does: each by what it is, its value under it")
{
    Song song;
    const auto lfo = phazite::addModulator (song.context, song.a, ModulatorType::lfo);
    phazite::ui::ModulatorEditor editor { song.context, lfo };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    CHECK (phazite::test::findComponentWithTitle (editor, "Output") != nullptr);

    // An amount a knob; a choice whose buttons fit three cells its buttons; one of more, or wider, a list.
    auto* rate = dynamic_cast<phazite::ui::Knob*> (editor.findControl ("rate"));
    REQUIRE (rate != nullptr);
    CHECK (rate->getTitle() == juce::String ("Rate"));
    CHECK (dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControl ("bipolar")) != nullptr); // Unipolar, Bipolar
    CHECK (dynamic_cast<juce::ComboBox*> (editor.findControl ("syncType")) != nullptr);            // Free, Transport, Note
    CHECK (dynamic_cast<juce::ComboBox*> (editor.findControl ("wave")) != nullptr);                // eleven waves

    // Under the knob, its name and its value, which follows it.
    const auto readUnder = [&editor] (juce::Component& control)
    {
        const auto bounds = editor.getLocalArea (&control, control.getLocalBounds());
        juce::StringArray texts;

        for (auto* label : phazite::test::findAll<juce::Label> (editor))
        {
            const auto at = editor.getLocalArea (label, label->getLocalBounds());

            if (label->isShowing() && at.getY() >= bounds.getBottom() - 1 && at.getY() <= bounds.getBottom() + 2 * label->getHeight()
                && at.getHorizontalRange().contains (bounds.getCentreX()))
                texts.add (label->getText());
        }

        return texts;
    };

    auto handle = phazite::getModulatorParameter (song.context, lfo, "rate");
    const auto under = readUnder (*rate);
    CHECK (under.contains ("Rate"));
    CHECK (under.size() == 2);
    handle.setValue (handle.getRange().end);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (readUnder (*rate) != under);
}

TEST_CASE ("A modulator's Rate reads in Hertz only while Rate Type is Hertz, otherwise as a count of Rate Type's lengths")
{
    Song song;
    const auto lfo = phazite::addModulator (song.context, song.a, ModulatorType::lfo);
    phazite::ui::ModulatorEditor editor { song.context, lfo };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto* rate = dynamic_cast<phazite::ui::Knob*> (editor.findControl ("rate"));
    REQUIRE (rate != nullptr);
    auto handle = phazite::getModulatorParameter (song.context, lfo, "rate");
    auto rateType = phazite::getModulatorParameter (song.context, lfo, "rateType");

    const auto shownUnder = [&editor]
    {
        juce::StringArray texts;

        for (auto* label : phazite::test::findAll<juce::Label> (editor))
            if (label->isShowing())
                texts.add (label->getText());

        return texts;
    };

    // A bar, Rate Type's default: once a bar, in every Sync setting.
    const auto once = juce::String (phazite::text::units::multiple (juce::String ("1.00")));
    for (const auto sync : { 0.0f, 1.0f, 2.0f })
    {
        CAPTURE (sync);
        phazite::getModulatorParameter (song.context, lfo, "syncType").setValue (sync);
        ticker.tickNow();
        CHECK (rate->getTextFromValue (rate->getValue()) == once);
        CHECK (shownUnder().contains (once));
        CHECK (! shownUnder().joinIntoString (" ").contains ("Hz"));
    }

    // Typed as a count, with its sign or without.
    CHECK (rate->getValueFromText (phazite::text::units::multiple (juce::String ("2"))) == doctest::Approx (2.0));
    CHECK (rate->getValueFromText ("x3") == doctest::Approx (3.0));
    CHECK (rate->getValueFromText ("4") == doctest::Approx (4.0));

    // In Hertz, a frequency, the value under it following at the next tick.
    rateType.setValue (0.0f);
    ticker.tickNow();
    CHECK (rate->getTextFromValue (rate->getValue()).contains ("Hz"));
    CHECK (shownUnder().joinIntoString (" ").contains ("Hz"));
    CHECK (rate->getValueFromText ("2 Hz") == doctest::Approx (2.0));
    CHECK (handle.getBaseValue() == doctest::Approx (1.0f));

    phazite::undo (*song.song);
    ticker.tickNow();
    CHECK (shownUnder().contains (once));
}

TEST_CASE ("A random source's Smooth is faint and still while its Shape is 0, again after an Undo")
{
    Song song;
    const auto random = phazite::addModulator (song.context, song.a, ModulatorType::random);
    phazite::ui::ModulatorEditor editor { song.context, random };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto shape = phazite::getModulatorParameter (song.context, random, "shape");
    const auto smooth = phazite::getModulatorParameter (song.context, random, "smooth");

    ticker.tickNow();
    auto* control = editor.findControl ("smooth");
    REQUIRE (control != nullptr);
    CHECK (control->getAlpha() < 0.9f);
    CHECK (! control->getWantsKeyboardFocus());
    CHECK (editor.findControl ("shape")->getAlpha() == doctest::Approx (1.0f));

    // Still: a drag on it changes nothing.
    phazite::test::Mouse mouse (editor);
    const auto centre = editor.getLocalArea (control, control->getLocalBounds()).getCentre();
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -40));
    mouse.release();
    CHECK (smooth.getBaseValue() == doctest::Approx (0.0f));

    shape.setValue (0.5f);
    ticker.tickNow();
    CHECK (control->getAlpha() == doctest::Approx (1.0f));
    phazite::undo (*song.song);
    ticker.tickNow();
    CHECK (control->getAlpha() < 0.9f);
}

TEST_CASE ("Each modulator's editor shows its every parameter whole, apart, a breakpoint envelope's points in its picture alone")
{
    for (const auto type : { ModulatorType::lfo, ModulatorType::envelopeFollower, ModulatorType::steps, ModulatorType::random,
                             ModulatorType::breakpoints, ModulatorType::noteFollower, ModulatorType::macro })
    {
        CAPTURE ((int) type);
        Song song;
        const auto modulator = phazite::addModulator (song.context, song.a, type);
        phazite::ui::ModulatorEditor editor { song.context, modulator };
        phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };

        // A control for each parameter but the envelope's points, which its picture drags and types alone.
        for (const auto& parameter : phazite::getModulatorParameters (song.context, modulator))
        {
            CAPTURE (parameter.id);
            auto* control = editor.findControl (parameter.id);

            if (parameter.id.startsWith ("stage"))
            {
                CHECK (control == nullptr);
                continue;
            }

            REQUIRE (control != nullptr);
            CHECK (control->isShowing());
            CHECK (control->getTitle().isNotEmpty());
        }

        // Every name and value whole, nothing over another, the pictures at least as wide as four knobs.
        CHECK (phazite::test::findCutControls (editor).isEmpty());
        CHECK (phazite::test::findCutWords (editor).isEmpty());

        for (auto* picture :
             { phazite::test::findComponentWithTitle (editor, "Output"), phazite::test::findComponentWithTitle (editor, "Steps"),
               phazite::test::findComponentWithTitle (editor, "Breakpoints") })
            if (picture != nullptr)
                CHECK (picture->getWidth() >= 4 * phazite::ui::compactKnobSize);
    }
}

TEST_CASE ("A follower's filter's frequency is faint while its filter is off, again after an Undo")
{
    Song song;
    const auto follower = phazite::addModulator (song.context, song.a, ModulatorType::envelopeFollower);
    phazite::ui::ModulatorEditor editor { song.context, follower };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();

    auto lowPass = phazite::getModulatorParameter (song.context, follower, "lowPassEnabled");
    lowPass.setValue (0.0f);
    song.song->getHistory().clear();
    ticker.tickNow();
    REQUIRE (editor.findControl ("lowPassFrequency") != nullptr);
    CHECK (editor.findControl ("lowPassFrequency")->getAlpha() < 0.9f);
    CHECK (editor.findControl ("lowPassEnabled")->getAlpha() == doctest::Approx (1.0f));

    lowPass.setValue (1.0f);
    ticker.tickNow();
    CHECK (editor.findControl ("lowPassFrequency")->getAlpha() == doctest::Approx (1.0f));
    phazite::undo (*song.song);
    ticker.tickNow();
    CHECK (editor.findControl ("lowPassFrequency")->getAlpha() < 0.9f);
}

TEST_CASE ("A step sequencer's steps are drawn with the mouse")
{
    Song song;
    const auto steps = phazite::addModulator (song.context, song.a, ModulatorType::steps);
    phazite::ui::ModulatorEditor editor { song.context, steps };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto* view = phazite::test::findComponentWithTitle (editor, "Steps");
    REQUIRE (view != nullptr);
    const auto before = phazite::getSteps (song.context, steps);
    REQUIRE (before.size() >= 4);

    // A drag along the top: the steps it passes go all the way up, as one undo step.
    const auto stepWidth = view->getWidth() / (int) before.size();
    phazite::test::Mouse mouse (*view);
    mouse.press ({ stepWidth / 2, 2 });
    mouse.dragTo ({ stepWidth + stepWidth / 2, 2 });
    mouse.dragTo ({ 2 * stepWidth + stepWidth / 2, 2 });
    mouse.release();

    const auto after = phazite::getSteps (song.context, steps);
    CHECK (after[0] == doctest::Approx (1.0f).epsilon (0.1));
    CHECK (after[1] == doctest::Approx (1.0f).epsilon (0.1));
    CHECK (after[2] == doctest::Approx (1.0f).epsilon (0.1));
    CHECK (after[3] == doctest::Approx (before[3]));
    CHECK (song.describeUndo() == juce::String ("Undo Change Steps"));

    phazite::undo (*song.song);
    CHECK (phazite::getSteps (song.context, steps)[1] == doctest::Approx (before[1]));
}
