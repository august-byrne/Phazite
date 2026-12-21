// SPDX-License-Identifier: AGPL-3.0-or-later
// Choices shown as pictures of their sound: the list with pictures (src/ui/components/PictureList.h), the option chosen's
// picture before its name and each option's in the list as it opens, painted where a picture could go missing; a choice
// shown by pictures in a device's editor (PictureChoice, src/ui/devices/ParameterControls.h), its buttons where they fit
// and its list where they don't, in every editor that shows one, at a third of the dock, in the dock and at a 1920 by 1080
// window's; and the pictures' shapes drawn from what the devices play (src/ui/devices/WavePicture.h, DeviceGraph.h).
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/PlaylistValues.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Devices.h"
#include "model/modulation/ModulationModel.h"
#include "model/project/internal/Project.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PictureList.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceGraph.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/GraphChoice.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/WavePicture.h"
#include "ui/input/CommandBridge.h"
#include "ui/mixer/Inspector.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace
{
using phazite::ui::OptionPicture;
using phazite::ui::PictureList;
using phazite::ui::WaveSet;

// The LFO's shapes, as the Synth's LFOs name them, by their places in WaveSet::lfo.
const juce::StringArray lfoShapes { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "Random" };

// The look, the app's, while it lives.
struct AppLook
{
    AppLook() { juce::LookAndFeel::setDefaultLookAndFeel (&look); }
    ~AppLook() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

    phazite::ui::LookAndFeel look;
};

// A list with pictures in a window, as wide as it needs, in a holder that counts the wheel's turns passed up to it.
struct ListScreen : juce::Component
{
    explicit ListScreen (OptionPicture pictures)
        : list (std::move (pictures))
    {
        list.addItemList (lfoShapes, 1);
        list.setTitle ("Shape");
        list.setSelectedId (1, juce::dontSendNotification);
        addAndMakeVisible (list);
        window = std::make_unique<phazite::test::TestWindow> (
            *this, PictureList::getWidthFor ({ lfoShapes.begin(), lfoShapes.end() }, true), phazite::ui::controlHeight);
    }

    ~ListScreen() override { window = nullptr; }

    void resized() override { list.setBounds (getLocalBounds()); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override { ++wheelsPassedUp; }

    PictureList list;
    int wheelsPassedUp = 0;
    std::unique_ptr<phazite::test::TestWindow> window;
};

// The pixels within an area that differ between two images of one size, by more than a tenth of their brightness.
int countDifferences (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
{
    REQUIRE (a.getBounds() == b.getBounds());
    auto differ = 0;

    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            differ += std::abs (a.getPixelAt (x, y).getPerceivedBrightness() - b.getPixelAt (x, y).getPerceivedBrightness()) > 0.1f ? 1 : 0;

    return differ;
}

// Where a closed list draws its picture: left of its label, whose words follow it.
juce::Rectangle<int> getPictureArea (PictureList& list)
{
    auto labels = phazite::test::findAll<juce::Label> (list);
    REQUIRE (labels.size() == 1);
    return list.getLocalBounds().withRight (labels[0]->getX());
}

// One item of a list's menu painted alone, as its menu paints it, with the list as its menu's target.
juce::Image paintMenuItem (juce::ComboBox& list, int option, int& idealWidth)
{
    auto& look = list.getLookAndFeel();
    const juce::PopupMenu::Item* found = nullptr;

    for (juce::PopupMenu::MenuItemIterator items (*list.getRootMenu()); items.next();)
        if (items.getItem().itemID == option + 1)
            found = &items.getItem();

    REQUIRE (found != nullptr);
    const auto options = juce::PopupMenu::Options().withTargetComponent (&list);
    auto idealHeight = 0;
    look.getIdealPopupMenuItemSizeWithOptions (found->text, false, -1, idealWidth, idealHeight, options);
    juce::Image image (juce::Image::ARGB, idealWidth, std::max (1, idealHeight), true, juce::SoftwareImageType());
    juce::Graphics g (image);
    look.drawPopupMenuBackgroundWithOptions (g, idealWidth, idealHeight, options);
    look.drawPopupMenuItemWithOptions (g, image.getBounds(), false, *found, options);
    return image;
}

// A song with one of Phazite's own devices on its first track.
struct SongWithDevice
{
    explicit SongWithDevice (const char* typeID)
        : device (phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], typeID))
    {
    }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, device); }

    phazite::Song::Ptr song = phazite::createSong(); // before the device, which is added to it
    phazite::DeviceID device;
};

// Calls look with each of an editor's modes shown in turn (by its tab, as a click shows it), each of its views in each, and
// in each its pages and its parts under tabs.
void forEveryViewOf (phazite::ui::DeviceEditorBase& editor, const std::function<void()>& look)
{
    auto* modes = editor.getModeTabs();

    for (int mode = 0; mode < (modes != nullptr ? modes->getNumTabs() : 1); ++mode)
    {
        if (modes != nullptr)
        {
            auto& tab = modes->getTab (mode);
            REQUIRE (tab.onClick != nullptr);
            tab.onClick();
            phazite::test::dispatchPendingMessages();
        }

        for (int view = 0; view < editor.getNumViews(); ++view)
        {
            editor.showView (view);
            phazite::test::forEveryPage (editor.getLayout(), look);
        }
    }
}
} // namespace

TEST_CASE ("A list with pictures shows the option chosen, by its picture and its name, takes the keys as any list does, and is "
           "read by its option's name")
{
    AppLook look;
    ListScreen screen (phazite::ui::getWavePictures (WaveSet::lfo));
    auto& list = screen.list;
    CHECK (list.getText() == "Sine");

    // Read by its title and, as its value, the option chosen's name.
    const auto handler = static_cast<juce::Component&> (list).createAccessibilityHandler(); // public as a component's
    REQUIRE (handler != nullptr);
    CHECK (handler->getTitle() == "Shape");
    REQUIRE (handler->getValueInterface() != nullptr);
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "Sine");

    // Down picks the next option, Up the one before, each told as any list's choice is.
    auto changes = 0;
    list.onChange = [&changes] { ++changes; };
    CHECK (list.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (list.getSelectedId() == 2);
    CHECK (list.getText() == "Triangle");
    CHECK (handler->getValueInterface()->getCurrentValueAsString() == "Triangle");
    CHECK (phazite::test::dispatchMessagesUntil ([&changes] { return changes == 1; }));
    CHECK (list.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK (list.getSelectedId() == 1);

    // The wheel leaves it as it leaves every list of Phazite's (juce::ComboBox's own: its wheel is off), passed up to
    // what holds it, so that a wheel turned over an editor changes no choice by the way.
    phazite::test::Mouse mouse (list);
    mouse.wheel (list.getLocalBounds().getCentre(), -0.25f);
    CHECK (list.getSelectedId() == 1);
    CHECK (screen.wheelsPassedUp > 0);

    // Its words begin after its picture's room, the room every list's chevron leaves on its right.
    const auto pictureArea = getPictureArea (list);
    CHECK (pictureArea.getWidth() >= phazite::ui::getListPictureRoom());
}

TEST_CASE ("A list with pictures paints each option's picture, closed with it chosen and in its menu, and one gone shows")
{
    AppLook look;

    // The lists: with every option's picture; with every one's but the fourth's, which draws nothing, a picture gone missing
    // as a test must see; and with none drawn, laid out as the others.
    const auto pictures = phazite::ui::getWavePictures (WaveSet::lfo);
    const OptionPicture oneMissing = [pictures] (int option, juce::Rectangle<float> box)
    { return option == 3 ? juce::Path() : pictures (option, box); };
    const OptionPicture noneDrawn = [] (int, juce::Rectangle<float>) { return juce::Path(); };

    ListScreen screen (pictures), missing (oneMissing), none (noneDrawn);
    const auto snapshot = [] (PictureList& list) { return list.createComponentSnapshot (list.getLocalBounds(), true, 1.0f); };
    std::vector<juce::Image> painted;

    for (int option = 0; option < lfoShapes.size(); ++option)
    {
        CAPTURE (option);

        for (auto* each : { &screen, &missing, &none })
            each->list.setSelectedItemIndex (option, juce::dontSendNotification);

        // Its picture where the picture goes, left of its name, a line across that room at least; gone where it is missing.
        const auto image = snapshot (screen.list);
        const auto area = getPictureArea (screen.list);
        CHECK (countDifferences (image, snapshot (none.list), image.getBounds()) > area.getWidth());
        CHECK (countDifferences (image, snapshot (none.list), area.expanded (phazite::ui::Space::xs, 0))
               == countDifferences (image, snapshot (none.list), image.getBounds()));
        CHECK ((countDifferences (snapshot (missing.list), snapshot (none.list), image.getBounds()) == 0) == (option == 3));
        painted.push_back (image.getClippedImage (area).createCopy());
    }

    // Each option's picture its own.
    for (size_t a = 0; a < painted.size(); ++a)
        for (size_t b = a + 1; b < painted.size(); ++b)
        {
            CAPTURE (a);
            CAPTURE (b);
            CHECK (countDifferences (painted[a], painted[b], painted[a].getBounds()) > 0);
        }

    // Disabled, its picture fades as its words do.
    screen.list.setSelectedItemIndex (0, juce::dontSendNotification);
    none.list.setSelectedItemIndex (0, juce::dontSendNotification);
    const auto enabled = snapshot (screen.list);
    screen.list.setEnabled (false);
    none.list.setEnabled (false);
    const auto disabled = snapshot (screen.list);
    const auto area = getPictureArea (screen.list);
    CHECK (countDifferences (disabled, snapshot (none.list), area) > 0);
    CHECK (countDifferences (disabled, enabled, area) > 0);
    screen.list.setEnabled (true);
    none.list.setEnabled (true);

    // Wide enough for the option chosen's name beside its picture, that name there and its tooltip what it picks; a pixel
    // narrower and down to the picture's own room, its picture alone, with no name cut short beside it, the option's name
    // then in its tooltip before what it picks, while a shorter name still shows beside its picture there. Its name placed
    // again as soon as another option is chosen, before any message, so that no frame shows a long name cut beside it.
    screen.list.setTooltip ("About");
    auto labels = phazite::test::findAll<juce::Label> (screen.list);
    REQUIRE (labels.size() == 1);
    constexpr int longest = 3, shortest = 0; // Saw Down, Sine
    const auto sawDownWidth = PictureList::getWidthFor ({ lfoShapes[longest] }, true);
    REQUIRE (sawDownWidth - 1 >= PictureList::getWidthFor ({ lfoShapes[shortest] }, true));
    const auto choose = [&] (int option)
    {
        for (auto* each : { &screen, &none })
            each->list.setSelectedItemIndex (option, juce::dontSendNotification);
    };
    const auto resize = [&] (int width)
    {
        for (auto* each : { &screen, &none })
            each->window->setSize (width, phazite::ui::controlHeight);
    };

    resize (sawDownWidth);
    choose (longest);
    CHECK (labels[0]->getWidth() > 0);
    CHECK_FALSE (phazite::ui::showsPictureAlone (screen.list));
    CHECK (screen.list.getTooltip() == "About");

    for (const auto width : { sawDownWidth - 1, 2 * phazite::ui::Space::xl + 3 * phazite::ui::Space::xs })
    {
        CAPTURE (width);
        resize (width);
        choose (longest);
        CHECK (labels[0]->getWidth() == 0);
        CHECK (phazite::ui::showsPictureAlone (screen.list));
        CHECK (countDifferences (snapshot (screen.list), snapshot (none.list), screen.list.getLocalBounds()) > 0);
        CHECK (screen.list.getTooltip() == lfoShapes[longest] + ". About");
    }

    resize (sawDownWidth - 1);
    choose (shortest);
    CHECK (labels[0]->getWidth() > 0);
    CHECK_FALSE (phazite::ui::showsPictureAlone (screen.list));
    CHECK (screen.list.getTooltip() == "About");
    choose (longest);
    CHECK (labels[0]->getWidth() == 0);

    // Narrower than its picture's room, its name, cut short, as a list of names shows it.
    for (auto* each : { &screen, &none })
        each->window->setSize (phazite::ui::Space::xl, phazite::ui::controlHeight);

    CHECK_FALSE (phazite::ui::showsPictureAlone (screen.list));
    screen.list.setTooltip ({});

    for (auto* each : { &screen, &none })
        each->window->setSize (PictureList::getWidthFor ({ lfoShapes.begin(), lfoShapes.end() }, true), phazite::ui::controlHeight);

    // In its menu, each item as wide as a plain list's and its picture's room, its picture drawn there; gone where missing.
    juce::ComboBox plain;
    plain.addItemList (lfoShapes, 1);

    for (int option = 0; option < lfoShapes.size(); ++option)
    {
        CAPTURE (option);
        auto plainWidth = 0, width = 0, missingWidth = 0, noneWidth = 0;
        paintMenuItem (plain, option, plainWidth);
        const auto item = paintMenuItem (screen.list, option, width);
        const auto missingItem = paintMenuItem (missing.list, option, missingWidth);
        const auto noneItem = paintMenuItem (none.list, option, noneWidth);
        CHECK (width == plainWidth + phazite::ui::getMenuPictureGap() + phazite::ui::getListPictureRoom());
        CHECK (countDifferences (item, noneItem, item.getBounds()) > phazite::ui::getListPictureRoom());
        CHECK ((countDifferences (missingItem, noneItem, item.getBounds()) == 0) == (option == 3));
    }
}

TEST_CASE ("A choice shown by pictures shows its buttons where they fit whole and its list where they don't, both the device's "
           "choice")
{
    AppLook look;
    SongWithDevice song (phazite::devices::Synth::typeID);
    const auto device = song.getDevice();
    phazite::ui::PictureChoice choice (device, phazite::devices::Synth::lfo1Shape, phazite::ui::getWavePictures (WaveSet::lfo));
    CHECK (choice.getTitle() == "LFO 1 Shape");
    CHECK (choice.getList().getTitle() == "LFO 1 Shape");
    CHECK (choice.getButtonsWidth() > choice.getListWidth());

    phazite::test::TestWindow window (choice, choice.getButtonsWidth(), phazite::ui::controlHeight);
    CHECK (choice.showsButtons());
    CHECK (choice.getButtons().isShowing());
    CHECK_FALSE (choice.getList().isShowing());

    // Each button named by its option, in its title and its tooltip, as the list's items are.
    auto buttons = phazite::test::findAll<juce::Button> (choice.getButtons());
    REQUIRE (buttons.size() == lfoShapes.size());

    for (int option = 0; option < lfoShapes.size(); ++option)
    {
        CAPTURE (option);
        CHECK (buttons[option]->getTooltip() == lfoShapes[option]);
        CHECK (buttons[option]->getTitle().contains (lfoShapes[option]));
        CHECK (choice.getList().getItemText (option) == lfoShapes[option]);
    }

    // A pixel narrower, its list, whose option is the device's.
    window.setSize (choice.getButtonsWidth() - 1, phazite::ui::controlHeight);
    CHECK_FALSE (choice.showsButtons());
    CHECK (choice.getList().isShowing());
    CHECK (choice.getList().getBounds() == choice.getLocalBounds());
    CHECK (choice.getList().getText() == "Sine");

    // The choice set elsewhere (a click on its button) shows in the list at the ticker's next tick.
    window.setSize (choice.getButtonsWidth(), phazite::ui::controlHeight);
    phazite::test::Mouse mouse (*buttons[2]);
    mouse.click (buttons[2]->getLocalBounds().getCentre());
    CHECK (buttons[2]->getToggleState());
    window.setSize (choice.getButtonsWidth() - 1, phazite::ui::controlHeight);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (choice.getList().getText() == "Saw Up");
}

TEST_CASE ("Every choice of a device's editor shown by pictures shows its buttons where the editor has room for them and its list "
           "with the pictures where it hasn't, whole, at a third of the dock, in the dock and at a 1920 by 1080 window's")
{
    AppLook look;

    // The choices shown by pictures in each editor, by their parameters' IDs.
    const std::map<std::string, std::set<std::string>> pictured {
        { phazite::devices::Synth::typeID, { "filterType", "lfo1Shape", "lfo2Shape" } },
        { phazite::devices::FmSynth::typeID, { "filterType", "lfoShape" } },
        { phazite::devices::Sampler::typeID, { "filterType", "lfoShape" } },
        { "phaziteEq", { "band3Type" } },                             // the band selected as the EQ opens
        { phazite::devices::DrumSampler::typeID, { "pad36Filter" } }, // the pad selected as it opens
    };

    auto listsSeen = 0, listsWithPictures = 0;
    std::set<std::string> withButtons;

    for (const auto* info : phazite::getOwnDevices())
    {
        const auto typeID = std::string (info->typeID);
        CAPTURE (typeID);
        SongWithDevice song (typeID.c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());

        if (base == nullptr)
        {
            editor = nullptr;
            continue;
        }

        const auto expected = pictured.contains (typeID) ? pictured.at (typeID) : std::set<std::string>();

        for (const auto& id : expected)
        {
            CAPTURE (id);
            CHECK (dynamic_cast<phazite::ui::PictureChoice*> (base->findControlForTests (id)) != nullptr);
        }

        // The dock's sizes in a 1280 by 800 window and a 1920 by 1080 one, and a third of the first.
        for (const auto& [width, height] : { std::pair { 184, 272 }, std::pair { 552, 272 }, std::pair { 1192, 398 } })
        {
            CAPTURE (width);
            phazite::test::TestWindow window (*editor, width, std::max (height, base->getMinimumHeightAtWidth (width)));

            forEveryViewOf (*base,
                            [&]
                            {
                                for (auto* choice : phazite::test::findAll<phazite::ui::PictureChoice> (*base))
                                {
                                    if (! choice->isShowing())
                                        continue;

                                    CAPTURE (choice->getTitle());
                                    CHECK_FALSE (expected.empty()); // only where this test expects it
                                    CHECK (choice->showsButtons() == (choice->getWidth() >= choice->getButtonsWidth()));
                                    listsSeen += choice->showsButtons() ? 0 : 1;

                                    if (choice->showsButtons())
                                        withButtons.insert (typeID + " at " + std::to_string (width) + ": "
                                                            + choice->getTitle().toStdString());

                                    // In the dock and at a 1920 by 1080 window's, its list at least as wide as a list of its
                                    // names (at a third of the dock, a grid's cells narrow, every list's with them), the
                                    // option chosen's name beside its picture where it has the room.
                                    std::vector<juce::String> names;

                                    for (int item = 0; item < choice->getList().getNumItems(); ++item)
                                        names.push_back (choice->getList().getItemText (item));

                                    if (width > 184)
                                        CHECK (choice->getWidth() >= PictureList::getWidthFor (names, false));

                                    listsWithPictures += choice->getWidth() >= choice->getListWidth() ? 1 : 0;
                                }

                                if (width > 184)
                                    CHECK (phazite::test::findCutControls (*base).joinIntoString (", ") == juce::String());
                            });
        }

        // A choice on the display that draws what it changes (the Filter's types, the Saturator's shapes, Motion's waves): at a
        // third of the dock, in every view it shows in, its buttons or its list with the pictures; the Filter's nine as that
        // list, which shows its option's name whole.
        {
            phazite::test::TestWindow window (*editor, 184, base->getMinimumHeightAtWidth (184));
            auto shownChoices = 0;

            forEveryViewOf (*base,
                            [&]
                            {
                                for (auto* choice : phazite::test::findAll<phazite::ui::GraphChoice> (*base))
                                {
                                    if (! choice->isShowing())
                                        continue;

                                    ++shownChoices;
                                    CAPTURE (choice->getTitle());
                                    auto& list = dynamic_cast<PictureList&> (choice->getList());

                                    if (choice->showsButtons())
                                        CHECK (choice->getButtons().isShowing());
                                    else
                                        CHECK ((list.isShowing() && list.getOptionPictures() != nullptr));

                                    if (typeID == phazite::devices::FilterEffect::typeID)
                                    {
                                        CHECK_FALSE (choice->showsButtons());
                                        CHECK (list.getWidth() >= PictureList::getWidthFor ({ list.getText() }, true));
                                    }
                                }
                            });

            if (typeID == phazite::devices::FilterEffect::typeID || typeID == phazite::devices::Motion::typeID
                || typeID == phazite::devices::Saturator::typeID)
                CHECK (shownChoices >= 1);
        }

        editor = nullptr; // before its song
    }

    CHECK (listsSeen > 0);
    CHECK (listsWithPictures > 0);

    // Its buttons where its part has the room to spare: the LFOs' Shapes in the Synth's and the Sampler's parts in the dock,
    // and the EQ's band Type at a 1920 by 1080 window's, where the band's row has it; and only there (a drum pad's three
    // types, beside its pad's filter knobs, nowhere).
    const std::set<std::string> buttonsWhere { "phaziteSynth at 552: LFO 1 Shape", "phaziteSynth at 552: LFO 2 Shape",
                                               "phaziteSampler at 552: LFO Shape", "phaziteEq at 1192: Band 3 Type" };
    CHECK (withButtons == buttonsWhere);
}

TEST_CASE ("A modulator's Wave is a list with each wave's picture, and a clip's fade shapes are drawn by the fade's curve")
{
    AppLook look;
    phazite::test::TestSong song;
    const auto lfo = phazite::addModulator (song.context, song.firstTrack, phazite::ModulatorType::lfo);
    phazite::ui::ModulatorEditor editor { song.context, lfo };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto* wave = dynamic_cast<PictureList*> (editor.findControl ("wave"));
    REQUIRE (wave != nullptr);
    CHECK (wave->getOptionPictures() != nullptr);
    CHECK (wave->getNumItems() == 11);

    // Each wave's picture its own, none empty, and the same every time (Random's steps are a fixed pattern).
    const juce::Rectangle<float> box { 0.0f, 0.0f, 24.0f, 12.0f };
    std::set<std::string> drawn;

    for (int option = 0; option < wave->getNumItems(); ++option)
    {
        CAPTURE (option);
        const auto path = phazite::ui::makeWavePicture (WaveSet::modulator, option, box);
        CHECK_FALSE (path.isEmpty());
        CHECK (box.expanded (1.0f).contains (path.getBounds()));
        CHECK (path.toString() == phazite::ui::makeWavePicture (WaveSet::modulator, option, box).toString());
        drawn.insert (path.toString().toStdString());
    }

    CHECK (drawn.size() == 11);

    // Every set's pictures within their box, and a filter's types each its own.
    for (const auto set : { WaveSet::oscillator, WaveSet::lfo, WaveSet::sweep })
        for (int option = 0; option < (set == WaveSet::sweep ? 2 : 4); ++option)
            CHECK (box.expanded (1.0f).contains (phazite::ui::makeWavePicture (set, option, box).getBounds()));

    std::set<std::string> filters;

    for (int type = 0; type < (int) std::size (phazite::devices::dsp::filterModeIDs); ++type)
        filters.insert (phazite::ui::graph::makeFilterTypePicture (type, box).toString().toStdString());

    CHECK (filters.size() == std::size (phazite::devices::dsp::filterModeIDs));

    // The fade's curves, which the inspector's Shape list draws: a convex fade above the line, a concave one below, an
    // S-curve below it early and above it late, each from silence to the whole level.
    for (const auto curve : { phazite::linearFade, phazite::convexFade, phazite::concaveFade, phazite::sCurveFade })
    {
        CHECK (phazite::getFadeGain (curve, 0.0f) == doctest::Approx (0.0f));
        CHECK (phazite::getFadeGain (curve, 1.0f) == doctest::Approx (1.0f));
    }

    CHECK (phazite::getFadeGain (phazite::linearFade, 0.25f) == doctest::Approx (0.25f));
    CHECK (phazite::getFadeGain (phazite::convexFade, 0.25f) > 0.25f);
    CHECK (phazite::getFadeGain (phazite::concaveFade, 0.25f) < 0.25f);
    CHECK (phazite::getFadeGain (phazite::sCurveFade, 0.25f) < 0.25f);
    CHECK (phazite::getFadeGain (phazite::sCurveFade, 0.75f) > 0.75f);
}

TEST_CASE ("The inspector's fade Shape draws each option by the curve its command gives the selected clips' fades")
{
    AppLook look;
    phazite::test::TemporaryFolder temp;
    phazite::test::TestSong song;
    const auto clip = song.addAudioClip (song.firstTrack, phazite::test::writeSound (temp.folder.getChildFile ("tone.wav"), 2.0), 0.0);
    phazite::ui::CommandBridge commands { song.commands };
    phazite::ui::Inspector inspector { commands, song.context };
    phazite::test::TestWindow window { inspector, 300, 900 };
    song.select (clip);
    phazite::test::dispatchPendingMessages();
    auto* shape = dynamic_cast<PictureList*> (phazite::test::findComponentWithTitle (inspector, "Fade shape"));
    REQUIRE (shape != nullptr);
    REQUIRE (shape->getOptionPictures() != nullptr);

    // Where a picture's line is at a place across its box: what it draws there, from its flattened segments.
    const auto heightAt = [] (const juce::Path& picture, float x)
    {
        for (juce::PathFlatteningIterator segment (picture); segment.next();)
            if (std::min (segment.x1, segment.x2) <= x && x <= std::max (segment.x1, segment.x2)
                && ! juce::exactlyEqual (segment.x1, segment.x2))
                return segment.y1 + (x - segment.x1) / (segment.x2 - segment.x1) * (segment.y2 - segment.y1);

        return std::numeric_limits<float>::quiet_NaN();
    };

    const juce::Rectangle<float> box { 0.0f, 0.0f, 96.0f, 48.0f };
    REQUIRE (shape->getNumItems() == 4);

    // Each option picked, as a person picks it, in an order that changes the shape every time: the clip's fades take the
    // curve its picture draws.
    for (const auto option : { 1, 2, 3, 0 })
    {
        CAPTURE (shape->getItemText (option));
        shape->setSelectedItemIndex (option, juce::sendNotificationSync);
        phazite::test::dispatchPendingMessages();
        const auto info = phazite::getClip (song.context, clip);
        REQUIRE (info.has_value());
        CHECK (info->fadeInCurve == info->fadeOutCurve);
        const auto picture = shape->getOptionPictures() (option, box);

        for (const auto along : { 0.25f, 0.5f, 0.75f })
        {
            CAPTURE (along);
            const auto drawn = heightAt (picture, box.getX() + along * box.getWidth());
            const auto given = box.getBottom() - phazite::getFadeGain (info->fadeInCurve, along) * box.getHeight();
            CHECK (std::abs (drawn - given) < 0.5f); // within half a pixel, its line made of straight pieces
        }
    }
}

namespace
{
// What a window holds for a picture: a component at its own size at its top left, with room below it for a list's menu.
struct Holder : juce::Component
{
    explicit Holder (juce::Component& shown) { addAndMakeVisible (shown); }
};

// Shows the view, the page and the part under tabs that show a control of an editor's, if any does.
bool showControl (phazite::ui::DeviceEditorBase& editor, const std::string& id)
{
    const auto shows = [&editor, &id]
    {
        auto* control = editor.findControlForTests (id);
        return control != nullptr && control->isShowing();
    };

    for (int view = 0; view < editor.getNumViews(); ++view)
    {
        editor.showView (view);
        auto& layout = editor.getLayout();

        for (int page = 0; page < std::max (1, layout.getNumPages()); ++page)
        {
            if (layout.usesPages())
                layout.showPage (page);

            if (shows())
                return true;

            for (int column = 0; column < layout.getNumColumns(); ++column)
                if (layout.usesTabs (column))
                    for (int part = 0; part < layout.getNumParts (column); ++part)
                    {
                        layout.showPart (column, part);

                        if (shows())
                            return true;
                    }
        }
    }

    return false;
}
} // namespace

// Pictures of the lists with pictures, for reviews of their look rather than for a test: the Synth's LFO Shape and Filter Type,
// the EQ's band Type, a modulator's Wave and the inspector's fade Shape, each closed and open, in Porcelain's dark and
// light themes and Classic's dark. Run them with
//   phazite_tests.exe --test-suite=picture-lists --no-skip
// with PHAZITE_DEVICE_PICTURES naming the folder for them (they go in its lists folder).
TEST_CASE ("Pictures of the lists with pictures, closed and open" * doctest::test_suite ("picture-lists") * doctest::skip())
{
    const juce::File folder (juce::SystemStats::getEnvironmentVariable ("PHAZITE_DEVICE_PICTURES", {}));
    REQUIRE_MESSAGE (folder.isDirectory(), "set PHAZITE_DEVICE_PICTURES to the folder for the pictures");
    const auto lists = folder.getChildFile ("lists");
    REQUIRE (lists.createDirectory());

    phazite::ui::LookAndFeel lookAndFeel { phazite::test::getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile (
        "resources/fonts/Inter") };
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::ScopedDisplay display;

    using phazite::ui::Look;
    using phazite::ui::ThemeName;
    const std::pair<Look, ThemeName> themes[] = { { Look::porcelain, ThemeName::dark },
                                                  { Look::porcelain, ThemeName::light },
                                                  { Look::classic, ThemeName::dark } };

    // A list in a window, closed, then open (its menu inside the window, as the main window shows it).
    const auto paint = [&lists] (phazite::test::TestWindow& window, juce::ComboBox& list, const juce::String& name)
    {
        phazite::ui::setPopupsInside (window);
        phazite::test::dispatchPendingMessages();
        const auto write = [&] (const juce::String& state)
        {
            const auto file = lists.getChildFile (name + "-" + state + ".png");
            file.deleteFile();
            juce::FileOutputStream stream (file);
            REQUIRE (juce::PNGImageFormat().writeImageToStream (window.paintEverything(), stream));
        };

        write ("closed");
        list.showPopup();
        phazite::test::dispatchPendingMessages();
        write ("open");
        juce::PopupMenu::dismissAllActiveMenus();
        phazite::test::dispatchPendingMessages();
    };

    for (const auto& [look, theme] : themes)
    {
        lookAndFeel.setTheme (phazite::ui::getThemeFor (look, phazite::ui::getMode (theme)));
        const juce::String ending =
            juce::String (look == Look::classic ? "classic" : "porcelain") + (theme == ThemeName::light ? "-light" : "-dark");

        // The Synth's lists, in a 1920 by 1080 window's dock, where its LFOs' Shapes are lists (in the dock, buttons); the
        // EQ's, in the dock.
        for (const auto& [typeID, ids, width, height] :
             { std::tuple { phazite::devices::Synth::typeID, std::vector<std::string> { "lfo1Shape", "filterType" }, 1192, 398 },
               std::tuple { "phaziteEq", std::vector<std::string> { "band3Type" }, 552, 272 } })
        {
            SongWithDevice song (typeID);
            auto editor = phazite::ui::createDeviceEditor (song.getDevice());
            auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());
            REQUIRE (base != nullptr);
            editor->setSize (width, std::max (height, base->getMinimumHeightAtWidth (width)));
            Holder holder (*editor);
            phazite::test::TestWindow window (holder, width, 720);

            for (const auto& id : ids)
            {
                REQUIRE (showControl (*base, id));
                auto* choice = dynamic_cast<phazite::ui::PictureChoice*> (base->findControlForTests (id));
                REQUIRE (choice != nullptr);
                CHECK_FALSE (choice->showsButtons());
                paint (window, choice->getList(), juce::String (typeID) + "-" + id + "-" + ending);
            }

            editor = nullptr;
        }

        // A modulator's Wave.
        {
            phazite::test::TestSong song;
            const auto lfo = phazite::addModulator (song.context, song.firstTrack, phazite::ModulatorType::lfo);
            phazite::ui::ModulatorEditor editor { song.context, lfo };
            Holder holder (editor);
            phazite::test::TestWindow window { holder, std::max (editor.getWidth(), 400), editor.getHeight() + 320 };
            auto* wave = dynamic_cast<juce::ComboBox*> (editor.findControl ("wave"));
            REQUIRE (wave != nullptr);
            paint (window, *wave, "modulator-wave-" + ending);
        }

        // The inspector with an audio clip selected, and its fade Shape.
        {
            phazite::test::TemporaryFolder temp;
            phazite::test::TestSong song;
            const auto clip =
                song.addAudioClip (song.firstTrack, phazite::test::writeSound (temp.folder.getChildFile ("tone.wav"), 2.0), 0.0);
            phazite::ui::CommandBridge commands { song.commands };
            phazite::ui::Inspector inspector { commands, song.context };
            phazite::test::TestWindow window { inspector, 300, 900 };
            song.select (clip);
            phazite::test::dispatchPendingMessages();
            auto* shape = dynamic_cast<juce::ComboBox*> (phazite::test::findComponentWithTitle (inspector, "Fade shape"));
            REQUIRE (shape != nullptr);
            REQUIRE (shape->isShowing());
            paint (window, *shape, "inspector-fade-shape-" + ending);
        }
    }
}
