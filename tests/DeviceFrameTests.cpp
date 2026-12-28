// SPDX-License-Identifier: AGPL-3.0-or-later
// The frame Phazite's own devices' editors share (src/ui/devices/DeviceEditorBase.h, DeviceLayout.h, ParameterControls.h):
// names and values whole in the dock, a choice shown by its count, a switch as a button, views and their header, the width
// a picture takes, the corner, controls still where they do nothing or sharing a cell, untitled parts, and the EQ on it.

#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/eq/Equalizer.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Devices.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/Controls.h"
#include "ui/components/PictureList.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/EqEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/theme/ButtonRole.h"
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
using phazite::devices::DrumSampler;
using phazite::devices::Equalizer;
using phazite::devices::Motion;
using phazite::devices::Synth;
using phazite::test::forEveryView;
using phazite::test::SongWithDevice;
using phazite::ui::ChoiceButtons;
using phazite::ui::DeviceEditorBase;
using phazite::ui::DeviceLayout;
using phazite::ui::Knob;
using phazite::ui::ParameterControls;
using phazite::ui::ParameterEntry;
using phazite::ui::ParameterSwitch;

// A menu's items' words, each with " (ticked)" after it where it is ticked.
juce::StringArray describeMenu (const juce::PopupMenu& menu)
{
    juce::StringArray items;

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
        items.add (item.getItem().text + (item.getItem().isTicked ? " (ticked)" : ""));

    return items;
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

// The words an editor shows in its grids of controls and its header that don't fit where they are drawn without squeezing:
// a name's or a value's by its words, quoted; a button's, a list's option's or a tab's by its control's title (a list with
// pictures narrower than a list of its names).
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
            if (! box->isShowing())
                continue;

            // A list with pictures at least as wide as a list of its names, its least: there it shows the option chosen's name
            // whole beside its picture where that fits, else its picture alone, the name in its tooltip.
            if (const auto* pictured = dynamic_cast<phazite::ui::PictureList*> (box);
                pictured != nullptr && pictured->getOptionPictures() != nullptr)
            {
                std::vector<juce::String> names;

                for (int item = 0; item < box->getNumItems(); ++item)
                    names.push_back (box->getItemText (item));

                if (box->getWidth() < phazite::ui::PictureList::getWidthFor (names, false))
                    squeezed.addIfNotAlreadyThere (box->getTitle());

                continue;
            }

            auto* label = phazite::test::findAll<juce::Label> (*box).getFirst();

            if (label == nullptr)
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
    // its label; an on/off switch, a PowerSwitch, shows a symbol and no word).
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

    // The names said beside a part's tab or page on purpose, each another control's word for the thing that part is:
    // - On the Multiband's Band page, a band's Sidechain switch, which sends that band's detector to the sidechain, beside
    //   the tab of the Sidechain part, which holds the sidechain's own settings. Both are the owner's word for one idea,
    //   which the page shows together; neither is renamed.
    // - The Sampler's LFO Target list, showing the target it starts on, Pitch, beside the tab of the Pitch part (Transpose
    //   and Fine): the list names what the LFO moves by that part's name.
    // - A slot of the Synth's matrix, showing the source it starts on, Envelope 2, beside that envelope's own tab: the slot
    //   names its source by the envelope's name.
    const std::pair<juce::String, juce::String> exceptions[] = { { "Multiband", "Sidechain (said beside it)" },
                                                                 { "Sampler", "Pitch (said beside it)" },
                                                                 { "Synth", "Envelope 2 (said beside it)" } };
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
                                  for (const auto* where : { "tab ", "page " })
                                      if (phazite::toString (info->name) == exception.first && names.contains (where + exception.second))
                                      {
                                          names.removeString (where + exception.second);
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

TEST_CASE ("At a third of the dock, each editor's pages and tabs show the names given for them: a column's own name on its "
           "page, a part's on a page of its own, an untitled part's name for what it holds, never its first control's")
{
    // In the app's font, whose widths say which parts share a page.
    const phazite::test::AppFontLook look;

    struct Names
    {
        juce::String device;
        std::vector<juce::String> shown, notShown;
    };

    // clang-format off
    const Names devicesNames[] = {
        { "Motion", { "page Graph", "page Sweep", "page Tone" }, { "Rate", "Feedback", "Chorus copies", "Character" } },
        { "Reverb", { "page Tail", "page Space", "page Tone" }, { "Character", "Damping", "Source" } },
        { "Delay", { "page Echoes", "page Repeats", "page Options" }, { "Time", "Feedback" } },
        { "Compressor", { "page Curve", "page History", "page Controls", "page Dynamics", "tab History", "tab Controls" },
          { "Threshold", "Attack" } },
        { "Stereo", { "page Image", "page Sides", "page Bass", "page Gain" }, { "Width", "Level", "Output" } },
        { "Synth", { "page Osc 1", "page Sub and Noise", "page Osc 2", "page Unison", "page Filter", "page Output", "tab Amp",
                     "tab Envelope 2", "page Matrix", "page Voice" }, {} },
        { "FM", { "page Tracking", "page Pitch Envelope", "page Voice", "page Output" }, {} },
        { "Multiband", { "page Band", "page Sidechain", "page Compression", "page Monitor" }, {} },
        { "Sampler", { "page Pitch", "page Voice", "page Filter Envelope", "page LFO" }, {} },
        { "Time", { "page Graph", "page Controls" }, { "Time", "Loop", "Slice", "Stop", "Note" } },
        { "Saturator", { "page Curve", "page Saturation", "page Options" }, { "Drive", "Level", "Character", "Output" } },
        { "Filter", { "page Response", "page Shape", "page Saturation" }, { "Cutoff", "Slope", "Drive" } },
        { "Age", { "page Deck", "page Machine", "page Artifacts" }, { "Wow", "Hiss" } },
        { "Vocoder", { "page Bands", "page Controls" }, { "Character", "Formant" } },
        { "Pitch", { "page Notes", "page Tuning", "page Timbre", "page Double" }, { "Fine", "Glide", "Formant", "Spread" } },
        { "Drum Sampler", { "page Pad", "page Sound", "page Envelope", "page Playback", "page Filter", "page Output", "page Layers" },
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

    // The Compressor's header among them, which takes rows more and shows its choices as lists there.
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

TEST_CASE ("A choice shows by what it is: a scale as buttons for two or three steps and a stepped knob for more, other words as "
           "buttons where they fit, else a list; a switch a button with its name")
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

    // Four slopes, a scale of four steps (its description says so): a knob that steps through them, a step an arrow key and
    // a notch of the wheel, each one undo step, and its help under the pointer.
    CHECK (Equalizer::info.parameters[(size_t) band (Equalizer::slope)].choicesAreAScale);
    auto* slope = dynamic_cast<Knob*> (grid.findControl (band (Equalizer::slope)));
    REQUIRE (slope != nullptr);
    CHECK (slope->getInterval() == doctest::Approx (1.0));
    CHECK (slope->getMaximum() == doctest::Approx (3.0));
    CHECK (slope->getTitle() == juce::String ("Band 1 Slope"));
    CHECK (slope->getTooltip().isNotEmpty());
    const auto slopeBefore = eq.valueOf ("band1Slope");
    slope->keyPressed (juce::KeyPress (slopeBefore < 3.0f ? juce::KeyPress::upKey : juce::KeyPress::downKey));
    const auto slopeStepped = eq.valueOf ("band1Slope");
    CHECK (std::abs (slopeStepped - slopeBefore) == doctest::Approx (1.0f));
    phazite::test::Mouse wheel (*slope);
    wheel.wheel (slope->getLocalBounds().getCentre(), slopeStepped < 3.0f ? 0.25f : -0.25f);
    const auto slopeWheeled = eq.valueOf ("band1Slope");
    CHECK (std::abs (slopeWheeled - slopeStepped) == doctest::Approx (1.0f));
    CHECK (slopeWheeled == std::round (slopeWheeled));

    // Five placements, words that don't fit three cells side by side: a list.
    CHECK (dynamic_cast<juce::ComboBox*> (grid.findControl (band (Equalizer::placement))) != nullptr);

    // The names drawn: the knobs' and the lists' under them, none for the switch; a value for each knob.
    juce::StringArray texts;

    for (auto* label : phazite::test::findAll<juce::Label> (grid))
        if (label->isShowing() && dynamic_cast<juce::ComboBox*> (label->getParentComponent()) == nullptr)
            texts.add (label->getText());

    CHECK (texts.contains ("Band 1 Slope"));
    CHECK (texts.contains ("Band 1 Type"));
    CHECK (texts.contains ("Band 1 Frequency"));
    CHECK_FALSE (texts.contains ("Band 1 On"));
    CHECK (texts.size() == 6); // four names and the slope's and the frequency's values
    CHECK (findSqueezed (grid).isEmpty());

    // An entry may ask for another way: the slopes as a list, the placements as buttons.
    ParameterControls asked (eq.getDevice(),
                             { ParameterEntry (band (Equalizer::slope)).showAs (ParameterEntry::Shown::list),
                               ParameterEntry (band (Equalizer::placement)).showAs (ParameterEntry::Shown::buttons) },
                             3);
    CHECK (dynamic_cast<juce::ComboBox*> (asked.findControl (band (Equalizer::slope))) != nullptr);
    CHECK (dynamic_cast<ChoiceButtons*> (asked.findControl (band (Equalizer::placement))) != nullptr);

    // A scale of two steps (the Synth's filter slopes): two buttons; two words that fit (the Drum Sampler's Trigger and
    // Gate): two buttons; Motion's eight voices, a scale: a knob that steps through them; three modes too long for three
    // cells: a list.
    SongWithDevice synth (Synth::typeID);
    ParameterControls slopes (synth.getDevice(), { ParameterEntry (Synth::filterSlope) }, 3);
    auto* slopeButtons = dynamic_cast<ChoiceButtons*> (slopes.findControl (Synth::filterSlope));
    REQUIRE (slopeButtons != nullptr);
    CHECK (slopeButtons->getNumButtons() == 2);
    SongWithDevice drums (DrumSampler::typeID);
    const auto padMode = DrumSampler::getParameterIndex (36, DrumSampler::mode);
    ParameterControls modes (drums.getDevice(), { ParameterEntry (padMode) }, 3);
    auto* modeButtons = dynamic_cast<ChoiceButtons*> (modes.findControl (padMode));
    REQUIRE (modeButtons != nullptr);
    CHECK (modeButtons->getButton (0).getButtonText() == juce::String ("Trigger"));
    CHECK (modeButtons->getButton (1).getButtonText() == juce::String ("Gate"));

    SongWithDevice motion (Motion::typeID);
    ParameterControls voices (motion.getDevice(), { ParameterEntry (Motion::voices), ParameterEntry (Motion::mode) }, 2);
    auto* voicesKnob = dynamic_cast<Knob*> (voices.findControl (Motion::voices));
    REQUIRE (voicesKnob != nullptr);
    CHECK (voicesKnob->getInterval() == doctest::Approx (1.0));
    CHECK (dynamic_cast<juce::ComboBox*> (voices.findControl (Motion::mode)) != nullptr);

    // A grid of no knobs is in short rows: a control and its name's line.
    ParameterControls noKnobs (eq.getDevice(), { ParameterEntry (band (Equalizer::placement)), ParameterEntry (band (Equalizer::type)) },
                               2);
    CHECK (noKnobs.getPreferredHeight() == ParameterControls::getShortRowHeight());
    CHECK (grid.getPreferredHeight() == ParameterControls::getCellHeight (ParameterControls::Size::compact));
}

TEST_CASE ("Main and More: one at a time under a header with a More button, a switch lit while More shows, a toggle button on "
           "then to a screen reader, pressed by a click, Space or Enter; side by side where they fit, the button hidden")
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

    // A switch, not a tab: a toggle button to a screen reader, on exactly while More shows; drawn as a device's switch is.
    CHECK (phazite::ui::getButtonRole (*more) != phazite::ui::ButtonRole::tab);
    CHECK (phazite::ui::getButtonIntent (*more) == phazite::ui::ButtonIntent::toggle);
    const auto handler = static_cast<juce::Component&> (*more).createAccessibilityHandler(); // public as a component's
    REQUIRE (handler != nullptr);
    CHECK (handler->getRole() == juce::AccessibilityRole::toggleButton);
    CHECK (handler->getCurrentState().isCheckable());
    CHECK_FALSE (handler->getCurrentState().isChecked());
    CHECK (more->getTitle() == "More");

    // A click with the mouse, then Space and Enter from the keyboard, each show the other view; the state follows.
    phazite::test::Mouse (*more).click (more->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (1));
    CHECK (handler->getCurrentState().isChecked());
    CHECK (static_cast<juce::Component&> (*more).keyPressed (juce::KeyPress (juce::KeyPress::spaceKey))); // public as a component's
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (0));
    CHECK_FALSE (handler->getCurrentState().isChecked());
    CHECK (static_cast<juce::Component&> (*more).keyPressed (juce::KeyPress (juce::KeyPress::returnKey))); // public as a component's
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (1));
    CHECK (more->getToggleState());
    CHECK (handler->getCurrentState().isChecked());
    more->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (0));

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

TEST_CASE ("An instrument's level stands at its editor's right end while its views show side by side, where that takes none of them "
           "away, and else last in its own view")
{
    // Side by side it stood where its view has it, in the editor's middle: under the drum pads' sweep, or between the Synth's
    // filter and its envelopes (the review of 2026-12-21).
    phazite::test::AppLook look;

    for (const auto& [typeID, parameter] :
         { std::pair { phazite::devices::Synth::typeID, "level" }, std::pair { phazite::devices::FmSynth::typeID, "level" },
           std::pair { phazite::devices::Sampler::typeID, "level" }, std::pair { phazite::devices::DrumSampler::typeID, "output" } })
    {
        CAPTURE (std::string (typeID));
        SongWithDevice song (typeID);
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        auto* base = dynamic_cast<DeviceEditorBase*> (editor.get());
        REQUIRE (base != nullptr);

        // The dock of a 1920 by 1080 window and of a 2560 by 1440 one.
        for (const auto& [width, height] : { std::pair { 1192, 398 }, std::pair { 1832, 560 } })
        {
            CAPTURE (width);
            phazite::test::TestWindow window (*editor, width, height);
            auto apart = 0;

            // The Synth's and the FM's views just fit the first: there a column more would show one view alone, so their level
            // stays in its view, whichever is chosen.
            const auto isTight =
                width == 1192 && (typeID == phazite::devices::Synth::typeID || typeID == phazite::devices::FmSynth::typeID);

            if (isTight)
            {
                forEveryView (*base, [&] { CHECK (base->getCorner() == nullptr); });
                continue;
            }

            forEveryView (*base,
                          [&, parameterID = parameter]
                          {
                              if (! base->areViewsSideBySide())
                                  return;

                              ++apart;
                              auto* level = base->findControlForTests (parameterID);
                              REQUIRE (level != nullptr);
                              REQUIRE (level->isShowing());
                              REQUIRE (base->getCorner() != nullptr);
                              const auto* corner = base->getCorner()->getContent (0, 0);
                              CHECK (corner->isParentOf (level));
                              CHECK (corner->getRight() <= base->getWidth());
                              CHECK (corner->getRight() >= base->getWidth() - phazite::ui::Space::xl);

                              // Every other part that shows stands left of it.
                              for (int view = 0; view < base->getNumViews(); ++view)
                              {
                                  if (! base->isViewShown (view))
                                      continue;

                                  const auto& layout = base->getViewLayout (view);

                                  for (int column = 0; column < layout.getNumColumns(); ++column)
                                      for (int part = 0; part < layout.getNumParts (column); ++part)
                                          if (const auto* content = layout.getContent (column, part); content->isShowing())
                                              CHECK (content->getRight() < corner->getX());
                              }

                              phazite::test::checkChildrenApart (*base);
                          });

            CHECK (apart > 0);
        }

        // A view alone, in the default dock: no corner, and the level on its own view, whole.
        phazite::test::TestWindow window (*editor, 552, 272);
        auto seen = false;

        forEveryView (*base,
                      [&, parameterID = parameter]
                      {
                          CHECK_FALSE (base->areViewsSideBySide());
                          CHECK (base->getCorner() == nullptr);
                          const auto* level = base->findControlForTests (parameterID);
                          seen = seen || (level != nullptr && level->isShowing());
                      });

        CHECK (seen);
        editor = nullptr; // before its song
    }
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

    // Narrow and short: a page each, the second column's parts each a page of its own, as it would show under tabs on its
    // page, named by their parts' names.
    layout.layOut ({ 0, 0, 200, 200 });
    REQUIRE (layout.usesPages());
    REQUIRE (layout.getNumPages() == 3);
    CHECK (layout.getPageName (0) == "Picture of it");
    CHECK (layout.getPageName (1) == "Sweep");
    CHECK (layout.getPageName (2) == "Output");
    layout.showPage (2);
    CHECK_FALSE (layout.usesTabs (1));
    CHECK (level.isVisible());
    CHECK_FALSE (knobs.isVisible());

    // Wide and short: side by side, the second's parts under tabs named by theirs, the part chosen still shown.
    layout.layOut ({ 0, 0, 440, 150 });
    CHECK_FALSE (layout.usesPages());
    REQUIRE (layout.usesTabs (1));
    REQUIRE (layout.getPartTab (1, 0) != nullptr);
    REQUIRE (layout.getPartTab (1, 1) != nullptr);
    CHECK (layout.getPartTab (1, 0)->getButtonText() == "Sweep");
    CHECK (layout.getPartTab (1, 1)->getButtonText() == "Output");
    CHECK (layout.getShownPart (1) == 1);
    CHECK (level.isVisible());
    CHECK_FALSE (knobs.isVisible());

    // And the other way: a part shown in its tab, its page shown as the column splits into pages, and back.
    layout.showPart (1, 0);
    layout.layOut ({ 0, 0, 200, 200 });
    REQUIRE (layout.getNumPages() == 3);
    CHECK (layout.getShownPage() == 1);
    CHECK (knobs.isVisible());
    CHECK_FALSE (level.isVisible());
    layout.layOut ({ 0, 0, 440, 150 });
    CHECK (layout.getShownPart (1) == 0);
    layout.showPart (1, 1);
    layout.layOut ({ 0, 0, 200, 200 });
    CHECK (layout.getShownPage() == 2);
    CHECK (level.isVisible());
    CHECK_FALSE (knobs.isVisible());

    // Narrow and taller: a page each column, the second's named by its first part, the page of the part chosen shown.
    layout.layOut ({ 0, 0, 200, 260 });
    REQUIRE (layout.getNumPages() == 2);
    CHECK (layout.getPageName (1) == "Sweep");
    CHECK (layout.getShownPage() == 1);
    CHECK_FALSE (layout.usesTabs (1));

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

    // A name too long for the bar beside the first page's: the page shown keeps its tab, lit, before the More button at the
    // bar's end, whose menu holds the first page.
    const juce::String longName ("Everything That Shapes the Sweep and the Output");
    layout.setColumnName (1, longName);
    CHECK (pageTab->isVisible());
    CHECK (pageTab->getToggleState());
    CHECK_FALSE (layout.getPageTab (0)->isVisible());
    REQUIRE (layout.getMorePagesButton() != nullptr);
    CHECK (layout.getMorePagesButton()->isVisible());
    CHECK (pageTab->getRight() <= layout.getMorePagesButton()->getX());
    CHECK (layout.getMorePagesButton()->getRight() == 200);
    CHECK (describeMenu (layout.getMorePagesMenu()) == juce::StringArray { "Picture of it" });

    // Short again: back in the bar, the More button gone.
    layout.setColumnName (1, "Controls");
    CHECK (layout.getNumPagesInBar() == 2);
    CHECK_FALSE (layout.getMorePagesButton()->isVisible());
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

TEST_CASE ("Every editor shows two rows of tabs at most in every view, page and mode, from the dock's size to a wide window's, "
           "and no views' tabs while every view shows")
{
    // The Synth's Sound at the dock's size once showed the views' tabs, the pages' bar and an oscillator's tabs: three rows.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    // The rows of the frame's tabs that show, by where they stand in the editor: the modes', the views', the pages' bars and
    // the columns' tabs (not an editor's own tabs in its parts, a band's).
    const auto countTabRows = [] (DeviceEditorBase& editor)
    {
        std::set<int> rows;
        const auto add = [&rows, &editor] (const juce::Component* component)
        {
            if (component != nullptr && component->isShowing())
                rows.insert (editor.getLocalArea (component->getParentComponent(), component->getBounds()).getCentreY());
        };

        add (editor.getModeTabs());

        for (int view = 0; view < editor.getNumViews(); ++view)
        {
            add (editor.getViewTab (view));
            const auto& layout = editor.getViewLayout (view);

            for (int page = 0; page < layout.getNumPages(); ++page)
                add (layout.getPageTab (page));

            for (int column = 0; column < layout.getNumColumns(); ++column)
                for (int part = 0; part < layout.getNumParts (column); ++part)
                    add (layout.getPartTab (column, part));
        }

        return (int) rows.size();
    };

    auto allShownSeen = 0;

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

        for (const auto& [width, height] : { std::pair { 552, 272 }, std::pair { 1192, 398 }, std::pair { 1832, 560 } })
        {
            CAPTURE (phazite::toString (info->name).toStdString());
            CAPTURE (width);
            phazite::test::TestWindow window (*editor, width, std::max (height, base->getMinimumHeightAtWidth (width)));

            forEveryView (*base,
                          [&]
                          {
                              CHECK (countTabRows (*base) <= 2);

                              // Every view showing: none of their tabs.
                              auto allShown = base->getNumViews() > 1 && base->getViewTab (0) != nullptr;

                              for (int view = 0; view < base->getNumViews(); ++view)
                                  allShown = allShown && base->isViewShown (view);

                              if (allShown)
                              {
                                  ++allShownSeen;

                                  for (int view = 0; view < base->getNumViews(); ++view)
                                      CHECK_FALSE (base->getViewTab (view)->isShowing());
                              }
                          });
        }

        editor = nullptr; // before its song
    }

    CHECK (allShownSeen > 0); // the Synth's at a wide window's size
}

TEST_CASE ("A column too tall for the height shows its parts side by side in the width to spare, else every part in rows of "
           "reading order, else its parts narrowed side by side, and under tabs only where none fits; the same layout for the "
           "same size, the part chosen kept")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor;
    juce::OwnedArray<juce::Component> contents;
    const auto part = [&contents] (const char* title, int width, int height)
    {
        return DeviceLayout::Part { .title = title,
                                    .content = contents.add (new juce::Component()),
                                    .width = width,
                                    .height = height,
                                    .minimumHeight = height };
    };

    SUBCASE ("Beside the columns, in the width they leave to spare")
    {
        DeviceLayout layout (editor, { { part ("Alpha", 200, 120) }, { part ("Bravo", 100, 100), part ("Charlie", 100, 100) } });
        phazite::test::TestWindow window (editor, 500, 140);
        layout.layOut ({ 0, 0, 500, 140 }); // the second column stacked: 236 tall
        CHECK_FALSE (layout.usesTabs (1));
        CHECK (layout.getPartTab (1, 0)->isVisible() == false);
        CHECK (contents[1]->isVisible());
        CHECK (contents[2]->isVisible());
        CHECK (contents[1]->getY() == contents[2]->getY());
        CHECK (contents[2]->getX() > contents[1]->getRight());
        CHECK (contents[1]->getX() > contents[0]->getRight());
        CHECK (contents[2]->getRight() <= 500);
    }

    SUBCASE ("Narrowed, their controls in more rows, where neither their own widths nor rows fit; never narrower than they wrap "
             "to whole, on a page of their own too")
    {
        // A part of controls 200 wide in one row 60 tall, in two rows from 100 wide, a column of its widest control.
        const auto wrapping = [&part] (const char* title)
        {
            auto made = part (title, 200, 60);
            made.heightsAt = [] (int width) -> DeviceLayout::Part::Heights
            {
                const auto height = width >= 200 ? 60 : 120;
                return { .height = height, .minimum = height, .whole = height };
            };
            made.wrapsTo = 100;
            return made;
        };

        DeviceLayout layout (editor, { { part ("Alpha", 200, 60) }, { wrapping ("Bravo"), wrapping ("Charlie") } });
        phazite::test::TestWindow window (editor, 450, 140);

        // Stacked 164 tall, side by side 412 wide beside Alpha, in rows 164 tall: narrowed, 138 tall each.
        layout.layOut ({ 0, 0, 450, 140 });
        CHECK_FALSE (layout.usesTabs (1));
        CHECK_FALSE (layout.usesPages());
        CHECK (contents[1]->isVisible());
        CHECK (contents[2]->isVisible());
        CHECK (contents[1]->getY() == contents[2]->getY());
        CHECK (contents[1]->getX() > contents[0]->getRight());
        CHECK (contents[2]->getX() > contents[1]->getRight());
        CHECK (contents[1]->getWidth() >= 100);
        CHECK (contents[2]->getWidth() >= 100);
        CHECK (contents[2]->getRight() <= 450);
        CHECK (contents[1]->getHeight() >= 120);

        // Too narrow for two of them at 100 beside Alpha: pages, the second with both of them narrowed side by side (under
        // the pages' bar, 144 tall).
        layout.layOut ({ 0, 0, 400, 170 });
        REQUIRE (layout.usesPages());
        CHECK (layout.getNumPages() == 2);
        layout.showPage (1);
        CHECK_FALSE (layout.usesTabs (1));
        CHECK (contents[1]->isVisible());
        CHECK (contents[2]->isVisible());
        CHECK (contents[1]->getY() == contents[2]->getY());
        CHECK (contents[1]->getWidth() >= 100);
        CHECK (contents[2]->getWidth() >= 100);

        // Too narrow for both at 100 on a page: a page each, at its own width.
        layout.layOut ({ 0, 0, 205, 170 });
        REQUIRE (layout.usesPages());
        CHECK (layout.getNumPages() == 3);
        layout.showPage (2);
        CHECK_FALSE (contents[1]->isVisible());
        CHECK (contents[2]->getWidth() == 200);
    }

    // Two columns side by side, the second too tall and too wide to lie flat beside the first.
    DeviceLayout layout (editor,
                         { { part ("Alpha", 200, 60) }, { part ("Bravo", 200, 60), part ("Charlie", 200, 60), part ("Delta", 200, 60) } });
    phazite::test::TestWindow window (editor, 420, 170);

    SUBCASE ("In rows of reading order where only they fit")
    {
        layout.layOut ({ 0, 0, 420, 170 });
        CHECK_FALSE (layout.usesTabs (1));
        CHECK_FALSE (layout.usesPages());

        for (auto* content : contents)
            CHECK (content->isVisible());

        CHECK (contents[0]->getY() == contents[1]->getY()); // Alpha beside Bravo
        CHECK (contents[1]->getX() > contents[0]->getRight());
        CHECK (contents[2]->getY() == contents[3]->getY()); // then Charlie beside Delta
        CHECK (contents[2]->getY() > contents[0]->getBottom());
        CHECK (contents[2]->getX() == contents[0]->getX());
    }

    SUBCASE ("Under tabs where nothing else fits, the part chosen kept as the tabs go and come back")
    {
        layout.layOut ({ 0, 0, 420, 100 });
        REQUIRE (layout.usesTabs (1));
        layout.showPart (1, 2);
        CHECK (contents[3]->isVisible());
        CHECK_FALSE (contents[1]->isVisible());

        layout.layOut ({ 0, 0, 420, 170 });
        CHECK_FALSE (layout.usesTabs (1));
        CHECK (contents[1]->isVisible());

        layout.layOut ({ 0, 0, 420, 100 });
        REQUIRE (layout.usesTabs (1));
        CHECK (layout.getShownPart (1) == 2);
        CHECK (contents[3]->isVisible());
        CHECK_FALSE (contents[1]->isVisible());
        CHECK (layout.getPartTab (1, 2)->getToggleState());
    }

    SUBCASE ("The same layout every time for the same size, whatever came before")
    {
        // What shows where, and which tabs: a layout drawn again must not change, or it flickers.
        const auto describe = [&layout, &contents]
        {
            juce::StringArray placed;

            for (auto* content : contents)
                placed.add (content->isVisible() ? content->getBounds().toString() : "hidden");

            for (int p = 0; p < layout.getNumParts (1); ++p)
                placed.add (layout.getPartTab (1, p)->isVisible() ? layout.getPartTab (1, p)->getBounds().toString() : "no tab");

            return placed.joinIntoString ("; ");
        };

        for (const auto& area : { juce::Rectangle<int> (0, 0, 420, 170), juce::Rectangle<int> (0, 0, 420, 100),
                                  juce::Rectangle<int> (0, 0, 220, 170), juce::Rectangle<int> (0, 0, 700, 300) })
        {
            CAPTURE (area.toString());
            layout.layOut (area);
            const auto first = describe();
            layout.layOut (area);
            CHECK (describe() == first);
            layout.layOut ({ 0, 0, 300, 120 });
            layout.layOut (area);
            CHECK (describe() == first);
        }
    }
}

TEST_CASE ("On a page, a column that would show under tabs shows its parts on pages of their own instead, as many side by side "
           "on each as fit, named by them; a page's More button's menu lists the pages whose tabs don't show")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor;
    juce::OwnedArray<juce::Component> contents;
    const auto part = [&contents] (const char* title, int width, int height)
    {
        return DeviceLayout::Part { .title = title,
                                    .content = contents.add (new juce::Component()),
                                    .width = width,
                                    .height = height,
                                    .minimumHeight = height };
    };

    DeviceLayout layout (
        editor, { { part ("Alpha", 240, 100) }, { part ("Bravo", 110, 100), part ("Charlie", 110, 100), part ("Delta", 110, 100) } });
    phazite::test::TestWindow window (editor, 240, 150);
    layout.layOut ({ 0, 0, 240, 150 });
    REQUIRE (layout.usesPages());
    CHECK (layout.getNumPages() == 3);
    CHECK (layout.getPageName (0) == "Alpha");
    CHECK (layout.getPageName (1) == juce::String ("Bravo") + phazite::text::ui::devices::deviceLayout::pageNamesSeparator + "Charlie");
    CHECK (layout.getPageName (2) == "Delta");

    for (int page = 0; page < layout.getNumPages(); ++page)
    {
        CAPTURE (page);
        layout.showPage (page);
        CHECK_FALSE (layout.usesTabs (1));

        for (int p = 0; p < layout.getNumParts (1); ++p)
            CHECK_FALSE (layout.getPartTab (1, p)->isVisible());
    }

    layout.showPage (1);
    CHECK (contents[1]->isVisible());
    CHECK (contents[2]->isVisible());
    CHECK_FALSE (contents[3]->isVisible());
    CHECK (contents[1]->getY() == contents[2]->getY());

    // Too narrow for every page's tab: the page shown is a lit tab, the rest in the button's menu.
    layout.showPage (2);
    layout.layOut ({ 0, 0, 120, 150 });
    REQUIRE (layout.usesPages());
    auto* more = layout.getMorePagesButton();
    REQUIRE (more != nullptr);
    const auto shown = layout.getShownPage();
    CHECK (layout.getPageName (shown) == "Delta");
    CHECK (layout.getPageTab (shown)->isVisible());
    CHECK (layout.getPageTab (shown)->getToggleState());

    REQUIRE (more->isVisible());
    juce::StringArray hidden;

    for (int page = 0; page < layout.getNumPages(); ++page)
    {
        CHECK ((page == shown || layout.getPageTab (page)->isVisible() == (page < layout.getNumPagesInBar())));

        if (! layout.getPageTab (page)->isVisible())
            hidden.add (layout.getPageName (page));
    }

    CHECK_FALSE (hidden.isEmpty());
    CHECK (describeMenu (layout.getMorePagesMenu()) == hidden);
}

TEST_CASE ("Under tabs, no switch stands in a tab: the shown part's switch alone shows, at the right end of the tabs' row")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor;
    juce::OwnedArray<juce::Component> contents;
    juce::OwnedArray<juce::TextButton> switches;
    std::vector<DeviceLayout::Part> parts;

    for (const auto* title : { "Alpha", "Bravo", "Charlie" })
    {
        auto* partSwitch = switches.add (new juce::TextButton());
        partSwitch->setClickingTogglesState (true);
        parts.push_back ({ .title = title,
                           .content = contents.add (new juce::Component()),
                           .width = 200,
                           .height = 100,
                           .minimumHeight = 100,
                           .titleSwitch = partSwitch });
    }

    DeviceLayout layout (editor, { parts });
    phazite::test::TestWindow window (editor, 200, 140);
    layout.layOut ({ 0, 0, 200, 140 });
    REQUIRE (layout.usesTabs (0));

    for (int shown = 0; shown < 3; ++shown)
    {
        CAPTURE (shown);
        layout.showPart (0, shown);

        for (int p = 0; p < 3; ++p)
        {
            CAPTURE (p);
            auto* partSwitch = switches[p];
            CHECK (partSwitch->getParentComponent() == &editor);
            CHECK (partSwitch->isVisible() == (p == shown));

            for (int t = 0; t < 3; ++t)
                if (partSwitch->isVisible() && layout.getPartTab (0, t)->isVisible())
                    CHECK_FALSE (partSwitch->getBounds().intersects (layout.getPartTab (0, t)->getBounds()));
        }

        const auto& shownSwitch = *switches[shown];
        CHECK (shownSwitch.getRight() <= 200);
        CHECK (shownSwitch.getBounds().getCentreY() == layout.getPartTab (0, 0)->getBounds().getCentreY());
        CHECK (shownSwitch.getX() >= layout.getPartTab (0, 2)->getRight());
    }

    // Off, its tab says so, faint, while another part shows.
    switches[1]->setToggleState (false, juce::sendNotificationSync);
    switches[0]->setToggleState (true, juce::sendNotificationSync);
    CHECK (layout.isPartOff (0, 1));
    CHECK_FALSE (layout.isPartOff (0, 0));
}

TEST_CASE ("In a stack, a part that stands at the end stands in the room the part before it leaves at its last row's right, in "
           "front of it, in the column of the cell it gives; the part before taking the column's height")
{
    using phazite::ui::DeviceLayout;

    // The room's width and height, and the cell's left and width in it, as the part before declares them; where it stands
    // then, left of the part's content's right edge (none where it doesn't fit there).
    struct Case
    {
        int roomWidth, roomHeight, cellX, cellWidth, fromRight;
    };

    for (const auto& c : { Case { 100, 60, 200, 80, 90 },  // centred under the cell's column
                           Case { 100, 60, 260, 40, 60 },  // the cell's centre too far right: kept inside the room
                           Case { 100, 70, 0, 0, 80 },     // no cell: centred in the room
                           Case { 30, 60, 270, 30, 0 },    // too narrow
                           Case { 100, 40, 200, 80, 0 } }) // too short
    {
        CAPTURE (c.roomWidth);
        CAPTURE (c.roomHeight);
        CAPTURE (c.cellX);
        juce::Component editor, controls, level;
        DeviceLayout::Part part { .title = "Alpha",
                                  .content = &controls,
                                  .width = 300,
                                  .height = 150,
                                  .minimumHeight = 100,
                                  .grows = true };

        // None where shorter (more rows).
        part.freeAtEnd = [c] (int width, int height) -> DeviceLayout::EndRoom
        {
            if (height < 250)
                return {};

            const juce::Rectangle<int> room (width - c.roomWidth, height - c.roomHeight, c.roomWidth, c.roomHeight);
            return { room, juce::Rectangle<int> (c.cellX, room.getY(), c.cellWidth, room.getHeight()) };
        };

        DeviceLayout::Part end { .content = &level, .width = 60, .height = 60, .minimumHeight = 60 };
        end.standsAtEnd = true;
        DeviceLayout layout (editor, { { part, end.withName ("Output") } });
        editor.setSize (300, 300);
        layout.layOut ({ 0, 0, 300, 300 });
        REQUIRE_FALSE (layout.usesTabs (0));
        REQUIRE (controls.isVisible());
        REQUIRE (level.isVisible());

        // A child of the editor, as every part is, whether or not it stands in the room.
        CHECK (level.getParentComponent() == &editor);
        phazite::test::checkChildrenApart (editor, layout.getPartsInCorners());

        if (c.fromRight > 0)
        {
            // In the room, in front of the part before it; that part down to the column's foot.
            const auto corners = layout.getPartsInCorners();
            REQUIRE (corners.size() == 1);
            CHECK (corners.front().front == &level);
            CHECK (corners.front().host == &controls);
            const auto room =
                juce::Rectangle<int> (controls.getRight() - c.roomWidth, controls.getBottom() - c.roomHeight, c.roomWidth, c.roomHeight);
            CHECK (corners.front().room == room);
            CHECK (controls.getBottom() == 300);
            CHECK (level.getBounds()
                   == juce::Rectangle<int> (60, 60).withCentre (room.getCentre()).withX (controls.getRight() - c.fromRight));
            CHECK (editor.getIndexOfChildComponent (&level) > editor.getIndexOfChildComponent (&controls));

            // Laid out again where its last row has no room: under that part, and no part in another's room.
            layout.layOut ({ 0, 0, 300, 300 });
            CHECK (layout.getPartsInCorners().size() == 1);
            layout.layOut ({ 0, 0, 300, 240 });
            CHECK (layout.getPartsInCorners().empty());
            CHECK (level.getY() >= controls.getBottom());
            phazite::test::checkChildrenApart (editor, layout.getPartsInCorners());
        }
        else
        {
            // Its last row has no room for it: under that part, at the column's right end, at its own width.
            CHECK (layout.getPartsInCorners().empty());
            CHECK (level.getY() >= controls.getBottom());
            CHECK (level.getRight() == 300);
            CHECK (level.getWidth() == 60);
        }
    }
}

TEST_CASE ("Under tabs, a part's title control sits in the tabs' row where it has room there, else on a row of its own, and "
           "never over its switch")
{
    using phazite::ui::DeviceLayout;

    // A control that fits beside the tabs at their names' widths and the switch, and one too wide for that.
    for (const auto controlWidth : { 80, 240 })
    {
        CAPTURE (controlWidth);
        juce::Component editor, control;
        juce::OwnedArray<juce::Component> contents;
        juce::OwnedArray<juce::TextButton> switches;
        std::vector<DeviceLayout::Part> parts;

        for (const auto* title : { "Alpha", "Bravo", "Charlie" })
        {
            auto* partSwitch = switches.add (new juce::TextButton());
            partSwitch->setClickingTogglesState (true);
            parts.push_back ({ .title = title,
                               .content = contents.add (new juce::Component()),
                               .width = 300,
                               .height = 100,
                               .minimumHeight = 100,
                               .titleSwitch = partSwitch });
        }

        parts.front().titleControl = &control;
        parts.front().titleControlWidth = controlWidth;
        DeviceLayout layout (editor, { parts });
        phazite::test::TestWindow window (editor, 300, 200);
        layout.layOut ({ 0, 0, 300, 200 });
        REQUIRE (layout.usesTabs (0));
        layout.showPart (0, 0);
        REQUIRE (control.isVisible());
        REQUIRE (switches[0]->isVisible());
        const auto tabs = layout.getPartTab (0, 0)->getBounds().getUnion (layout.getPartTab (0, 2)->getBounds());

        CHECK_FALSE (control.getBounds().intersects (switches[0]->getBounds()));
        CHECK_FALSE (control.getBounds().intersects (tabs));
        CHECK (control.getRight() <= 300);
        CHECK_FALSE (contents[0]->getBounds().intersects (control.getBounds()));

        if (controlWidth == 80)
        {
            // Room: in the tabs' row, after them, before the switch.
            CHECK (control.getBounds().getCentreY() == tabs.getCentreY());
            CHECK (control.getX() >= tabs.getRight());
            CHECK (control.getRight() <= switches[0]->getX());
        }
        else
        {
            // None: on a row of its own, under the tabs, over its part.
            CHECK (control.getY() >= tabs.getBottom());
            CHECK (control.getBottom() <= contents[0]->getY());
        }

        // Another part shown: the control hidden with its part.
        layout.showPart (0, 1);
        CHECK_FALSE (control.isVisible());
    }
}
