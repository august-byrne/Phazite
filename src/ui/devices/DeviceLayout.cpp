// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceLayout.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace componentWords = ::phazite::text::ui::components; // the tool row's More, which the pages' More button is named as

namespace
{
    constexpr int partGap = Space::s, columnGap = DeviceLayout::columnGap;
    constexpr int tabBarHeight = 22;

    // How the pages' and the views' tabs look.
    constexpr TabLook pageTabLook { .pillHeight = TabTint::pagePillHeight, .textSize = TextSize::small, .ellipsis = true };

    // A part's height and its least at the width it is given: its own, unless it wraps narrower than its width, or takes
    // what width there is.
    DeviceLayout::Part::Heights getHeightsAt (const DeviceLayout::Part& part, int width)
    {
        if (part.heightsAt != nullptr && (width < part.width || part.takesWidth))
            return part.heightsAt (width);

        return { part.height, part.minimumHeight };
    }

    // A part's title's row: none for one without a title.
    int getTitleHeight (const DeviceLayout::Part& part)
    {
        return part.title.isEmpty() ? 0 : DeviceLayout::titleHeight;
    }

    // A part's title as drawn, and how wide its words are.
    juce::FontOptions getTitleFont()
    {
        return DeviceLayout::getTitleFont();
    }

    int getTitleWordsWidth (const juce::String& title)
    {
        return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (getTitleFont(), title)));
    }

    // What names a part where it shows alone, on its tab or its page: its title, or untitled, its name, or its content's title.
    juce::String getNameAlone (const DeviceLayout::Part& part)
    {
        if (part.title.isNotEmpty())
            return part.title;

        if (part.name.isNotEmpty() || part.content == nullptr)
            return part.name;

        return part.content->getTitle();
    }

    // The words of a part's tabs (paintTab()), and of a note in their row, and how wide some are.
    juce::Font getTabFont()
    {
        return TabLook { .textSize = TextSize::small }.getFont();
    }

    int getTabWordsWidth (const juce::String& words)
    {
        return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (getTabFont(), words)));
    }

    // A part's tab in a row with its name whole: its words, and a margin each side.
    int getTabWidth (const DeviceLayout::Part& part)
    {
        return getTabWordsWidth (getNameAlone (part)) + 2 * Space::s;
    }

    // A part's tab, where its column shows its parts one at a time: a page tab (paintTab()) of a row above the part, its line
    // along its foot, on the part's side; a click shows its part, and does nothing else. A part that can be switched off has
    // its name faint while it is off; its switch stands at the row's right end while it shows (DeviceLayout::placeTabs()).
    class PartTab : public juce::TextButton
    {
    public:
        PartTab (const juce::String& name, juce::Button* switchOfPart)
            : juce::TextButton (name),
              partSwitch (switchOfPart)
        {
            setButtonRole (*this, ButtonRole::tab);
            setTitle (name);
            setTooltip (words::deviceLayout::shows (name));
        }

        bool isPartOff() const { return partSwitch != nullptr && ! partSwitch->getToggleState(); }

        // Its part faint as what it shows does nothing (DeviceLayout::setPartFaint()), as while it is off.
        void setFaint (bool isFaint)
        {
            if (std::exchange (faint, isFaint) != isFaint)
                repaint();
        }

        // Its part's title changed: its name, and its tooltip where no note explains it.
        void rename (const juce::String& name)
        {
            setButtonText (name);
            setTitle (name);

            if (! noted)
                setTooltip (words::deviceLayout::shows (name));
        }

        // A part noted (DeviceLayout::setPartNote()): its name faint, its tooltip the note's explanation; or not.
        void setNoted (bool isNoted, const juce::String& explanation)
        {
            setTooltip (isNoted && explanation.isNotEmpty() ? explanation : juce::String (words::deviceLayout::shows (getButtonText())));

            if (std::exchange (noted, isNoted) != isNoted)
                repaint();
        }

        void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
        {
            const TabLook look { .pillHeight = (float) getHeight(),
                                 .textSize = TextSize::small,
                                 .ellipsis = true,
                                 .nameAlpha = isPartOff() || noted || faint ? SwitchTint::partOff : 1.0f };
            paintTab (g, *this, getLocalBounds().toFloat(), getToggleState(), isMouseOver, isMouseDown, look);
        }

    private:
        juce::Component::SafePointer<juce::Button> partSwitch;
        bool noted = false, faint = false;
    };

    // The pages' bar's More button, at its end, which opens the menu of the pages whose tabs don't show: as a view's tools'
    // More button (ToolRow.h), quiet, three dots. The arrows move the keyboard focus along the bar, and Space opens its menu,
    // as Enter does.
    class MorePagesButton : public IconButton
    {
    public:
        MorePagesButton()
            : IconButton (componentWords::toolRow::more, Icon::moreActions)
        {
            setButtonIntent (*this, ButtonIntent::open);
            setQuiet (true);
            setTooltip (words::deviceLayout::tooltips::morePagesThoseWhose);
            setWantsKeyboardFocus (true);
            setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were: Space still plays
        }

        std::function<void (int)> onArrow; // -1 left, 1 right

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.isKeyCode (juce::KeyPress::leftKey) || key.isKeyCode (juce::KeyPress::rightKey))
            {
                if (onArrow != nullptr)
                    onArrow (key.isKeyCode (juce::KeyPress::leftKey) ? -1 : 1);

                return true;
            }

            if (key.isKeyCode (juce::KeyPress::spaceKey))
            {
                triggerClick();
                return true;
            }

            return IconButton::keyPressed (key);
        }
    };

    // Shares an amount out among rows by each one's weight, the rounding's rest to the last with any, so that they add up to
    // it exactly; returns what was given.
    int shareOut (std::vector<int>& heights, int amount, const std::function<juce::int64 (size_t)>& weightOf)
    {
        juce::int64 total = 0;
        auto last = heights.size();

        for (size_t r = 0; r < heights.size(); ++r)
            if (const auto weight = weightOf (r); weight > 0)
            {
                total += weight;
                last = r;
            }

        if (total == 0 || amount == 0)
            return 0;

        auto given = 0;

        for (size_t r = 0; r < heights.size(); ++r)
            if (const auto weight = weightOf (r); weight > 0)
            {
                const auto share = r == last ? amount - given : (int) ((juce::int64) amount * weight / total);
                heights[r] += share;
                given += share;
            }

        return given;
    }

    // Rows one under another in a height, each as tall as it wants (first) where they fit, the rows that grow taking what is
    // left over; short of room, the rows that grow giving way first, down to their least (second), then the others.
    std::vector<int> fitRowHeights (const std::vector<std::pair<int, int>>& heights, const std::vector<bool>& grows, int room)
    {
        std::vector<int> rowHeights;
        auto wanted = 0, growing = 0;

        for (size_t r = 0; r < heights.size(); ++r)
        {
            rowHeights.push_back (heights[r].first);
            wanted += (r > 0 ? partGap : 0) + heights[r].first;
            growing += grows[r] ? 1 : 0;
        }

        if (room < wanted)
        {
            const auto slackOf = [&heights, &grows] (bool growingRows)
            {
                return [&heights, &grows, growingRows] (size_t r) -> juce::int64
                { return grows[r] == growingRows ? heights[r].first - heights[r].second : 0; };
            };
            auto shortfall = wanted - room;
            juce::int64 growingSlack = 0;

            for (size_t r = 0; r < heights.size(); ++r)
                growingSlack += slackOf (true) (r);

            const auto fromGrowing = (int) std::min ((juce::int64) shortfall, growingSlack);
            shortfall += shareOut (rowHeights, -fromGrowing, slackOf (true));
            shareOut (rowHeights, -shortfall, slackOf (false));
        }
        else if (room > wanted && growing > 0)
        {
            shareOut (rowHeights, room - wanted, [&grows] (size_t r) -> juce::int64 { return grows[r] ? 1 : 0; });
        }

        return rowHeights;
    }

    // What is to spare of a width beyond widths side by side to those that take width, shared alike; then none wider than
    // what is left of the width.
    void giveToTakers (std::vector<int>& widths, const std::vector<bool>& takes, int width)
    {
        std::vector<size_t> taking;
        auto used = 0;

        for (size_t n = 0; n < widths.size(); ++n)
        {
            used += (n > 0 ? columnGap : 0) + widths[n];

            if (takes[n])
                taking.push_back (n);
        }

        if (width > used && ! taking.empty())
        {
            const auto extra = width - used;

            for (size_t t = 0; t < taking.size(); ++t)
                widths[taking[t]] += extra / (int) taking.size() + (t < (size_t) (extra % (int) taking.size()) ? 1 : 0);
        }
    }

    // The least width a part narrows to beside others (a graph's), else its own.
    int getLeastWidth (const DeviceLayout::Part& part)
    {
        return part.minimumWidth > 0 ? std::min (part.minimumWidth, part.width) : part.width;
    }

    // Whether a part fits a height at a width, under its title: narrower than its own, with every name and value whole.
    bool fitsAt (const DeviceLayout::Part& part, int width, int height)
    {
        const auto heights = getHeightsAt (part, width);
        return getTitleHeight (part) + (width < part.width ? std::max (heights.minimum, heights.whole) : heights.minimum) <= height;
    }

    // The least width a part narrows to beside others in a height: a graph's least, or where it wraps (controls in more rows,
    // Part::wrapsTo), the narrowest at which it still fits the height whole; its least where it doesn't fit even so.
    int findNarrowestPartWidth (const DeviceLayout::Part& part, int height)
    {
        const auto least = getLeastWidth (part);

        if (part.heightsAt == nullptr || part.wrapsTo <= 0 || part.wrapsTo >= least || part.minimumWidth > 0 || part.takesWidth
            || ! fitsAt (part, least, height))
            return least;

        auto low = part.wrapsTo, high = least;

        while (low < high)
        {
            const auto middle = (low + high) / 2;

            if (fitsAt (part, middle, height))
                high = middle;
            else
                low = middle + 1;
        }

        return high;
    }

    void fitWithin (std::vector<int>& widths, int width)
    {
        auto left = width;

        for (size_t n = 0; n < widths.size(); ++n)
        {
            left -= n > 0 ? columnGap : 0;
            widths[n] = std::clamp (widths[n], 0, std::max (0, left));
            left -= widths[n];
        }
    }

    // A part's switch heard as it switches (a click, an undo, automation as the ticker brings it up to date): its title or
    // tab shows it.
    struct SwitchWatch : private juce::Value::Listener
    {
        SwitchWatch (juce::Button& button, std::function<void()> switched)
            : state (button.getToggleStateValue()), // the button's own, not the song's: the same value, shared
              onSwitched (std::move (switched))
        {
            state.addListener (this);
        }

        ~SwitchWatch() override { state.removeListener (this); }

    private:
        juce::Value state;
        std::function<void()> onSwitched;

        void valueChanged (juce::Value&) override { onSwitched(); }
    };
} // namespace

struct DeviceLayout::ColumnState
{
    juce::OwnedArray<PartTab> tabs;
    std::vector<std::unique_ptr<SwitchWatch>> switchWatches;
    std::vector<juce::Rectangle<int>> titles;    // the parts' titles, while stacked
    juce::Rectangle<int> area;                   // none while its page doesn't show
    juce::String name;                           // its page's, where it leads one
    std::vector<juce::String> notes;             // after the parts' titles (setPartNote())
    std::vector<bool> faint;                     // the parts whose titles show faint as what they show does nothing
    std::vector<juce::Rectangle<int>> noteAreas; // where a note follows its part's title's words, while titled and it takes notes
    juce::Rectangle<int> tabNote;                // the shown part's note in the tabs' row, where it has room there
    int tabNotePart = -1;                        // and which part's it is
    bool takesNotes = false;                     // its parts may have notes (setTakesNotes()): its tabs at their names' widths
    std::vector<juce::Rectangle<int>> spread;    // its parts' areas, while they show side by side or in rows of parts
    std::vector<bool> spreadLeads;               // in rows of parts (placeFlowWhereFits()): each area's, whether it leads its row
    size_t tabsFrom = 0;                         // the first part under its tabs: those before it show under their titles
    int shown = 0;
    bool tabbed = false, spreads = false;
    bool leads = false;               // first in its row or on its page: no line before it
    bool pinned = false;              // leads every page
    bool onlyWhereRoom = false;       // pinned only where the others fit beside it (setPinnedWhereRoom())
    std::optional<InCorner> inCorner; // its last part, where it stands in the room the part before it leaves (placeStack())
};

DeviceLayout::DeviceLayout (juce::Component& e, std::vector<Column> c)
    : editor (e),
      columns (std::move (c))
{
    static int nextRadioGroup = 0x5e7a0000;

    for (size_t i = 0; i < columns.size(); ++i)
    {
        auto state = std::make_unique<ColumnState>();
        const auto group = ++nextRadioGroup;

        for (size_t p = 0; p < columns[i].size(); ++p)
        {
            auto& part = columns[i][p];

            // Its title, or untitled its name, names what it shows, for screen readers, where it has no title of its own.
            if (part.content != nullptr)
            {
                if (part.content->getTitle().isEmpty())
                    part.content->setTitle (part.title.isNotEmpty() ? part.title : part.name);

                editor.addAndMakeVisible (part.content);
            }

            auto* partSwitch = dynamic_cast<juce::Button*> (part.titleSwitch);
            jassert ((partSwitch == nullptr) == (part.titleSwitch == nullptr)); // a switch is a button

            if (part.titleSwitch != nullptr)
                editor.addChildComponent (part.titleSwitch);

            if (part.titleControl != nullptr)
                editor.addChildComponent (part.titleControl);

            // As it switches, its title, or its tab, faint or not.
            if (partSwitch != nullptr)
                state->switchWatches.push_back (std::make_unique<SwitchWatch> (*partSwitch,
                                                                               [this, column = i, index = p]
                                                                               {
                                                                                   const auto& switched = *states[column];

                                                                                   if (index < switched.titles.size())
                                                                                       editor.repaint (switched.titles[index]);

                                                                                   if (auto* tab = switched.tabs[(int) index])
                                                                                       tab->repaint();
                                                                               }));

            // Tabs only for a column of several parts.
            if (columns[i].size() > 1)
            {
                auto* tab = state->tabs.add (new PartTab (getNameAlone (part), partSwitch));
                tab->setClickingTogglesState (true);
                tab->setRadioGroupId (group);
                tab->setToggleState (p == 0, juce::dontSendNotification);
                tab->onClick = [this, column = (int) i, index = (int) p] { showPart (column, index); };
                editor.addChildComponent (tab);
            }
        }

        state->notes.resize (columns[i].size());
        state->faint.resize (columns[i].size());
        state->noteAreas.resize (columns[i].size());
        states.push_back (std::move (state));
    }

    // The pages' More button, which shows as the bar runs out of room.
    auto more = std::make_unique<MorePagesButton>();
    more->onClick = [this] { showMorePagesMenu(); };
    more->onArrow = [this, button = more.get()] (int step) { moveFocusAlongBar (*button, step); };
    editor.addChildComponent (*more);
    moreButton = std::move (more);
}

DeviceLayout::~DeviceLayout() = default;

bool DeviceLayout::spreads (size_t column) const
{
    return states[column]->spreads;
}

bool DeviceLayout::takesWidth (size_t column) const
{
    return std::any_of (columns[column].begin(), columns[column].end(), [] (const Part& part) { return part.takesWidth; });
}

bool DeviceLayout::takesWidth() const
{
    for (size_t i = 0; i < columns.size(); ++i)
        if (takesWidth (i))
            return true;

    return false;
}

void DeviceLayout::setSpreads (int column)
{
    if (! juce::isPositiveAndBelow (column, (int) columns.size()) || columns[(size_t) column].size() < 2)
        return;

    states[(size_t) column]->spreads = true;
}

void DeviceLayout::setPartNote (int column, int part, const juce::String& note, const juce::String& explanation)
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return;

    auto& state = *states[(size_t) column];
    jassert (state.takesNotes); // declared before it is laid out (setTakesNotes()), so that its tabs never move for a note

    if (state.notes[(size_t) part] == note)
        return;

    state.notes[(size_t) part] = note;

    if (auto* tab = state.tabs[part])
        tab->setNoted (note.isNotEmpty(), explanation);

    // Under tabs, the word in their row, which may now take the room after them (and the tabs their names' widths).
    if (state.tabbed)
    {
        placeAgain (column);
        editor.repaint (state.area);
    }
    else if ((size_t) part < state.titles.size())
    {
        editor.repaint (state.titles[(size_t) part]);
    }
}

void DeviceLayout::setPartTitle (int column, int part, const juce::String& title)
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return;

    auto& changed = columns[(size_t) column][(size_t) part];

    if (changed.title.isEmpty() || title.isEmpty())
    {
        jassertfalse; // a titled part keeps its title's row, and an untitled one has none to show a title in
        return;
    }

    if (changed.title == title)
        return;

    if (changed.content != nullptr && changed.content->getTitle() == changed.title)
        changed.content->setTitle (title);

    changed.title = title;

    if (auto* tab = states[(size_t) column]->tabs[part])
        tab->rename (title);

    renamePages();
}

void DeviceLayout::renamePages()
{
    for (int page = 0; page < pageTabs.size(); ++page)
    {
        const auto name = getPageName (page);
        pageTabs[page]->setButtonText (name);
        pageTabs[page]->setTitle (name);
        pageTabs[page]->setTooltip (words::deviceLayout::shows (name));
    }

    placeAgainWhereShown();
}

void DeviceLayout::setTitleControl (int column, int part, juce::Component* control, int width)
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return;

    auto& changed = columns[(size_t) column][(size_t) part];

    if (changed.titleControl == control)
        return;

    if (changed.titleControl != nullptr)
        changed.titleControl->setVisible (false);

    changed.titleControl = control;
    changed.titleControlWidth = width;

    if (control != nullptr)
        editor.addChildComponent (*control);

    placeAgainWhereShown();
}

void DeviceLayout::placeAgainWhereShown()
{
    // Placed again only while it shows (hidden, hide(), its columns have no area): the tabs' widths go by the names.
    if (std::any_of (states.begin(), states.end(), [] (const auto& state) { return ! state->area.isEmpty(); }))
    {
        layOut (laidOut, laidOutAfterAnother);
        editor.repaint (laidOut);
    }
}

void DeviceLayout::setPartFaint (int column, int part, bool faint)
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return;

    auto& state = *states[(size_t) column];

    if (state.faint[(size_t) part] == faint)
        return;

    state.faint[(size_t) part] = faint;

    if (auto* tab = state.tabs[part])
        tab->setFaint (faint);

    if ((size_t) part < state.titles.size())
        editor.repaint (state.titles[(size_t) part]);
}

bool DeviceLayout::isPartFaint (int column, int part) const
{
    return isPartOff (column, part)
           || (juce::isPositiveAndBelow (part, getNumParts (column)) && states[(size_t) column]->faint[(size_t) part]);
}

void DeviceLayout::setTakesNotes (int column)
{
    if (juce::isPositiveAndBelow (column, (int) columns.size()))
        states[(size_t) column]->takesNotes = true;
}

void DeviceLayout::placeNoteArea (size_t column, size_t part)
{
    // After the title's words, measured as it is laid out (the look's font then), in a column that takes notes.
    auto& state = *states[column];

    if (state.takesNotes && part < state.titles.size())
        state.noteAreas[part] = state.titles[part].withTrimmedLeft (getTitleWordsWidth (columns[column][part].title) + Space::s);
}

juce::Rectangle<int> DeviceLayout::getTabNoteArea (int column) const
{
    return juce::isPositiveAndBelow (column, (int) states.size()) ? states[(size_t) column]->tabNote : juce::Rectangle<int>();
}

juce::String DeviceLayout::getPartNote (int column, int part) const
{
    return juce::isPositiveAndBelow (part, getNumParts (column)) ? states[(size_t) column]->notes[(size_t) part] : juce::String();
}

bool DeviceLayout::showsTitled (int column, int part) const
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return false;

    const auto& state = *states[(size_t) column];
    return (size_t) part < state.titles.size() && ! state.titles[(size_t) part].isEmpty();
}

void DeviceLayout::setColumnName (int column, const juce::String& name)
{
    if (! juce::isPositiveAndBelow (column, (int) columns.size()))
        return;

    if (states[(size_t) column]->name == name)
        return;

    states[(size_t) column]->name = name;
    renamePages();
}

juce::String DeviceLayout::getColumnName (int column) const
{
    return juce::isPositiveAndBelow (column, (int) columns.size()) ? states[(size_t) column]->name : juce::String();
}

void DeviceLayout::setPinned (int column)
{
    if (juce::isPositiveAndBelow (column, (int) columns.size()))
        states[(size_t) column]->pinned = true;
}

void DeviceLayout::setPinnedWhereRoom (int column)
{
    if (! juce::isPositiveAndBelow (column, (int) columns.size()))
        return;

    states[(size_t) column]->pinned = true;
    states[(size_t) column]->onlyWhereRoom = true;
}

void DeviceLayout::setRows (std::vector<int> firstColumns)
{
    jassert (std::none_of (states.begin(), states.end(), [] (const auto& state) { return state->pinned; })); // not with pinned ones
    rowStarts = { 0 };

    for (const auto column : firstColumns)
        if (juce::isPositiveAndBelow (column, (int) columns.size()) && column > 0)
            rowStarts.push_back ((size_t) column);

    std::sort (rowStarts.begin(), rowStarts.end());
    rowStarts.erase (std::unique (rowStarts.begin(), rowStarts.end()), rowStarts.end());
}

juce::FontOptions DeviceLayout::getTitleFont()
{
    return juce::FontOptions (TextSize::small, juce::Font::bold);
}

bool DeviceLayout::startsRow (size_t column) const
{
    return std::find (rowStarts.begin(), rowStarts.end(), column) != rowStarts.end();
}

bool DeviceLayout::fitsSideBySide (int width) const
{
    return rowStarts.empty() && (columns.size() < 2 || width >= getNarrowestWidth());
}

bool DeviceLayout::rowGrows (const std::vector<size_t>& row) const
{
    return std::any_of (row.begin(), row.end(), [this] (size_t i)
                        { return std::any_of (columns[i].begin(), columns[i].end(), [] (const Part& part) { return part.grows; }); });
}

std::vector<std::pair<int, int>> DeviceLayout::getRowHeights (const std::vector<std::vector<size_t>>& rows, int width) const
{
    std::vector<std::pair<int, int>> heights;

    for (const auto& row : rows)
    {
        const auto widths = getWidthsOf (row, width);
        auto wanted = 0, least = 0;

        for (size_t n = 0; n < row.size(); ++n)
        {
            wanted = std::max (wanted, getStackHeight (row[n], widths[n]));
            least = std::max (least, getColumnMinimumHeight (row[n], widths[n]));
        }

        heights.emplace_back (wanted, std::min (least, wanted));
    }

    return heights;
}

juce::Component* DeviceLayout::getContent (int column, int part) const
{
    if (! juce::isPositiveAndBelow (column, (int) columns.size())
        || ! juce::isPositiveAndBelow (part, (int) columns[(size_t) column].size()))
        return nullptr;

    return columns[(size_t) column][(size_t) part].content;
}

juce::Component* DeviceLayout::getTitleSwitch (int column, int part) const
{
    if (! juce::isPositiveAndBelow (column, (int) columns.size())
        || ! juce::isPositiveAndBelow (part, (int) columns[(size_t) column].size()))
        return nullptr;

    return columns[(size_t) column][(size_t) part].titleSwitch;
}

int DeviceLayout::getWidthOf (size_t column) const
{
    auto width = 0;

    for (const auto& part : columns[column])
        width = std::max (width, part.width);

    return width;
}

std::pair<int, int> DeviceLayout::getSpreadWidths (size_t column) const
{
    const auto& parts = columns[column];
    auto all = 0, others = 0;

    for (size_t p = 0; p < parts.size(); ++p)
    {
        all += (p > 0 ? columnGap : 0) + parts[p].width;
        others = std::max (others, p > 0 ? parts[p].width : 0);
    }

    return { parts.empty() ? 0 : parts.front().width + columnGap + others, all };
}

int DeviceLayout::getSpreadWidthWithin (int width) const
{
    // Each column that spreads as wide as its next way of showing its parts that fits, in their order.
    auto total = getWidth();

    for (size_t column = 0; column < columns.size(); ++column)
    {
        if (! spreads (column))
            continue;

        const auto own = getWidthOf (column);
        const auto [firstApart, all] = getSpreadWidths (column);

        for (const auto wider : { all, firstApart })
            if (wider > own && total - own + wider <= width)
            {
                total += wider - own;
                break;
            }
    }

    return total;
}

int DeviceLayout::getMinimumWidthOf (size_t column) const
{
    auto width = 0;

    for (const auto& part : columns[column])
        width = std::max (width, part.minimumWidth > 0 ? std::min (part.minimumWidth, part.width) : part.width);

    return width;
}

int DeviceLayout::getStackHeight (size_t column, int width) const
{
    auto height = 0;

    // One that spreads: as tall as under its tabs.
    if (spreads (column))
    {
        for (const auto& part : columns[column])
            height = std::max (height, getControlRowHeight (column, part, width) + getHeightsAt (part, width).height);

        return tabBarHeight + Space::xs + height;
    }

    for (size_t n = 0; n < columns[column].size(); ++n)
        height += (n > 0 ? partGap : 0) + getTitleHeight (columns[column][n]) + getHeightsAt (columns[column][n], width).height;

    return height;
}

int DeviceLayout::getStackMinimumHeight (size_t column, int width) const
{
    auto height = 0;

    if (spreads (column))
    {
        for (const auto& part : columns[column])
            height = std::max (height, getControlRowHeight (column, part, width) + getHeightsAt (part, width).minimum);

        return tabBarHeight + Space::xs + height;
    }

    return getStackedMinimumHeight (column, width);
}

int DeviceLayout::getStackedMinimumHeight (size_t column, int width) const
{
    auto height = 0;

    for (size_t n = 0; n < columns[column].size(); ++n)
        height += (n > 0 ? partGap : 0) + getTitleHeight (columns[column][n]) + getHeightsAt (columns[column][n], width).minimum;

    return height;
}

int DeviceLayout::getStackWholeHeight (size_t column, int width) const
{
    auto height = 0;

    for (size_t n = 0; n < columns[column].size(); ++n)
    {
        const auto heights = getHeightsAt (columns[column][n], width);
        height += (n > 0 ? partGap : 0) + getTitleHeight (columns[column][n]) + std::max (heights.minimum, heights.whole);
    }

    return height;
}

bool DeviceLayout::showsWholeUnderTabs (size_t column, int width, int height) const
{
    // Never a picture hidden under a tab for the sake of words: its column stacks, and squeezes them.
    auto tallest = 0;

    for (const auto& part : columns[column])
    {
        if (part.grows)
            return false;

        const auto heights = getHeightsAt (part, width);
        tallest = std::max (tallest, getControlRowHeight (column, part, width) + std::max (heights.minimum, heights.whole));
    }

    return tabBarHeight + Space::xs + tallest <= height;
}

bool DeviceLayout::holdsInTabRow (size_t column, const Part& part, int width, size_t from) const
{
    if (part.titleControl == nullptr || part.titleControlWidth <= 0)
        return false;

    auto tabs = 0;

    for (auto p = getFirstUnderTabs (column, from); p < columns[column].size(); ++p)
        tabs += getTabWidth (columns[column][p]);

    return tabs + Space::s + part.titleControlWidth <= getTabRowRoom (column, width, from);
}

size_t DeviceLayout::getFirstUnderTabs (size_t column, size_t from) const
{
    return std::min (from, std::max<size_t> (1, columns[column].size()) - 1);
}

bool DeviceLayout::hasSwitchUnderTabs (size_t column, size_t from) const
{
    const auto& parts = columns[column];

    return std::any_of (parts.begin() + (std::ptrdiff_t) getFirstUnderTabs (column, from), parts.end(),
                        [] (const Part& part) { return part.titleSwitch != nullptr; });
}

int DeviceLayout::getTabRowRoom (size_t column, int width, size_t from) const
{
    return width - (hasSwitchUnderTabs (column, from) ? titleHeight + Space::xs : 0);
}

bool DeviceLayout::hasTabsAtNameWidths (size_t column, int width, size_t from) const
{
    // The same for whichever part shows, so that the tabs stay where they are as they are clicked: at their names' widths
    // where a part's title control fits beside them, or where the column takes notes and they fit; else sharing the width.
    const auto& parts = columns[column];
    auto tabs = 0;

    for (auto p = getFirstUnderTabs (column, from); p < parts.size(); ++p)
        tabs += getTabWidth (parts[p]);

    if (tabs > getTabRowRoom (column, width, from))
        return false;

    return states[column]->takesNotes
           || std::any_of (parts.begin(), parts.end(), [&] (const Part& part) { return holdsInTabRow (column, part, width, from); });
}

int DeviceLayout::getControlRowHeight (size_t column, const Part& part, int width) const
{
    // As every part shows under tabs: as tall as the column is measured.
    return part.titleControl == nullptr || holdsInTabRow (column, part, width, 0) ? 0 : titleHeight;
}

int DeviceLayout::getColumnMinimumHeight (size_t column, int width) const
{
    if (columns[column].size() < 2)
        return getStackMinimumHeight (column, width);

    auto tallest = 0;

    for (const auto& part : columns[column])
        tallest = std::max (tallest, getControlRowHeight (column, part, width) + getHeightsAt (part, width).minimum);

    return std::min (getStackMinimumHeight (column, width), tabBarHeight + Space::xs + tallest);
}

int DeviceLayout::getWidth() const
{
    // In rows, its widest row's.
    auto width = 0, widest = 0;

    for (size_t i = 0; i < columns.size(); ++i)
    {
        width = (i > 0 && ! startsRow (i) ? width + columnGap : 0) + getWidthOf (i);
        widest = std::max (widest, width);
    }

    return widest;
}

int DeviceLayout::getNarrowestWidth() const
{
    auto width = 0, widest = 0;

    for (size_t i = 0; i < columns.size(); ++i)
    {
        width = (i > 0 && ! startsRow (i) ? width + columnGap : 0) + getMinimumWidthOf (i);
        widest = std::max (widest, width);
    }

    return widest;
}

int DeviceLayout::getMinimumHeight() const
{
    if (! rowStarts.empty())
        return getMinimumHeightForWidth (getWidth());

    auto height = 0;

    for (size_t i = 0; i < columns.size(); ++i)
        height = std::max (height, getColumnMinimumHeight (i, getWidthOf (i)));

    return height;
}

int DeviceLayout::getMinimumHeightForWidth (int width) const
{
    auto height = 0;

    if (fitsSideBySide (width))
    {
        std::vector<size_t> all (columns.size());
        std::iota (all.begin(), all.end(), size_t (0));
        const auto widths = getWidthsOf (all, width);

        for (size_t i = 0; i < columns.size(); ++i)
            height = std::max (height, getColumnMinimumHeight (i, widths[i]));

        return height;
    }

    // In rows, each at its least, where they take less than pages would.
    auto rowsHeight = 0;

    if (! rowStarts.empty())
        for (const auto& [wanted, least] : getRowHeights (split (width, false), width))
            rowsHeight += (rowsHeight > 0 ? partGap : 0) + least;

    // In pages, under their bar: each column at the width its page gives it.
    for (const auto& page : split (width, true))
    {
        const auto widths = getWidthsOf (page, width);

        for (size_t n = 0; n < page.size(); ++n)
            height = std::max (height, getColumnMinimumHeight (page[n], widths[n]));
    }

    const auto pagesHeight = pageBarHeight + Space::xs + height;
    return rowStarts.empty() ? pagesHeight : std::min (rowsHeight, pagesHeight);
}

int DeviceLayout::getMinimumWidth() const
{
    // The widest page: its column beside the pinned ones.
    auto pinned = 0, widest = 0;

    for (size_t i = 0; i < columns.size(); ++i)
    {
        if (states[i]->pinned)
            pinned += getMinimumWidthOf (i) + columnGap;
        else
            widest = std::max (widest, getMinimumWidthOf (i));
    }

    return widest > 0 ? pinned + widest : std::max (0, pinned - columnGap);
}

std::vector<std::vector<size_t>> DeviceLayout::split (int width, bool asPages) const
{
    // Pages share the room the pinned columns leave them, which lead each.
    std::vector<size_t> pinned;
    auto room = width;

    for (size_t i = 0; i < columns.size() && asPages; ++i)
    {
        if (states[i]->pinned)
        {
            pinned.push_back (i);
            room -= getMinimumWidthOf (i) + columnGap;
        }
    }

    // One pinned only where there is room beside it: none of them, where the others' widest doesn't fit beside them.
    const auto isPinned = [this, &pinned] (size_t i) { return std::find (pinned.begin(), pinned.end(), i) != pinned.end(); };
    auto othersLeast = 0;

    for (size_t i = 0; i < columns.size() && ! pinned.empty(); ++i)
        if (! isPinned (i))
            othersLeast = std::max (othersLeast, getMinimumWidthOf (i));

    if (othersLeast > room && std::any_of (pinned.begin(), pinned.end(), [this] (size_t i) { return states[i]->onlyWhereRoom; }))
    {
        pinned.clear();
        room = width;
    }

    std::vector<std::vector<size_t>> rows;
    auto used = 0;

    for (size_t i = 0; i < columns.size(); ++i)
    {
        if (isPinned (i))
            continue;

        const auto least = getMinimumWidthOf (i);

        if (! rows.empty() && ! startsRow (i) && used + columnGap + least <= room)
        {
            rows.back().push_back (i);
            used += columnGap + least;
        }
        else
        {
            rows.push_back ({ i });
            used = least;
        }
    }

    for (auto& row : rows)
        row.insert (row.begin(), pinned.begin(), pinned.end());

    return rows;
}

int DeviceLayout::getHeightForWidth (int width) const
{
    if (fitsSideBySide (width))
    {
        std::vector<size_t> all (columns.size());
        std::iota (all.begin(), all.end(), size_t (0));
        const auto widths = getWidthsOf (all, width);
        auto height = 0;

        for (size_t i = 0; i < columns.size(); ++i)
            height = std::max (height, getStackHeight (i, widths[i]));

        return height;
    }

    // Wrapped: rows of columns, each as tall as its tallest stack.
    auto total = 0;

    for (const auto& row : split (width, false))
    {
        const auto widths = getWidthsOf (row, width);
        auto rowHeight = 0;

        for (size_t n = 0; n < row.size(); ++n)
            rowHeight = std::max (rowHeight, getStackHeight (row[n], widths[n]));

        total += (total > 0 ? partGap : 0) + rowHeight;
    }

    return total;
}

std::vector<int> DeviceLayout::getWidthsOf (const std::vector<size_t>& row, int width) const
{
    std::vector<WidthWanted> wanted;

    for (const auto i : row)
        wanted.push_back ({ getMinimumWidthOf (i), getWidthOf (i), takesWidth (i) });

    return shareWidth (wanted, width, true);
}

std::vector<int> DeviceLayout::shareWidth (const std::vector<WidthWanted>& row, int width, bool spareToTakers)
{
    // Each at least its least; what the width has to spare widens those that narrowed, alike, back to their own.
    auto least = 0, narrowed = 0;

    for (size_t n = 0; n < row.size(); ++n)
    {
        least += (n > 0 ? columnGap : 0) + row[n].least;
        narrowed += row[n].own - row[n].least;
    }

    const auto spare = std::max (0, width - least);
    std::vector<int> widths;
    std::vector<bool> takes;

    for (const auto& each : row)
    {
        const auto most = each.own - each.least;
        widths.push_back (each.least + (spare >= narrowed ? most : (int) ((juce::int64) spare * most / narrowed)));
        takes.push_back (each.takes);
    }

    if (spareToTakers)
        giveToTakers (widths, takes, width);

    // None wider than what is left of the width, as placeRow() cuts them.
    fitWithin (widths, width);
    return widths;
}

bool DeviceLayout::needsTabs (size_t column, int width, int height) const
{
    // As place() and placeSpread() choose.
    if (columns[column].size() < 2)
        return false;

    if (spreads (column))
    {
        const auto [firstApart, all] = getSpreadWidths (column);
        return width < all && (width >= firstApart || height < getStackedMinimumHeight (column, width));
    }

    return height < getStackMinimumHeight (column, width)
           || (height < getStackWholeHeight (column, width) && showsWholeUnderTabs (column, width, height));
}

int DeviceLayout::getFlatWidth (size_t column, size_t from, size_t to) const
{
    auto width = 0;

    for (auto p = from; p < to; ++p)
        width += (p > from ? columnGap : 0) + columns[column][p].width;

    return width;
}

int DeviceLayout::getNarrowestFlatWidth (size_t column, size_t from, size_t to, int height) const
{
    auto width = 0;

    for (auto p = from; p < to; ++p)
        width += (p > from ? columnGap : 0) + getNarrowestPartWidth (columns[column][p], height);

    return width;
}

int DeviceLayout::getNarrowestPartWidth (const Part& part, int height) const
{
    if (! keepsNarrowest)
        return findNarrowestPartWidth (part, height);

    for (const auto& each : narrowestKept)
        if (each.part == &part && each.height == height)
            return each.width;

    const auto width = findNarrowestPartWidth (part, height);
    narrowestKept.push_back ({ &part, height, width });
    return width;
}

std::vector<int> DeviceLayout::getSideBySideWidths (size_t column, size_t from, size_t to, int width, int height) const
{
    // Where the width gives each its own, none narrows: no need to seek how far each could.
    const auto narrows = width < getFlatWidth (column, from, to);
    std::vector<WidthWanted> wanted;

    for (auto p = from; p < to; ++p)
    {
        const auto& part = columns[column][p];
        wanted.push_back ({ narrows ? getNarrowestPartWidth (part, height) : part.width, part.width, part.takesWidth });
    }

    return shareWidth (wanted, width, true);
}

bool DeviceLayout::fitsFlat (size_t column, size_t from, size_t to, int width, int height) const
{
    const auto widths = getSideBySideWidths (column, from, to, width, height);

    for (auto p = from; p < to; ++p)
        if (! fitsAt (columns[column][p], widths[p - from], height))
            return false;

    return true;
}

bool DeviceLayout::isWhole (const PagePiece& piece) const
{
    return piece.from == 0 && piece.to == columns[piece.column].size();
}

DeviceLayout::Page DeviceLayout::getWholePieces (const std::vector<size_t>& row) const
{
    Page pieces;

    for (const auto i : row)
        pieces.push_back ({ i, 0, columns[i].size() });

    return pieces;
}

DeviceLayout::RowPlan DeviceLayout::planRow (const Page& row, int width, int height, bool narrows) const
{
    // Each at its width as it is designed, narrowed as the width needs; a piece of a page apart as wide as its parts.
    std::vector<WidthWanted> wanted;

    for (const auto& piece : row)
    {
        if (isWhole (piece) && ! piece.apart)
        {
            wanted.push_back ({ getMinimumWidthOf (piece.column), getWidthOf (piece.column), takesWidth (piece.column) });
            continue;
        }

        wanted.push_back (getRowsWidth (piece, height));
    }

    RowPlan plan;
    plan.widths = shareWidth (wanted, width, false);
    plan.flat.assign (row.size(), false);
    auto spare = width;

    for (size_t n = 0; n < row.size(); ++n)
        spare -= (n > 0 ? columnGap : 0) + plan.widths[n];

    spare = std::max (0, spare);

    // A column too tall for the height: its parts side by side in the width to spare beside the columns, where they fit so,
    // the leftmost first; else under tabs.
    for (size_t n = 0; n < row.size(); ++n)
    {
        const auto& piece = row[n];

        if (piece.apart || ! isWhole (piece))
        {
            plan.flat[n] = true;
            continue;
        }

        if (! needsTabs (piece.column, plan.widths[n], height))
            continue;

        const auto count = columns[piece.column].size();
        const auto flatWidth = std::min (getFlatWidth (piece.column, 0, count), plan.widths[n] + spare);

        const auto leastFlat = narrows ? getNarrowestFlatWidth (piece.column, 0, count, height) : getFlatWidth (piece.column, 0, count);

        if (leastFlat <= flatWidth && fitsFlat (piece.column, 0, count, flatWidth, height))
        {
            spare -= flatWidth - plan.widths[n];
            plan.widths[n] = flatWidth;
            plan.flat[n] = true;
        }
        else
        {
            plan.tabbed = true;
        }
    }

    // What is still to spare to those that take width.
    std::vector<bool> takes;

    for (const auto& each : wanted)
        takes.push_back (each.takes);

    giveToTakers (plan.widths, takes, width);
    fitWithin (plan.widths, width);
    return plan;
}

std::vector<std::pair<size_t, size_t>> DeviceLayout::splitParts (size_t column, int room, int height, bool narrows) const
{
    const auto& parts = columns[column];

    if (room <= 0)
        return {};

    std::vector<std::pair<size_t, size_t>> groups;
    size_t from = 0;
    auto used = 0;

    for (size_t p = 0; p < parts.size(); ++p)
    {
        const auto width = std::min (narrows ? getNarrowestPartWidth (parts[p], height) : getLeastWidth (parts[p]), room);

        // Alone in a room narrower than it, as squeezed as it goes.
        if (getTitleHeight (parts[p]) + getHeightsAt (parts[p], width).minimum > height)
            return {};

        if (p > from && used + columnGap + width <= room)
        {
            used += columnGap + width;
        }
        else
        {
            if (p > from)
                groups.emplace_back (from, p);

            from = p;
            used = width;
        }
    }

    groups.emplace_back (from, parts.size());
    return groups;
}

int DeviceLayout::getRowsHeight (size_t column, const std::vector<std::pair<size_t, size_t>>& groups, int room, int height) const
{
    const auto& parts = columns[column];
    auto rowsHeight = 0;

    for (size_t g = 0; g < groups.size(); ++g)
    {
        const auto widths = getSideBySideWidths (column, groups[g].first, groups[g].second, room, height);
        auto title = 0, tallest = 0;

        for (auto p = groups[g].first; p < groups[g].second; ++p)
        {
            const auto heights = getHeightsAt (parts[p], widths[p - groups[g].first]);
            title = std::max (title, getTitleHeight (parts[p]));
            tallest = std::max (tallest,
                                widths[p - groups[g].first] < parts[p].width ? std::max (heights.minimum, heights.whole) : heights.minimum);
        }

        rowsHeight += (g > 0 ? partGap : 0) + title + tallest;
    }

    return rowsHeight;
}

DeviceLayout::WidthWanted DeviceLayout::getRowsWidth (const PagePiece& piece, int height) const
{
    // The widest of its rows (all of its parts in one, where it has no rows), at its parts' least widths and at their own.
    const auto& parts = columns[piece.column];
    WidthWanted wanted;
    auto rowFrom = piece.from;

    for (size_t r = 0; r <= piece.rowsFrom.size(); ++r)
    {
        const auto rowTo = r < piece.rowsFrom.size() ? piece.rowsFrom[r] : piece.to;
        auto least = 0, own = 0;

        for (auto p = rowFrom; p < rowTo; ++p)
        {
            least += (p > rowFrom ? columnGap : 0) + getNarrowestPartWidth (parts[p], height);
            own += (p > rowFrom ? columnGap : 0) + parts[p].width;
            wanted.takes = wanted.takes || parts[p].takesWidth;
        }

        wanted.least = std::max (wanted.least, least);
        wanted.own = std::max (wanted.own, own);
        rowFrom = rowTo;
    }

    return wanted;
}

std::vector<DeviceLayout::Page> DeviceLayout::splitIntoPages (int width, int height) const
{
    std::vector<Page> result;

    for (const auto& columnsOnPage : split (width, true))
    {
        const auto whole = getWholePieces (columnsOnPage);
        const auto plan = planRow (whole, width, height, false);

        if (! plan.tabbed)
        {
            result.push_back (whole);
            continue;
        }

        // A column that would still show under tabs takes pages of its own, each led by the pinned columns, in its place among
        // the others, which share theirs; one with a part that doesn't fit a page even alone keeps its tabs.
        Page pinned;
        auto room = width;

        for (size_t n = 0; n < whole.size(); ++n)
        {
            if (states[whole[n].column]->pinned)
            {
                pinned.push_back (whole[n]);
                room -= plan.widths[n] + columnGap;
            }
        }

        auto shared = pinned;
        auto sharedHasOwn = false;

        const auto flush = [&result, &shared, &sharedHasOwn, &pinned]
        {
            if (sharedHasOwn)
                result.push_back (shared);

            shared = pinned;
            sharedHasOwn = false;
        };

        for (size_t n = 0; n < whole.size(); ++n)
        {
            const auto column = whole[n].column;

            if (states[column]->pinned)
                continue;

            if (! plan.flat[n] && needsTabs (column, plan.widths[n], height))
            {
                // At their own widths where they fit one page so, side by side or in rows; else narrowed, where that fits one
                // page or takes fewer.
                const auto fitsOnePage = [this, column, room, height] (const std::vector<std::pair<size_t, size_t>>& groups)
                { return ! groups.empty() && (groups.size() == 1 || getRowsHeight (column, groups, room, height) <= height); };
                const auto atOwn = splitParts (column, room, height, false);
                const auto narrowed = splitParts (column, room, height, true);
                const auto takesNarrowed = ! fitsOnePage (atOwn) && ! narrowed.empty()
                                           && (atOwn.empty() || fitsOnePage (narrowed) || narrowed.size() < atOwn.size());

                if (const auto& groups = takesNarrowed ? narrowed : atOwn; ! groups.empty())
                {
                    flush();

                    // All of them on one page, in rows across it, where they fit so; else a page for each group.
                    if (groups.size() > 1 && getRowsHeight (column, groups, room, height) <= height)
                    {
                        PagePiece inRows { column, 0, columns[column].size(), true };

                        for (size_t g = 1; g < groups.size(); ++g)
                            inRows.rowsFrom.push_back (groups[g].first);

                        auto own = pinned;
                        own.push_back (inRows);
                        result.push_back (own);
                        continue;
                    }

                    for (const auto& [from, to] : groups)
                    {
                        auto own = pinned;
                        own.push_back ({ column, from, to, true });
                        result.push_back (own);
                    }

                    continue;
                }
            }

            shared.push_back (whole[n]);
            sharedHasOwn = true;
        }

        flush();
    }

    return result;
}

std::vector<std::vector<DeviceLayout::FlowPart>> DeviceLayout::getFlowRows (int width) const
{
    // In reading order, as many in a row as fit at their own widths (one wider than the width alone, at the width).
    std::vector<std::vector<FlowPart>> rows;
    auto used = 0;

    for (size_t c = 0; c < columns.size(); ++c)
    {
        for (size_t p = 0; p < columns[c].size(); ++p)
        {
            const auto partWidth = std::min (columns[c][p].width, width);

            if (! rows.empty() && used + columnGap + partWidth <= width)
            {
                rows.back().push_back ({ c, p, partWidth });
                used += columnGap + partWidth;
            }
            else
            {
                rows.push_back ({ { c, p, partWidth } });
                used = partWidth;
            }
        }
    }

    return rows;
}

bool DeviceLayout::placeFlowWhereFits (juce::Rectangle<int> area)
{
    // Each row as tall as its tallest part, under a title's row where one of its parts is titled, untitled ones level with
    // the titled ones' content; where every part fits so.
    const auto rows = getFlowRows (area.getWidth());
    std::vector<std::pair<int, int>> heights;
    std::vector<bool> grows, titledRows;
    auto least = 0;

    for (const auto& row : rows)
    {
        auto wanted = 0, leastOfRow = 0;
        auto titled = false, growing = false;

        for (const auto& each : row)
        {
            const auto& part = columns[each.column][each.part];
            const auto partHeights = getHeightsAt (part, each.width);
            wanted = std::max (wanted, partHeights.height);
            // Narrower than its own width, its names whole where tabs would show them whole (showsWholeUnderTabs()); where
            // they wouldn't either, as squeezed as it goes.
            const auto wholeUnderTabs = tabBarHeight + Space::xs + partHeights.whole <= area.getHeight();
            leastOfRow = std::max (leastOfRow, each.width < part.width && wholeUnderTabs ? std::max (partHeights.minimum, partHeights.whole)
                                                                                         : partHeights.minimum);
            titled = titled || part.title.isNotEmpty();
            growing = growing || part.grows;
        }

        const auto title = titled ? titleHeight : 0;
        heights.emplace_back (title + wanted, title + std::min (leastOfRow, wanted));
        grows.push_back (growing);
        titledRows.push_back (titled);
        least += (least > 0 ? partGap : 0) + heights.back().second;
    }

    if (rows.empty() || least > area.getHeight())
        return false;

    setPages ({});
    const auto rowHeights = fitRowHeights (heights, grows, area.getHeight());

    for (size_t c = 0; c < columns.size(); ++c)
    {
        auto& state = *states[c];
        state.tabbed = false;
        state.area = {};
        state.tabNote = {};
        state.titles.assign (columns[c].size(), {});
        state.spread.clear();
        state.spreadLeads.clear();

        for (auto* tab : state.tabs)
            tab->setVisible (false);
    }

    for (size_t r = 0; r < rows.size(); ++r)
    {
        auto rowArea = area.removeFromTop (rowHeights[r]);
        area.removeFromTop (partGap);

        // Each at its own width, what the row has to spare to those that take width, alike.
        std::vector<int> widths;
        std::vector<bool> takes;

        for (const auto& each : rows[r])
        {
            widths.push_back (each.width);
            takes.push_back (columns[each.column][each.part].takesWidth);
        }

        giveToTakers (widths, takes, rowArea.getWidth());
        fitWithin (widths, rowArea.getWidth());

        for (size_t n = 0; n < rows[r].size(); ++n)
        {
            if (n > 0)
                rowArea.removeFromLeft (columnGap);

            const auto cell = rowArea.removeFromLeft (widths[n]);
            const auto& each = rows[r][n];
            const auto& part = columns[each.column][each.part];
            auto& state = *states[each.column];
            state.spread.push_back (cell);
            state.spreadLeads.push_back (n == 0 && (r > 0 || ! laidOutAfterAnother));
            state.area = state.area.isEmpty() ? cell : state.area.getUnion (cell);

            auto content = cell;
            const auto title = content.removeFromTop (titledRows[r] ? titleHeight : 0);

            // One that stands at the end (a synth's level): at the foot of a row it shares, as beside a picture's controls; alone
            // in its row, at its top.
            if (part.standsAtEnd && ! part.grows && rows[r].size() > 1)
                content = content.removeFromBottom (std::min (content.getHeight(), getHeightsAt (part, content.getWidth()).height));

            placeTitled (each.column, each.part, part.title.isEmpty() ? juce::Rectangle<int>() : title, content);
        }
    }

    return true;
}

void DeviceLayout::placeRow (const std::vector<size_t>& row, juce::Rectangle<int> area, bool underTitles)
{
    const auto pieces = getWholePieces (row);
    auto plan = planRow (pieces, area.getWidth(), area.getHeight());

    if (underTitles)
        fitWidthsToHeight (pieces, plan, area.getHeight());

    placePlanned (pieces, area, plan, underTitles);
}

void DeviceLayout::fitWidthsToHeight (const Page& row, RowPlan& plan, int height) const
{
    // A part whose width follows its height (Part::widthAt), alone in its column: as wide as that, within its least and what
    // the columns that take width have above theirs, the first of them first.
    const auto taker = [&] (size_t n) { return ! plan.flat[n] && takesWidth (row[n].column); };

    for (size_t n = 0; n < row.size(); ++n)
    {
        const auto& parts = columns[row[n].column];

        if (plan.flat[n] || parts.size() != 1 || parts.front().widthAt == nullptr)
            continue;

        auto room = 0;
        auto anyTaker = false;

        for (size_t t = 0; t < row.size(); ++t)
        {
            if (t == n || ! taker (t))
                continue;

            anyTaker = true;
            room += std::max (0, plan.widths[t] - getMinimumWidthOf (row[t].column));
        }

        if (! anyTaker)
            continue;

        const auto& part = parts.front();
        const auto least = getLeastWidth (part);
        const auto wanted = std::max (least, part.widthAt (std::max (0, height - getTitleHeight (part))));
        auto change = std::min (wanted - plan.widths[n], room);
        plan.widths[n] += change;

        for (size_t t = 0; t < row.size() && change != 0; ++t)
        {
            if (t == n || ! taker (t))
                continue;

            const auto given = change > 0 ? std::min (change, std::max (0, plan.widths[t] - getMinimumWidthOf (row[t].column))) : change;
            plan.widths[t] -= given;
            change -= given;
        }
    }
}

void DeviceLayout::placePlanned (const Page& row, juce::Rectangle<int> area, const RowPlan& plan, bool underTitles)
{
    const auto titled = [this] (size_t i) { return ! columns[i].empty() && columns[i].front().title.isNotEmpty(); };
    const auto anyTitled =
        underTitles && std::any_of (row.begin(), row.end(), [&titled] (const PagePiece& piece) { return titled (piece.column); });

    for (size_t n = 0; n < row.size(); ++n)
    {
        if (n > 0)
            area.removeFromLeft (columnGap);

        auto columnArea = area.removeFromLeft (plan.widths[n]);
        const auto& piece = row[n];
        const auto leads = n == 0 && ! laidOutAfterAnother;
        auto& state = *states[piece.column];

        if (plan.flat[n])
        {
            state.leads = leads;

            if (piece.rowsFrom.empty())
                placeFlat ((int) piece.column, columnArea, piece.from, piece.to);
            else
                placeInRows ((int) piece.column, columnArea, piece);

            continue;
        }

        // In a row of setRows() where a part is titled, an untitled one's controls level with the titled one's.
        if (anyTitled && ! titled (piece.column) && ! rowGrows ({ piece.column }))
            columnArea.removeFromTop (std::min (
                titleHeight, std::max (0, columnArea.getHeight() - getColumnMinimumHeight (piece.column, columnArea.getWidth()))));

        place (piece.column, columnArea, leads);
    }
}

void DeviceLayout::place (size_t i, juce::Rectangle<int> columnArea, bool leads)
{
    states[i]->leads = leads;

    if (spreads (i))
        placeSpread ((int) i, columnArea);
    else if (columns[i].size() > 1
             && (columnArea.getHeight() < getStackMinimumHeight (i, columnArea.getWidth())
                 || (columnArea.getHeight() < getStackWholeHeight (i, columnArea.getWidth())
                     && showsWholeUnderTabs (i, columnArea.getWidth(), columnArea.getHeight()))))
        placeTabs ((int) i, columnArea);
    else
        placeStack ((int) i, columnArea);
}

void DeviceLayout::layOut (juce::Rectangle<int> area, bool afterAnother)
{
    laidOut = area;
    laidOutAfterAnother = afterAnother;

    // How narrow each part goes in a height, sought once while it is laid out (getNarrowestPartWidth()).
    const auto keptAlready = std::exchange (keepsNarrowest, true);
    const juce::ScopeGuard forgetNarrowest { [this, keptAlready]
                                             {
                                                 keepsNarrowest = keptAlready;

                                                 if (! keptAlready)
                                                     narrowestKept.clear();
                                             } };

    std::vector<size_t> all (columns.size());
    std::iota (all.begin(), all.end(), size_t (0));

    for (auto& state : states)
    {
        state->spreadLeads.clear();
        state->inCorner.reset();
    }

    // Side by side, the graphs narrowed as far as the width needs, where they fit: each column as designed, or a column too
    // tall for the area with its parts side by side in the width to spare; where one would still show under tabs, the parts
    // in rows of reading order, where they all fit so; else that column's parts side by side, narrowed (their controls in
    // more rows) where they fit so; else that column under tabs.
    if (fitsSideBySide (area.getWidth()))
    {
        const auto everyColumn = getWholePieces (all);
        auto plan = planRow (everyColumn, area.getWidth(), area.getHeight(), false);

        if (plan.tabbed)
        {
            if (placeFlowWhereFits (area))
                return;

            plan = planRow (everyColumn, area.getWidth(), area.getHeight());
        }

        setPages ({});
        placePlanned (everyColumn, area, plan, false);
        return;
    }

    // In rows (setRows()), where they fit at their least: each as tall as it wants, the rows that grow taking what is left
    // over, or giving way first, down to their least.
    if (! rowStarts.empty())
    {
        const auto rows = split (area.getWidth(), false);
        const auto heights = getRowHeights (rows, area.getWidth());
        auto least = 0;
        std::vector<bool> grows;

        for (size_t r = 0; r < rows.size(); ++r)
        {
            least += (r > 0 ? partGap : 0) + heights[r].second;
            grows.push_back (rowGrows (rows[r]));
        }

        if (least <= area.getHeight())
        {
            const auto rowHeights = fitRowHeights (heights, grows, area.getHeight());
            auto tabbed = false;

            for (size_t r = 0; r < rows.size(); ++r)
                tabbed = tabbed || planRow (getWholePieces (rows[r]), area.getWidth(), rowHeights[r], false).tabbed;

            if (tabbed && placeFlowWhereFits (area))
                return;

            setPages ({});

            for (size_t r = 0; r < rows.size(); ++r)
            {
                placeRow (rows[r], area.removeFromTop (rowHeights[r]), true);
                area.removeFromTop (partGap);
            }

            return;
        }
    }

    // Wrapped into rows, every part showing at the height it wants, where the height there is takes them.
    if (getHeightForWidth (area.getWidth()) <= area.getHeight())
    {
        setPages ({});

        for (const auto& row : split (area.getWidth(), false))
        {
            const auto widths = getWidthsOf (row, area.getWidth());
            auto rowHeight = 0;

            for (size_t n = 0; n < row.size(); ++n)
                rowHeight = std::max (rowHeight, getStackHeight (row[n], widths[n]));

            placeRow (row, area.removeFromTop (rowHeight));
            area.removeFromTop (partGap);
        }

        return;
    }

    // One page: a column wider than the room, beside the pinned ones, as it is designed; where a column would show under tabs
    // so, every part in rows of reading order, where they all fit so; else as side by side above.
    if (split (area.getWidth(), true).size() < 2)
    {
        const auto everyColumn = getWholePieces (all);
        auto plan = planRow (everyColumn, area.getWidth(), area.getHeight(), false);

        if (plan.tabbed)
        {
            if (placeFlowWhereFits (area))
                return;

            plan = planRow (everyColumn, area.getWidth(), area.getHeight());
        }

        setPages ({});
        placePlanned (everyColumn, area, plan, false);
        return;
    }

    // Every part in rows of reading order, where they all fit so, before pages.
    if (placeFlowWhereFits (area))
        return;

    // In pages: as many columns on each as fit side by side, one page at a time under the bar of their names, each part under
    // its title still; a column that would show under tabs there makes pages of its own, as many of its parts side by side
    // on each as fit.
    setPages (splitIntoPages (area.getWidth(), area.getHeight() - pageBarHeight - Space::xs));

    if (pages.empty())
    {
        placeRow (all, area);
        return;
    }

    placePageBar (area.removeFromTop (pageBarHeight));
    area.removeFromTop (Space::xs);

    const auto& shown = pages[(size_t) shownPage];

    for (size_t i = 0; i < columns.size(); ++i)
        if (std::none_of (shown.begin(), shown.end(), [i] (const PagePiece& piece) { return piece.column == i; }))
            hide (i);

    placePlanned (shown, area, planRow (shown, area.getWidth(), area.getHeight()), false);
}

void DeviceLayout::hide()
{
    for (size_t i = 0; i < columns.size(); ++i)
        hide (i);

    for (auto* tab : pageTabs)
        tab->setVisible (false);

    moreButton->setVisible (false);
}

void DeviceLayout::placePageBar (juce::Rectangle<int> bar)
{
    // Every page's tab, each as wide as its name, where they all fit; otherwise as many as fit before the More button at the
    // bar's right end, whose menu holds the rest. The page shown is always a lit tab: while it is one of the rest, its tab
    // takes the place of the last before the button.
    const auto count = pageTabs.size();
    std::vector<int> widths;
    auto all = 0;

    for (int i = 0; i < count; ++i)
    {
        widths.push_back (std::min (static_cast<PageTab*> (pageTabs[i])->getIdealWidth(), bar.getWidth()));
        all += (i > 0 ? Space::xs : 0) + widths.back();
    }

    const auto buttonWidth = pageBarHeight;
    const auto fitting = [&widths, count] (int room)
    {
        auto used = 0, n = 0;

        while (n < count && used + widths[(size_t) n] <= room)
            used += widths[(size_t) n++] + Space::xs;

        return n;
    };

    pagesInBar = count;

    if (all > bar.getWidth())
    {
        const auto room = bar.getWidth() - buttonWidth - Space::xs;
        pagesInBar = fitting (room);

        if (shownPage >= pagesInBar)
            pagesInBar = fitting (room - widths[(size_t) shownPage] - Space::xs);
    }

    const auto overflows = pagesInBar < count;
    moreButton->setVisible (overflows);

    if (overflows)
        moreButton->setBounds (bar.removeFromRight (buttonWidth));

    for (int i = 0; i < count; ++i)
    {
        auto* tab = pageTabs[i];
        const auto inBar = i < pagesInBar || i == shownPage;
        tab->setToggleState (i == shownPage, juce::dontSendNotification);
        tab->setVisible (inBar);

        if (inBar)
        {
            tab->setBounds (bar.removeFromLeft (std::min (widths[(size_t) i], bar.getWidth())));
            bar.removeFromLeft (Space::xs);
        }
    }
}

juce::PopupMenu DeviceLayout::getMorePagesMenu()
{
    // The pages whose tabs don't show. Its items call back into the layout once the menu has closed: only while its More
    // button, which it owns, is there.
    juce::PopupMenu menu;
    const juce::Component::SafePointer<juce::Component> button (moreButton.get());

    for (int i = pagesInBar; i < getNumPages(); ++i)
        if (i != shownPage)
            menu.addItem (getPageName (i), true, false,
                          [this, button, i]
                          {
                              if (button != nullptr)
                                  showPage (i);
                          });

    return menu;
}

void DeviceLayout::showMorePagesMenu()
{
    getMorePagesMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (moreButton.get()));
}

void DeviceLayout::moveFocusAlongBar (const juce::Component& from, int step)
{
    // The bar's tabs in order, the More button last, those showing.
    std::vector<juce::Component*> bar;

    for (auto* tab : pageTabs)
        if (tab->isVisible())
            bar.push_back (tab);

    if (moreButton->isVisible())
        bar.push_back (moreButton.get());

    const auto at = std::find (bar.begin(), bar.end(), &from);

    if (at == bar.end())
        return;

    const auto index = (int) std::distance (bar.begin(), at) + step;

    if (juce::isPositiveAndBelow (index, (int) bar.size()))
        bar[(size_t) index]->grabKeyboardFocus();
}

juce::Button* DeviceLayout::getPageTab (int page) const
{
    return pageTabs[page];
}

juce::Button* DeviceLayout::getMorePagesButton() const noexcept
{
    return pages.empty() ? nullptr : moreButton.get();
}

void DeviceLayout::hide (size_t index)
{
    auto& state = *states[index];
    state.area = {};
    state.titles.clear();
    state.tabNote = {};
    state.inCorner.reset();

    for (auto* tab : state.tabs)
        tab->setVisible (false);

    state.spread.clear();
    state.spreadLeads.clear();

    for (const auto& part : columns[index])
        hidePart (part);
}

void DeviceLayout::hidePart (const Part& part)
{
    for (auto* component : { part.content, part.titleControl, part.titleSwitch })
        if (component != nullptr)
            component->setVisible (false);
}

void DeviceLayout::setPages (std::vector<Page> newPages)
{
    if (newPages.size() < 2)
        newPages.clear();

    if (newPages == pages)
        return; // the bar as it is: its More button keeps the focus it may have

    moreButton->setVisible (false); // until the bar is placed, if it shows

    pages = std::move (newPages);
    pageTabs.clear();
    pagesInBar = 0;

    // The page that shows the part chosen last, so that a page chosen comes back as the pages change with the width.
    if (chosenPart.has_value())
        if (const auto page = findPageShowing (chosenPart->first, chosenPart->second); page >= 0)
            shownPage = page;

    shownPage = juce::jlimit (0, std::max (0, (int) pages.size() - 1), shownPage);

    static int nextRadioGroup = 0x1a6e0000; // each layout's page tabs a group of their own
    const auto group = ++nextRadioGroup;

    for (int i = 0; i < (int) pages.size(); ++i)
    {
        auto* tab = new PageTab (getPageName (i));
        pageTabs.add (tab);
        tab->setRadioGroupId (group);
        tab->onClick = [this, i] { showPage (i); };
        tab->onArrow = [this, tab] (int step) { moveFocusAlongBar (*tab, step); };
        editor.addChildComponent (tab);
    }
}

int DeviceLayout::findPageShowing (size_t column, size_t part) const
{
    for (size_t page = 0; page < pages.size(); ++page)
        for (const auto& piece : pages[page])
            if ((! states[piece.column]->pinned || pages[page].size() == 1) && piece.column == column && piece.from <= part
                && part < std::max (piece.to, piece.from + 1))
                return (int) page;

    return -1;
}

juce::String DeviceLayout::getPageName (int page) const
{
    if (! juce::isPositiveAndBelow (page, (int) pages.size()))
        return {};

    const auto& pieces = pages[(size_t) page];
    juce::StringArray names;

    // Named by its own columns, not the pinned ones that lead it; a pinned column on a page of its own (setPinnedWhereRoom())
    // by its own name; some of a column's parts by their names.
    for (const auto& piece : pieces)
    {
        if (states[piece.column]->pinned && pieces.size() > 1)
            continue;

        const auto& column = columns[piece.column];

        if (isWhole (piece))
            names.add (states[piece.column]->name.isNotEmpty() ? states[piece.column]->name
                       : column.empty()                        ? juce::String()
                                                               : getNameAlone (column.front()));
        else
            for (auto p = piece.from; p < std::min (piece.to, column.size()); ++p)
                names.add (getNameAlone (column[p]));
    }

    names.removeEmptyStrings();
    return names.joinIntoString (juce::String (words::deviceLayout::pageNamesSeparator));
}

void DeviceLayout::showPage (int page)
{
    if (! juce::isPositiveAndBelow (page, (int) pages.size()) || page == shownPage)
        return;

    shownPage = page;

    // Remembered by the first part of its own it shows, which a page shows again however the width splits the pages, and
    // which its column's tabs show where the column goes under tabs; a part shown in its tab is remembered alike (showPart()).
    for (const auto& piece : pages[(size_t) page])
        if (! states[piece.column]->pinned || pages[(size_t) page].size() == 1)
        {
            chosenPart = std::make_pair (piece.column, piece.from);

            if (! isWhole (piece))
                states[piece.column]->shown = (int) piece.from;

            break;
        }

    layOut (laidOut, laidOutAfterAnother);
    editor.repaint();
}

void DeviceLayout::placeStack (int index, juce::Rectangle<int> area)
{
    auto& column = columns[(size_t) index];
    auto& state = *states[(size_t) index];
    state.tabbed = false;
    state.area = area;
    state.titles.clear();
    state.spread.clear();
    state.spreadLeads.clear();
    state.tabNote = {};
    state.inCorner.reset();

    for (auto* tab : state.tabs)
        tab->setVisible (false);

    // What the parts want, then shrunk as far as they can, or grown where they can, to the height there is.
    const auto getHeights = [&column, &area] (size_t numParts)
    {
        auto titles = std::max (0, (int) numParts - 1) * partGap;
        auto wanted = 0, shrinkable = 0, growing = 0;

        for (size_t n = 0; n < numParts; ++n)
        {
            const auto heights = getHeightsAt (column[n], area.getWidth());
            titles += getTitleHeight (column[n]);
            wanted += heights.height;
            shrinkable += heights.height - heights.minimum;
            growing += column[n].grows ? 1 : 0;
        }

        const auto room = std::max (0, area.getHeight() - titles);
        std::vector<int> result;

        for (size_t n = 0; n < numParts; ++n)
        {
            const auto heights = getHeightsAt (column[n], area.getWidth());
            auto height = heights.height;

            if (room < wanted && shrinkable > 0)
                height -= (wanted - room) * (heights.height - heights.minimum) / shrinkable;
            else if (room > wanted && column[n].grows)
                height += (room - wanted) / growing;

            result.push_back (height);
        }

        return result;
    };

    // A last part that stands at the end (a synth's level), untitled, in the room the part before it leaves at the right of
    // its last row, where it fits there: the part before it then takes the column's height.
    auto count = column.size();
    auto heightsOfParts = getHeights (count);
    std::optional<juce::Rectangle<int>> endPlace; // where it stands, in the part before it,
    juce::Rectangle<int> endRoom;                 // in the room that part leaves

    if (count > 1)
    {
        const auto& end = column[count - 1];
        const auto& host = column[count - 2];

        if (end.standsAtEnd && ! end.grows && end.title.isEmpty() && end.content != nullptr && host.freeAtEnd != nullptr
            && host.content != nullptr && ! host.standsAtEnd)
        {
            const auto before = getHeights (count - 1);
            const auto endWidth = std::min (end.width, area.getWidth());
            const auto endHeight = getHeightsAt (end, endWidth).height;
            const auto leaves = host.freeAtEnd (area.getWidth(), before.back());

            if (leaves.room.getWidth() >= endWidth && leaves.room.getHeight() >= endHeight)
            {
                heightsOfParts = before;
                count -= 1;

                // In the cell's column, as the row above has its controls, kept inside the room; centred in the row.
                const auto cell = leaves.cell.isEmpty() ? leaves.room : leaves.cell;
                const auto x = juce::jlimit (leaves.room.getX(), leaves.room.getRight() - endWidth, cell.getCentreX() - endWidth / 2);
                endPlace = juce::Rectangle<int> (endWidth, endHeight).withCentre (leaves.room.getCentre()).withX (x);
                endRoom = leaves.room;
            }
        }
    }

    for (size_t n = 0; n < count; ++n)
    {
        const auto& part = column[n];
        const auto height = heightsOfParts[n];

        state.titles.push_back (area.removeFromTop (getTitleHeight (part)));
        jassert (part.titleSwitch == nullptr || part.title.isNotEmpty()); // a switch is at a title's end

        // Its switch at its title's right end.
        if (part.titleSwitch != nullptr)
        {
            part.titleSwitch->setVisible (true);
            part.titleSwitch->setBounds (
                state.titles.back().removeFromRight (titleHeight + Space::xs).withSizeKeepingCentre (titleHeight, titleHeight));
        }

        placeTitleControl (part, state.titles.back());
        placeNoteArea ((size_t) index, n);

        if (part.content != nullptr)
        {
            // One that stands at the end (a synth's level): at the right, at its own width, last as the column is read.
            auto content = area.removeFromTop (std::max (0, height));

            if (part.standsAtEnd && part.width < content.getWidth())
                content = content.removeFromRight (part.width);

            part.content->setVisible (true);
            part.content->setBounds (content);
        }
        else
        {
            area.removeFromTop (std::max (0, height));
        }

        area.removeFromTop (partGap);
    }

    // In front of the part before it, a child of the editor as every part is (not inside that part's content, which would show
    // it faint with that part off, and name it among that part's controls to screen readers).
    if (endPlace.has_value())
    {
        const auto& end = column.back();
        const auto& host = *column[count - 1].content;
        state.titles.push_back ({});
        end.content->setVisible (true);
        end.content->setBounds (endPlace->translated (host.getX(), host.getY()));
        end.content->toFront (false);
        state.inCorner = InCorner { end.content, &host, endRoom.translated (host.getX(), host.getY()) };
    }
}

void DeviceLayout::placeTabs (int index, juce::Rectangle<int> area)
{
    auto& column = columns[(size_t) index];
    auto& state = *states[(size_t) index];
    state.tabbed = true;
    state.inCorner.reset();
    state.area = area;
    state.titles.clear();
    state.spread.clear();
    state.spreadLeads.clear();
    state.tabNote = {};

    // The tabs share the column's width: those from the first under tabs, where a column that spreads shows those before it
    // under their titles.
    const auto from = (int) std::min (state.tabsFrom, column.size() - 1);
    const auto shownPart = std::max (state.shown, from);
    auto bar = area.removeFromTop (tabBarHeight).reduced (0, 1);
    const auto rowWidth = bar.getWidth();

    // The shown part's switch at the row's right end, never inside a tab: the others' hidden, their tabs faint while off.
    juce::Rectangle<int> switchArea;

    if (hasSwitchUnderTabs ((size_t) index, (size_t) from))
        switchArea = bar.removeFromRight (titleHeight + Space::xs).withSizeKeepingCentre (titleHeight, titleHeight);

    // The tabs at their names' widths where a title control or a note may follow them (hasTabsAtNameWidths()); the shown
    // part's title control in their row, after them, where it fits beside them and the switch.
    const auto& shownOne = column[(size_t) shownPart];
    const auto atNames = hasTabsAtNameWidths ((size_t) index, rowWidth, (size_t) from);
    const auto inRow = atNames && holdsInTabRow ((size_t) index, shownOne, rowWidth, (size_t) from);
    const auto tabWidth = bar.getWidth() / std::max (1, state.tabs.size() - from);

    for (int i = 0; i < state.tabs.size(); ++i)
    {
        auto* tab = state.tabs[i];
        tab->setVisible (i >= from);

        if (i < from)
            continue;

        tab->setConnectedEdges ((i > from ? juce::Button::ConnectedOnLeft : 0)
                                | (i + 1 < state.tabs.size() ? juce::Button::ConnectedOnRight : 0));
        tab->setToggleState (i == shownPart, juce::dontSendNotification);
        tab->setBounds (atNames                     ? bar.removeFromLeft (getTabWidth (column[(size_t) i]))
                        : i + 1 < state.tabs.size() ? bar.removeFromLeft (tabWidth)
                                                    : bar);
    }

    // The shown part's note right after the tabs, where it has room there beside the title control; else its tab's tooltip
    // alone says it.
    state.tabNotePart = -1;
    const auto& note = state.notes[(size_t) shownPart];

    if (const auto noteWidth = note.isEmpty() ? 0 : getTabWordsWidth (note);
        atNames && noteWidth > 0 && Space::s + noteWidth + (inRow ? Space::s + shownOne.titleControlWidth : 0) <= bar.getWidth())
    {
        state.tabNote = bar.removeFromLeft (Space::s + noteWidth).withTrimmedLeft (Space::s);
        state.tabNotePart = shownPart;
    }

    if (inRow)
        shownOne.titleControl->setBounds (bar.withTrimmedLeft (Space::s));

    area.removeFromTop (Space::xs);

    for (size_t p = 0; p < column.size(); ++p)
    {
        auto& part = column[p];
        const auto shown = (int) p == shownPart;

        if ((int) p < from)
            continue; // under its title, beside the tabs (placeSpread())

        if (part.titleControl != nullptr)
            part.titleControl->setVisible (shown);

        if (part.titleSwitch != nullptr)
        {
            part.titleSwitch->setVisible (shown);

            if (shown)
                part.titleSwitch->setBounds (switchArea);
        }

        if (part.content == nullptr)
            continue;

        part.content->setVisible (shown);

        if (shown)
        {
            auto room = area;

            if (part.titleControl != nullptr && ! inRow)
                part.titleControl->setBounds (room.removeFromTop (titleHeight));

            part.content->setBounds (
                room.withHeight (part.grows ? room.getHeight() : std::min (room.getHeight(), getHeightsAt (part, room.getWidth()).height)));
        }
    }
}

void DeviceLayout::placeSpread (int index, juce::Rectangle<int> area)
{
    auto& column = columns[(size_t) index];
    auto& state = *states[(size_t) index];
    const auto count = column.size();

    // All side by side where they fit at their own widths; else the first beside the others under tabs, where that fits; else
    // one over another where they fit so (a filter over a level); else all under tabs.
    const auto [firstApart, all] = getSpreadWidths ((size_t) index);
    auto others = 0;

    for (size_t p = 1; p < count; ++p)
        others = std::max (others, column[p].width);

    state.tabsFrom = area.getWidth() >= all ? count : area.getWidth() >= firstApart ? 1 : 0;

    if (state.tabsFrom == count)
    {
        placeFlat (index, area, 0, count);
        return;
    }

    if (state.tabsFrom == 0)
    {
        if (area.getHeight() >= getStackedMinimumHeight ((size_t) index, area.getWidth()))
            placeStack (index, area);
        else
            placeTabs (index, area);

        return;
    }

    // Each at its own width, the tabs' as wide as their widest part; what is to spare to those that take width, alike.
    std::vector<int> widths;
    auto taking = 0;

    for (size_t p = 0; p < state.tabsFrom; ++p)
    {
        widths.push_back (column[p].width);
        taking += column[p].takesWidth ? 1 : 0;
    }

    const auto tabsTakeWidth =
        std::any_of (column.begin() + (std::ptrdiff_t) state.tabsFrom, column.end(), [] (const Part& part) { return part.takesWidth; });

    widths.push_back (others);
    taking += tabsTakeWidth ? 1 : 0;

    auto used = (int) (widths.size() - 1) * columnGap;

    for (const auto width : widths)
        used += width;

    const auto spare = std::max (0, area.getWidth() - used);

    for (size_t n = 0; n < widths.size() && taking > 0; ++n)
        if (n < state.tabsFrom ? column[n].takesWidth : tabsTakeWidth)
            widths[n] += spare / taking;

    std::vector<juce::Rectangle<int>> areas;
    auto left = area;

    for (const auto width : widths)
    {
        if (! areas.empty())
            left.removeFromLeft (columnGap);

        areas.push_back (left.removeFromLeft (width));
    }

    // The tabs, then the parts before them under their titles.
    state.tabNote = {};
    placeTabs (index, areas.back());
    state.tabbed = true;
    state.inCorner.reset();
    state.area = area;
    state.spread = areas;
    state.titles.assign (count, {});

    for (size_t p = 0; p < state.tabsFrom; ++p)
    {
        auto partArea = areas[p];
        const auto title = partArea.removeFromTop (getTitleHeight (column[p]));

        // One that stands at the end (a synth's level): at the others' foot, beside the controls a picture over controls has.
        if (column[p].standsAtEnd && ! column[p].grows)
            partArea = partArea.removeFromBottom (std::min (partArea.getHeight(), getHeightsAt (column[p], partArea.getWidth()).height));

        placeTitled ((size_t) index, p, title, partArea);
    }
}

void DeviceLayout::placeFlat (int index, juce::Rectangle<int> area, size_t from, size_t to)
{
    // The parts from one to another side by side, each at its own width under its title, what is to spare to those that take
    // width; the column's others hidden (on other pages).
    placeInRows (index, area, { (size_t) index, from, std::min (to, columns[(size_t) index].size()), true });
}

void DeviceLayout::placeInRows (int index, juce::Rectangle<int> area, const PagePiece& piece)
{
    auto& column = columns[(size_t) index];
    auto& state = *states[(size_t) index];
    state.tabbed = false;
    state.area = area;
    state.tabNote = {};
    state.spread.clear();
    state.spreadLeads.clear();
    state.titles.assign (column.size(), {});

    for (auto* tab : state.tabs)
        tab->setVisible (false);

    for (size_t p = 0; p < column.size(); ++p)
        if (p < piece.from || p >= piece.to)
            hidePart (column[p]);

    // Its rows, each as tall as its tallest part under a title's row where one is titled; one with a part that grows takes
    // what is left over, as rows give way to the height there is.
    std::vector<std::pair<size_t, size_t>> rows;
    auto rowFrom = piece.from;

    for (const auto next : piece.rowsFrom)
    {
        rows.emplace_back (rowFrom, next);
        rowFrom = next;
    }

    rows.emplace_back (rowFrom, piece.to);
    std::vector<std::pair<int, int>> heights;
    std::vector<bool> grows;

    for (const auto& [from, to] : rows)
    {
        const auto widths = getSideBySideWidths ((size_t) index, from, to, area.getWidth(), area.getHeight());
        auto title = 0, wanted = 0, least = 0;
        auto growing = false;

        for (auto p = from; p < to; ++p)
        {
            const auto partHeights = getHeightsAt (column[p], widths[p - from]);
            title = std::max (title, getTitleHeight (column[p]));
            wanted = std::max (wanted, partHeights.height);
            least = std::max (least,
                              widths[p - from] < column[p].width ? std::max (partHeights.minimum, partHeights.whole) : partHeights.minimum);
            growing = growing || column[p].grows;
        }

        heights.emplace_back (title + std::max (wanted, least), title + least);
        grows.push_back (growing);
    }

    const auto rowHeights = rows.size() == 1 ? std::vector<int> { area.getHeight() } : fitRowHeights (heights, grows, area.getHeight());

    for (size_t r = 0; r < rows.size(); ++r)
    {
        placeSideBySide ((size_t) index, area.removeFromTop (rowHeights[r]), rows[r].first, rows[r].second, r == 0 ? state.leads : true);
        area.removeFromTop (partGap);
    }
}

void DeviceLayout::placeSideBySide (size_t index, juce::Rectangle<int> area, size_t from, size_t to, bool leads)
{
    auto& column = columns[index];
    auto& state = *states[index];
    const auto widths = getSideBySideWidths (index, from, to, area.getWidth(), area.getHeight());
    auto left = area;

    for (auto p = from; p < to; ++p)
    {
        if (p > from)
            left.removeFromLeft (columnGap);

        const auto cell = left.removeFromLeft (widths[p - from]);
        state.spread.push_back (cell);
        state.spreadLeads.push_back (p == from && leads);

        auto partArea = cell;
        const auto title = partArea.removeFromTop (getTitleHeight (column[p]));

        // One that stands at the end (a synth's level): at the others' foot, where it shares its row; alone, at its top.
        if (column[p].standsAtEnd && ! column[p].grows && to - from > 1)
            partArea = partArea.removeFromBottom (std::min (partArea.getHeight(), getHeightsAt (column[p], partArea.getWidth()).height));

        placeTitled (index, p, title, partArea);
    }
}

void DeviceLayout::placeTitled (size_t index, size_t p, juce::Rectangle<int> title, juce::Rectangle<int> content)
{
    auto& part = columns[index][p];
    auto& state = *states[index];

    if (part.titleSwitch != nullptr)
    {
        part.titleSwitch->setVisible (true);
        part.titleSwitch->setBounds (title.removeFromRight (titleHeight + Space::xs).withSizeKeepingCentre (titleHeight, titleHeight));
    }

    placeTitleControl (part, title);
    state.titles[p] = title;
    placeNoteArea (index, p);

    if (part.content != nullptr)
    {
        part.content->setVisible (true);
        part.content->setBounds (content.withHeight (
            part.grows ? content.getHeight() : std::min (content.getHeight(), getHeightsAt (part, content.getWidth()).height)));
    }
}

void DeviceLayout::placeTitleControl (const Part& part, juce::Rectangle<int>& title) const
{
    // After the title's words, up to its switch; the title then as wide as its words.
    if (part.titleControl == nullptr)
        return;

    const auto words = std::min (title.getWidth(), getTitleWordsWidth (part.title));
    auto row = title.withTrimmedLeft (words + Space::s);
    title.setWidth (words);
    part.titleControl->setVisible (true);
    part.titleControl->setBounds (row);
}

void DeviceLayout::paint (juce::Graphics& g) const
{
    const auto& p = getPalette (editor);

    for (size_t i = 0; i < columns.size(); ++i)
    {
        const auto& state = *states[i];

        // Each column a plate (ui/theme/Materials.h): in Classic a line before each column but the first in its row or on its
        // page. A column whose parts show side by side, a plate for each of its areas, as columns side by side; in rows of
        // parts, no line before the first of each row.
        const auto plates = state.spread.empty() ? std::span<const juce::Rectangle<int>> (&state.area, 1)
                                                 : std::span<const juce::Rectangle<int>> (state.spread);

        for (size_t n = 0; n < plates.size(); ++n)
        {
            const auto& plate = plates[n];

            if (! plate.isEmpty())
                drawPlate (g, getLook (editor), p,
                           { .kind = PlateKind::column,
                             .area = plate.toFloat(),
                             .divider = (state.spreadLeads.empty() ? n == 0 && state.leads : (bool) state.spreadLeads[n])
                                            ? juce::Rectangle<int>()
                                            : juce::Rectangle<int> (plate.getX() - columnGap / 2, plate.getY(), 1, plate.getHeight()) });
        }

        // Its parts' titles as given, in Title Case, as the look's pane headers are (SectionHeader.h): semibold, in the text
        // colour; faint while the part is off; a note after one's words, faint.
        g.setFont (getTitleFont());

        for (size_t t = 0; t < state.titles.size() && t < columns[i].size(); ++t)
        {
            if (state.titles[t].isEmpty())
                continue;

            const auto title = getTitle ((int) i, (int) t);
            g.setColour (p.text.withMultipliedAlpha (isPartFaint ((int) i, (int) t) ? SwitchTint::partOff : 1.0f));
            g.drawText (title, state.titles[t], juce::Justification::centredLeft, true);

            if (const auto& note = state.notes[t]; note.isNotEmpty())
            {
                g.setColour (p.text.withMultipliedAlpha (SwitchTint::partOff));
                g.drawText (note, state.noteAreas[t], juce::Justification::centredLeft, true);
            }
        }

        // Under tabs, the shown part's note in their row, faint, in the tabs' words.
        if (! state.tabNote.isEmpty() && state.tabNotePart >= 0)
        {
            g.setFont (getTabFont());
            g.setColour (p.text.withMultipliedAlpha (SwitchTint::partOff));
            g.drawText (state.notes[(size_t) state.tabNotePart], state.tabNote, juce::Justification::centredLeft, false);
        }
    }
}

int DeviceLayout::getNumParts (int column) const
{
    return juce::isPositiveAndBelow (column, (int) columns.size()) ? (int) columns[(size_t) column].size() : 0;
}

juce::String DeviceLayout::getTitle (int column, int part) const
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return {};

    return columns[(size_t) column][(size_t) part].title;
}

juce::String DeviceLayout::getPartName (int column, int part) const
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return {};

    return getNameAlone (columns[(size_t) column][(size_t) part]);
}

std::vector<DeviceLayout::InCorner> DeviceLayout::getPartsInCorners() const
{
    std::vector<InCorner> result;

    for (const auto& state : states)
        if (state->inCorner.has_value())
            result.push_back (*state->inCorner);

    return result;
}

juce::Button* DeviceLayout::getPartTab (int column, int part) const
{
    return juce::isPositiveAndBelow (column, (int) states.size()) ? states[(size_t) column]->tabs[part] : nullptr;
}

bool DeviceLayout::isPartOff (int column, int part) const
{
    if (! juce::isPositiveAndBelow (part, getNumParts (column)))
        return false;

    const auto* partSwitch = dynamic_cast<const juce::Button*> (columns[(size_t) column][(size_t) part].titleSwitch);
    return partSwitch != nullptr && ! partSwitch->getToggleState();
}

bool DeviceLayout::usesTabs (int column) const
{
    return juce::isPositiveAndBelow (column, (int) states.size()) && states[(size_t) column]->tabbed;
}

int DeviceLayout::getShownPart (int column) const
{
    return juce::isPositiveAndBelow (column, (int) states.size()) ? states[(size_t) column]->shown : 0;
}

void DeviceLayout::showPart (int column, int part)
{
    if (! juce::isPositiveAndBelow (column, (int) states.size())
        || ! juce::isPositiveAndBelow (part, (int) columns[(size_t) column].size()))
        return;

    auto& state = *states[(size_t) column];
    state.shown = part;
    chosenPart = std::make_pair ((size_t) column, (size_t) part); // the page that shows it where the column splits into pages

    if (state.tabbed)
    {
        placeAgain (column);
        editor.repaint();
    }
}

void DeviceLayout::placeAgain (int column)
{
    auto& state = *states[(size_t) column];

    if (! state.tabbed)
        return;

    state.inCorner.reset();

    if (state.spreads)
        placeSpread (column, state.area);
    else
        placeTabs (column, state.area);
}
//==============================================================================
PageTab::PageTab (const juce::String& name)
    : juce::Button (name)
{
    setButtonRole (*this, ButtonRole::tab);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were: Space still plays
    setTitle (name);
    setTooltip (words::deviceLayout::shows (name));
    setClickingTogglesState (true);
}

int PageTab::getIdealWidth() const
{
    const auto textWidth =
        getButtonText().isEmpty() ? 0 : juce::roundToInt (juce::GlyphArrangement::getStringWidth (pageTabLook.getFont(), getButtonText()));
    return textWidth + 2 * TabTint::pageTextInset;
}

bool PageTab::keyPressed (const juce::KeyPress& key)
{
    if (key.isKeyCode (juce::KeyPress::leftKey) || key.isKeyCode (juce::KeyPress::rightKey))
    {
        if (onArrow != nullptr)
            onArrow (key.isKeyCode (juce::KeyPress::leftKey) ? -1 : 1);

        return true;
    }

    if (key.isKeyCode (juce::KeyPress::spaceKey))
    {
        triggerClick();
        return true;
    }

    return juce::Button::keyPressed (key);
}

void PageTab::paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown)
{
    paintTab (g, *this, getLocalBounds().toFloat(), getToggleState(), isMouseOver, isMouseDown, pageTabLook);
}
} // namespace phazite::ui
