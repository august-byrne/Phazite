// SPDX-License-Identifier: AGPL-3.0-or-later
// The frame Phazite's own devices' editors share (src/ui/devices/DeviceEditorBase.h, DeviceLayout.h, ParameterControls.h):
// names and values whole in the dock, a choice shown by its count, a switch as a button, views and their header, the width
// a picture takes, the corner, controls still where they do nothing or sharing a cell, untitled parts, and the EQ on it.

#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/eq/Equalizer.h"
#include "devices/motion/Motion.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Devices.h"
#include "model/devices/internal/Parameters.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/EqEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
using phazite::devices::Delay;
using phazite::devices::Equalizer;
using phazite::devices::Motion;
using phazite::ui::ChoiceButtons;
using phazite::ui::DeviceEditorBase;
using phazite::ui::DeviceLayout;
using phazite::ui::Knob;
using phazite::ui::ParameterControls;
using phazite::ui::ParameterEntry;
using phazite::ui::ParameterSwitch;

// A song outside a project with a device of a type on its track, open in a context of its own, whose session plays it.
struct SongWithDevice
{
    explicit SongWithDevice (const char* type)
    {
        phazite::setSong (context, song.get());
        id = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], type);
        REQUIRE (id.isValid());
        phazite::getSession (context)->update();
    }

    ~SongWithDevice() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() { return phazite::makeDeviceHandle (*song, id); }

    void set (const char* parameter, float value)
    {
        phazite::test::setValueAsControl (*song, phazite::ParameterRef { id, parameter }, value);
    }

    float valueOf (const char* parameter) const { return phazite::getValueSetByHand (*song, phazite::ParameterRef { id, parameter }); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID id;
};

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

// The words an editor shows in its grids of controls and its header that don't fit where they are drawn without squeezing:
// a name's or a value's by its words, quoted; a button's, a list's option's or a tab's by its control's title.
juce::StringArray findSqueezed (juce::Component& editor)
{
    juce::StringArray squeezed;

    for (auto* grid : phazite::test::findAll<ParameterControls> (editor))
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
                squeezed.addIfNotAlreadyThere (label->getText().quoted());
        }

        for (auto* button : phazite::test::findAll<juce::TextButton> (*grid))
            if (button->isShowing() && ! fitsButton (*button))
                squeezed.addIfNotAlreadyThere (button->getTitle());

        for (auto* box : phazite::test::findAll<juce::ComboBox> (*grid))
        {
            auto* label = phazite::test::findAll<juce::Label> (*box).getFirst();

            if (! box->isShowing() || label == nullptr)
                continue;

            const auto room = label->getBorderSize().subtractedFrom (label->getLocalBounds());

            for (int item = 0; item < box->getNumItems(); ++item)
                if (juce::GlyphArrangement::getStringWidth (label->getFont(), box->getItemText (item)) > (float) room.getWidth() + 0.5f)
                    squeezed.addIfNotAlreadyThere (box->getTitle());
        }
    }

    if (auto* base = dynamic_cast<DeviceEditorBase*> (&editor); base != nullptr && base->getHeader() != nullptr)
    {
        auto& header = *base->getHeader();

        for (auto* button : phazite::test::findAll<juce::TextButton> (header))
            if (button->isShowing() && ! fitsButton (*button))
                squeezed.addIfNotAlreadyThere (button->getTitle());

        for (auto* tab : phazite::test::findAll<phazite::ui::PageTab> (header))
            if (tab->isShowing() && tab->getWidth() < tab->getIdealWidth())
                squeezed.addIfNotAlreadyThere (tab->getButtonText());

        for (auto* tabs : phazite::test::findAll<phazite::ui::ChoiceTabs> (header))
            if (tabs->isShowing() && tabs->getWidth() < tabs->getIdealWidth())
                squeezed.addIfNotAlreadyThere (tabs->getTitle());
    }

    return squeezed;
}

// Calls look with each of an editor's views shown in turn, in each of its modes (each shown by its tab, as a click shows it),
// and in each its pages and its parts under tabs; then shows the mode and the view it showed again.
void forEveryView (DeviceEditorBase& editor, const std::function<void()>& look)
{
    auto* modes = editor.getModeTabs();
    const auto modeShown = editor.getShownMode();
    const auto shown = editor.getShownView();

    const auto showMode = [&editor, modes] (int mode)
    {
        auto& tab = modes->getTab (mode);
        REQUIRE (tab.onClick != nullptr);
        tab.onClick();
        phazite::test::dispatchPendingMessages();
        REQUIRE (editor.getShownMode() == mode);
    };

    for (int mode = 0; mode < (modes != nullptr ? modes->getNumTabs() : 1); ++mode)
    {
        if (modes != nullptr)
            showMode (mode);

        // The views of the mode shown: a view of another mode doesn't show.
        for (int view = 0; view < editor.getNumViews(); ++view)
        {
            editor.showView (view);

            if (editor.getShownView() == view)
                phazite::test::forEveryPage (editor.getLayout(), look);
        }
    }

    if (modes != nullptr)
        showMode (modeShown);

    editor.showView (shown);
}

// Parts of one of the EQ's bands' controls (its first five: on, type, frequency, gain and Q), for editors made here.
std::vector<ParameterEntry> getBandEntries (int band)
{
    std::vector<ParameterEntry> entries;

    for (const auto field : { Equalizer::on, Equalizer::type, Equalizer::frequency, Equalizer::gain, Equalizer::q })
        entries.emplace_back (Equalizer::getParameterIndex (band, field));

    return entries;
}

// An editor made here, of the EQ's parameters: Main and More, or views of its own, with a corner or without, a part with a
// picture, an untitled part.
class TestEditor final : public DeviceEditorBase
{
public:
    enum class Kind
    {
        mainAndMore,
        namedViews,
        picture,
        plainParts,
        untitled
    };

    TestEditor (const phazite::DeviceHandle& d, Kind kind, bool withCorner)
        : DeviceEditorBase (d)
    {
        if (withCorner)
            setCorner ({ makeControlsPart ({}, { Equalizer::outputParameter }, 1) });

        // not user text in the block below: the test's own parts' titles
        switch (kind)
        {
            case Kind::mainAndMore:
                setParts ({ { makeControlsPart ("One", getBandEntries (0), 5) }, { makeControlsPart ("Two", getBandEntries (1), 5) } },
                          { { makeControlsPart ("Three", getBandEntries (2), 5) } });
                break;
            case Kind::namedViews:
                setViews ({ { "First", { { makeControlsPart ("One", getBandEntries (0), 5) } } },
                            { "Second", { { makeControlsPart ("Two", getBandEntries (1), 5) } } },
                            { "Third", { { makeControlsPart ("Three", getBandEntries (2), 5) } } } });
                break;
            case Kind::picture:
                picture = &keep (std::make_unique<juce::Component>());
                setParts ({ { makePicturePart ("Picture", *picture, 120, 60, getBandEntries (0), 5) },
                            { makeControlsPart ("Two", getBandEntries (1), 5) } });
                break;
            case Kind::plainParts:
                setParts ({ { makeControlsPart ("One", getBandEntries (0), 5) }, { makeControlsPart ("Two", getBandEntries (1), 5) } });
                break;
            case Kind::untitled:
                setParts ({ { makeControlsPart ({}, getBandEntries (0), 5), makeControlsPart ("Two", getBandEntries (1), 5) } });
                break;
        }
    }

    juce::Component* picture = nullptr;
};

// The least width at which an editor shows more than one view side by side; 0 where none up to a limit.
int findSideBySideWidth (DeviceEditorBase& editor, int height)
{
    for (int width = 200; width <= DeviceEditorBase::maximumSideBySideWidth; ++width)
    {
        editor.setSize (width, height);

        if (editor.areViewsSideBySide())
            return width;
    }

    return 0;
}

// The names an editor shows for its parts shown alone, on its pages' bar and its columns' tabs, each as "page" or "tab" and
// the name; and each tab of its layouts, in layoutTabs.
juce::StringArray findNamesShownAlone (DeviceEditorBase& editor, std::set<const juce::Component*>& layoutTabs)
{
    juce::StringArray alone;

    const auto addLayout = [&layoutTabs, &alone] (const DeviceLayout& layout)
    {
        const auto addPage = [&alone] (const juce::Button& tab)
        {
            // The page's columns' names, apart as the bar joins them.
            juce::StringArray names;
            names.addTokens (tab.getButtonText(), juce::String (phazite::text::ui::devices::deviceLayout::pageNamesSeparator).trim(), {});
            names.trim();
            names.removeEmptyStrings();

            for (const auto& name : names)
                alone.add ("page " + name);
        };

        for (int page = 0; page < layout.getNumPages(); ++page)
            if (auto* tab = layout.getPageTab (page))
                if (layoutTabs.insert (tab).second && tab->isShowing())
                    addPage (*tab);

        if (auto* more = layout.getMoreTab())
            if (layoutTabs.insert (more).second && more->isShowing())
                addPage (*more);

        for (int column = 0; column < layout.getNumColumns(); ++column)
            for (int part = 0; part < layout.getNumParts (column); ++part)
                if (auto* tab = layout.getPartTab (column, part))
                    if (layoutTabs.insert (tab).second && tab->isShowing())
                        alone.add ("tab " + tab->getButtonText());
    };

    for (int view = 0; view < editor.getNumViews(); ++view)
        if (editor.isViewShown (view))
            addLayout (editor.getViewLayout (view));

    if (const auto* corner = editor.getCorner())
        addLayout (*corner);

    return alone;
}

// The names an editor shows for its parts shown alone, on its pages' bar (each column's of a page by itself, as the bar's
// tab or its More tab reads it) and on a column's tabs, that another page or tab there says too, or any other word it shows
// (a control's name or a switch's, a header's tab, a value): each as "page" or "tab" and the name. A part shown alone is
// named by a word for what it holds, never one said beside it; a page holding parts under tabs is named by a word for all
// of them (its column's own name), never as one of its tabs.
juce::StringArray findRepeatedNames (DeviceEditorBase& editor)
{
    std::set<const juce::Component*> layoutTabs;
    const auto alone = findNamesShownAlone (editor, layoutTabs);

    // Every other word it shows, each with what shows it: its labels' and the words on its buttons (a list's chosen option by
    // its label; a switch drawn as a light, a PowerSwitch, shows none).
    std::vector<std::pair<juce::String, const juce::Component*>> said;

    for (auto* label : phazite::test::findAll<juce::Label> (editor))
        if (label->isShowing() && label->getText().isNotEmpty())
            said.emplace_back (label->getText(), label);

    for (auto* button : phazite::test::findAll<juce::Button> (editor))
        if (button->isShowing() && layoutTabs.count (button) == 0 && button->getButtonText().isNotEmpty()
            && (dynamic_cast<juce::TextButton*> (button) != nullptr || dynamic_cast<phazite::ui::PageTab*> (button) != nullptr))
            said.emplace_back (button->getButtonText(), button);

    // The contents of its titled parts that show, by their titles: inside one, a control may say its part's own name, which
    // its tab shows; nowhere else.
    std::vector<std::pair<juce::String, const juce::Component*>> titledContents;

    const auto addTitled = [&titledContents] (const DeviceLayout& layout)
    {
        for (int column = 0; column < layout.getNumColumns(); ++column)
            for (int part = 0; part < layout.getNumParts (column); ++part)
                if (const auto* content = layout.getContent (column, part);
                    content != nullptr && content->isShowing() && layout.getTitle (column, part).isNotEmpty())
                    titledContents.emplace_back (layout.getTitle (column, part), content);
    };

    for (int view = 0; view < editor.getNumViews(); ++view)
        if (editor.isViewShown (view))
            addTitled (editor.getViewLayout (view));

    if (const auto* corner = editor.getCorner())
        addTitled (*corner);

    // Said by a component outside every titled part of that name.
    const auto saidBesideIt = [&said, &titledContents] (const juce::String& name)
    {
        const auto insidePartNamed = [&titledContents, &name] (const juce::Component* sayer)
        {
            return std::any_of (titledContents.begin(), titledContents.end(), [&name, sayer] (const auto& titled)
                                { return titled.first.equalsIgnoreCase (name) && titled.second->isParentOf (sayer); });
        };

        return std::any_of (said.begin(), said.end(), [&name, &insidePartNamed] (const auto& word)
                            { return word.first.equalsIgnoreCase (name) && ! insidePartNamed (word.second); });
    };

    juce::StringArray repeated;

    for (int i = 0; i < alone.size(); ++i)
    {
        const auto name = alone[i].fromFirstOccurrenceOf (" ", false, false);

        if (saidBesideIt (name))
            repeated.addIfNotAlreadyThere (alone[i] + " (said beside it)");

        // Two pages, two tabs, or a page and a tab, of one name.
        for (int j = 0; j < alone.size(); ++j)
            if (j != i && alone[j].fromFirstOccurrenceOf (" ", false, false).equalsIgnoreCase (name))
                repeated.addIfNotAlreadyThere (alone[i] + " (twice)");
    }

    return repeated;
}
} // namespace

TEST_CASE ("Where a part shows alone, on a page or a tab, at a third of the dock, in the dock and at a 1920 by 1080 window's, "
           "and at the least height the dock allows at the first two, it is named by a word nothing else there says, neither "
           "another page or tab nor a control")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    std::map<std::string, juce::StringArray> repeated;
    auto namesSeen = 0;

    // The names said beside a part's tab on purpose, each another control's word for the thing that part is:
    // - On the Multiband's Band page, a band's Sidechain switch, which sends that band's detector to the sidechain, beside
    //   the tab of the Sidechain part, which holds the sidechain's own settings. Both are the owner's word for one idea,
    //   which the page shows together; neither is renamed.
    // - The Sampler's LFO Target list, showing the target it starts on, Pitch, beside the tab of the Pitch part (Transpose
    //   and Fine): the list names what the LFO moves by that part's name.
    // - A slot of the Synth's matrix, showing the source it starts on, Envelope 2, beside that envelope's own tab: the slot
    //   names its source by the envelope's name.
    const std::pair<juce::String, juce::String> exceptions[] = { { "Multiband", "tab Sidechain (said beside it)" },
                                                                 { "Sampler", "tab Pitch (said beside it)" },
                                                                 { "Synth", "tab Envelope 2 (said beside it)" } };
    std::set<juce::String> exceptionsSeen;

    for (const auto* info : phazite::getOwnDevices())
    {
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        REQUIRE (editor != nullptr);
        auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());

        if (base == nullptr)
        {
            editor = nullptr;
            continue;
        }

        // Each width at its least height (0: the editor's own least there, the dock's least) and at the dock's own.
        for (const auto& [width, height] :
             { std::pair { 184, 0 }, std::pair { 184, 272 }, std::pair { 552, 0 }, std::pair { 552, 260 }, std::pair { 1192, 398 } })
        {
            const auto shownHeight = std::max (height, base->getMinimumHeightAtWidth (width));
            const auto key =
                phazite::toString (info->name).toStdString() + " at " + std::to_string (width) + " by " + std::to_string (shownHeight);
            phazite::test::TestWindow window (*editor, width, shownHeight);
            forEveryView (*base,
                          [&]
                          {
                              namesSeen += base->getLayout().usesPages() ? 1 : 0;
                              auto names = findRepeatedNames (*base);

                              for (const auto& exception : exceptions)
                                  if (phazite::toString (info->name) == exception.first && names.contains (exception.second))
                                  {
                                      names.removeString (exception.second);
                                      exceptionsSeen.insert (exception.first + ": " + exception.second);
                                  }

                              repeated[key].mergeArray (names, true);
                          });
        }

        editor = nullptr; // before its song
    }

    CHECK (namesSeen > 0);
    CHECK (exceptionsSeen.size() == std::size (exceptions)); // each still said, or it goes from the list

    for (const auto& [key, names] : repeated)
    {
        CAPTURE (key);
        CHECK (names.joinIntoString (", ") == juce::String());
    }
}

TEST_CASE ("At a third of the dock, each editor's pages and tabs show the names given for them: a column's own name on a page "
           "that holds tabs, an untitled part's name for what it holds, never its first control's")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    struct Names
    {
        juce::String device;
        std::vector<juce::String> shown, notShown;
    };

    // clang-format off
    const Names devicesNames[] = {
        { "Motion", { "page Graph", "page Controls", "tab Sweep", "tab Tone" }, { "Rate", "Feedback", "Chorus copies", "Character" } },
        { "Reverb", { "page Tail", "page Controls", "tab Space", "tab Tone" }, { "Character", "Damping", "Source" } },
        { "Delay", { "page Echoes", "page Controls", "tab Repeats", "tab Options" }, { "Time", "Feedback" } },
        { "Compressor", { "page Curve", "page Timing", "page History", "page Dynamics", "tab History", "tab Controls", "tab Shape", "tab Detector" },
          { "Threshold", "Attack" } },
        { "Stereo", { "page Image", "page Widening", "page Gain", "tab Sides", "tab Bass" }, { "Width", "Level", "Output" } },
        { "Synth", { "page Source 1", "page Source 2", "page Tone", "tab Osc 1", "tab Sub and Noise", "tab Osc 2", "tab Unison",
                     "tab Filter", "tab Output" }, {} },
        { "FM", { "page Tracking", "page Pitch Envelope", "page Global", "tab Voice", "tab Output" }, {} },
        { "Multiband", { "page Dynamics", "page Graphs", "tab Band", "tab Sidechain", "tab Compression", "tab Monitor" }, {} },
        { "Sampler", { "page Global", "page Modulation", "tab Pitch", "tab Voice", "tab Filter Envelope", "tab LFO" }, {} },
        { "Time", { "page Graph", "page Controls" }, { "Time", "Loop", "Slice", "Stop", "Note" } },
        { "Saturator", { "page Curve", "page Saturation", "page Options" }, { "Drive", "Level", "Character", "Output" } },
        { "Filter", { "page Response", "page Shape", "page Saturation" }, { "Cutoff", "Slope", "Drive" } },
        { "Age", { "page Deck", "page Machine", "page Artifacts" }, { "Wow", "Hiss" } },
        { "Vocoder", { "page Bands", "page Controls" }, { "Character", "Formant" } },
        { "Drum Sampler", { "page Pad", "page Tone", "page Options", "tab Sound", "tab Envelope", "tab Playback", "tab Filter",
                            "tab Output", "tab Layers" },
          { "Start", "Tune", "Kit Level" } },
    };
    // clang-format on
    auto found = 0;

    for (const auto* info : phazite::getOwnDevices())
        for (const auto& names : devicesNames)
        {
            if (phazite::toString (info->name) != names.device)
                continue;

            CAPTURE (names.device);
            ++found;
            SongWithDevice song (std::string (info->typeID).c_str());
            auto editor = phazite::ui::createDeviceEditor (song.getDevice());
            auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());
            REQUIRE (base != nullptr);
            phazite::test::TestWindow window (*editor, 184, std::max (272, base->getMinimumHeightAtWidth (184)));
            juce::StringArray shown;

            forEveryView (*base,
                          [&]
                          {
                              std::set<const juce::Component*> layoutTabs;
                              shown.mergeArray (findNamesShownAlone (*base, layoutTabs), true);
                          });

            for (const auto& name : names.shown)
            {
                CAPTURE (name);
                CHECK (shown.contains (name));
            }

            for (const auto& name : names.notShown)
            {
                CAPTURE (name);
                CHECK_FALSE (shown.contains ("page " + name));
                CHECK_FALSE (shown.contains ("tab " + name));
            }

            editor = nullptr; // before its song
        }

    CHECK (found == (int) std::size (devicesNames));
}

TEST_CASE ("In the dock and wider, every name and value a device's editor draws, and every control's words, show unsqueezed")
{
    // In the app's look, whose fonts set the widths; at the default dock and at the dock of a 1920 by 1080 window, every view
    // and mode, every page and every part under tabs.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    for (const auto* info : phazite::getOwnDevices())
    {
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        REQUIRE (editor != nullptr);
        auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());

        if (base == nullptr)
        {
            editor = nullptr;
            continue;
        }

        for (const auto& [width, height] : { std::pair { 552, 260 }, std::pair { 1192, 398 } })
        {
            const auto key = phazite::toString (info->name).toStdString() + " at " + std::to_string (width);
            CAPTURE (key);
            phazite::test::TestWindow window (*editor, width, std::max (height, base->getMinimumHeightAtWidth (width)));
            juce::StringArray squeezed;
            forEveryView (*base, [&] { squeezed.mergeArray (findSqueezed (*editor)); });
            CAPTURE (squeezed.joinIntoString (", "));
            CHECK (squeezed.isEmpty());
        }

        editor = nullptr; // before its song
    }
}

TEST_CASE ("Every editor's header shows each of its items whole at every width down to a third of the dock, its views' tabs or "
           "their list among them, in rows more where they don't fit beside the modes, a choice that doesn't fit a row as a list")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    auto headersSeen = 0, rowsMore = 0, lists = 0;

    for (const auto* info : phazite::getOwnDevices())
    {
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        REQUIRE (editor != nullptr);
        auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());

        if (base == nullptr || base->getHeader() == nullptr)
        {
            editor = nullptr;
            continue;
        }

        ++headersSeen;

        // From the default dock to a third of it, in steps of 16 pixels.
        for (int width = 552; width >= 184; width -= 16)
        {
            CAPTURE (phazite::toString (info->name).toStdString());
            CAPTURE (width);
            phazite::test::TestWindow window (*editor, width, std::max (260, base->getMinimumHeightAtWidth (width)));

            forEveryView (*base,
                          [&]
                          {
                              auto& header = *base->getHeader();

                              if (! header.isShowing())
                                  return;

                              rowsMore += header.getHeight() > phazite::ui::ChoiceTabs::height ? 1 : 0;

                              for (const auto& [item, least] : base->getShownHeaderItems())
                              {
                                  CAPTURE (item->getTitle().toStdString());
                                  CHECK (item->isShowing());
                                  CHECK (item->getWidth() >= least);
                                  CHECK (header.getLocalBounds().contains (item->getBounds()));
                                  lists += dynamic_cast<juce::ComboBox*> (item) != nullptr ? 1 : 0;

                                  // A list there leaves the keys where they were at a click, as the tabs and buttons
                                  // it stands for do.
                                  if (dynamic_cast<juce::ComboBox*> (item) != nullptr)
                                      CHECK_FALSE (item->getMouseClickGrabsKeyboardFocus());
                              }

                              CHECK (phazite::test::findCutControls (header).joinIntoString (", ") == juce::String());

                              // What the editor shows under it starts under its rows.
                              auto& layout = base->getLayout();

                              for (int column = 0; column < layout.getNumColumns(); ++column)
                                  if (auto* content = layout.getContent (column, layout.getShownPart (column));
                                      content != nullptr && content->isShowing())
                                      CHECK (editor->getLocalArea (content, content->getLocalBounds()).getY() >= header.getBottom());
                          });
        }

        editor = nullptr; // before its song
    }

    // The Compressor's and the Filter's headers among them, which take rows more and show their choices as lists there.
    CHECK (headersSeen > 0);
    CHECK (rowsMore > 0);
    CHECK (lists > 0);
}

TEST_CASE ("Where an editor's views' tabs don't fit its header, they show as one list there, from which each view is chosen by "
           "the mouse or the keys as its tab's click chooses it, without an undo step")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    juce::StringArray listed;

    for (const auto* info : phazite::getOwnDevices())
    {
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        REQUIRE (editor != nullptr);
        auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());
        const auto name = phazite::toString (info->name);
        CAPTURE (name.toStdString());

        // At a third of the dock: every view's tab whole, or their list.
        if (base != nullptr && base->getNumViews() > 1 && base->getViewTab (0) != nullptr)
        {
            const auto numViews = base->getNumViews();
            phazite::test::TestWindow window (*editor, 184, std::max (260, base->getMinimumHeightAtWidth (184)));
            juce::ComboBox* list = nullptr;

            for (const auto& [item, least] : base->getShownHeaderItems())
                if (auto* box = dynamic_cast<juce::ComboBox*> (item); box != nullptr && box->getTitle() == "View")
                    list = box;

            if (list == nullptr)
            {
                for (int view = 0; view < numViews; ++view)
                {
                    auto* tab = dynamic_cast<phazite::ui::PageTab*> (base->getViewTab (view));
                    REQUIRE (tab != nullptr);
                    CHECK (tab->isShowing());
                    CHECK (tab->getWidth() >= tab->getIdealWidth());
                }
            }
            else
            {
                listed.add (name);
                const auto undoBefore = phazite::describeUndo (song.song.get());
                CHECK (list->isShowing());
                CHECK (list->getTooltip().isNotEmpty());
                CHECK (list->getWantsKeyboardFocus());
                REQUIRE (list->getNumItems() == numViews);

                for (int view = 0; view < numViews; ++view)
                {
                    CHECK (list->getItemText (view) == base->getViewName (view));
                    CHECK_FALSE (base->getViewTab (view)->isShowing());
                }

                // Each chosen there shows as its tab's click shows it, the same pages.
                for (int view = numViews - 1; view >= 0; --view)
                {
                    CAPTURE (view);
                    list->setSelectedId (view + 1, juce::sendNotificationSync);
                    CHECK (base->getShownView() == view);
                    CHECK (base->isViewShown (view));
                    const auto pages = base->getLayout().getNumPages();

                    base->showView ((view + 1) % numViews);
                    CHECK (list->getSelectedId() == (view + 1) % numViews + 1);
                    base->getViewTab (view)->triggerClick();
                    phazite::test::dispatchPendingMessages();
                    CHECK (base->getShownView() == view);
                    CHECK (list->getSelectedId() == view + 1);
                    CHECK (base->getLayout().getNumPages() == pages);
                }

                // The keys step through them.
                CHECK (list->keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
                phazite::test::dispatchPendingMessages();
                CHECK (base->getShownView() == 1);

                // A click opens it and leaves the keys where they were, as a tab's click does.
                {
                    phazite::test::ScopedDisplay display; // for its menu
                    phazite::test::Mouse (*list).click (list->getLocalBounds().getCentre());
                    CHECK (list->isPopupActive());
                    phazite::test::dispatchPendingMessages(); // the list shows its menu on the next message
                    CHECK_FALSE (list->hasKeyboardFocus (true));
                    juce::PopupMenu::dismissAllActiveMenus();
                    phazite::test::dispatchPendingMessages();
                    CHECK_FALSE (list->hasKeyboardFocus (true));
                }

                CHECK (phazite::describeUndo (song.song.get()) == undoBefore);
            }
        }

        editor = nullptr; // before its song
    }

    CHECK (listed.contains ("Synth"));
    CHECK (listed.contains ("FM"));
}

TEST_CASE ("A choice shows by its count: a few short options as buttons, many numbers as a stepped knob, else a list; a switch a "
           "button with its name")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    SongWithDevice eq (Equalizer::typeID);
    const auto band = [] (Equalizer::Field field) { return Equalizer::getParameterIndex (0, field); };
    ParameterControls grid (eq.getDevice(),
                            { ParameterEntry (band (Equalizer::on)), ParameterEntry (band (Equalizer::type)),
                              ParameterEntry (band (Equalizer::slope)), ParameterEntry (band (Equalizer::placement)),
                              ParameterEntry (band (Equalizer::frequency)) },
                            5);
    phazite::test::TestWindow window (grid, grid.getPreferredWidth(), grid.getPreferredHeight());

    // The switch: a button with the parameter's name on it, and no name's line under it.
    auto* on = dynamic_cast<ParameterSwitch*> (grid.findControl (band (Equalizer::on)));
    REQUIRE (on != nullptr);
    CHECK (on->getButtonText() == juce::String ("Band 1 On"));
    CHECK (on->getTitle() == juce::String ("Band 1 On"));
    CHECK (on->getToggleState() == (eq.valueOf ("band1On") > 0.5f));

    // Six shapes: too long to fit as buttons in three cells, a list as wide as its longest.
    CHECK (dynamic_cast<juce::ComboBox*> (grid.findControl (band (Equalizer::type))) != nullptr);

    // Four slopes, each a number of the same unit: four buttons, the unit left off, which their titles keep.
    auto* slope = dynamic_cast<ChoiceButtons*> (grid.findControl (band (Equalizer::slope)));
    REQUIRE (slope != nullptr);
    REQUIRE (slope->getNumButtons() == 4);
    CHECK (slope->getButton (0).getButtonText() == juce::String ("12"));
    CHECK (slope->getButton (3).getButtonText() == juce::String ("48"));
    CHECK (slope->getButton (3).getTitle() == juce::String ("Band 1 Slope: 48 dB/oct"));
    CHECK (slope->getHeight() == phazite::ui::controlHeight);

    // Five placements, words that don't fit three cells side by side: a list.
    CHECK (dynamic_cast<juce::ComboBox*> (grid.findControl (band (Equalizer::placement))) != nullptr);

    // The names drawn: the knob's and the lists' and the slope's under them, none for the switch; a value for the knob alone.
    juce::StringArray texts;

    for (auto* label : phazite::test::findAll<juce::Label> (grid))
        if (label->isShowing() && dynamic_cast<juce::ComboBox*> (label->getParentComponent()) == nullptr)
            texts.add (label->getText());

    CHECK (texts.contains ("Band 1 Slope"));
    CHECK (texts.contains ("Band 1 Type"));
    CHECK (texts.contains ("Band 1 Frequency"));
    CHECK_FALSE (texts.contains ("Band 1 On"));
    CHECK (texts.size() == 5); // four names and the frequency's value
    CHECK (findSqueezed (grid).isEmpty());

    // An entry may ask for another way: the slopes as a list, the shapes as a knob that steps through them, the placements
    // as buttons.
    ParameterControls asked (eq.getDevice(),
                             { ParameterEntry (band (Equalizer::slope)).showAs (ParameterEntry::Shown::list),
                               ParameterEntry (band (Equalizer::type)).showAs (ParameterEntry::Shown::steppedKnob),
                               ParameterEntry (band (Equalizer::placement)).showAs (ParameterEntry::Shown::buttons) },
                             3);
    CHECK (dynamic_cast<juce::ComboBox*> (asked.findControl (band (Equalizer::slope))) != nullptr);
    auto* typeKnob = dynamic_cast<Knob*> (asked.findControl (band (Equalizer::type)));
    REQUIRE (typeKnob != nullptr);
    CHECK (typeKnob->getInterval() == doctest::Approx (1.0));
    CHECK (dynamic_cast<ChoiceButtons*> (asked.findControl (band (Equalizer::placement))) != nullptr);

    // Eight numbers (Motion's voices): a knob that steps through them; three modes too long for three cells: a list.
    SongWithDevice motion (Motion::typeID);
    ParameterControls voices (motion.getDevice(), { ParameterEntry (Motion::voices), ParameterEntry (Motion::mode) }, 2);
    auto* voicesKnob = dynamic_cast<Knob*> (voices.findControl (Motion::voices));
    REQUIRE (voicesKnob != nullptr);
    CHECK (voicesKnob->getInterval() == doctest::Approx (1.0));
    CHECK (dynamic_cast<juce::ComboBox*> (voices.findControl (Motion::mode)) != nullptr);

    // A grid of no knobs is in short rows: a control and its name's line.
    ParameterControls noKnobs (eq.getDevice(), { ParameterEntry (band (Equalizer::slope)), ParameterEntry (band (Equalizer::type)) }, 2);
    CHECK (noKnobs.getPreferredHeight() == ParameterControls::getShortRowHeight());
    CHECK (grid.getPreferredHeight() == ParameterControls::getCellHeight (ParameterControls::Size::compact));
}

TEST_CASE ("Main and More: one at a time under a header with a More button, lit while More shows; side by side where they fit, "
           "the button hidden")
{
    SongWithDevice eq (Equalizer::typeID);
    TestEditor editor (eq.getDevice(), TestEditor::Kind::mainAndMore, false);
    constexpr int height = 300;
    phazite::test::TestWindow window (editor, 400, height);
    REQUIRE (editor.getNumViews() == 2);
    CHECK_FALSE (editor.isMoreView (0));
    CHECK (editor.isMoreView (1));
    REQUIRE (editor.getHeader() != nullptr);
    auto* more = editor.getMoreButton();
    REQUIRE (more != nullptr);

    // Narrow: Main alone, the button showing, dark; the views under the header.
    editor.setSize (400, height);
    CHECK (editor.isViewShown (0));
    CHECK_FALSE (editor.isViewShown (1));
    CHECK (more->isShowing());
    CHECK_FALSE (more->getToggleState());
    CHECK (editor.getViewLayout (0).getContent (0, 0)->getY() >= editor.getHeader()->getBottom());

    // A click shows More in Main's place, the button lit; another shows Main again.
    more->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (1));
    CHECK_FALSE (editor.isViewShown (0));
    CHECK (editor.getViewLayout (1).getContent (0, 0)->isShowing());
    CHECK_FALSE (editor.getViewLayout (0).getContent (0, 0)->isShowing());
    CHECK (more->getToggleState());
    more->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (0));
    CHECK_FALSE (more->getToggleState());

    // Wide enough for both at their own widths: side by side, Main first, and no More button; nor its header's row, which
    // holds nothing else, so that the views start where the header did.
    const auto both = findSideBySideWidth (editor, height);
    REQUIRE (both > 0);
    CHECK (editor.isViewShown (0));
    CHECK (editor.isViewShown (1));
    CHECK_FALSE (more->isShowing());
    CHECK_FALSE (editor.getHeader()->isVisible());
    const auto sideBySideTop = editor.getViewLayout (0).getContent (0, 0)->getY();
    editor.setSize (both - 1, height);
    CHECK (editor.getHeader()->isVisible());
    CHECK (editor.getViewLayout (0).getContent (0, 0)->getY() == sideBySideTop + phazite::ui::ChoiceTabs::height + phazite::ui::Space::xs);
    editor.setSize (both, height);
    CHECK (editor.getHeightForWidth (both) < editor.getHeightForWidth (both - 1));
    CHECK (editor.getViewLayout (1).getContent (0, 0)->getX() > editor.getViewLayout (0).getContent (1, 0)->getRight());

    // Its own window: wide enough for both.
    TestEditor own (eq.getDevice(), TestEditor::Kind::mainAndMore, false);
    CHECK (own.getWidth() >= both);
    CHECK (own.getWidth() <= DeviceEditorBase::maximumSideBySideWidth);

    // An editor of parts alone has no header.
    TestEditor plain (eq.getDevice(), TestEditor::Kind::plainParts, false);
    CHECK (plain.getHeader() == nullptr);
    CHECK (plain.getMoreButton() == nullptr);
}

TEST_CASE ("Named views: tabs in the header, as many side by side as fit from the one chosen, and the arrows move along the tabs")
{
    SongWithDevice eq (Equalizer::typeID);
    TestEditor editor (eq.getDevice(), TestEditor::Kind::namedViews, false);
    constexpr int height = 300;
    phazite::test::TestWindow window (editor, 300, height);
    REQUIRE (editor.getNumViews() == 3);
    CHECK (editor.getMoreButton() == nullptr);

    for (int view = 0; view < 3; ++view)
    {
        REQUIRE (editor.getViewTab (view) != nullptr);
        CHECK (editor.getViewTab (view)->isShowing());
    }

    CHECK (editor.getViewTab (0)->getButtonText() == juce::String ("First"));

    // One at a time: a click on a tab shows its view alone, its tab lit.
    editor.setSize (300, height);
    CHECK (editor.isViewShown (0));
    CHECK_FALSE (editor.areViewsSideBySide());
    editor.getViewTab (2)->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (2));
    CHECK_FALSE (editor.isViewShown (0));
    CHECK (editor.getViewTab (2)->getToggleState());
    CHECK_FALSE (editor.getViewTab (0)->getToggleState());

    // Two at a time: the chosen one with the one before it, at the end; a click on the first shows it with the second.
    const auto two = findSideBySideWidth (editor, height);
    REQUIRE (two > 0);
    editor.setSize (two, height);
    CHECK (editor.isViewShown (2));
    CHECK (editor.isViewShown (1));
    CHECK_FALSE (editor.isViewShown (0));
    CHECK (editor.getViewTab (1)->getToggleState());
    editor.getViewTab (0)->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (0));
    CHECK (editor.isViewShown (1));
    CHECK_FALSE (editor.isViewShown (2));

    // The arrows along the header's tabs.
    const auto press = [] (juce::Component& tab, int key) { return tab.keyPressed (juce::KeyPress (key)); };
    editor.getViewTab (0)->grabKeyboardFocus();
    REQUIRE (editor.getViewTab (0)->hasKeyboardFocus (false));
    CHECK (press (*editor.getViewTab (0), juce::KeyPress::rightKey));
    CHECK (editor.getViewTab (1)->hasKeyboardFocus (false));
    CHECK (press (*editor.getViewTab (1), juce::KeyPress::leftKey));
    CHECK (editor.getViewTab (0)->hasKeyboardFocus (false));

    // Its own window: all three side by side, where they fit one.
    TestEditor own (eq.getDevice(), TestEditor::Kind::namedViews, false);
    own.setSize (own.getWidth(), height);
    CHECK (own.isViewShown (0));
    CHECK (own.isViewShown (1));
    CHECK (own.isViewShown (2));
}

TEST_CASE ("A picture's part takes the width its view has to spare; parts of controls alone keep their own widths, at the left")
{
    SongWithDevice eq (Equalizer::typeID);
    constexpr int height = 320;

    // Side by side at both widths: wider than the parts' own widths together.
    TestEditor withPicture (eq.getDevice(), TestEditor::Kind::picture, false);
    auto& layout = withPicture.getLayout();
    const auto wide = layout.getWidth() + 100;
    phazite::test::TestWindow window (withPicture, wide, height);
    REQUIRE (layout.getContent (1, 0)->getY() == layout.getContent (0, 0)->getY());
    const auto pictureThen = withPicture.picture->getWidth();
    const auto controlsThen = layout.getContent (1, 0)->getWidth();
    withPicture.setSize (wide + 400, height);
    CHECK (withPicture.picture->getWidth() >= pictureThen + 380);
    CHECK (layout.getContent (1, 0)->getWidth() == controlsThen);
    CHECK (layout.getContent (1, 0)->getRight() > wide + 300);

    TestEditor plain (eq.getDevice(), TestEditor::Kind::plainParts, false);
    const auto plainWide = plain.getLayout().getWidth() + 100;
    phazite::test::TestWindow plainWindow (plain, plainWide, height);
    const auto firstThen = plain.getLayout().getContent (0, 0)->getBounds();
    const auto secondThen = plain.getLayout().getContent (1, 0)->getBounds();
    REQUIRE (secondThen.getY() == firstThen.getY());
    plain.setSize (plainWide + 400, height);
    CHECK (plain.getLayout().getContent (0, 0)->getBounds() == firstThen);
    CHECK (plain.getLayout().getContent (1, 0)->getBounds() == secondThen);
}

TEST_CASE ("The corner shows at the right of every view and page, untitled, beside the views")
{
    SongWithDevice eq (Equalizer::typeID);
    TestEditor editor (eq.getDevice(), TestEditor::Kind::mainAndMore, true);
    constexpr int height = 200;
    phazite::test::TestWindow window (editor, 360, height);
    REQUIRE (editor.getCorner() != nullptr);
    auto* corner = editor.getCorner()->getContent (0, 0);
    REQUIRE (corner != nullptr);
    CHECK (editor.getCorner()->getTitle (0, 0).isEmpty());

    // Narrow, Main's two parts on pages of their own, More in their place: the corner on each, at the right, past them.
    for (const auto width : { 360, 600 })
    {
        CAPTURE (width);
        editor.setSize (width, height);
        auto pagesSeen = 0;

        forEveryView (editor,
                      [&]
                      {
                          ++pagesSeen;
                          CHECK (corner->isShowing());
                          CHECK (corner->getRight() <= editor.getWidth());
                          CHECK (corner->getRight() >= editor.getWidth() - phazite::ui::Space::xl);

                          for (auto* grid : phazite::test::findAll<ParameterControls> (editor))
                              if (grid->isShowing() && grid != corner)
                                  CHECK (grid->getRight() < corner->getX());
                      });
        CHECK (pagesSeen >= 2);
    }

    editor.setSize (360, height);
    CHECK (editor.getLayout().usesPages());
}

TEST_CASE ("A control that does nothing as the device is set shows faint and still, its menu still opening; two parameters may "
           "share a cell, the one that applies showing")
{
    const phazite::test::ScopedDisplay display;
    SongWithDevice delay (Delay::typeID);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    // The delay's time or its note in one cell, by its Sync; its right side's time, which does nothing while Link is on.
    const auto synced = [] (const std::vector<float>& values) { return values[(size_t) Delay::sync] > 0.5f; };
    const auto unlinked = [] (const std::vector<float>& values) { return values[(size_t) Delay::link] < 0.5f; };
    ParameterControls grid (delay.getDevice(),
                            { ParameterEntry (Delay::sync), ParameterEntry (Delay::time).swapsWith (ParameterEntry (Delay::note), synced),
                              ParameterEntry (Delay::timeRight).doingSomethingWhile (unlinked) },
                            3);
    phazite::test::TestWindow window (grid, grid.getPreferredWidth(), grid.getPreferredHeight());
    grid.refresh();

    // Synced at first: the note shows, the time hidden; both found.
    auto* time = grid.findControl (Delay::time);
    auto* note = grid.findControl (Delay::note);
    REQUIRE (time != nullptr);
    REQUIRE (note != nullptr);
    CHECK (note->isShowing());
    CHECK_FALSE (time->isShowing());
    CHECK (note->getBounds().getCentre() == time->getBounds().getCentre());

    // Linked at first: the right side's time faint and still.
    auto* right = dynamic_cast<Knob*> (grid.findControl (Delay::timeRight));
    REQUIRE (right != nullptr);
    CHECK (grid.isStill (Delay::timeRight));
    CHECK (right->getAlpha() < 1.0f);
    CHECK_FALSE (right->getWantsKeyboardFocus());

    // A drag, the wheel and a double-click change nothing; a right-click there still shows its menu.
    const auto before = delay.valueOf ("timeRight");
    const auto centre = grid.getLocalArea (right, right->getLocalBounds()).getCentre();
    phazite::test::Mouse mouse (grid);
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -40));
    mouse.release();
    mouse.pause();
    mouse.wheel (centre, 0.5f);
    mouse.doubleClick (centre);
    CHECK (delay.valueOf ("timeRight") == doctest::Approx (before));
    auto* under = grid.getComponentAt (centre);
    REQUIRE (under != nullptr);
    CHECK (phazite::ui::ParameterMenuClicks::getMenuOf (*under).getNumItems() > 0);

    // Its tooltip still shows there, as over its value.
    auto* tooltip = dynamic_cast<juce::TooltipClient*> (under);
    REQUIRE (tooltip != nullptr);
    CHECK (tooltip->getTooltip() == right->getTooltip());

    // A click on its value types none: no field opens, and keys typed then change nothing.
    auto* readout = right->getValueReadout();
    REQUIRE (readout != nullptr);
    const auto valueLine = readout->getBounds().getCentre();
    CHECK (grid.getComponentAt (valueLine) == under);
    mouse.pause();
    mouse.click (valueLine);
    CHECK (right->getValueField() == nullptr);

    for (const auto key : { '1', '0', '0' })
        window.pressKey (juce::KeyPress (key, {}, key));

    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    window.releaseKeys();
    phazite::test::dispatchPendingMessages();
    CHECK (right->getValueField() == nullptr);
    CHECK (delay.valueOf ("timeRight") == doctest::Approx (before));

    // Nothing changed, nothing repaints as the ticker refreshes it.
    ticker->tickNow();
    window.takeRepaintedArea();
    ticker->tickNow();
    CHECK (window.takeRepaintedArea().isEmpty());

    // Unlinked: as strong as the rest, and a drag turns it; unsynced: the time in the note's place.
    delay.set ("link", 0.0f);
    delay.set ("sync", 0.0f);
    ticker->tickNow();
    CHECK_FALSE (grid.isStill (Delay::timeRight));
    CHECK (juce::exactlyEqual (right->getAlpha(), 1.0f));
    CHECK (time->isShowing());
    CHECK_FALSE (note->isShowing());
    mouse.pause();
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -40));
    mouse.release();
    CHECK (delay.valueOf ("timeRight") > before);

    // A click on its value now opens the field to type one.
    mouse.pause();
    mouse.click (valueLine);
    CHECK (right->getValueField() != nullptr);
    right->getValueField()->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    phazite::test::dispatchPendingMessages();

    // A change while the mouse holds a control waits for it to be let go: linked again in the middle of a drag of the right
    // side's time, it stays as strong, turning, until the release; and synced in the middle of a drag of the time, the time
    // stays in its cell until then.
    const auto dragged = delay.valueOf ("timeRight");
    mouse.pause();
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -20));
    delay.set ("link", 1.0f);
    ticker->tickNow();
    CHECK_FALSE (grid.isStill (Delay::timeRight));
    mouse.dragTo (centre.translated (0, -40));
    CHECK (delay.valueOf ("timeRight") > dragged);
    mouse.release();
    ticker->tickNow();
    CHECK (grid.isStill (Delay::timeRight));

    const auto timeCentre = time->getBounds().getCentre();
    mouse.pause();
    mouse.press (timeCentre);
    mouse.dragTo (timeCentre.translated (0, -20));
    delay.set ("sync", 1.0f);
    ticker->tickNow();
    CHECK (time->isShowing());
    CHECK_FALSE (note->isShowing());
    mouse.release();
    ticker->tickNow();
    CHECK_FALSE (time->isShowing());
    CHECK (note->isShowing());
}

TEST_CASE ("A grid its editor shows the values in reads none on its own tick: the editor reads them once a tick for all of them")
{
    SongWithDevice delay (Delay::typeID);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    const auto unlinked = [] (const std::vector<float>& values) { return values[(size_t) Delay::link] < 0.5f; };
    ParameterControls grid (delay.getDevice(), { ParameterEntry (Delay::timeRight).doingSomethingWhile (unlinked) }, 1);
    phazite::test::TestWindow window (grid, grid.getPreferredWidth(), grid.getPreferredHeight());

    // The device linked, which leaves the right side's time doing nothing; the values its editor read say unlinked.
    delay.set ("link", 1.0f);
    std::vector<float> read;

    for (const auto& parameter : Delay::info.parameters)
        read.push_back (parameter.defaultValue);

    read[(size_t) Delay::link] = 0.0f;
    grid.refresh (read);
    CHECK_FALSE (grid.isStill (Delay::timeRight));

    // The grid's own tick reads nothing of the device: it shows what the editor gave it until the editor gives it more.
    ticker->tickNow();
    CHECK_FALSE (grid.isStill (Delay::timeRight));
    read[(size_t) Delay::link] = 1.0f;
    grid.refresh (read);
    CHECK (grid.isStill (Delay::timeRight));
}

TEST_CASE ("A part without a title has no title's row; under tabs, its tab takes its first control's name")
{
    SongWithDevice eq (Equalizer::typeID);
    TestEditor editor (eq.getDevice(), TestEditor::Kind::untitled, false);
    phazite::test::TestWindow window (editor, 600, 600);
    auto& layout = editor.getLayout();
    REQUIRE (layout.getNumParts (0) == 2);
    CHECK (layout.getTitle (0, 0).isEmpty());

    // Stacked: the untitled part at the top of the column, the titled one under its title's row.
    editor.setSize (600, 600);
    REQUIRE_FALSE (layout.usesTabs (0));
    const auto first = layout.getContent (0, 0)->getBounds();
    const auto second = layout.getContent (0, 1)->getBounds();
    CHECK (second.getY() - first.getBottom() > phazite::ui::Space::m);
    TestEditor titled (eq.getDevice(), TestEditor::Kind::plainParts, false);
    phazite::test::TestWindow titledWindow (titled, 600, 600);
    CHECK (first.getY() < titled.getLayout().getContent (0, 0)->getY());

    // Short: under tabs, the untitled part's named by its first control.
    editor.setSize (600, editor.getMinimumHeight());
    REQUIRE (layout.usesTabs (0));
    REQUIRE (layout.getPartTab (0, 0) != nullptr);
    CHECK (layout.getPartTab (0, 0)->getButtonText() == juce::String ("Band 1 On"));
}

TEST_CASE ("An untitled part shown alone is named by the name it gives for that, on its tab, its page and to a screen reader; "
           "without one, by its content's title")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor, picture, knobs, level;
    picture.setTitle ("Picture of it");
    const DeviceLayout::Part picturePart { .content = &picture, .width = 300, .height = 160, .minimumHeight = 120, .grows = true };
    const auto knobsPart = DeviceLayout::Part { .content = &knobs, .width = 120, .height = 100, .minimumHeight = 100 }.withName ("Sweep");
    const auto levelPart = DeviceLayout::Part { .content = &level, .width = 120, .height = 100, .minimumHeight = 100 }.withName ("Output");
    DeviceLayout layout (editor, { { picturePart }, { knobsPart, levelPart } });
    CHECK (knobs.getTitle() == "Sweep"); // what a screen reader says of it
    CHECK (layout.getPartName (0, 0) == "Picture of it");
    CHECK (layout.getPartName (1, 0) == "Sweep");
    CHECK (layout.getPartName (1, 1) == "Output");

    // Narrow and short: a page each, named by their first parts, the second's parts under tabs named by theirs.
    layout.layOut ({ 0, 0, 200, 200 });
    REQUIRE (layout.usesPages());
    REQUIRE (layout.getNumPages() == 2);
    CHECK (layout.getPageName (0) == "Picture of it");
    CHECK (layout.getPageName (1) == "Sweep");
    layout.showPage (1);
    REQUIRE (layout.usesTabs (1));
    REQUIRE (layout.getPartTab (1, 0) != nullptr);
    REQUIRE (layout.getPartTab (1, 1) != nullptr);
    CHECK (layout.getPartTab (1, 0)->getButtonText() == "Sweep");
    CHECK (layout.getPartTab (1, 1)->getButtonText() == "Output");

    // The column named for all it holds: its page says that at once, to a screen reader and in its tooltip too, as wide as
    // the new name, and its tabs still their parts' names.
    namespace layoutWords = phazite::text::ui::devices::deviceLayout;
    layout.setColumnName (1, "Controls");
    CHECK (layout.getPageName (1) == "Controls");
    auto* pageTab = dynamic_cast<phazite::ui::PageTab*> (layout.getPageTab (1));
    REQUIRE (pageTab != nullptr);
    CHECK (pageTab->getButtonText() == "Controls");
    CHECK (pageTab->getTitle() == "Controls");
    CHECK (pageTab->getTooltip() == juce::String (layoutWords::shows (juce::String ("Controls"))));
    REQUIRE (layout.getNumPagesInBar() == 2);
    CHECK (pageTab->getWidth() == pageTab->getIdealWidth());
    CHECK (layout.getPartTab (1, 0)->getButtonText() == "Sweep");

    // A name too long for the bar beside the first page's: the page shown goes into the More tab, which reads as it.
    const juce::String longName ("Everything That Shapes the Sweep and the Output");
    layout.setColumnName (1, longName);
    CHECK_FALSE (pageTab->isVisible());
    REQUIRE (layout.getMoreTab() != nullptr);
    CHECK (layout.getMoreTab()->isVisible());
    CHECK (layout.getMoreTab()->getButtonText() == longName);
    CHECK (layout.getMoreTab()->getTitle() == juce::String (layoutWords::morePagesShowing (longName)));

    // Short again: back in the bar, the More tab gone.
    layout.setColumnName (1, "Controls");
    CHECK (layout.getNumPagesInBar() == 2);
    CHECK_FALSE (layout.getMoreTab()->isVisible());
    CHECK (pageTab->isVisible());
    CHECK (pageTab->getWidth() == pageTab->getIdealWidth());
}

TEST_CASE ("To a screen reader, no two parts an editor shows in one mode are named alike, nor any as a button inside it")
{
    using Contents = std::map<juce::Component*, juce::String>; // each part's content, and its title

    const auto addParts = [] (const DeviceLayout& layout, Contents& contents)
    {
        for (int column = 0; column < layout.getNumColumns(); ++column)
            for (int part = 0; part < layout.getNumParts (column); ++part)
                if (auto* content = layout.getContent (column, part))
                    contents[content] = content->getTitle();
    };

    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        REQUIRE (editor != nullptr);
        auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());

        if (base == nullptr)
        {
            editor = nullptr;
            continue;
        }

        // The parts of each mode's views (every view's, in an editor without modes), with the corner's, which shows in each.
        std::map<int, Contents> byMode;

        for (int view = 0; view < base->getNumViews(); ++view)
            addParts (base->getViewLayout (view), byMode[base->getViewMode (view)]);

        Contents corner;

        if (const auto* cornerLayout = base->getCorner())
            addParts (*cornerLayout, corner);

        for (const auto& mode : byMode)
        {
            CAPTURE (mode.first);
            auto parts = mode.second;
            parts.insert (corner.begin(), corner.end());
            juce::StringArray titles;

            for (const auto& part : parts)
            {
                auto* content = part.first;
                const auto& title = part.second;
                CAPTURE (title);
                CHECK (title.isNotEmpty());
                CHECK_FALSE (titles.contains (title));
                titles.add (title);

                for (const auto* button : phazite::test::findAll<juce::Button> (*content))
                {
                    CHECK (button->getTitle() != title);
                    CHECK (button->getButtonText() != title);
                }
            }
        }

        editor = nullptr; // before its song
    }
}

TEST_CASE ("An untitled part after a picture keeps its column's left edge and its width; only one that stands at the end moves "
           "to the right end")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor, graph, knobs, level;
    DeviceLayout layout (editor,
                         { { { .title = "Graph", .content = &graph, .width = 300, .height = 160, .minimumHeight = 80, .grows = true },
                             { .title = {}, .content = &knobs, .width = 120, .height = 60, .minimumHeight = 60 } } });
    layout.layOut ({ 0, 0, 400, 300 });
    REQUIRE_FALSE (layout.usesTabs (0));
    CHECK (knobs.getX() == graph.getX());
    CHECK (knobs.getWidth() == graph.getWidth());

    // The same column with a part that stands at the end: at the right end, at its own width.
    DeviceLayout atEnd (editor,
                        { { { .title = "Graph", .content = &graph, .width = 300, .height = 160, .minimumHeight = 80, .grows = true },
                            { .title = {}, .content = &level, .width = 120, .height = 60, .minimumHeight = 60, .standsAtEnd = true } } });
    atEnd.layOut ({ 0, 0, 400, 300 });
    REQUIRE_FALSE (atEnd.usesTabs (0));
    CHECK (level.getRight() == graph.getRight());
    CHECK (level.getWidth() == 120);
}

TEST_CASE ("The EQ's editor in the default dock: its graph most of the width, the Output and the Phase at its right, every dot "
           "inside it, the band's row in one row under both")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    SongWithDevice eq (Equalizer::typeID);
    phazite::ui::EqEditor editor (eq.getDevice());
    constexpr int dockWidth = 552, dockHeight = 260;
    REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= 272);
    phazite::test::TestWindow window (editor, dockWidth, std::max (dockHeight, editor.getMinimumHeightAtWidth (dockWidth)));

    // One view, untitled, no pages, no corner of the frame's; the graph taking what the Output and the Phase leave at its
    // right, which stop at its foot, the band's row in one row across the whole width under both.
    CHECK (editor.getNumViews() == 1);
    CHECK (editor.getHeader() == nullptr);
    CHECK (editor.getCorner() == nullptr);
    CHECK_FALSE (editor.getLayout().usesPages());
    CHECK (editor.getLayout().getTitle (0, 0).isEmpty());
    auto& graph = editor.getGraph();
    CHECK (graph.getWidth() >= 400);
    CHECK (graph.getHeight() >= 160);
    CHECK (editor.isBandRowOne());
    CHECK (phazite::test::findCutControls (editor).isEmpty());
    CHECK (phazite::test::findCutWords (editor).isEmpty());
    const auto inEditor = [&editor] (juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    auto* output = editor.findControlForTests ("output");
    REQUIRE (output != nullptr);
    CHECK (output->isShowing());
    CHECK (inEditor (*output).getX() > inEditor (graph).getRight());
    CHECK (inEditor (*output).getRight() <= editor.getWidth());
    CHECK (inEditor (*output).getBottom() <= inEditor (graph).getBottom());
    CHECK (inEditor (editor.getDynamicSwitch()).getY() > inEditor (graph).getBottom());
    CHECK (inEditor (editor.getDynamicSwitch()).getRight() > inEditor (graph).getRight());
    MESSAGE ("The graph " << graph.getWidth() << " by " << graph.getHeight() << " in the default dock");

    // Every dot inside the graph, the last at 20 kHz and the first at 20 Hz too.
    eq.set ("band8Frequency", 20000.0f);
    eq.set ("band1Frequency", 20.0f);
    editor.refresh();
    const auto inside = graph.getLocalBounds().toFloat().reduced (phazite::ui::GraphTint::dotRadius - 0.5f);

    for (int band = 0; band < Equalizer::numBands; ++band)
    {
        CAPTURE (band);
        CHECK (inside.contains (editor.getDotPosition (band)));
    }

    // Wider: the band's row in one row, the graph wider.
    const auto graphAtDock = graph.getBounds();
    editor.setSize (1192, std::max (398, editor.getMinimumHeightAtWidth (1192)));
    CHECK (editor.isBandRowOne());
    CHECK (graph.getWidth() > graphAtDock.getWidth() + 500);
    CHECK (phazite::test::findCutControls (editor).isEmpty());

    // A dynamic band: its Amount and Threshold show, in a row of their own where the row has no room for them, the graph
    // giving up height for it, the editor still within the dock.
    editor.setSize (dockWidth, std::max (dockHeight, editor.getMinimumHeightAtWidth (dockWidth)));
    const auto graphHeightBefore = graph.getHeight();
    editor.makeDynamic (2);
    editor.refresh();
    REQUIRE (editor.showsDynamicKnobs());
    CHECK (editor.getMinimumHeightAtWidth (dockWidth) <= 272);
    editor.setSize (dockWidth, std::max (dockHeight, editor.getMinimumHeightAtWidth (dockWidth)));
    CHECK (phazite::test::findCutControls (editor).isEmpty());
    CHECK (graph.getHeight() <= graphHeightBefore);
    MESSAGE ("The graph " << graph.getWidth() << " by " << graph.getHeight() << " in the default dock, the band dynamic");

    auto narrowest = dockWidth;

    while (narrowest > 300 && ! editor.hasDynamicRowOfItsOwn())
    {
        --narrowest;
        editor.setSize (narrowest, std::max (dockHeight, editor.getMinimumHeightAtWidth (narrowest)));
    }

    REQUIRE (editor.hasDynamicRowOfItsOwn());
    const auto graphWithRow = graph.getHeight();
    eq.set ("band3Dynamic", 0.0f);
    editor.refresh();
    CHECK_FALSE (editor.showsDynamicKnobs());
    CHECK (graph.getHeight() > graphWithRow);
    MESSAGE ("The Dynamic's knobs in a row of their own below " << narrowest + 1 << " pixels");

    // At 552 by 272, the pictures' dock: the graph with the Dynamic off and on.
    editor.setSize (dockWidth, 272);
    MESSAGE ("At 552 by 272 the graph " << graph.getWidth() << " by " << graph.getHeight());
    editor.makeDynamic (2);
    editor.refresh();
    MESSAGE ("At 552 by 272, the band dynamic, the graph " << graph.getWidth() << " by " << graph.getHeight());
    CHECK (phazite::test::findCutControls (editor).joinIntoString (", ") == juce::String());

    // At a third of the dock, too narrow for the graph and the Output side by side: the graph across the whole width, the
    // Output and the Phase under it, over the band's row, nothing cut.
    constexpr int third = dockWidth / 3;
    eq.set ("band3Dynamic", 0.0f);
    editor.refresh();
    editor.setSize (third, dockHeight);
    CHECK (graph.getHeight() > 0);
    MESSAGE ("At a third of the dock by " << dockHeight << ", the graph " << graph.getWidth() << " by " << graph.getHeight());
    editor.setSize (third, editor.getMinimumHeightAtWidth (third));
    CHECK (inEditor (*output).getY() > inEditor (graph).getBottom());
    CHECK (inEditor (*output).getBottom() <= inEditor (editor.getDynamicSwitch()).getY());
    CHECK (phazite::test::findCutControls (editor).joinIntoString (", ") == juce::String());
    phazite::test::checkChildrenApart (editor);
}
