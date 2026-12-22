// SPDX-License-Identifier: AGPL-3.0-or-later
// The multiband's editor (src/ui/devices/MultibandEditor.h): a control for every parameter but its curves' points; Main whole
// in the default dock, the band's curve and Monitor over their table of value strips, and Main and More side by side at 1192
// by 398 and 1832 by 560, every name whole, the curve and Monitor at the left and the bands' picture at the right end, no
// wider than its share; at a third of the dock, the curve and Monitor on Main's first pages and the table a band at a time,
// every control reachable; a band's name selecting it in place, a double-click doing nothing more; its Mode a list in Main
// and four buttons in More, one parameter; a
// value strip dragged, typed, stepped with the keys, put back by a double-click, its menu and its modulation's drag, each one
// undo step, and no fill drawn where it stands at its origin; a band's level dragged in the picture and on its strip, the
// same parameter; the pointer and the hint over everything a drag moves; the curve (src/ui/devices/DynamicsCurve.h, the
// compressor's too), its line and its area lit up to the level heard, its points, tension handles and menus, each one undo
// step; and the Sidechain part, its key's track named in Monitor.
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/dynamics/Multiband.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/ModulationModel.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/MultibandEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <array>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace
{
using phazite::devices::Multiband;
using phazite::ui::MultibandEditor;
namespace curves = phazite::devices::curves;

// The default dock, beside the Devices view's column, and the dock of a 1920 by 1080 window.
constexpr int dockWidth = 552, dockHeight = 260, wideWidth = 1192, wideHeight = 398;

// A third of the dock, as tall as a 1280 by 800 window's dock (the devices' pictures').
constexpr int thirdHeight = 272;

// A dock as wide as the default and tall enough that Main shows its whole table under the curve and Monitor, the rows' names
// showing: where a click on a name is tried.
constexpr int tallDockHeight = 400;

// A multiband on a track of its own song, open in a context of its own whose session plays it.
struct Song
{
    Song()
    {
        phazite::setSong (context, song.get());
        multiband = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], Multiband::typeID);
        REQUIRE (multiband.isValid());
        phazite::getSession (context)->update();
        song->getHistory().clear();
    }

    ~Song() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, multiband); }

    float valueOf (std::string_view id) const
    {
        return phazite::getValueSetByHand (*song, phazite::ParameterRef { multiband, juce::String (id.data(), id.size()) });
    }

    float pointValue (int band, int point, curves::PointField field) const
    {
        return valueOf (Multiband::info.parameters[(size_t) Multiband::getPointParameter (band, point, field)].id);
    }

    float pointCount (int band) const
    {
        return valueOf (Multiband::info.parameters[(size_t) Multiband::getBandParameter (band, Multiband::points)].id);
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID multiband;
};

bool isPoint (std::string_view id)
{
    return id.find ("Point") != std::string_view::npos && id.find ("Points") == std::string_view::npos;
}

juce::String getTooltipOf (juce::Component& component)
{
    auto* client = dynamic_cast<juce::TooltipClient*> (&component);
    REQUIRE (client != nullptr);
    return client->getTooltip();
}

juce::String idOf (int parameter)
{
    const auto id = Multiband::info.parameters[(size_t) parameter].id;
    return { id.data(), id.size() };
}

// What Main's table holds (besides the bands' keys, getBandKey()): the low, mid and high bands' Mode, Input, Attack,
// Release and Output, then the Master's Input, Ceiling and Output and Band Mix; and the header's low cut and
// crossovers. The bands' picture's slopes are More's (getPictureIDs()).
std::vector<juce::String> getTableIDs (int band)
{
    std::vector<juce::String> ids;

    if (band == Multiband::master)
    {
        for (const auto* id : { "masterPre", "masterCeiling", "masterPost", "lmhMix" })
            ids.emplace_back (id);

        return ids;
    }

    for (const auto field : { Multiband::mode, Multiband::pre, Multiband::attack, Multiband::release, Multiband::post })
        ids.push_back (idOf (Multiband::getBandParameter (band, field)));

    return ids;
}

std::vector<juce::String> getMainIDs()
{
    std::vector<juce::String> ids { "lowCut", "lowFrequency", "highFrequency" };

    for (int band = Multiband::low; band <= Multiband::high; ++band)
    {
        for (const auto field : { Multiband::mode, Multiband::pre, Multiband::attack, Multiband::release, Multiband::post })
            ids.push_back (idOf (Multiband::getBandParameter (band, field)));
    }

    for (const auto* id : { "masterPre", "masterCeiling", "masterPost", "lmhMix" })
        ids.emplace_back (id);

    return ids;
}

// The slopes in the bands' picture's top corners, in More.
std::vector<juce::String> getPictureIDs()
{
    return { "lowSlope", "highSlope" };
}

// What More shows of a band, and Main doesn't: its mode's buttons and Sidechain, its width, detection, hold, slow release,
// curves and Drive; the low, mid and high bands' Ceiling; the master's Attack and Release, the three bands' Look-Ahead,
// and in the Sidechain part the master's Hears Mid.
std::vector<juce::String> getMoreIDs (int band)
{
    std::vector<juce::String> ids;

    for (const auto field : { Multiband::stereo, Multiband::detection, Multiband::sustain, Multiband::release2, Multiband::curve,
                              Multiband::releaseCurve, Multiband::saturation, Multiband::key })
        ids.push_back (idOf (Multiband::getBandParameter (band, field)));

    if (band == Multiband::master)
    {
        for (const auto field : { Multiband::mode, Multiband::attack, Multiband::release })
            ids.push_back (idOf (Multiband::getBandParameter (band, field)));

        ids.emplace_back ("midDrivesMaster");
        ids.emplace_back ("lmhDelay");
    }
    else
    {
        ids.push_back (idOf (Multiband::getBandParameter (band, Multiband::ceiling)));
    }

    return ids;
}

bool isWhole (MultibandEditor& editor, const juce::String& id)
{
    auto* control = editor.findControlForTests (id.toStdString());
    REQUIRE (control != nullptr);
    return control->isShowing() && control->getWidth() > 0 && control->getHeight() > 0
           && editor.getLocalBounds().contains (editor.getLocalArea (control, control->getLocalBounds()));
}

juce::Rectangle<int> boundsOf (MultibandEditor& editor, const juce::String& id)
{
    auto* control = editor.findControlForTests (id.toStdString());
    REQUIRE (control != nullptr);
    return editor.getLocalArea (control, control->getLocalBounds());
}

// Whether a button's words fit it unsqueezed, inside the margins the look gives them (LookAndFeel::drawButtonText()).
bool fitsButton (juce::TextButton& button)
{
    const auto font = button.getLookAndFeel().getTextButtonFont (button, button.getHeight());
    const auto cornerSize = std::min (button.getHeight(), button.getWidth()) / 2;
    const auto fontHeight = juce::roundToInt (font.getHeight() * 0.6f);
    const auto left = std::min (fontHeight, 2 + cornerSize / (button.isConnectedOnLeft() ? 4 : 2));
    const auto right = std::min (fontHeight, 2 + cornerSize / (button.isConnectedOnRight() ? 4 : 2));
    return juce::GlyphArrangement::getStringWidth (font, button.getButtonText()) <= (float) (button.getWidth() - left - right) + 0.5f;
}

// The names and values the editor shows that don't fit where they are drawn: a value strip's name and the widest of its
// values, a name over a column, a button's words, a list's options.
juce::StringArray findCut (juce::Component& editor)
{
    juce::StringArray cut;

    for (auto* strip : phazite::test::findAll<phazite::ui::ValueStrip> (editor))
        if (strip->isShowing() && strip->getWidth() < strip->getPreferredWidth())
            cut.add (strip->getTitle());

    for (auto* grid : phazite::test::findAll<phazite::ui::ParameterControls> (editor))
    {
        if (! grid->isShowing())
            continue;

        for (auto* label : phazite::test::findAll<juce::Label> (*grid))
        {
            if (! label->isShowing() || label->getText().isEmpty()
                || dynamic_cast<juce::ComboBox*> (label->getParentComponent()) != nullptr)
                continue;

            const auto room = label->getBorderSize().subtractedFrom (label->getLocalBounds());

            if (juce::GlyphArrangement::getStringWidth (label->getFont(), label->getText()) > (float) room.getWidth() + 0.5f)
                cut.add (label->getText().quoted());
        }

        for (auto* button : phazite::test::findAll<juce::TextButton> (*grid))
            if (button->isShowing() && ! fitsButton (*button))
                cut.add (button->getTitle());

        for (auto* box : phazite::test::findAll<juce::ComboBox> (*grid))
        {
            auto* label = phazite::test::findAll<juce::Label> (*box).getFirst();

            if (! box->isShowing() || label == nullptr)
                continue;

            const auto room = label->getBorderSize().subtractedFrom (label->getLocalBounds());

            for (int item = 0; item < box->getNumItems(); ++item)
                if (juce::GlyphArrangement::getStringWidth (label->getFont(), box->getItemText (item)) > (float) room.getWidth() + 0.5f)
                    cut.addIfNotAlreadyThere (box->getTitle());
        }
    }

    return cut;
}

int findView (const MultibandEditor& editor, bool more)
{
    for (int view = 0; view < editor.getNumViews(); ++view)
        if (editor.isMoreView (view) == more)
            return view;

    FAIL ("no such view");
    return 0;
}

// The editor's More, with each of its pages and its parts under tabs in turn.
void forEveryPageOfMore (MultibandEditor& editor, const std::function<void()>& look)
{
    editor.showView (findView (editor, true));
    phazite::test::forEveryPage (editor.getLayout(), look);
}

void click (juce::Component& component)
{
    phazite::test::Mouse mouse (component);
    mouse.click (component.getLocalBounds().getCentre());
}

// Every value the multiband holds but one's (by ID), in its order: what a gesture must leave as it was.
std::vector<float> getValuesBut (const Song& song, std::string_view skipped)
{
    std::vector<float> held;

    for (const auto& parameter : Multiband::info.parameters)
        if (parameter.id != skipped)
            held.push_back (song.valueOf (parameter.id));

    return held;
}

// Where a component shows in the editor.
juce::Rectangle<int> boundsIn (MultibandEditor& editor, juce::Component& component)
{
    return editor.getLocalArea (&component, component.getLocalBounds());
}

// Main's pictures, the curve and Monitor, side by side over the table: the curve square, at the left; Monitor beside it,
// level with it, as tall as the curve's tools reach; both over the rows' names and every strip.
void checkMainPictures (MultibandEditor& editor)
{
    auto& curve = editor.getCurve();
    auto& monitor = editor.getMonitor();
    REQUIRE (curve.isShowing());
    REQUIRE (editor.isMonitorShowing());
    const auto curveBounds = boundsIn (editor, *curve.getParentComponent()),
               monitorBounds = boundsIn (editor, *monitor.getParentComponent());
    CHECK (curve.getWidth() == curve.getHeight());
    CHECK (curveBounds.getRight() + phazite::ui::DeviceLayout::columnGap <= monitorBounds.getX());
    CHECK (monitorBounds.getY() < curveBounds.getBottom());
    CHECK (curveBounds.getY() < monitorBounds.getBottom());

    for (const auto& id : getMainIDs())
    {
        if (! editor.findControlForTests (id.toStdString())->isShowing() || id == "lowCut" || id.endsWith ("Frequency"))
            continue;

        CAPTURE (id);
        CHECK (boundsOf (editor, id).getY() >= std::max (curveBounds.getBottom(), monitorBounds.getBottom()));
    }
}

// The app's look in its font, Inter, as the window draws it, for a case that measures names; JUCE's cache of typefaces
// emptied as it is set and unset, as a case before may have filled it with the system's font for the same family and style.
struct AppFontLook
{
    AppFontLook()
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        juce::Typeface::clearTypefaceCache();
    }

    ~AppFontLook()
    {
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        juce::Typeface::clearTypefaceCache();
    }

    phazite::ui::LookAndFeel lookAndFeel { phazite::test::getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile (
        "resources/fonts/Inter") };
};
} // namespace

TEST_CASE ("The multiband's editor has a control for every parameter but its curves' points")
{
    Song song;
    const auto device = song.getDevice();
    CHECK (dynamic_cast<MultibandEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);
    CHECK (dynamic_cast<MultibandEditor*> (phazite::ui::createDeviceEditor (song.context, song.multiband).get()) != nullptr);

    // In a window of its own, as wide as it wants: Main and More side by side, on the master, as Maximus opens; the curve and
    // Monitor at the left, the bands' picture at the right end, at its own width.
    MultibandEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    CHECK (editor.getSelectedBand() == Multiband::master);
    CHECK (editor.areViewsSideBySide());
    checkMainPictures (editor);
    REQUIRE (editor.getBandsGraph().isShowing());
    CHECK (boundsIn (editor, editor.getMonitor()).getRight() < boundsIn (editor, editor.getBandsGraph()).getX());
    CHECK (editor.getBandsGraph().getWidth() <= 240);

    for (const auto& parameter : Multiband::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        // The curves' points are the curve's to edit.
        const auto id = juce::String (parameter.id.data(), parameter.id.size());
        const auto hasNone = isPoint (parameter.id) || id.endsWith ("Points");
        CHECK ((editor.findControlForTests (parameter.id) != nullptr) == ! hasNone);
    }

    // Monitor's traces are in its Traces menu, each ticked while it shows; an item switches it.
    const auto menu = editor.getTracesMenu();

    for (const auto* name : { "In", "Band In", "Out", "Heard", "Gain", "All Gains", "Input/Output Gains" })
        CHECK (phazite::test::findMenuItem (menu, { name }) != nullptr);

    REQUIRE (phazite::test::findMenuItem (menu, { "Heard" }) != nullptr);
    const auto heard = phazite::test::findMenuItem (menu, { "Heard" })->isTicked;
    REQUIRE (phazite::test::runMenuItem (menu, { "Heard" }));
    const auto after = editor.getTracesMenu();
    CHECK (phazite::test::findMenuItem (after, { "Heard" })->isTicked != heard);
}

TEST_CASE ("In the default dock the multiband's Main shows the curve large, beside the table a band at a time over Monitor, no "
           "pages and no tabs, the band tabs setting the band for all three")
{
    phazite::ui::LookAndFeel lookAndFeel; // the app's look, whose fonts set the widths
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Song song;

    // The mid band's corner lower than the others', so that its curve shows which band it is.
    const auto midCornerY = idOf (Multiband::getPointParameter (Multiband::mid, 1, curves::pointY));
    song.getDevice().getParameter (midCornerY.toStdString()).setValue (0.5f);
    song.song->getHistory().clear();
    MultibandEditor editor (song.getDevice());

    // The default dock, and a 1280 by 800 window's, a little taller.
    for (const auto height : { dockHeight, thirdHeight })
    {
        CAPTURE (height);
        REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= height);
        phazite::test::TestWindow window (editor, dockWidth, height);
        CHECK_FALSE (editor.areViewsSideBySide());
        CHECK_FALSE (editor.isMoreView (editor.getShownView()));
        CHECK (editor.showsOtherMain());
        CHECK_FALSE (editor.getLayout().usesPages());

        for (int column = 0; column < editor.getLayout().getNumColumns(); ++column)
            CHECK_FALSE (editor.getLayout().usesTabs (column));

        // The curve at the left, square, as tall as Main less its tools' row, the tools whole under it; the table at its
        // right, a band at a time under the band tabs; Monitor under the table, its Traces and Speed in its title's row,
        // its plot the height the band's row leaves. The table's names and the bands' picture don't show.
        auto& curve = editor.getCurve();
        REQUIRE (curve.isShowing());
        CHECK (curve.getWidth() == curve.getHeight());
        CHECK (curve.getWidth() >= 180);
        const auto curveBounds = boundsIn (editor, *curve.getParentComponent());
        auto* tools = phazite::test::findAll<phazite::ui::DynamicsCurveTools> (editor).getFirst();
        REQUIRE (tools != nullptr);
        CHECK_FALSE (tools->isCompact());
        CHECK (tools->getFreezeButton().isShowing());
        CHECK (boundsIn (editor, *tools).getY() >= boundsIn (editor, curve).getBottom());

        REQUIRE (editor.isMonitorShowing());
        const auto monitor = boundsIn (editor, editor.getMonitor());
        CHECK (monitor.getX() >= curveBounds.getRight() + phazite::ui::DeviceLayout::columnGap);
        CHECK (monitor.getHeight() >= 80);
        CHECK (monitor.getRight() <= editor.getWidth());
        CHECK_FALSE (editor.getBandsGraph().isShowing());

        for (int band = Multiband::low; band <= Multiband::high; ++band)
            CHECK_FALSE (editor.getBandRowButton (band).isShowing());

        // Each band by its tab: that band selected for the curve, Monitor and the row at once; the row's controls whole, at
        // the curve's right, over Monitor; the tab lit, More's tab with it; nothing else of the table showing.
        for (int band = Multiband::low; band <= Multiband::master; ++band)
        {
            CAPTURE (band);
            auto& tab = editor.getTableTab (band);
            REQUIRE (tab.isShowing());
            CHECK (boundsIn (editor, tab).getX() >= curveBounds.getRight() + phazite::ui::DeviceLayout::columnGap);
            click (tab);
            CHECK (editor.getSelectedBand() == band);
            CHECK (tab.getToggleState());
            CHECK (editor.getBandButton (band).getToggleState());
            CHECK ((editor.getCurve().getPoints()[1][(size_t) curves::pointY] == doctest::Approx (0.5f)) == (band == Multiband::mid));
            CHECK_FALSE (editor.isMoreView (editor.getShownView()));

            for (const auto& id : getTableIDs (band))
            {
                CAPTURE (id);
                REQUIRE (isWhole (editor, id));
                CHECK (boundsOf (editor, id).getX() >= curveBounds.getRight() + phazite::ui::DeviceLayout::columnGap);
                CHECK (boundsOf (editor, id).getBottom() <= monitor.getY());
            }

            for (int other = Multiband::low; other <= Multiband::master; ++other)
                if (other != band)
                    for (const auto& id : getTableIDs (other))
                        CHECK_FALSE (editor.findControlForTests (id.toStdString())->isShowing());

            // Its key after the tabs, at their row's right end, as a part's switch under tabs is; the master's none.
            if (band != Multiband::master)
            {
                auto* key = editor.findControlForTests (std::array { "lowMute", "midMute", "highMute" }[(size_t) band]);
                REQUIRE (key != nullptr);
                CHECK (key->isShowing());
                CHECK (boundsIn (editor, *key).getX() > boundsIn (editor, editor.getTableTab (Multiband::master)).getRight());
                CHECK (boundsIn (editor, *key).getRight() == boundsIn (editor, *key->getParentComponent()).getRight());
            }

            CHECK (findCut (editor).joinIntoString (", ") == juce::String());
            phazite::test::checkChildrenApart (editor);
        }

        CHECK_FALSE (song.song->getHistory().canUndo());

        // The header's strips whole; More's own controls not shown.
        for (const auto* id : { "lowCut", "lowFrequency", "highFrequency" })
            CHECK (isWhole (editor, id));

        for (const auto& id : getMoreIDs (Multiband::mid))
            CHECK_FALSE (editor.findControlForTests (id.toStdString())->isShowing());

        for (const auto& id : getPictureIDs())
            CHECK_FALSE (editor.findControlForTests (id.toStdString())->isShowing());
    }
}

TEST_CASE ("Where the multiband's whole table leaves the curve a side of 150 or more, Main shows the curve and Monitor over it")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Song song;
    MultibandEditor editor (song.getDevice());

    // A dock as wide as the default and taller: the whole table under the curve and Monitor, the rows' names showing.
    phazite::test::TestWindow window (editor, dockWidth, tallDockHeight);
    REQUIRE_FALSE (editor.areViewsSideBySide());
    CHECK_FALSE (editor.showsOtherMain());
    checkMainPictures (editor);
    CHECK (editor.getCurve().getWidth() >= 150);

    for (const auto& id : getMainIDs())
    {
        CAPTURE (id);
        CHECK (isWhole (editor, id));
    }

    // A row for each band, in the order the sound goes: low over mid over high over the Master, each row's controls left
    // to right as the sound meets them, its name at its head, its key at the head's right end, the keys in one column.
    const std::array<const char*, 3> bandNames { "low", "mid", "high" };
    const auto keysX = boundsIn (editor, editor.getBandKey (0)).getX();

    for (size_t row = 0; row < bandNames.size(); ++row)
    {
        const juce::String band (bandNames[row]);
        CAPTURE (band);
        const auto head = boundsIn (editor, editor.getBandRowButton ((int) row));
        CHECK (head.getY() >= boundsIn (editor, editor.getMonitor()).getBottom());
        CHECK (head.getRight() <= boundsOf (editor, band + "Mode").getX());
        const auto keyBounds = boundsIn (editor, editor.getBandKey ((int) row));
        CHECK (head.getRight() + phazite::ui::Space::xs <= keyBounds.getX());
        CHECK (keyBounds.getRight() <= boundsOf (editor, band + "Mode").getX());
        CHECK (keyBounds.getX() == keysX);
        CHECK (keyBounds.getCentreY() == head.getCentreY());
        const std::array<juce::String, 5> columns { band + "Mode", band + "Pre", band + "Attack", band + "Release", band + "Post" };

        for (size_t i = 0; i + 1 < columns.size(); ++i)
        {
            CHECK (boundsOf (editor, columns[i]).getRight() <= boundsOf (editor, columns[i + 1]).getX());
            CHECK (boundsOf (editor, columns[i]).getCentreY() == boundsOf (editor, columns[i + 1]).getCentreY());
        }

        if (row > 0)
            CHECK (boundsOf (editor, band + "Pre").getY() >= boundsOf (editor, juce::String (bandNames[row - 1]) + "Pre").getBottom());

        CHECK (boundsOf (editor, band + "Attack").getHeight() == phazite::ui::valueStripHeight);
    }

    CHECK (boundsOf (editor, "masterPre").getY() >= boundsOf (editor, "highPre").getBottom());
    CHECK (boundsOf (editor, "masterPre").getRight() <= boundsOf (editor, "masterCeiling").getX());
    CHECK (boundsOf (editor, "masterPost").getRight() <= boundsOf (editor, "lmhMix").getX());

    // The header's strips, and the master row's, each with its name on it.
    for (const auto& [id, caption] :
         { std::pair { "lowCut", "Low Cut" }, std::pair { "lowFrequency", "Low/Mid" }, std::pair { "highFrequency", "Mid/High" },
           std::pair { "masterPre", "Input" }, std::pair { "masterCeiling", "Ceiling" }, std::pair { "lmhMix", "Band Mix" } })
    {
        CAPTURE (id);
        auto* strip = dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests (id));
        REQUIRE (strip != nullptr);
        CHECK (strip->getCaption() == juce::String (caption));
    }

    CHECK (findCut (editor).joinIntoString (", ") == juce::String());
    phazite::test::checkChildrenApart (editor);

    // Shorter, as the default dock is, the curve beside the table: by the rule, not by the dock's size.
    editor.setSize (dockWidth, dockHeight);
    CHECK (editor.showsOtherMain());
}

TEST_CASE ("At 1192 by 398 and 1832 by 560 the multiband's Main and More show side by side, the curve and Monitor at the left, "
           "the bands' picture at the right end, every name whole")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Song song;
    MultibandEditor editor (song.getDevice());
    std::vector<int> curveSides, monitorWidths;

    // The docks of a 1920 by 1080 window and of a 2560 by 1440 one.
    for (const auto& [width, height] : { std::pair { wideWidth, wideHeight }, std::pair { 1832, 560 } })
    {
        CAPTURE (width);
        phazite::test::TestWindow window (editor, width, std::max (height, editor.getMinimumHeightAtWidth (width)));
        CHECK (editor.getHeight() == height);
        CHECK (editor.areViewsSideBySide());
        CHECK_FALSE (editor.getLayout().usesPages());

        // Main then More: the curve and Monitor at the left, over the table; the bands' picture at the right end, no wider than
        // its slopes and three bands read, the width to spare Monitor's.
        checkMainPictures (editor);
        auto& graph = editor.getBandsGraph();
        REQUIRE (graph.isShowing());
        const auto graphBounds = boundsIn (editor, graph);
        CHECK (boundsIn (editor, editor.getMonitor()).getRight() < graphBounds.getX());
        CHECK (graphBounds.getRight() >= editor.getWidth() - phazite::ui::DeviceEditorBase::margin - 1);
        CHECK (graph.getWidth() >= phazite::ui::GraphTint::minimumWidth);
        CHECK (graph.getWidth() <= 240);
        CHECK (editor.getMonitor().getWidth() > graph.getWidth());
        curveSides.push_back (editor.getCurve().getWidth());
        monitorWidths.push_back (editor.getMonitor().getWidth());

        for (const auto& id : getMainIDs())
        {
            CAPTURE (id);
            CHECK (isWhole (editor, id));
        }

        for (const auto& id : getPictureIDs())
        {
            CAPTURE (id);
            CHECK (isWhole (editor, id));
            CHECK (graphBounds.contains (boundsOf (editor, id)));
        }

        const auto checkBand = [&editor] (int band)
        {
            CAPTURE (band);
            CHECK (editor.getSelectedBand() == band);

            for (const auto& id : getMoreIDs (band))
            {
                CAPTURE (id);
                CHECK (isWhole (editor, id));
            }

            // One picker, the table's names, which More's band says as its title; and one Mode for each band, the table's list, the
            // master's, which the table hasn't, in More.
            CHECK (editor.getBandRowButton (band).getToggleState());
            CHECK_FALSE (editor.getBandButton (band).isShowing());
            const auto& more = editor.getViewLayout (findView (editor, true));
            CHECK (more.getTitle (0, 0)
                   == juce::String (band == Multiband::master ? "Master Band"
                                    : band == Multiband::low  ? "Low Band"
                                                              : "High Band"));
            auto modeButtons = 0;

            for (const auto* group : phazite::test::findAll<phazite::ui::ChoiceButtons> (editor))
                if (group->isShowing() && group->getNumButtons() == 3)
                    ++modeButtons;

            CHECK (modeButtons == (band == Multiband::master ? 1 : 0));
            CHECK (findCut (editor).joinIntoString (", ") == juce::String());
            phazite::test::checkChildrenApart (editor);
        };

        editor.selectBand (Multiband::master);
        checkBand (Multiband::master);

        // Look-Ahead, the low, mid and high bands' one, is the master's in More, and says it is the three bands'; Curve and
        // Release Curve say what their numbers do.
        CHECK (getTooltipOf (*editor.findControlForTests ("lmhDelay")).contains ("low, mid and high bands"));
        CHECK (getTooltipOf (*editor.findControlForTests ("masterCurve")).contains ("1 the sharpest, 8 the roundest"));
        CHECK (getTooltipOf (*editor.findControlForTests ("masterReleaseCurve")).contains ("1 evenly"));

        // A band's name in the table selects it, More staying beside Main.
        click (editor.getBandRowButton (Multiband::low));
        checkBand (Multiband::low);
        click (editor.getBandRowButton (Multiband::high));
        checkBand (Multiband::high);
        CHECK (editor.areViewsSideBySide());
        CHECK_FALSE (song.song->getHistory().canUndo()); // picking a band changes nothing of the song

        // The Sidechain part shows, in turn where it shares a column with the band under tabs.
        auto sidechainShown = false;

        forEveryPageOfMore (editor,
                            [&]
                            {
                                sidechainShown = sidechainShown || editor.isSidechainShowing();
                                CHECK (findCut (editor).joinIntoString (", ") == juce::String());
                            });

        CHECK (sidechainShown);
    }

    // In the taller and wider dock, the curve and Monitor grow: they are the device's most important pictures.
    REQUIRE (curveSides.size() == 2);
    CHECK (curveSides[1] > curveSides[0]);
    CHECK (monitorWidths[1] > monitorWidths[0]);
}

TEST_CASE ("A click on a band's name in Main's whole table selects it in place: its curve and Monitor show it, More a click away")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Song song;

    // The mid band's corner lower than the others', so that its curve shows which band it is.
    const auto midCornerY = idOf (Multiband::getPointParameter (Multiband::mid, 1, curves::pointY));
    song.getDevice().getParameter (midCornerY.toStdString()).setValue (0.5f);
    song.song->getHistory().clear();

    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, tallDockHeight);
    REQUIRE_FALSE (editor.isMoreView (editor.getShownView()));
    REQUIRE (editor.getCurve().getPoints().size() > 1);
    CHECK (editor.getCurve().getPoints()[1][(size_t) curves::pointY] != doctest::Approx (0.5f));

    // The mid band's name: the mid band selected, Main staying, its curve and Monitor showing it, its name and More's tab lit.
    auto& head = editor.getBandRowButton (Multiband::mid);
    CHECK (head.getButtonText() == juce::String ("Mid"));
    CHECK (head.getTooltip().contains ("Mid"));
    click (head);
    CHECK (editor.getSelectedBand() == Multiband::mid);
    CHECK_FALSE (editor.isMoreView (editor.getShownView()));
    checkMainPictures (editor);
    CHECK (editor.getCurve().getPoints()[1][(size_t) curves::pointY] == doctest::Approx (0.5f));
    CHECK (head.getToggleState());
    CHECK_FALSE (editor.getBandRowButton (Multiband::master).getToggleState());
    CHECK (editor.getBandButton (Multiband::mid).getToggleState());
    CHECK_FALSE (song.song->getHistory().canUndo());

    // More, a click away on its button: the mid band there, every page and part of it with nothing cut, each of its controls
    // shown on one of them.
    auto* more = editor.getMoreButton();
    REQUIRE (more != nullptr);
    REQUIRE (more->isShowing());
    click (*more);
    CHECK (editor.isMoreView (editor.getShownView()));
    CHECK (editor.findControlForTests ("midStereo")->isShowing());
    CHECK_FALSE (editor.findControlForTests ("lowStereo")->isShowing());
    std::set<juce::String> shown;

    forEveryPageOfMore (editor,
                        [&]
                        {
                            CHECK (findCut (editor).joinIntoString (", ") == juce::String());

                            for (const auto& id : getMoreIDs (Multiband::mid))
                                if (isWhole (editor, id))
                                    shown.insert (id);
                        });

    CHECK (shown.size() == getMoreIDs (Multiband::mid).size());

    // The master's tab there, and Main again: the master's name lit in the table, its curve shown.
    click (editor.getBandButton (Multiband::master));
    CHECK (editor.getSelectedBand() == Multiband::master);
    editor.showView (findView (editor, false));
    CHECK (editor.getBandRowButton (Multiband::master).getToggleState());
    CHECK_FALSE (editor.getBandRowButton (Multiband::mid).getToggleState());
    CHECK (editor.getCurve().getPoints()[1][(size_t) curves::pointY] != doctest::Approx (0.5f));
    CHECK_FALSE (song.song->getHistory().canUndo());

    // Enter on a band's name selects it too, the keyboard's focus staying on it.
    auto& high = editor.getBandRowButton (Multiband::high);
    high.grabKeyboardFocus();
    REQUIRE (high.hasKeyboardFocus (false));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (editor.isMoreView (editor.getShownView()));
    CHECK (editor.getSelectedBand() == Multiband::high);
    CHECK (high.hasKeyboardFocus (false));
}

TEST_CASE ("In the default dock the multiband's More shows on one page, each band beside the bands' picture")
{
    const AppFontLook look;
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    editor.showView (findView (editor, true));

    // No pages: the band beside the bands' picture, the Sidechain part under a tab beside the band's; each of the band's
    // controls whole under one of them, and the picture's slopes whole.
    for (int band = Multiband::low; band <= Multiband::master; ++band)
    {
        CAPTURE (band);
        editor.selectBand (band);
        CHECK (editor.getLayout().getNumPages() == 0);
        CHECK (editor.findControlForTests (idOf (Multiband::getBandParameter (band, Multiband::stereo)).toStdString())->isShowing());
        CHECK (editor.getBandsGraph().isShowing());
        CHECK (editor.getBandsGraph().getWidth() >= 160); // its least (MultibandEditor.cpp: narrowestBands)
        CHECK_FALSE (editor.getCurve().isShowing());

        for (const auto& id : getPictureIDs())
            CHECK (isWhole (editor, id));

        std::set<juce::String> shown;

        phazite::test::forEveryPage (editor.getLayout(),
                                     [&]
                                     {
                                         CHECK (editor.getLayout().getNumPages() == 0);

                                         for (const auto& id : getMoreIDs (band))
                                             if (isWhole (editor, id))
                                                 shown.insert (id);
                                     });

        CHECK (shown.size() == getMoreIDs (band).size());
    }
}

TEST_CASE ("The multiband never shows two pickers of its band: the table's names, its tabs or More's tabs, one at a time")
{
    Song song;
    MultibandEditor editor (song.getDevice());

    // A third of the dock, the dock, the device's own window just above where Main and More stand side by side, and wider.
    // And so low that Main shows in pages, its table out of sight on the first: there More keeps its own.
    const auto lowest = editor.getMinimumHeightAtWidth (wideWidth);

    for (const auto& [width, height] :
         { std::pair { dockWidth / 3, thirdHeight }, std::pair { dockWidth, dockHeight }, std::pair { 1167, 430 },
           std::pair { wideWidth, wideHeight }, std::pair { 1832, 560 }, std::pair { wideWidth, lowest } })
    {
        CAPTURE (width);
        CAPTURE (height);
        phazite::test::TestWindow window (editor, width, height);

        // Beside Main's page of the table, More's tabs and the table's names both show there: one is out of sight a page later.
        const auto isPaged = editor.areViewsSideBySide() && editor.getViewLayout (0).usesPages();

        for (const auto more : { false, true })
        {
            CAPTURE (more);
            editor.showView (findView (editor, more));

            // One, but on a third of the dock's page of the curve, which has none.
            for (int band = Multiband::low; band <= Multiband::master; ++band)
            {
                const auto shown = (editor.getTableTab (band).isShowing() ? 1 : 0) + (editor.getBandButton (band).isShowing() ? 1 : 0)
                                   + (editor.getBandRowButton (band).isShowing() ? 1 : 0);

                if (isPaged)
                    CHECK (editor.getBandButton (band).isShowing());
                else
                    CHECK (shown <= 1);

                if (width >= dockWidth)
                    CHECK (shown >= 1);
            }
        }
    }
}

TEST_CASE ("A double-click on a band's name in Main's whole table selects it in place and does nothing more")
{
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, tallDockHeight);
    REQUIRE_FALSE (editor.isMoreView (editor.getShownView()));

    // Every value but the curves' points and the choices off its default, so that a second press landing on a control would
    // change it (a knob's double-click puts it back to its default, a switch's press turns it).
    for (const auto& parameter : Multiband::info.parameters)
    {
        if (isPoint (parameter.id) || ! parameter.choices.empty())
            continue;

        for (const auto proportion : { 0.37f, 0.63f })
        {
            auto value = parameter.minimum + proportion * (parameter.maximum - parameter.minimum);

            if (parameter.step.has_value())
                value = parameter.minimum + std::round ((value - parameter.minimum) / *parameter.step) * *parameter.step;

            if (std::abs (value - parameter.defaultValue) > 1.0e-3f)
            {
                song.getDevice().getParameter (parameter.id).setValue (value);
                break;
            }
        }
    }

    song.song->getHistory().clear();
    editor.refresh();

    // Each band's name, double-clicked: that band selected, Main staying, every value as it was, no value's field opened, no
    // undo step.
    for (int band = Multiband::low; band <= Multiband::master; ++band)
    {
        CAPTURE (band);
        const auto before = getValuesBut (song, {});
        auto& head = editor.getBandRowButton (band);
        phazite::test::Mouse mouse (editor);
        mouse.doubleClick (boundsIn (editor, head).getCentre());
        mouse.pause();
        CHECK_FALSE (editor.isMoreView (editor.getShownView()));
        CHECK (editor.getSelectedBand() == band);
        CHECK (head.getToggleState());
        CHECK (editor.getCurve().isShowing());
        CHECK (getValuesBut (song, {}) == before);
        CHECK_FALSE (song.song->getHistory().canUndo());

        for (auto* slider : phazite::test::findAll<phazite::ui::ValueSlider> (editor))
            CHECK (slider->getValueField() == nullptr);
    }
}

TEST_CASE ("At a third of the dock the multiband's table shows a band at a time under its tabs, every control reachable")
{
    // In the app's font, as the window draws it there (the header's crossovers in three rows, More beside the first).
    const AppFontLook look;
    Song song;
    MultibandEditor editor (song.getDevice());

    // Each band by its tab over the table, on every page and under every tab: its controls shown inside the editor, each strip
    // carrying its column's name and showing it, squeezed at most a little; and where the dock is as tall as a 1080 window's,
    // every name whole too.
    const auto checkAt = [&] (int height, bool namesWhole)
    {
        CAPTURE (height);
        phazite::test::TestWindow window (editor, dockWidth / 3, height);
        editor.showView (findView (editor, false));
        std::set<juce::String> shown;

        for (int band = Multiband::low; band <= Multiband::master; ++band)
        {
            CAPTURE (band);

            phazite::test::forEveryPage (editor.getLayout(),
                                         [&]
                                         {
                                             auto& tab = editor.getTableTab (band);

                                             if (! tab.isShowing())
                                                 return;

                                             click (tab);
                                             CHECK (editor.getSelectedBand() == band);
                                             CHECK (tab.getToggleState());
                                             phazite::test::checkChildrenApart (editor);

                                             if (namesWhole)
                                                 CHECK (findCut (editor).joinIntoString (", ") == juce::String());

                                             for (const auto& id : getTableIDs (band))
                                             {
                                                 if (isWhole (editor, id))
                                                     shown.insert (id);

                                                 auto* each =
                                                     dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests (id.toStdString()));

                                                 if (each != nullptr && each->isShowing())
                                                 {
                                                     CAPTURE (id);
                                                     CHECK (each->getCaption().isNotEmpty());
                                                     CHECK (each->isCaptionShown());
                                                 }
                                             }

                                             const auto first = getTableIDs (band)[band == Multiband::master ? 0 : 1];
                                             auto* strip =
                                                 dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests (first.toStdString()));
                                             REQUIRE (strip != nullptr);
                                             CHECK (strip->getCaption() == juce::String ("Input"));
                                         });
        }

        for (int band = Multiband::low; band <= Multiband::master; ++band)
            for (const auto& id : getTableIDs (band))
            {
                CAPTURE (id);
                CHECK (shown.count (id) == 1);
            }
    };

    checkAt (thirdHeight, false);
    checkAt (wideHeight, true);

    // Wide again, and tall enough for the whole table: every row, the strips without their columns' names, which stand over
    // the table.
    phazite::test::TestWindow window (editor, dockWidth, tallDockHeight);
    auto* strip = dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests ("lowPre"));
    REQUIRE (strip != nullptr);
    CHECK (strip->getCaption().isEmpty());

    for (const auto& id : getMainIDs())
    {
        CAPTURE (id);
        CHECK (isWhole (editor, id));
    }

    CHECK_FALSE (song.song->getHistory().canUndo());
}

TEST_CASE ("At a third of the dock the multiband's Main leads with the curve and Monitor, its pages and More's named by words none of "
           "their tabs says")
{
    const AppFontLook look;
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth / 3, thirdHeight);
    editor.showView (findView (editor, false));
    auto& layout = editor.getLayout();
    REQUIRE (layout.usesPages());

    // The first page the curve's, whole with its tools; Monitor's before the table's.
    const auto firstShowing = [&] (const std::function<bool()>& shows)
    {
        for (int page = 0; page < layout.getNumPages(); ++page)
        {
            layout.showPage (page);

            if (shows())
                return page;
        }

        return -1;
    };

    const auto curvePage = firstShowing ([&] { return editor.getCurve().isShowing(); });
    const auto monitorPage = firstShowing ([&] { return editor.isMonitorShowing(); });
    const auto tablePage = firstShowing ([&] { return editor.getTableTab (Multiband::low).isShowing(); });
    CHECK (curvePage == 0);
    CHECK (monitorPage >= 0);
    CHECK (monitorPage < tablePage);

    layout.showPage (curvePage);
    auto* tools = phazite::test::findAll<phazite::ui::DynamicsCurveTools> (editor).getFirst();
    REQUIRE (tools != nullptr);
    CHECK_FALSE (tools->isCompact());
    CHECK (tools->getFreezeButton().isShowing());
    CHECK (editor.getCurve().getWidth() >= 96);
    CHECK (editor.getCurve().getWidth() == editor.getCurve().getHeight());

    // Each page's name none of the tabs it shows says: not a band's name, nor More's parts' titles.
    for (const auto more : { false, true })
    {
        CAPTURE (more);
        editor.showView (findView (editor, more));

        for (int page = 0; page < editor.getLayout().getNumPages(); ++page)
        {
            const auto name = editor.getLayout().getPageName (page);
            CAPTURE (name);
            CHECK (name.isNotEmpty());

            for (const auto* tab : { "Low", "Mid", "High", "Master", "Band", "Sidechain" })
                CHECK (name != juce::String (tab));
        }
    }
}

TEST_CASE ("A band's Mode is a list in the multiband's Main and three buttons in its More, the same parameter")
{
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, wideWidth, wideHeight);
    REQUIRE (editor.areViewsSideBySide());
    editor.selectBand (Multiband::low);

    // The list, in the low band's row; then, where More shows alone, the buttons at the top of its band.
    juce::ComboBox* list = nullptr;
    phazite::ui::ChoiceButtons* buttons = nullptr;

    for (auto* box : phazite::test::findAll<juce::ComboBox> (editor))
        if (box->isShowing() && box->getNumItems() == 3 && box->getTitle().startsWith ("Low"))
            list = box;

    window.setSize (dockWidth, dockHeight);
    editor.setSize (dockWidth, dockHeight);
    editor.showView (findView (editor, true));
    REQUIRE_FALSE (editor.areViewsSideBySide());

    for (auto* group : phazite::test::findAll<phazite::ui::ChoiceButtons> (editor))
        if (group->isShowing() && group->getNumButtons() == 3)
            buttons = group;

    REQUIRE (list != nullptr);
    REQUIRE (buttons != nullptr);
    const std::array<const char*, 3> names { "Compress", "No Compression", "Bypass" };

    for (int i = 0; i < 3; ++i)
    {
        CHECK (list->getItemText (i) == juce::String (names[(size_t) i]));
        CHECK (buttons->getButton (i).getButtonText() == juce::String (names[(size_t) i]));
        CHECK (buttons->getButton (i).getTooltip().isNotEmpty());
    }

    // The low band's Bypass joins it to the mid band, which works on it.
    CHECK (buttons->getButton (2).getTooltip().contains ("joins the mid band"));

    // No Compression by its button: the low band's mode, one undo step, which the list shows.
    click (buttons->getButton (1));
    CHECK (song.valueOf ("lowMode") == doctest::Approx (1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Mode"));
    CHECK (song.valueOf ("midMode") == doctest::Approx (0.0f));

    const auto show = [&] (int width, int height)
    {
        window.setSize (width, height);
        editor.setSize (width, height);
        editor.refresh();
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    };
    show (wideWidth, wideHeight);
    REQUIRE (list->isShowing());
    CHECK_FALSE (buttons->isShowing()); // beside Main, More shows no Mode of its own
    CHECK (list->getSelectedItemIndex() == 1);

    // Bypass from the list: the same parameter, its button lit where More shows alone again.
    list->setSelectedItemIndex (2, juce::sendNotificationSync);
    CHECK (song.valueOf ("lowMode") == doctest::Approx (2.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Mode"));
    show (dockWidth, dockHeight);
    REQUIRE (buttons->isShowing());
    CHECK (buttons->getButton (2).getToggleState());
    CHECK_FALSE (buttons->getButton (1).getToggleState());
    phazite::undo (*song.song);
    CHECK (song.valueOf ("lowMode") == doctest::Approx (1.0f));
}

TEST_CASE ("A value strip shows its value and title, drags, takes a value typed and the arrow keys, each one undo step")
{
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, tallDockHeight); // the whole table
    auto* strip = dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests ("midAttack"));
    REQUIRE (strip != nullptr);
    REQUIRE (strip->isShowing());

    // Its title says which band's it is, its caption is empty (its column's name is above the table), and screen readers
    // read the value it draws.
    CHECK (strip->getTitle().contains ("Mid"));
    CHECK (strip->getTitle().contains ("Attack"));
    CHECK (strip->getCaption().isEmpty());
    CHECK (strip->getHeight() == phazite::ui::valueStripHeight);
    const auto handler = strip->createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    REQUIRE (handler->getValueInterface() != nullptr);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == strip->getTextFromValue (strip->getValue()));
    CHECK (strip->getTextFromValue (strip->getValue()).contains ("10"));

    // A right-click shows the parameter's menu, at the pointer, and changes nothing.
    {
        phazite::ui::LookAndFeel lookAndFeel;
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
        const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
        phazite::ui::setPopupsInside (window);
        const auto at = strip->getLocalBounds().getCentre();
        phazite::test::Mouse menuMouse (*strip);
        menuMouse.press (at, juce::ModifierKeys::rightButtonModifier);
        CHECK (phazite::test::isMenuShownAt (strip->localPointToGlobal (at)));
        juce::PopupMenu::dismissAllActiveMenus();
        menuMouse.release();
        phazite::test::dispatchPendingMessages();
        CHECK_FALSE (song.song->getHistory().canUndo());
    }

    // Dragged, up and to the right: more, one undo step; and back.
    const auto before = song.valueOf ("midAttack");
    phazite::test::Mouse mouse (*strip);
    const auto centre = strip->getLocalBounds().getCentre();
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (10, -10));
    mouse.dragTo (centre + juce::Point<int> (20, -20));
    mouse.release();
    CHECK (song.valueOf ("midAttack") > before);
    CHECK (song.describeUndo() == juce::String ("Undo Change Mid Attack"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("midAttack") == doctest::Approx (before));
    CHECK_FALSE (song.song->getHistory().canUndo());
    editor.refresh();
    phazite::test::dispatchPendingMessages();

    // A number typed with it focused opens its field: 25 and Enter set it exactly, one undo step.
    strip->grabKeyboardFocus();
    window.pressKey (juce::KeyPress ('2', {}, '2'));
    REQUIRE (strip->getValueField() != nullptr);
    window.pressKey (juce::KeyPress ('5', {}, '5'));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (song.valueOf ("midAttack") == doctest::Approx (25.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Mid Attack"));
    phazite::undo (*song.song);
    CHECK_FALSE (song.song->getHistory().canUndo());
    editor.refresh();

    // The arrow keys step it, up for more, down for less.
    strip->grabKeyboardFocus();
    const auto atStart = song.valueOf ("midAttack");
    window.pressKey (juce::KeyPress (juce::KeyPress::upKey));
    CHECK (song.valueOf ("midAttack") > atStart);
    CHECK (song.describeUndo() == juce::String ("Undo Change Mid Attack"));
    window.pressKey (juce::KeyPress (juce::KeyPress::downKey));
    window.pressKey (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (song.valueOf ("midAttack") < atStart);

    // A double-click puts it back to its default, one undo step.
    const auto defaultValue =
        Multiband::info.parameters[(size_t) Multiband::getBandParameter (Multiband::mid, Multiband::attack)].defaultValue;
    mouse.doubleClick (centre);
    CHECK (song.valueOf ("midAttack") == doctest::Approx (defaultValue));
    CHECK (song.describeUndo() == juce::String ("Undo Change Mid Attack"));

    // Escape in the middle of a drag puts it back where it was, leaving nothing to undo or redo of the drag.
    song.song->getHistory().clear();
    const auto beforeDrag = song.valueOf ("midAttack");
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (10, -10));
    mouse.dragTo (centre + juce::Point<int> (20, -20));
    REQUIRE (song.valueOf ("midAttack") > beforeDrag);
    window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.release();
    mouse.pause();
    CHECK (song.valueOf ("midAttack") == doctest::Approx (beforeDrag));
    CHECK_FALSE (song.song->getHistory().canUndo());
    CHECK_FALSE (song.song->getHistory().canRedo());

    // Modulated, a press in the lane along its foot drags the modulation's amount, its value staying: one undo step.
    auto handle = phazite::getParameter (song.context, phazite::ParameterRef { song.multiband, "midAttack" });
    const auto lfo = phazite::modulateWithNew (handle, phazite::ModulatorType::lfo, 0.25f);
    REQUIRE (lfo.isValid());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    REQUIRE (strip->getModulation().has_value());
    const auto amount = phazite::getModulations (song.context, phazite::ParameterRef { song.multiband, "midAttack" })[0].amount;
    const auto value = song.valueOf ("midAttack");
    const juce::Point<int> foot (strip->getWidth() / 2, strip->getHeight() - 2);
    mouse.press (foot);
    mouse.dragTo (foot - juce::Point<int> (0, 20));
    mouse.dragTo (foot - juce::Point<int> (0, 40));
    mouse.release();
    mouse.pause();
    CHECK (phazite::getModulations (song.context, phazite::ParameterRef { song.multiband, "midAttack" })[0].amount > amount);
    CHECK (song.valueOf ("midAttack") == doctest::Approx (value));
    CHECK (song.describeUndo() == juce::String ("Undo Change Modulation"));
}

TEST_CASE ("A value strip draws no fill where its value stands at its origin, so that nothing strikes its value")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, tallDockHeight); // the whole table
    auto* strip = dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests ("midPost"));
    REQUIRE (strip != nullptr);
    REQUIRE (strip->isShowing());

    // Over its text's line, in its middle and to each side, where a fill from the middle would show.
    const auto drawn = [strip] { return strip->createComponentSnapshot (strip->getLocalBounds(), true, 1.0f); };
    const auto middle = strip->getWidth() / 2, quarter = strip->getWidth() / 4, y = 3;

    // At 0 dB: its surface alone across.
    auto image = drawn();
    CHECK (image.getPixelAt (middle, y) == image.getPixelAt (middle - quarter, y));
    CHECK (image.getPixelAt (middle, y) == image.getPixelAt (middle + quarter, y));
    CHECK (strip->getShownText() == strip->getTextFromValue (0.0));

    // At +12 dB: filled from the middle to the right, its text as its value is.
    song.getDevice().getParameter ("midPost").setValue (12.0f);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    phazite::test::dispatchPendingMessages();
    image = drawn();
    CHECK (image.getPixelAt (middle + quarter / 2, y) != image.getPixelAt (middle - quarter, y));
    CHECK (strip->getShownText() == strip->getTextFromValue (12.0));
}

TEST_CASE ("The multiband's graph: a crossover drags left or right, a band's level up or down, its strip the same, one undo step each")
{
    Song song;
    MultibandEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    editor.showView (findView (editor, true));
    auto& graph = editor.getBandsGraph();
    REQUIRE (graph.isShowing());
    phazite::test::Mouse mouse (graph);
    const auto middle = juce::roundToInt (editor.getBandsY (-12.0f));

    // The low crossover, from 120 Hz to 240 Hz.
    mouse.press ({ juce::roundToInt (editor.getBandsX (120.0)), middle });
    mouse.dragTo ({ juce::roundToInt (editor.getBandsX (180.0)), middle });
    mouse.dragTo ({ juce::roundToInt (editor.getBandsX (240.0)), middle });
    mouse.release();
    CHECK (song.valueOf ("lowFrequency") == doctest::Approx (240.0f).epsilon (0.04));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Frequency"));

    // The mid band, up by 6 dB: its level, which is its Output (its Input stays as it was), as one undo step.
    const auto inMid = juce::roundToInt (editor.getBandsX (1000.0));
    mouse.press ({ inMid, juce::roundToInt (editor.getBandsY (0.0f)) });
    mouse.dragTo ({ inMid, juce::roundToInt (editor.getBandsY (3.0f)) });
    mouse.dragTo ({ inMid, juce::roundToInt (editor.getBandsY (6.0f)) });
    mouse.release();
    CHECK (std::abs (song.valueOf ("midPost") - 6.0f) < 0.6f); // within a pixel of the graph
    CHECK (song.valueOf ("midPre") == doctest::Approx (0.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Mid Output"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("midPost") == doctest::Approx (0.0f));
    editor.refresh();

    // Its strip, in Main's table (the mid band's row, beside the curve in the default dock), is the same parameter: dragged
    // up, one undo step of the same name.
    editor.selectBand (Multiband::mid);
    editor.showView (findView (editor, false));
    auto* knob = dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests ("midPost"));
    REQUIRE (knob != nullptr);
    CHECK (knob->isShowing());
    phazite::test::Mouse knobMouse (*knob);
    const auto centre = knob->getLocalBounds().getCentre();
    knobMouse.press (centre);
    knobMouse.dragTo (centre - juce::Point<int> (0, 10));
    knobMouse.dragTo (centre - juce::Point<int> (0, 20));
    knobMouse.release();
    const auto turned = song.valueOf ("midPost");
    CHECK (turned > 0.5f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Mid Output"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("midPost") == doctest::Approx (0.0f));
    editor.showView (findView (editor, true));

    // A level set on the strip is where the graph's band stands: dragged from there, it goes on from it.
    song.getDevice().getParameter ("midPost").setValue (-6.0f);
    editor.refresh();
    mouse.press ({ inMid, juce::roundToInt (editor.getBandsY (-6.0f)) });
    mouse.dragTo ({ inMid, juce::roundToInt (editor.getBandsY (-3.0f)) });
    mouse.dragTo ({ inMid, juce::roundToInt (editor.getBandsY (0.0f)) });
    mouse.release();
    CHECK (std::abs (song.valueOf ("midPost")) < 0.6f);

    // A double-click puts a crossover back where it started.
    phazite::undo (*song.song);
    mouse.doubleClick ({ juce::roundToInt (editor.getBandsX (240.0)), middle });
    CHECK (song.valueOf ("lowFrequency") == doctest::Approx (120.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Frequency"));

    // A click on a band, without a drag, selects it, More staying, and changes nothing.
    mouse.pause();
    mouse.click ({ juce::roundToInt (editor.getBandsX (60.0)), middle });
    CHECK (editor.getSelectedBand() == Multiband::low);
    CHECK (editor.isMoreView (editor.getShownView()));
    CHECK (song.valueOf ("lowPost") == doctest::Approx (0.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Frequency"));

    // A double-click on a band's level puts it back at 0 dB, from above, at or under it, More staying and nothing else
    // changing.
    for (const auto level : { 6.0f, 0.0f, -6.0f })
    {
        CAPTURE (level);
        song.getDevice().getParameter ("lowPost").setValue (level);
        editor.refresh();
        const auto others = getValuesBut (song, "lowPost");
        const auto steps = song.describeUndo();
        mouse.doubleClick ({ juce::roundToInt (editor.getBandsX (60.0)), juce::roundToInt (editor.getBandsY (level)) });
        CHECK (song.valueOf ("lowPost") == doctest::Approx (0.0f));
        CHECK (editor.isMoreView (editor.getShownView()));
        CHECK (getValuesBut (song, "lowPost") == others);
        CHECK (song.describeUndo() == (std::abs (level) > 0.0f ? juce::String ("Undo Change Low Output") : steps));
    }
}

TEST_CASE ("Over the multiband's graphs, the pointer shows which way a drag goes, what it moves lights up, and its hint says what")
{
    Song song;
    MultibandEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, wideWidth, wideHeight);
    REQUIRE (editor.areViewsSideBySide());
    auto& graph = editor.getBandsGraph();
    phazite::test::Mouse mouse (graph);
    const auto middle = juce::roundToInt (editor.getBandsY (-12.0f));

    // A crossover: sideways; a band's level: up and down; each named in the hint.
    mouse.moveTo ({ juce::roundToInt (editor.getBandsX (5000.0)), middle });
    CHECK (graph.getMouseCursor() == juce::MouseCursor::LeftRightResizeCursor);
    CHECK (getTooltipOf (graph).contains ("crossover between the mid and high bands"));

    mouse.moveTo ({ juce::roundToInt (editor.getBandsX (1000.0)), middle });
    CHECK (graph.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    CHECK (getTooltipOf (graph).contains ("mid band's level"));

    // The low cut's edge, at the left: sideways.
    mouse.moveTo ({ juce::roundToInt (editor.getBandsX (20.0)) + 2, middle });
    CHECK (graph.getMouseCursor() == juce::MouseCursor::LeftRightResizeCursor);
    CHECK (getTooltipOf (graph).contains ("low cut"));

    // Off the graph, the plain pointer, and no hint of its own.
    mouse.moveTo ({ -20, -20 });
    CHECK (graph.getMouseCursor() == juce::MouseCursor::NormalCursor);
    CHECK (getTooltipOf (graph).isEmpty());

    // The curve: a point both ways, the curve's ends and a line's handle up and down, each with its hint.
    auto& curve = editor.getCurve();
    phazite::test::Mouse onCurve (curve);
    onCurve.moveTo (curve.getPointPosition (1).roundToInt());
    CHECK (curve.getMouseCursor() == juce::MouseCursor::DraggingHandCursor);
    CHECK (getTooltipOf (curve).startsWith ("Point 2"));

    onCurve.moveTo (curve.getPointPosition (0).roundToInt());
    CHECK (curve.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    CHECK (getTooltipOf (curve).contains ("start"));

    REQUIRE (curve.getTensionPosition (1).has_value());
    onCurve.moveTo (curve.getTensionPosition (1)->roundToInt());
    CHECK (curve.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    CHECK (getTooltipOf (curve).contains ("bend"));

    // Out, and back in away from any handle: the plain pointer, none left from before (2026-11-10).
    onCurve.moveTo (curve.getPointPosition (1).roundToInt());
    onCurve.moveTo ({ -20, -20 });
    CHECK (curve.getMouseCursor() == juce::MouseCursor::NormalCursor);
    onCurve.moveTo (curve.getPosition (0.9f, 0.1f).roundToInt());
    CHECK (curve.getMouseCursor() == juce::MouseCursor::NormalCursor);
    CHECK (getTooltipOf (curve).isEmpty());
}

TEST_CASE ("The multiband's curve: points drag, lines bend, points are added and deleted, each one undo step")
{
    Song song;
    MultibandEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    editor.selectBand (Multiband::low);
    auto& curve = editor.getCurve();
    phazite::test::Mouse mouse (curve);

    // The corner at 0 dB, dragged down (Shift keeps it where it is up and down, so here Ctrl keeps it across).
    const auto zero = curves::axisForDecibels (0.0f);
    const auto corner = curve.getPointPosition (1).roundToInt();
    mouse.press (corner, juce::ModifierKeys::ctrlModifier);
    mouse.dragTo (corner + juce::Point<int> (25, 20));
    mouse.release();
    CHECK (song.pointValue (Multiband::low, 1, curves::pointY) < zero - 0.05f);
    CHECK (song.pointValue (Multiband::low, 1, curves::pointX) == doctest::Approx (zero)); // Ctrl: across, it stayed
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));
    phazite::undo (*song.song);
    editor.refresh();
    CHECK (song.pointValue (Multiband::low, 1, curves::pointY) == doctest::Approx (zero));

    // The handle of the line before it, dragged up: bent up; right-clicked: straight again.
    REQUIRE (curve.getTensionPosition (1).has_value());
    const auto handle = curve.getTensionPosition (1)->roundToInt();
    mouse.press (handle);
    mouse.dragTo (handle - juce::Point<int> (0, 30));
    mouse.release();
    CHECK (song.pointValue (Multiband::low, 1, curves::pointTension) > 0.1f);
    CHECK (song.describeUndo() == juce::String ("Undo Bend Line"));
    editor.refresh();
    mouse.click (curve.getTensionPosition (1)->roundToInt(), juce::ModifierKeys::rightButtonModifier);
    CHECK (song.pointValue (Multiband::low, 1, curves::pointTension) == doctest::Approx (0.0f));

    // A right-click away from the points adds one there; Alt and a click deletes it.
    const auto empty = curve.getPosition (0.92f, 0.3f).roundToInt();
    mouse.click (empty, juce::ModifierKeys::rightButtonModifier);
    CHECK (song.pointCount (Multiband::low) == doctest::Approx (4.0f));
    CHECK (song.pointValue (Multiband::low, 2, curves::pointX) == doctest::Approx (0.92f).epsilon (0.02));
    CHECK (song.describeUndo() == juce::String ("Undo Add Point"));
    editor.refresh();
    mouse.click (curve.getPointPosition (2).roundToInt(), juce::ModifierKeys::altModifier);
    CHECK (song.pointCount (Multiband::low) == doctest::Approx (3.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Delete Point"));

    // The point menu's shapes, and the curve menu's shapes to start from.
    curve.setPointType (1, (int) curves::PointType::stairs);
    CHECK (song.pointValue (Multiband::low, 1, curves::pointType) == doctest::Approx ((float) curves::PointType::stairs));
    REQUIRE (curve.applyShape ("noCompression"));
    CHECK (song.pointCount (Multiband::low) == doctest::Approx (2.0f));
    CHECK (song.pointValue (Multiband::low, 1, curves::pointY) == doctest::Approx (1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Curve"));
    CHECK_FALSE (curve.applyShape ("noSuchShape"));
}

TEST_CASE ("The multiband's curve has room for its toolbar's buttons wherever it shows: Freeze and Snap, besides its menu")
{
    Song song;
    MultibandEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    auto* tools = phazite::test::findAll<phazite::ui::DynamicsCurveTools> (editor).getFirst();
    REQUIRE (tools != nullptr);

    // Main, from a third of the dock to where it shows beside More, in the default dock's height and a 1920 by 1080 window's,
    // its curve at its narrowest and wider.
    editor.selectBand (Multiband::low);

    for (int width = dockWidth / 3; width <= wideWidth; width += 8)
    {
        for (const auto height : { dockHeight, wideHeight })
        {
            CAPTURE (width);
            CAPTURE (height);
            editor.setSize (width, height);
            editor.showView (findView (editor, false));
            phazite::test::forEveryPage (editor.getLayout(),
                                         [&]
                                         {
                                             if (editor.getCurve().isShowing())
                                             {
                                                 CHECK_FALSE (tools->isCompact());
                                                 CHECK (tools->getFreezeButton().isShowing());
                                                 CHECK (editor.getCurve().getWidth() == editor.getCurve().getHeight());
                                             }
                                         });
        }
    }

    // In the dock, Freeze by its button: the curve takes no edits until Freeze is off again.
    editor.setSize (dockWidth, dockHeight);
    editor.showView (findView (editor, false));
    auto clicked = false;

    phazite::test::forEveryPage (editor.getLayout(),
                                 [&]
                                 {
                                     if (clicked || ! tools->getFreezeButton().isShowing())
                                         return;

                                     clicked = true;
                                     click (tools->getFreezeButton());
                                     CHECK (editor.getCurve().isFrozen());
                                     click (tools->getFreezeButton());
                                     CHECK_FALSE (editor.getCurve().isFrozen());
                                 });

    CHECK (clicked);
}

TEST_CASE ("The multiband's curve draws its line, and lights the area under it up to the level the band's compressor hears")
{
    Song song;
    const auto device = song.getDevice();
    MultibandEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    editor.selectBand (Multiband::low);
    auto& curve = editor.getCurve();
    const auto pixelAt = [&] (juce::Image& image, float across, float up)
    {
        const auto at = window.getLocalPoint (&curve, curve.getPosition (across, up)).roundToInt();
        return image.getPixelAt (at.x, at.y);
    };
    const auto band = juce::Colour (phazite::ui::partColours[Multiband::low]);
    const auto quiet = curves::axisForDecibels (-21.0f), loud = curves::axisForDecibels (4.5f); // between grid lines (every 6 dB)

    // The line, up the diagonal to 0 dB: in the band's colour over the grid's grey line (no line at all was drawn, and the
    // area under it a wedge from the first point to the last: 2026-11-01).
    {
        auto image = window.paintEverything();
        const auto onLine = pixelAt (image, 0.3f, 0.3f);
        CHECK (std::abs (onLine.getRed() - band.getRed()) < 40);
        CHECK (std::abs (onLine.getGreen() - band.getGreen()) < 40);

        // In silence, nothing lit.
        CHECK (pixelAt (image, quiet, 0.02f).getRed() < pixelAt (image, loud, 0.02f).getRed() + 10);
    }

    // A tone in the low band, at -6 dB: lit up to it, not past it.
    auto* multiband = device.getProcessor<Multiband>();
    REQUIRE (multiband != nullptr);
    multiband->prepare (48000.0, 480);
    std::vector<float> values;

    for (const auto& parameter : Multiband::info.parameters)
        values.push_back (song.valueOf (parameter.id));

    juce::AudioBuffer<float> buffer (2, 480);

    for (int block = 0, sample = 0; block < 20; ++block)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i, ++sample)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, 0.5f * std::sin (juce::MathConstants<float>::twoPi * 60.0f * (float) sample / 48000.0f));

        phazite::devices::ProcessContext context;
        context.channels = buffer.getArrayOfWritePointers();
        context.numChannels = 2;
        context.numSamples = buffer.getNumSamples();
        context.parameters = values;
        multiband->process (context);
    }

    editor.refresh();
    auto image = window.paintEverything();
    CHECK (pixelAt (image, quiet, 0.02f).getRed() > pixelAt (image, loud, 0.02f).getRed() + 40);
}

TEST_CASE ("The multiband's Monitor, hidden while a loud sound plays and shown again in silence, shows silence")
{
    Song song;
    const auto device = song.getDevice();
    auto* multiband = device.getProcessor<Multiband>();
    REQUIRE (multiband != nullptr);
    multiband->prepare (48000.0, 480);
    MultibandEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    std::vector<float> values;

    for (const auto& parameter : Multiband::info.parameters)
        values.push_back (song.valueOf (parameter.id));

    // A loud 60 Hz tone, a block at a time, as the audio thread plays it.
    const auto playLoud = [&] (int blocks)
    {
        juce::AudioBuffer<float> buffer (2, 480);

        for (int block = 0, sample = 0; block < blocks; ++block)
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i, ++sample)
                for (int channel = 0; channel < 2; ++channel)
                    buffer.setSample (channel, i, 0.7f * std::sin (juce::MathConstants<float>::twoPi * 60.0f * (float) sample / 48000.0f));

            phazite::devices::ProcessContext context;
            context.channels = buffer.getArrayOfWritePointers();
            context.numChannels = 2;
            context.numSamples = buffer.getNumSamples();
            context.parameters = values;
            multiband->process (context);
        }
    };

    ticker.tickNow();
    editor.selectBand (Multiband::master);

    // Showing, a short loud hit between two ticks shows in the next column.
    playLoud (2);
    ticker.tickNow();
    CHECK (editor.getMonitorLoudest() > -12.0f);

    // Hidden, played to, shown again with nothing more: Monitor afresh, the silence now.
    editor.setVisible (false);
    ticker.tickNow();
    playLoud (20);
    editor.setVisible (true);
    ticker.tickNow();
    CHECK (editor.getMonitorLoudest() < -100.0f);
}

TEST_CASE ("The multiband's Sidechain part picks the key's track, which Monitor names while the band shown hears it")
{
    Song song;
    const auto kick = phazite::ensureTracks (*song.song, 2)[1];
    phazite::setTrackName (*song.song, kick, "Kick");
    auto shown = phazite::ui::createDeviceEditor (song.context, song.multiband);
    auto* editor = dynamic_cast<MultibandEditor*> (shown.get());
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());

    // Its picker, at the Sidechain part's top; the kick chosen there (as its menu chooses it), the bands whose Key is on hear it.
    auto* picker = editor->getSidechainButton();
    REQUIRE (picker != nullptr);
    CHECK (picker->isShowing());
    CHECK (picker->getY() <= editor->getListenButton().getY());
    phazite::setSidechainSource (song.context, song.multiband, kick);
    editor->refresh();
    CHECK (phazite::getSidechainSource (song.context, song.multiband) == kick);

    // The part says which bands hear the key, under Listen.
    const auto listeners = [editor]
    {
        for (auto* child : editor->getSidechainPart().getChildren())
            if (auto* label = dynamic_cast<juce::Label*> (child))
                return label->getText();

        return juce::String();
    };

    // As it was made, it starts ducking its lows under the kick: Monitor names the kick while the low band shows, which hears
    // it through its Key, and not for another band, nor once the low band's Key is off.
    editor->selectBand (Multiband::low);
    editor->refresh();
    CHECK (song.valueOf ("lowKey") == doctest::Approx (1.0f));
    CHECK (editor->getMonitorKeyName() == juce::String ("Kick"));
    CHECK (listeners() == juce::String ("Heard by the low band, in place of its own sound"));
    song.getDevice().getParameter ("highKey").setValue (1.0f);
    song.getDevice().getParameter ("masterKey").setValue (1.0f);
    editor->refresh();
    CHECK (listeners() == juce::String ("Heard by the low, high and master bands, in place of their own sound"));
    song.getDevice().getParameter ("highKey").setValue (0.0f);
    song.getDevice().getParameter ("masterKey").setValue (0.0f);
    editor->selectBand (Multiband::mid);
    editor->refresh();
    CHECK (editor->getMonitorKeyName().isEmpty());
    song.getDevice().getParameter ("lowKey").setValue (0.0f);
    editor->selectBand (Multiband::low);
    editor->refresh();
    CHECK (editor->getMonitorKeyName().isEmpty());
    CHECK (listeners().startsWith ("No band hears it yet"));

    // Without the project, its editor has no picker.
    MultibandEditor alone (song.getDevice());
    CHECK (alone.getSidechainButton() == nullptr);
    shown = nullptr;
}

TEST_CASE ("The master's Hears Mid sits on Listen's row, faint and still while the master can't hear the mid band, and the part "
           "says while it does")
{
    Song song;
    auto shown = phazite::ui::createDeviceEditor (song.context, song.multiband);
    auto* editor = dynamic_cast<MultibandEditor*> (shown.get());
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());
    auto* hearsMid = editor->findControlForTests ("midDrivesMaster");
    REQUIRE (hearsMid != nullptr);
    auto& listen = editor->getListenButton();
    REQUIRE (listen.isShowing());
    REQUIRE (hearsMid->isShowing());

    // Its switch level with Listen, whether beside the cuts or under them.
    const auto onListensRow = [&]
    {
        const auto switchArea = editor->getLocalArea (hearsMid, hearsMid->getLocalBounds());
        const auto listenArea = editor->getLocalArea (&listen, listen.getLocalBounds());
        CHECK (switchArea.getY() == listenArea.getY());
        CHECK (switchArea.getHeight() == listenArea.getHeight());
        CHECK (switchArea.getX() >= listenArea.getRight());
    };

    onListensRow();
    auto& part = editor->getSidechainPart();
    const auto partWidth = part.getWidth();
    part.setSize (partWidth / 2, part.getHeight());
    onListensRow();
    part.setSize (partWidth, part.getHeight());

    const auto listeners = [editor]
    {
        for (auto* child : editor->getSidechainPart().getChildren())
            if (auto* label = dynamic_cast<juce::Label*> (child))
                return label->getText();

        return juce::String();
    };

    // On while the master is On and doesn't hear the key; faint and still (not disabled, so that its menu opens) while the
    // master's mode isn't On or its Sidechain is on, and the part says the master hears the mid band only while it does.
    const auto check = [&] (bool acts)
    {
        CAPTURE (song.valueOf ("masterMode"));
        CAPTURE (song.valueOf ("masterKey"));
        editor->refresh();
        CHECK ((hearsMid->getAlpha() < 1.0f) != acts);
        CHECK (hearsMid->getWantsKeyboardFocus() == acts);
        CHECK (hearsMid->isEnabled());
        CHECK (listeners().contains ("The master hears the mid band") == (acts && song.valueOf ("midDrivesMaster") > 0.5f));
    };

    song.getDevice().getParameter ("midDrivesMaster").setValue (1.0f);
    check (true);
    CHECK (listeners() == juce::String ("No band hears it yet: turn on a band's Sidechain\nThe master hears the mid band"));

    for (const auto mode : { Multiband::Mode::compressionOff, Multiband::Mode::off })
    {
        song.getDevice().getParameter ("masterMode").setValue ((float) mode);
        check (false);
    }

    song.getDevice().getParameter ("masterMode").setValue ((float) Multiband::Mode::on);
    song.getDevice().getParameter ("masterKey").setValue (1.0f);
    check (false);
    song.getDevice().getParameter ("masterKey").setValue (0.0f);
    check (true);
    song.getDevice().getParameter ("midDrivesMaster").setValue (0.0f);
    check (true);
    shown = nullptr;
}

TEST_CASE ("The multiband's curve by numbers too: the readout, Type Values and the arrow keys, each one undo step")
{
    // The curve is the compressor's component (src/ui/devices/DynamicsCurve.h), so the bands' curves are as exact.
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, wideWidth, wideHeight);
    editor.selectBand (Multiband::mid);
    auto& curve = editor.getCurve();
    REQUIRE (curve.isShowing());

    // Its first band limits at 0 dB: the corner, and its line on, a limit.
    CHECK (curve.describePoint (1) == juce::String ("In 0.0 dB, Out 0.0 dB"));
    CHECK (curve.describeRatio (1) == juce::String ("Limit"));

    REQUIRE (curve.setPointLevels (1, "-6, -9"));
    const auto decibelsOf = [&song] (curves::PointField field)
    { return juce::Decibels::gainToDecibels (curves::fromAxis (song.pointValue (Multiband::mid, 1, field))); };
    CHECK (decibelsOf (curves::pointX) == doctest::Approx (-6.0f).epsilon (1.0e-4));
    CHECK (decibelsOf (curves::pointY) == doctest::Approx (-9.0f).epsilon (1.0e-4));
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));
    editor.refresh();

    // Two presses of Shift and Up on it, then Left to the first point: one step, up 2 dB.
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    REQUIRE (curve.getChosenPoint() == 1);
    curve.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0));
    curve.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0));
    curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey));
    CHECK (decibelsOf (curves::pointY) == doctest::Approx (-7.0f).epsilon (1.0e-3));
    phazite::undo (*song.song);
    editor.refresh();
    CHECK (decibelsOf (curves::pointY) == doctest::Approx (-9.0f).epsilon (1.0e-3));
    CHECK (song.describeUndo() == juce::String ("Undo Move Point")); // the typed move, still there
}

TEST_CASE ("A run of arrow presses on a band's curve ends as another band shows: it moves the band it began on alone")
{
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    editor.selectBand (Multiband::low);
    auto& curve = editor.getCurve();
    const auto lowBefore = song.pointValue (Multiband::low, 1, curves::pointY);
    const auto midBefore = song.pointValue (Multiband::mid, 1, curves::pointY);

    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    REQUIRE (curve.getChosenPoint() == 1);
    curve.keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0));
    REQUIRE (phazite::Gesture::isInProgress (*song.song));

    // Another band shown within the run's half second: the run ends, the low band's point moved, the mid band's untouched.
    editor.selectBand (Multiband::mid);
    CHECK_FALSE (phazite::Gesture::isInProgress (*song.song));
    curve.keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0));
    CHECK (song.pointValue (Multiband::low, 1, curves::pointY) < lowBefore);
    CHECK (song.pointValue (Multiband::mid, 1, curves::pointY) < midBefore);
    curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)); // ends the mid band's run
    phazite::undo (*song.song);
    editor.refresh();
    CHECK (song.pointValue (Multiband::mid, 1, curves::pointY) == doctest::Approx (midBefore));
    CHECK (song.pointValue (Multiband::low, 1, curves::pointY) < lowBefore); // the low band's own step, still there
}

TEST_CASE ("The multiband's band tabs are tabs: the open band's line at its foot in its band's colour, no pill, none under the others")
{
    phazite::ui::LookAndFeel lookAndFeel; // Phazite's look, which draws a button by its role
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    editor.showView (findView (editor, true)); // More alone, which picks its band by its tabs
    const auto p = phazite::ui::getPalette (editor);
    const auto paint = [&p] (juce::Component& component)
    {
        juce::Image image (juce::Image::ARGB, component.getWidth(), component.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (p.surface);
        component.paintEntireComponent (g, false);
        return image;
    };

    phazite::test::Mouse (editor.getBandButton (Multiband::mid)).click (editor.getBandButton (Multiband::mid).getLocalBounds().getCentre());
    REQUIRE (editor.getSelectedBand() == Multiband::mid);
    auto& mid = editor.getBandButton (Multiband::mid);
    auto& master = editor.getBandButton (Multiband::master);
    REQUIRE (phazite::ui::getButtonRole (mid) == phazite::ui::ButtonRole::tab);
    REQUIRE (phazite::ui::getButtonRole (editor.getBandRowButton (Multiband::mid)) == phazite::ui::ButtonRole::tab);

    const auto selected = paint (mid), other = paint (master);
    const auto line = selected.getPixelAt (mid.getWidth() / 2, mid.getHeight() - 1);
    const auto colour = mid.findColour (juce::TextButton::buttonOnColourId);
    CHECK (std::abs (line.getRed() - colour.getRed()) + std::abs (line.getGreen() - colour.getGreen())
               + std::abs (line.getBlue() - colour.getBlue())
           <= 6);
    CHECK (selected.getPixelAt (2, mid.getHeight() / 2) == p.surface);
    CHECK (other.getPixelAt (master.getWidth() / 2, master.getHeight() - 1) == p.surface);
}

TEST_CASE ("The multiband's picture draws how far each band's compressor turns it down, hanging from its level, and nothing in silence")
{
    Song song;
    const auto device = song.getDevice();
    auto* multiband = device.getProcessor<Multiband>();
    REQUIRE (multiband != nullptr);
    multiband->prepare (48000.0, 480);
    MultibandEditor editor (device);
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    editor.showView (findView (editor, true));
    auto& graph = editor.getBandsGraph();
    REQUIRE (graph.isShowing());
    const auto pixelBelowLevel = [&] (juce::Image& image, double frequency)
    {
        const auto at =
            window.getLocalPoint (&graph, juce::Point<float> (editor.getBandsX (frequency), editor.getBandsY (0.0f) + 6.0f)).roundToInt();
        return image.getPixelAt (at.x, at.y);
    };

    // In silence: nothing turned down.
    editor.refresh();
    CHECK (editor.getShownReduction (Multiband::low) == doctest::Approx (0.0f));
    auto quiet = window.paintEverything();

    // A loud 60 Hz tone, the low band's Input up 18 dB into its limit at 0 dB: the low band turned down, the others not.
    song.getDevice().getParameter ("lowPre").setValue (18.0f);
    std::vector<float> values;

    for (const auto& parameter : Multiband::info.parameters)
        values.push_back (song.valueOf (parameter.id));

    juce::AudioBuffer<float> buffer (2, 480);

    for (int block = 0, sample = 0; block < 20; ++block)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i, ++sample)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, 0.5f * std::sin (juce::MathConstants<float>::twoPi * 60.0f * (float) sample / 48000.0f));

        phazite::devices::ProcessContext context;
        context.channels = buffer.getArrayOfWritePointers();
        context.numChannels = 2;
        context.numSamples = buffer.getNumSamples();
        context.parameters = values;
        multiband->process (context);
    }

    editor.refresh();
    CHECK (editor.getShownReduction (Multiband::low) > 3.0f);
    CHECK (editor.getShownReduction (Multiband::high) == doctest::Approx (0.0f));

    // Drawn under the low band's level, in its region alone.
    auto loud = window.paintEverything();
    CHECK (pixelBelowLevel (loud, 60.0) != pixelBelowLevel (quiet, 60.0));
    CHECK (pixelBelowLevel (loud, 10000.0) == pixelBelowLevel (quiet, 10000.0));
}

TEST_CASE ("A multiband band's key, as a chain's: a click mutes the band, a right-click solos it alone, Ctrl+right-click with the "
           "others, each one undo step")
{
    Song song;
    MultibandEditor editor (song.getDevice());
    // Main's keys beside More's picture.
    phazite::test::TestWindow window (editor, wideWidth, wideHeight);
    REQUIRE (editor.areViewsSideBySide());
    const auto tick = [] { juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); };

    auto& low = editor.getBandKey (Multiband::low);
    auto& high = editor.getBandKey (Multiband::high);
    REQUIRE (low.isShowing());
    CHECK (low.getTitle().contains ("Low"));
    const auto right = juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier);
    phazite::test::Mouse lowMouse (low), highMouse (high);
    const auto middle = low.getLocalBounds().getCentre();

    // The bands' picture: a band that doesn't sound (muted, or silenced by another's solo) drawn faint, its colour weaker
    // under its level.
    auto& graph = editor.getBandsGraph();
    const auto strengthUnder = [&] (double frequency)
    {
        editor.refresh();
        auto image = window.paintEverything();
        const auto at =
            window.getLocalPoint (&graph, juce::Point<float> (editor.getBandsX (frequency), editor.getBandsY (0.0f) + 6.0f)).roundToInt();
        return image.getPixelAt (at.x, at.y).getSaturation();
    };
    const auto lowSounding = strengthUnder (60.0), midSounding = strengthUnder (1000.0), highSounding = strengthUnder (10000.0);

    // A click mutes, again plays.
    lowMouse.click (middle);
    CHECK (song.valueOf ("lowMute") == doctest::Approx (1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Mute"));
    CHECK (strengthUnder (60.0) < lowSounding);
    CHECK (strengthUnder (1000.0) == doctest::Approx (midSounding));
    lowMouse.click (middle);
    CHECK (song.valueOf ("lowMute") == doctest::Approx (0.0f));
    CHECK (strengthUnder (60.0) == doctest::Approx (lowSounding));

    // A right-click solos alone; Ctrl+right-click adds; a right-click on the one soloed alone ends the solos.
    highMouse.click (middle, right);
    CHECK (song.valueOf ("highSolo") == doctest::Approx (1.0f));
    CHECK (strengthUnder (60.0) < lowSounding);
    CHECK (strengthUnder (1000.0) < midSounding);
    CHECK (strengthUnder (10000.0) == doctest::Approx (highSounding));
    lowMouse.click (middle, right.withFlags (juce::ModifierKeys::commandModifier));
    CHECK (song.valueOf ("lowSolo") == doctest::Approx (1.0f));
    CHECK (song.valueOf ("highSolo") == doctest::Approx (1.0f));
    CHECK (song.valueOf ("midSolo") == doctest::Approx (0.0f));
    tick();
    CHECK (editor.getBandKey (Multiband::mid).getTooltip().isNotEmpty());
    lowMouse.click (middle, right);
    CHECK (song.valueOf ("lowSolo") == doctest::Approx (1.0f));
    CHECK (song.valueOf ("highSolo") == doctest::Approx (0.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Low Solo"));
    lowMouse.click (middle, right);
    CHECK (song.valueOf ("lowSolo") == doctest::Approx (0.0f));

    // Each was one step: the Undos walk back to the low band soloed with the high one.
    phazite::undo (*song.song);
    phazite::undo (*song.song);
    CHECK (song.valueOf ("lowSolo") == doctest::Approx (1.0f));
    CHECK (song.valueOf ("highSolo") == doctest::Approx (1.0f));
}

// The submenus of a menu, each by its name and its first item's text (a parameter's menu's header, its name).
std::vector<std::pair<juce::String, juce::String>> getSubmenus (const juce::PopupMenu& menu)
{
    std::vector<std::pair<juce::String, juce::String>> found;

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
        if (const auto* submenu = item.getItem().subMenu.get(); submenu != nullptr)
        {
            juce::PopupMenu::MenuItemIterator first (*submenu);
            found.emplace_back (item.getItem().text, first.next() ? first.getItem().text : juce::String());
        }

    return found;
}

TEST_CASE ("A right-click on a multiband band's name, in its head and in its tab at a third of the dock, shows its key's Mute "
           "and Solo menus; the master's has none")
{
    // The right-click shows the menu, which JUCE places on its display: without one (Linux CI's machine), it read a display
    // that wasn't there and crashed. JUCE workaround T3 (docs/juce-workarounds.md).
    const phazite::test::ScopedDisplay display;
    Song song;
    MultibandEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    using Submenus = std::vector<std::pair<juce::String, juce::String>>;
    const auto lowMenus = Submenus { { "Mute", "Low Mute" }, { "Solo", "Low Solo" } };
    CHECK (getSubmenus (phazite::ui::ParameterMenuClicks::getMenuOf (editor.getBandRowButton (Multiband::low))) == lowMenus);
    CHECK (getSubmenus (phazite::ui::ParameterMenuClicks::getMenuOf (editor.getBandRowButton (Multiband::master))).empty());

    // Each submenu is the parameter's own menu: Automate among its items.
    const auto menu = phazite::ui::ParameterMenuClicks::getMenuOf (editor.getBandRowButton (Multiband::high));
    auto automates = 0;

    for (juce::PopupMenu::MenuItemIterator item (menu, true); item.next();)
        automates += item.getItem().text == "Automate" ? 1 : 0;

    CHECK (automates == 2);

    // A right-click on the name shows the menu and leaves More as it was.
    const auto before = editor.getSelectedBand();
    auto& other = editor.getBandRowButton (before == Multiband::mid ? Multiband::high : Multiband::mid);
    phazite::test::Mouse (other).click (other.getLocalBounds().getCentre(), juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier));
    CHECK (editor.getSelectedBand() == before);
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages(); // its window gone now, not as the program ends, when JUCE's singletons go

    // At a third, the table's page comes after the curve's and Monitor's.
    editor.setSize (dockWidth / 3, thirdHeight);
    auto& layout = editor.getLayout();

    for (int page = 0; page < layout.getNumPages() && ! editor.getTableTab (Multiband::mid).isShowing(); ++page)
        layout.showPage (page);

    REQUIRE (editor.getTableTab (Multiband::mid).isShowing());
    CHECK (getSubmenus (phazite::ui::ParameterMenuClicks::getMenuOf (editor.getTableTab (Multiband::mid)))
           == Submenus { { "Mute", "Mid Mute" }, { "Solo", "Mid Solo" } });
}

TEST_CASE ("A multiband band's key counts solos as they are heard: the mid band on Bypass soloed silences the others; a low band "
           "on Bypass, which the mid band plays, has its key faint and still and its solo silencing none")
{
    Song song;
    MultibandEditor editor (song.getDevice());
    // Main's keys beside More's picture.
    phazite::test::TestWindow window (editor, wideWidth, wideHeight);
    REQUIRE (editor.areViewsSideBySide());
    auto device = song.getDevice();
    const auto tick = [] { juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); };
    const auto silenced = [&] (int band)
    { return editor.getBandKey (band).getTooltip().startsWith ("Silent while other bands are soloed"); };
    auto& graph = editor.getBandsGraph();
    const auto strengthUnder = [&] (double frequency)
    {
        editor.refresh();
        auto image = window.paintEverything();
        const auto at =
            window.getLocalPoint (&graph, juce::Point<float> (editor.getBandsX (frequency), editor.getBandsY (0.0f) + 6.0f)).roundToInt();
        return image.getPixelAt (at.x, at.y).getSaturation();
    };
    const auto lowSounding = strengthUnder (60.0), highSounding = strengthUnder (10000.0);

    // The mid band on Bypass, soloed: the low and high bands' keys show them silent by its solo, and the picture draws them
    // faint.
    device.getParameter ("midMode").setValue ((float) Multiband::Mode::off);
    device.getParameter ("midSolo").setValue (1.0f);
    tick();
    CHECK (silenced (Multiband::low));
    CHECK (silenced (Multiband::high));
    CHECK (editor.getBandKey (Multiband::mid).getAlpha() == doctest::Approx (1.0f));
    CHECK (strengthUnder (60.0) < lowSounding);
    CHECK (strengthUnder (10000.0) < highSounding);

    // The low band on Bypass: its key faint and still, saying why; a click and a right-click on it change nothing.
    device.getParameter ("midSolo").setValue (0.0f);
    device.getParameter ("midMode").setValue ((float) Multiband::Mode::on);
    device.getParameter ("lowMode").setValue ((float) Multiband::Mode::off);
    tick();
    auto& low = editor.getBandKey (Multiband::low);
    CHECK (low.getAlpha() < 1.0f);
    CHECK (! low.getWantsKeyboardFocus());
    CHECK (low.getTooltip().contains ("mid band"));
    const auto undoBefore = song.describeUndo();
    phazite::test::Mouse lowMouse (low);
    const auto middle = low.getLocalBounds().getCentre();
    lowMouse.click (middle);
    lowMouse.click (middle, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier));
    CHECK (song.valueOf ("lowMute") == doctest::Approx (0.0f));
    CHECK (song.valueOf ("lowSolo") == doctest::Approx (0.0f));
    CHECK (song.describeUndo() == undoBefore);

    // Its solo, kept from before or automated, silences no band, in the keys and the picture.
    device.getParameter ("lowSolo").setValue (1.0f);
    tick();
    CHECK (! silenced (Multiband::mid));
    CHECK (! silenced (Multiband::high));
    CHECK (strengthUnder (10000.0) == doctest::Approx (highSounding));

    // Its Mode back On: its key plays again, and its solo, kept, silences the others.
    device.getParameter ("lowMode").setValue ((float) Multiband::Mode::on);
    tick();
    CHECK (low.getAlpha() == doctest::Approx (1.0f));
    CHECK (low.getWantsKeyboardFocus());
    CHECK (silenced (Multiband::mid));
    CHECK (silenced (Multiband::high));
}
