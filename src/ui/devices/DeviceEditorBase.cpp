// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceEditorBase.h"
#include "DeviceTint.h"
#include "model/base/Utf8.h"
#include "ui/components/PowerSwitch.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>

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
    return { .title = title,
             .content = &made,
             .width = made.getPreferredWidth(),
             .height = made.getPreferredHeight(),
             .minimumHeight = made.getPreferredHeight(),
             .heightsAt = [&made] (int width) -> DeviceLayout::Part::Heights
             {
                 const auto height = made.getHeightForWidth (width);
                 return { height, height };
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
             } };
}

void DeviceEditorBase::setParts (std::vector<DeviceLayout::Column> columns, std::vector<int> sideTabColumns)
{
    layouts.push_back (std::make_unique<DeviceLayout> (*this, std::move (columns)));

    for (const auto column : sideTabColumns)
        layouts.back()->setSideTabs (column);

    // Its own size, as a window of its own first shows it: its parts side by side, or where that is wider than such a window
    // should be, wrapped into rows that wide.
    const auto width = std::min (getWidthForHeight (0), maximumWindowWidth);
    setSize (width, getHeightForWidth (width));
}

void DeviceEditorBase::setModes (devices::DeviceParameter modeParameter, std::vector<std::vector<DeviceLayout::Column>> modes,
                                 const std::vector<juce::String>& tooltips)
{
    auto& tabs = keep (std::make_unique<ChoiceTabs> (device, modeParameter, tooltips));
    modeTabs = &tabs;
    addControl (modeParameter, tabs);
    addAndMakeVisible (tabs);

    for (auto& columns : modes)
        layouts.push_back (std::make_unique<DeviceLayout> (*this, std::move (columns)));

    // The mode's parts at once, and as the mode changes: by a tab's click, or elsewhere.
    shownMode = juce::jlimit (0, (int) layouts.size() - 1, tabs.getChosen());
    tabs.onChange = [this] (int mode) { showMode (mode); };

    const auto width = std::min (getWidthForHeight (0), maximumWindowWidth);
    setSize (width, getHeightForWidth (width));
    showMode (shownMode);
}

void DeviceEditorBase::showMode (int mode)
{
    if (! juce::isPositiveAndBelow (mode, (int) layouts.size()))
        return;

    shownMode = mode;
    resized();
    repaint();
    modeShown (mode);
}

int DeviceEditorBase::getTabsHeight() const noexcept
{
    return modeTabs != nullptr ? ChoiceTabs::height + Space::xs : 0;
}

juce::Rectangle<int> DeviceEditorBase::getPartsArea() const
{
    return getLocalBounds().reduced (margin, marginY).withTrimmedTop (getTabsHeight());
}

// With modes, as wide and as tall as the widest and tallest of them, so that it keeps its size from mode to mode.
int DeviceEditorBase::getMinimumHeight() const
{
    auto height = 0;

    for (const auto& layout : layouts)
        height = std::max (height, layout->getMinimumHeight());

    return 2 * marginY + getTabsHeight() + height;
}

int DeviceEditorBase::getWidthForHeight (int) const
{
    auto width = 0;

    for (const auto& layout : layouts)
        width = std::max (width, layout->getWidth());

    return 2 * margin + width;
}

int DeviceEditorBase::getHeightForWidth (int width) const
{
    auto height = 0;

    for (const auto& layout : layouts)
        height = std::max (height, layout->getHeightForWidth (width - 2 * margin));

    return 2 * marginY + getTabsHeight() + height;
}

int DeviceEditorBase::getMinimumWidth() const
{
    auto width = 0;

    for (const auto& layout : layouts)
        width = std::max (width, layout->getMinimumWidth());

    return 2 * margin + width;
}

int DeviceEditorBase::getMinimumHeightAtWidth (int width) const
{
    auto height = 0;

    for (const auto& layout : layouts)
        height = std::max (height, layout->getMinimumHeightForWidth (width - 2 * margin));

    return 2 * marginY + getTabsHeight() + height;
}

void DeviceEditorBase::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);

    if (! layouts.empty())
        getLayout().paint (g);
}

void DeviceEditorBase::lookAndFeelChanged()
{
    applyDeviceTint (*this, device);
}

void DeviceEditorBase::resized()
{
    if (layouts.empty())
        return;

    if (modeTabs != nullptr)
        modeTabs->setBounds (getLocalBounds().reduced (margin, marginY).removeFromTop (ChoiceTabs::height));

    // The other modes' parts hidden first, as a part they share shows in the mode shown.
    for (size_t i = 0; i < layouts.size(); ++i)
        if ((int) i != shownMode)
            layouts[i]->hide();

    getLayout().layOut (getPartsArea());
}
} // namespace phazite::ui
