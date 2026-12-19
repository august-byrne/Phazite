// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceEditorBase.h"
#include "DeviceTint.h"
#include "model/base/Utf8.h"
#include "ui/components/PowerSwitch.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <numeric>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

DeviceEditorBase::DeviceEditorBase (const DeviceHandle& d)
    : device (d)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    if (const auto* info = device.getInfo())
        setTitle (phazite::toString (info->name));

    applyDeviceTint (*this, device);
}

DeviceEditorBase::~DeviceEditorBase() = default;

juce::Component* DeviceEditorBase::findControl (devices::DeviceParameter parameter) const
{
    // Where several show it (in each of a device's modes), the one that shows now.
    const auto isShown = [this] (const juce::Component& control)
    {
        for (const auto* each = &control; each != nullptr && each != this; each = each->getParentComponent())
            if (! each->isVisible())
                return false;

        return true;
    };

    juce::Component* found = nullptr;
    const auto consider = [&found, &isShown] (juce::Component* control)
    {
        if (control != nullptr && (found == nullptr || (! isShown (*found) && isShown (*control))))
            found = control;
    };

    for (auto* each : controls)
        consider (each->findControl (parameter));

    for (const auto& [index, control] : ownControls)
        if (index == parameter.getIndex())
            consider (control);

    return found;
}

juce::Component* DeviceEditorBase::findControlForTests (std::string_view parameterID) const
{
    const auto* info = device.getInfo();
    const auto index = info != nullptr ? devices::findParameter (*info, parameterID) : -1;
    return index >= 0 ? findControl (devices::DeviceParameter::atIndex (index)) : nullptr;
}

void DeviceEditorBase::addControl (devices::DeviceParameter parameter, juce::Component& control)
{
    jassert (findParameterInfo (device, parameter) != nullptr); // the device has no such parameter
    ownControls.emplace_back (parameter.getIndex(), &control);
}

ParameterControls& DeviceEditorBase::makeControls (const std::vector<ParameterEntry>& parameters, int columns, ParameterControls::Size size,
                                                   const juce::String& dropFromNames)
{
    auto& made = keep (std::make_unique<ParameterControls> (device, parameters, columns, size, dropFromNames));
    controls.push_back (&made);
    return made;
}

DeviceLayout::Part DeviceEditorBase::makeControlsPart (const juce::String& title, const std::vector<ParameterEntry>& parameters,
                                                       int columns, ParameterControls::Size size)
{
    auto& made = makeControls (parameters, columns, size, title);
    made.wrapWhereNarrow();

    // Untitled, it is named by its first control's name, under tabs and on a page.
    if (title.isEmpty() && ! parameters.empty())
        if (const auto* info = findParameterInfo (device, parameters.front().parameter))
            made.setTitle (parameters.front().shownName.isNotEmpty() ? parameters.front().shownName : phazite::toString (info->name));

    return { .title = title,
             .content = &made,
             .width = made.getPreferredWidth(),
             .height = made.getPreferredHeight(),
             .minimumHeight = made.getPreferredHeight(),
             .heightsAt = [&made] (int width) -> DeviceLayout::Part::Heights
             {
                 const auto whole = made.getPreferredHeightForWidth (width);
                 return { .height = whole, .minimum = made.getHeightForWidth (width), .whole = whole };
             } };
}

namespace
{
    // A part's switch: its parameter's, which the ticker brings up to date (an undo, automation), the part faint while it is off.
    class PartSwitch : public PowerSwitch,
                       private DisplayTicker::Display
    {
    public:
        PartSwitch (const DeviceHandle& device, devices::DeviceParameter parameter, juce::Component& content)
            : PowerSwitch (getParameterName (device, parameter)),
              DisplayTicker::Display (static_cast<juce::Component&> (*this)),
              part (&content)
        {
            setTooltip (words::deviceEditorBase::tooltips::switchesItOnOr);
            attachment.setParameter (getParameterOf (device, parameter));
            attachment.onSwitched = [this] { showState(); }; // as it switches, not at a right-click, which shows its menu
            showState();
        }

    private:
        ToggleAttachment attachment { *this };
        juce::Component::SafePointer<juce::Component> part;

        static juce::String getParameterName (const DeviceHandle& device, devices::DeviceParameter parameter)
        {
            if (const auto* info = findParameterInfo (device, parameter))
                return phazite::toString (info->name);

            return words::deviceEditorBase::texts::on;
        }

        void showState()
        {
            if (part != nullptr)
                part->setAlpha (getToggleState() ? 1.0f : SwitchTint::partOff);
        }

        void tick() override
        {
            attachment.update();
            showState();
        }
    };

    // A picture over controls, as one part's content. The controls wrap into more rows where they are narrower than their
    // knobs, if that leaves the picture its least height, and else narrow only, as the picture keeps its room.
    struct PictureAndControls : public juce::Component
    {
        PictureAndControls (juce::Component& p, ParameterControls& c, int pictureMinimum)
            : picture (p),
              controls (c),
              pictureMinimumHeight (pictureMinimum)
        {
            addAndMakeVisible (picture);
            addAndMakeVisible (controls);
        }

        void resized() override
        {
            controls.wrapWhereNarrow (getHeight() - Space::xs - controls.getHeightWhereWrapped (getWidth()) >= pictureMinimumHeight);
            auto area = getLocalBounds();
            controls.setBounds (area.removeFromBottom (controls.getHeightForWidth (getWidth())));
            area.removeFromBottom (Space::xs);
            picture.setBounds (area);
        }

        juce::Component& picture;
        ParameterControls& controls;
        const int pictureMinimumHeight;
    };
} // namespace

juce::Component& DeviceEditorBase::makePartSwitch (devices::DeviceParameter parameter, juce::Component& partContent)
{
    auto& made = keep (std::make_unique<PartSwitch> (device, parameter, partContent));
    addControl (parameter, made);
    return made;
}

DeviceLayout::Part DeviceEditorBase::makePicturePart (const juce::String& title, juce::Component& picture, int pictureHeight,
                                                      int pictureMinimumHeight, const std::vector<ParameterEntry>& parameters, int columns,
                                                      ParameterControls::Size size)
{
    auto& made = makeControls (parameters, columns, size, title);
    auto& part = keep (std::make_unique<PictureAndControls> (picture, made, pictureMinimumHeight));
    const auto below = Space::xs + made.getPreferredHeight();
    return { .title = title,
             .content = &part,
             .width = std::max (made.getPreferredWidth(), 3 * ParameterControls::getCellWidth (ParameterControls::Size::compact)),
             .height = pictureHeight + below,
             .minimumHeight = pictureMinimumHeight + below,
             .grows = true,
             .heightsAt = [&made, pictureHeight, pictureMinimumHeight] (int width) -> DeviceLayout::Part::Heights
             {
                 const auto controlsBelow = Space::xs + made.getHeightWhereWrapped (width);
                 return { pictureHeight + controlsBelow, pictureMinimumHeight + controlsBelow };
             },
             .takesWidth = true };
}

//==============================================================================
// The row along the editor's top: the modes' tabs or the views' tabs at its left, what the whole device is set by after them,
// and the More button at its right.
class DeviceEditorBase::Header : public juce::Component
{
public:
    ChoiceTabs* modes = nullptr;
    std::vector<PageTab*> viewTabs;
    std::vector<std::pair<juce::Component*, int>> items; // by their widths
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::unique_ptr<PageTab> more;

    void resized() override
    {
        auto area = getLocalBounds();

        if (more != nullptr && more->isVisible())
        {
            more->setBounds (area.removeFromRight (std::min (more->getIdealWidth(), area.getWidth())));
            area.removeFromRight (Space::m);
        }

        if (modes != nullptr)
        {
            modes->setBounds (area.removeFromLeft (std::min (modes->getIdealWidth(), area.getWidth())));
            area.removeFromLeft (Space::m);
        }

        for (auto* tab : viewTabs)
        {
            tab->setBounds (area.removeFromLeft (std::min (tab->getIdealWidth(), area.getWidth())));
            area.removeFromLeft (Space::xs);
        }

        if (! viewTabs.empty())
            area.removeFromLeft (Space::s);

        for (auto& [item, width] : items)
        {
            item->setBounds (area.removeFromLeft (std::min (width, area.getWidth())));
            area.removeFromLeft (Space::s);
        }
    }

    // The arrows move the keyboard's focus along the views' tabs and the More button, as along a layout's pages' bar.
    void moveFocus (const juce::Component& from, int step)
    {
        std::vector<juce::Component*> bar (viewTabs.begin(), viewTabs.end());

        if (more != nullptr && more->isVisible())
            bar.push_back (more.get());

        const auto at = std::find (bar.begin(), bar.end(), &from);

        if (at == bar.end())
            return;

        const auto index = (int) std::distance (bar.begin(), at) + step;

        if (juce::isPositiveAndBelow (index, (int) bar.size()))
            bar[(size_t) index]->grabKeyboardFocus();
    }
};

DeviceEditorBase::Header& DeviceEditorBase::getOrMakeHeader()
{
    if (header == nullptr)
    {
        header = std::make_unique<Header>();
        addAndMakeVisible (*header);
    }

    return *header;
}

void DeviceEditorBase::addHeaderChoice (devices::DeviceParameter parameter, const std::vector<juce::String>& tooltips)
{
    const auto* info = findParameterInfo (device, parameter);

    if (info == nullptr)
    {
        jassertfalse; // the device has no such parameter
        return;
    }

    auto& head = getOrMakeHeader();
    auto buttons = std::make_unique<ChoiceButtons> (device, parameter, ChoiceButtons::Direction::across, tooltips, getOptionTexts (*info));
    auto& made = *buttons;
    addControl (parameter, made);
    head.items.emplace_back (&made, made.getCompactWidth());
    head.addAndMakeVisible (made);
    head.owned.push_back (std::move (buttons));
}

void DeviceEditorBase::addHeaderSwitch (devices::DeviceParameter parameter, const juce::String& shownName)
{
    const auto* info = findParameterInfo (device, parameter);

    if (info == nullptr)
    {
        jassertfalse; // the device has no such parameter
        return;
    }

    auto& head = getOrMakeHeader();
    auto handle = getParameterOf (device, parameter);
    auto toggle = std::make_unique<ParameterSwitch> (device, parameter, shownName.isNotEmpty() ? shownName : phazite::toString (info->name),
                                                     describeParameter (*info, handle));
    auto& made = *toggle;
    addControl (parameter, made);
    head.items.emplace_back (&made, made.getPreferredWidth());
    head.addAndMakeVisible (made);
    head.owned.push_back (std::move (toggle));
}

void DeviceEditorBase::addToHeader (juce::Component& component, int width)
{
    auto& head = getOrMakeHeader();
    head.items.emplace_back (&component, width);
    head.addAndMakeVisible (component);
}

void DeviceEditorBase::setCorner (DeviceLayout::Column column)
{
    cornerLayout = std::make_unique<DeviceLayout> (*this, std::vector<DeviceLayout::Column> { std::move (column) });
}

void DeviceEditorBase::addView (juce::String name, std::vector<DeviceLayout::Column> columns, int mode, bool more,
                                const std::vector<int>& sideTabColumns)
{
    View view;
    view.name = std::move (name);
    view.layout = std::make_unique<DeviceLayout> (*this, std::move (columns));
    view.mode = mode;
    view.more = more;

    for (const auto column : sideTabColumns)
        view.layout->setSideTabs (column);

    views.push_back (std::move (view));
}

void DeviceEditorBase::setParts (std::vector<DeviceLayout::Column> columns, std::vector<int> sideTabColumns)
{
    addView ({}, std::move (columns), 0, false, sideTabColumns);
    finishLayout();
}

void DeviceEditorBase::setParts (std::vector<DeviceLayout::Column> main, std::vector<DeviceLayout::Column> more)
{
    addView ({}, std::move (main), 0, false);
    addView ({}, std::move (more), 0, true);
    finishLayout();
}

void DeviceEditorBase::setViews (std::vector<ViewParts> parts)
{
    hasNamedViews = true;

    for (auto& view : parts)
        addView (view.name, std::move (view.columns), 0, false, view.sideTabColumns);

    finishLayout();
}

void DeviceEditorBase::setModes (devices::DeviceParameter modeParameter, std::vector<std::vector<DeviceLayout::Column>> modes,
                                 const std::vector<juce::String>& tooltips)
{
    std::vector<ModeParts> parts;

    for (auto& columns : modes)
        parts.push_back ({ std::move (columns), {} });

    setModes (modeParameter, std::move (parts), tooltips);
}

void DeviceEditorBase::setModes (devices::DeviceParameter modeParameter, std::vector<ModeParts> modes,
                                 const std::vector<juce::String>& tooltips)
{
    auto& head = getOrMakeHeader();
    auto& tabs = keep (std::make_unique<ChoiceTabs> (device, modeParameter, tooltips));
    modeTabs = &tabs;
    head.modes = &tabs;
    addControl (modeParameter, tabs);
    head.addAndMakeVisible (tabs);

    for (size_t mode = 0; mode < modes.size(); ++mode)
    {
        addView ({}, std::move (modes[mode].main), (int) mode, false);

        if (! modes[mode].more.empty())
            addView ({}, std::move (modes[mode].more), (int) mode, true);
    }

    // The mode's parts at once, and as the mode changes: by a tab's click, or elsewhere.
    shownMode = juce::jlimit (0, (int) modes.size() - 1, tabs.getChosen());
    tabs.onChange = [this] (int mode) { showMode (mode); };
    finishLayout();
    showMode (shownMode);
}

void DeviceEditorBase::finishLayout()
{
    // The views' tabs and the More button, where it has them.
    if (hasNamedViews && views.size() > 1)
    {
        auto& head = getOrMakeHeader();

        for (size_t i = 0; i < views.size(); ++i)
        {
            auto tab = std::make_unique<PageTab> (views[i].name, false);
            tab->setClickingTogglesState (false); // lit while its view shows
            tab->onClick = [this, i] { chooseView ((int) i); };
            tab->onArrow = [this, t = tab.get()] (int step) { header->moveFocus (*t, step); };
            head.addAndMakeVisible (*tab);
            head.viewTabs.push_back (tab.get());
            views[i].tab = std::move (tab);
        }
    }

    if (std::any_of (views.begin(), views.end(), [] (const View& view) { return view.more; }))
    {
        auto& head = getOrMakeHeader();
        head.more = std::make_unique<PageTab> (juce::String (words::deviceEditorBase::more), false);
        head.more->setClickingTogglesState (false); // lit while the More view shows
        head.more->setTooltip (words::deviceEditorBase::tooltips::moreShowsTheRest);
        head.more->onClick = [this]
        {
            const auto showingMore = views[(size_t) shownView].more;

            for (size_t i = 0; i < views.size(); ++i)
                if (views[i].mode == shownMode && views[i].more != showingMore)
                    return chooseView ((int) i);
        };
        head.more->onArrow = [this] (int step) { header->moveFocus (*header->more, step); };
        head.addChildComponent (*head.more);
    }

    shownView = getCandidates().front();

    // Its own size, as a window of its own first shows it: its views side by side, where they are no wider than such a window
    // shows them, else its widest view, or where that is wider than such a window should be, wrapped into rows that wide.
    const auto all = getAllSideBySideWidth();
    const auto width = all <= maximumSideBySideWidth ? all : std::min (getWidthForHeight (0), maximumWindowWidth);
    setSize (width, getHeightForWidth (width));
}

int DeviceEditorBase::getNumLayouts() const noexcept
{
    return modeTabs != nullptr ? modeTabs->getNumTabs() : 1;
}

const DeviceLayout& DeviceEditorBase::getModeLayout (int mode) const
{
    for (const auto& view : views)
        if (view.mode == mode && ! view.more)
            return *view.layout;

    return *views.front().layout;
}

juce::Button* DeviceEditorBase::getViewTab (int view) const
{
    return juce::isPositiveAndBelow (view, (int) views.size()) ? views[(size_t) view].tab.get() : nullptr;
}

juce::Component* DeviceEditorBase::getHeader() const noexcept
{
    return header.get();
}

juce::Button* DeviceEditorBase::getMoreButton() const noexcept
{
    return header != nullptr ? header->more.get() : nullptr;
}

bool DeviceEditorBase::isViewShown (int view) const
{
    return std::find (shownGroup.begin(), shownGroup.end(), view) != shownGroup.end();
}

void DeviceEditorBase::showView (int view)
{
    chooseView (view);
}

void DeviceEditorBase::chooseView (int view)
{
    if (! juce::isPositiveAndBelow (view, (int) views.size()) || views[(size_t) view].mode != shownMode)
        return;

    shownView = view;
    resized();
    repaint();
}

void DeviceEditorBase::showMode (int mode)
{
    if (modeTabs == nullptr || ! juce::isPositiveAndBelow (mode, modeTabs->getNumTabs()))
        return;

    // Its More, if the More was chosen and it has one; else its Main.
    const auto wasMore = ! views.empty() && views[(size_t) shownView].more;
    shownMode = mode;
    const auto candidates = getCandidates();
    shownView = candidates.front();

    for (const auto view : candidates)
        if (views[(size_t) view].more == wasMore)
            shownView = view;

    resized();
    repaint();
    modeShown (mode);
}

std::vector<int> DeviceEditorBase::getCandidates() const
{
    std::vector<int> candidates;

    for (size_t i = 0; i < views.size(); ++i)
        if (hasNamedViews || views[i].mode == shownMode)
            candidates.push_back ((int) i);

    if (candidates.empty())
        candidates.push_back (0);

    return candidates;
}

std::vector<int> DeviceEditorBase::getGroupAt (int width) const
{
    const auto candidates = getCandidates();
    const auto widthOf = [this] (int view) { return views[(size_t) view].layout->getWidth(); };
    const auto fits = [&widthOf, width] (const std::vector<int>& group)
    {
        auto total = 0;

        for (size_t n = 0; n < group.size(); ++n)
            total += (n > 0 ? DeviceLayout::columnGap : 0) + widthOf (group[n]);

        return total <= width;
    };

    // A Main and its More: both where they fit, else the one chosen.
    if (! hasNamedViews)
        return candidates.size() > 1 && fits (candidates) ? candidates : std::vector<int> { shownView };

    // Named views: as many as fit from the one chosen, onward and then back; or those showing still, while they hold the one
    // chosen, fit and are as many, so that a click on a tab among them moves nothing.
    std::vector<int> group { shownView };

    for (auto next = shownView + 1; next < (int) views.size(); ++next)
    {
        auto wider = group;
        wider.push_back (next);

        if (! fits (wider))
            break;

        group = std::move (wider);
    }

    for (auto before = shownView - 1; before >= 0; --before)
    {
        auto wider = group;
        wider.insert (wider.begin(), before);

        if (! fits (wider))
            break;

        group = std::move (wider);
    }

    if (std::find (shownGroup.begin(), shownGroup.end(), shownView) != shownGroup.end() && fits (shownGroup)
        && shownGroup.size() >= group.size())
        return shownGroup;

    return group;
}

bool DeviceEditorBase::showsHeaderAt (int width) const
{
    if (header == nullptr)
        return false;

    // Its modes, its views' tabs or what the whole device is set by, always; the More button alone, while the Main and the
    // More don't fit side by side, which hides it.
    if (header->modes != nullptr || ! header->viewTabs.empty() || ! header->items.empty())
        return true;

    return header->more != nullptr && getGroupAt (width - 2 * margin - getCornerWidth()).size() == 1;
}

int DeviceEditorBase::getHeaderHeightAt (int width) const
{
    return showsHeaderAt (width) ? ChoiceTabs::height + Space::xs : 0;
}

int DeviceEditorBase::getCornerWidth() const
{
    return cornerLayout != nullptr ? cornerLayout->getWidth() + DeviceLayout::columnGap : 0;
}

int DeviceEditorBase::getAllSideBySideWidth() const
{
    // The widest mode's views side by side, or the named views'.
    auto widest = 0;

    for (int mode = 0; mode < std::max (1, getNumLayouts()); ++mode)
    {
        auto width = 0, count = 0;

        for (const auto& view : views)
            if (hasNamedViews || view.mode == mode)
                width += (count++ > 0 ? DeviceLayout::columnGap : 0) + view.layout->getWidth();

        widest = std::max (widest, width);
    }

    return 2 * margin + getCornerWidth() + widest;
}

juce::Rectangle<int> DeviceEditorBase::getViewsArea() const
{
    auto area = getLocalBounds().reduced (margin, marginY).withTrimmedTop (getHeaderHeightAt (getWidth()));

    if (cornerLayout != nullptr)
        area.removeFromRight (getCornerWidth());

    return area;
}

// With modes or views, as wide and as tall as the widest and tallest of them, so that it keeps its size from one to another;
// its header's row counted where it has one, at whatever width.
int DeviceEditorBase::getMinimumHeight() const
{
    auto height = cornerLayout != nullptr ? cornerLayout->getMinimumHeight() : 0;

    for (const auto& view : views)
        height = std::max (height, view.layout->getMinimumHeight());

    return 2 * marginY + (header != nullptr ? ChoiceTabs::height + Space::xs : 0) + height;
}

int DeviceEditorBase::getWidthForHeight (int) const
{
    auto width = 0;

    for (const auto& view : views)
        width = std::max (width, view.layout->getWidth());

    return 2 * margin + getCornerWidth() + width;
}

int DeviceEditorBase::getHeightForWidth (int width) const
{
    // Each view at the width it is given: its own, beside others, or all there is, where it takes width.
    const auto parts = width - 2 * margin - getCornerWidth();
    auto height = cornerLayout != nullptr ? cornerLayout->getHeightForWidth (cornerLayout->getWidth()) : 0;

    for (const auto& view : views)
        height = std::max (height,
                           view.layout->getHeightForWidth (view.layout->takesWidth() ? parts : std::min (parts, view.layout->getWidth())));

    return 2 * marginY + getHeaderHeightAt (width) + height;
}

int DeviceEditorBase::getMinimumWidth() const
{
    auto width = 0;

    for (const auto& view : views)
        width = std::max (width, view.layout->getMinimumWidth());

    return 2 * margin + getCornerWidth() + width;
}

int DeviceEditorBase::getMinimumHeightAtWidth (int width) const
{
    const auto parts = width - 2 * margin - getCornerWidth();
    auto height = cornerLayout != nullptr ? cornerLayout->getMinimumHeight() : 0;

    for (const auto& view : views)
        height = std::max (
            height, view.layout->getMinimumHeightForWidth (view.layout->takesWidth() ? parts : std::min (parts, view.layout->getWidth())));

    return 2 * marginY + getHeaderHeightAt (width) + height;
}

void DeviceEditorBase::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);

    for (const auto view : shownGroup)
        views[(size_t) view].layout->paint (g);

    if (cornerLayout != nullptr)
        cornerLayout->paint (g);
}

void DeviceEditorBase::lookAndFeelChanged()
{
    applyDeviceTint (*this, device);
}

void DeviceEditorBase::resized()
{
    if (views.empty())
        return;

    auto area = getViewsArea();

    if (cornerLayout != nullptr)
        cornerLayout->layOut (getLocalBounds()
                                  .reduced (margin, marginY)
                                  .withTrimmedTop (getHeaderHeightAt (getWidth()))
                                  .removeFromRight (cornerLayout->getWidth()),
                              true);

    // The views that show: the others hidden first, as a part they share shows in the view shown.
    shownGroup = getGroupAt (area.getWidth());

    for (size_t i = 0; i < views.size(); ++i)
        if (! isViewShown ((int) i))
            views[i].layout->hide();

    if (shownGroup.size() == 1)
    {
        views[(size_t) shownGroup.front()].layout->layOut (area);
    }
    else
    {
        // Side by side, each at its own width; what is to spare to those that take width, shared, else left at the right.
        std::vector<int> widths;
        auto used = 0, taking = 0;

        for (const auto view : shownGroup)
        {
            widths.push_back (views[(size_t) view].layout->getWidth());
            used += (used > 0 ? DeviceLayout::columnGap : 0) + widths.back();
            taking += views[(size_t) view].layout->takesWidth() ? 1 : 0;
        }

        const auto spare = std::max (0, area.getWidth() - used);

        for (size_t n = 0; n < shownGroup.size() && taking > 0; ++n)
            if (views[(size_t) shownGroup[n]].layout->takesWidth())
                widths[n] += spare / taking;

        for (size_t n = 0; n < shownGroup.size(); ++n)
        {
            if (n > 0)
                area.removeFromLeft (DeviceLayout::columnGap);

            views[(size_t) shownGroup[n]].layout->layOut (area.removeFromLeft (widths[n]), n > 0);
        }
    }

    // The header: the views' tabs lit while their views show, and the More button lit while the More shows, hidden while it
    // shows beside the Main.
    if (header != nullptr)
    {
        for (size_t i = 0; i < views.size(); ++i)
            if (views[i].tab != nullptr)
                views[i].tab->setToggleState (isViewShown ((int) i), juce::dontSendNotification);

        if (header->more != nullptr)
        {
            const auto candidates = getCandidates();
            const auto hasMore =
                std::any_of (candidates.begin(), candidates.end(), [this] (int view) { return views[(size_t) view].more; });
            header->more->setVisible (hasMore && shownGroup.size() == 1);
            header->more->setToggleState (views[(size_t) shownView].more, juce::dontSendNotification);
        }

        header->setVisible (showsHeaderAt (getWidth()));
        header->setBounds (getLocalBounds().reduced (margin, marginY).removeFromTop (ChoiceTabs::height));
        header->resized();
    }
}
} // namespace phazite::ui
