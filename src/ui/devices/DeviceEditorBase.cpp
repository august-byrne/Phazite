// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceEditorBase.h"
#include "DeviceTint.h"
#include "SidechainMenus.h"
#include "model/base/Utf8.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PictureList.h"
#include "ui/components/PowerSwitch.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <utility>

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

DeviceEditorBase::~DeviceEditorBase()
{
    closeValueBeside();
}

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

void DeviceEditorBase::setControlParameters (juce::Component& control, const std::vector<devices::DeviceParameter>& parameters)
{
    std::erase_if (ownControls, [&control] (const auto& own) { return own.second == &control; });

    for (const auto parameter : parameters)
        addControl (parameter, control);
}

ParameterControls& DeviceEditorBase::makeControls (const std::vector<ParameterEntry>& parameters, int columns, ParameterControls::Size size,
                                                   const juce::String& dropFromNames)
{
    auto& made = keep (std::make_unique<ParameterControls> (device, parameters, columns, size, dropFromNames));
    controls.push_back (&made);
    return made;
}

juce::String DeviceEditorBase::getFirstName (const std::vector<ParameterEntry>& parameters) const
{
    if (parameters.empty())
        return {};

    if (parameters.front().shownName.isNotEmpty())
        return parameters.front().shownName;

    const auto* info = findParameterInfo (device, parameters.front().parameter);
    return info != nullptr ? phazite::toString (info->name) : juce::String();
}

DeviceLayout::Part DeviceEditorBase::makeControlsPart (const juce::String& title, const std::vector<ParameterEntry>& parameters,
                                                       int columns, ParameterControls::Size size)
{
    auto& made = makeControls (parameters, columns, size, title);
    made.wrapWhereNarrow();

    return { .title = title,
             .name = title.isEmpty() ? getFirstName (parameters) : juce::String(),
             .content = &made,
             .width = made.getPreferredWidth(),
             .height = made.getPreferredHeight(),
             .minimumHeight = made.getPreferredHeight(),
             .heightsAt = [&made] (int width) -> DeviceLayout::Part::Heights
             {
                 const auto whole = made.getPreferredHeightForWidth (width);
                 return { .height = whole, .minimum = made.getHeightForWidth (width), .whole = whole };
             },
             .wrapsTo = made.getNarrowestWholeWidth(),
             .freeAtEnd = [&made] (int width, int height) { return made.getRoomAtEnd (width, height); } };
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
            attachment.onSwitched = [this] { showState(); }; // as it switches, not at a right-click, which shows its menu
            setParameter (device, parameter);
        }

        void setParameter (const DeviceHandle& device, devices::DeviceParameter parameter)
        {
            setName (getParameterName (device, parameter));
            setTitle (getName());
            setTooltip (getHelp (device, parameter));
            attachment.setParameter (getParameterOf (device, parameter));
            attachment.update();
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

        // What the switch does, where its parameter says (the FM's Filter Envelope On), as a control's tooltip says it; else
        // that it switches its part.
        static juce::String getHelp (const DeviceHandle& device, devices::DeviceParameter parameter)
        {
            if (const auto* info = findParameterInfo (device, parameter); info != nullptr && ! info->help.empty())
                return describeParameter (*info, getParameterOf (device, parameter));

            return words::deviceEditorBase::tooltips::switchesItOnOr;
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

    // Large knobs in a row, and compact ones at its right end, level with its foot; narrower, the compact ones under the large
    // ones' right end.
    class HeroRow : public juce::Component
    {
    public:
        HeroRow (ParameterControls& largeControls, ParameterControls& compactControls)
            : large (largeControls),
              compact (compactControls)
        {
            large.wrapWhereNarrow();
            addAndMakeVisible (large);
            addAndMakeVisible (compact);
        }

        int getPreferredWidth() const { return large.getPreferredWidth() + Space::m + compact.getPreferredWidth(); }
        int getPreferredHeight() const { return std::max (large.getPreferredHeight(), compact.getPreferredHeight()); }

        // Its heights at a width: in one row where that fits it, else the compact ones under the large ones.
        DeviceLayout::Part::Heights getHeightsAt (int width) const
        {
            if (width >= getPreferredWidth())
                return { .height = getPreferredHeight(), .minimum = getPreferredHeight(), .whole = getPreferredHeight() };

            const auto under = Space::xs + compact.getPreferredHeight();
            const auto whole = large.getPreferredHeightForWidth (width) + under;
            return { .height = whole, .minimum = large.getHeightForWidth (width) + under, .whole = whole };
        }

        void resized() override
        {
            auto area = getLocalBounds();

            if (area.getWidth() < getPreferredWidth())
            {
                auto under = area.removeFromBottom (compact.getPreferredHeight());
                compact.setBounds (under.removeFromRight (std::min (under.getWidth(), compact.getPreferredWidth())));
                large.setBounds (area.withTrimmedBottom (Space::xs));
                return;
            }

            large.setBounds (area.removeFromLeft (large.getPreferredWidth()).withHeight (large.getPreferredHeight()));
            const auto right = area.removeFromRight (std::min (area.getWidth(), compact.getPreferredWidth()));
            compact.setBounds (right.withTrimmedTop (std::max (0, large.getPreferredHeight() - compact.getPreferredHeight()))
                                   .withHeight (compact.getPreferredHeight()));
        }

    private:
        ParameterControls& large;   // the editor's
        ParameterControls& compact; // the editor's
    };
} // namespace

juce::Component& DeviceEditorBase::makePartSwitch (devices::DeviceParameter parameter, juce::Component& partContent)
{
    auto& made = keep (std::make_unique<PartSwitch> (device, parameter, partContent));
    addControl (parameter, made);
    return made;
}

void DeviceEditorBase::setPartSwitchParameter (juce::Component& partSwitch, devices::DeviceParameter parameter)
{
    auto* made = dynamic_cast<PartSwitch*> (&partSwitch);
    jassert (made != nullptr); // makePartSwitch() made it

    if (made == nullptr)
        return;

    made->setParameter (device, parameter);
    setControlParameters (partSwitch, { parameter });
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

DeviceLayout::Part DeviceEditorBase::makeHeroPart (const std::vector<ParameterEntry>& large, const std::vector<ParameterEntry>& compact)
{
    auto& largeControls = makeControls (large, (int) large.size(), ParameterControls::Size::large);
    auto& compactControls = makeControls (compact, (int) compact.size());
    auto& row = keep (std::make_unique<HeroRow> (largeControls, compactControls));

    return { .title = {},
             .name = getFirstName (large),
             .content = &row,
             .width = row.getPreferredWidth(),
             .height = row.getPreferredHeight(),
             .minimumHeight = row.getPreferredHeight(),
             .heightsAt = [kept = &row] (int width) { return kept->getHeightsAt (width); } };
}

//==============================================================================
// A choice of the header's as a list, where its buttons don't fit a row of the header by themselves: the same parameter, its
// options by their names, the one chosen brought in by
// the ticker as the buttons' is. The modes' too, where their tabs don't fit: then the tabs, hidden, are told of a change
// (follow), as the editor follows them.
namespace
{
    // A header's list's width: its longest option whole (PictureList::getWidthFor()).
    int getHeaderListWidth (const std::vector<juce::String>& options)
    {
        return PictureList::getWidthFor (options, false);
    }

    class HeaderList : public PictureList,
                       private DisplayTicker::Display
    {
    public:
        HeaderList (const DeviceHandle& device, devices::DeviceParameter parameter, const devices::ParameterInfo& info)
            : DisplayTicker::Display (static_cast<juce::Component&> (*this))
        {
            setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were, as the tabs it stands for
            auto handle = getParameterOf (device, parameter);
            setTitle (phazite::toString (info.name));
            setTooltip (describeParameter (info, handle));
            attachment.setParameter (std::move (handle));
            attachment.update();
            std::vector<juce::String> options;

            for (const auto& choice : info.choices)
                options.push_back (phazite::toString (choice));

            width = getHeaderListWidth (options);

            // A choice made here, then what follows it told at once.
            auto choose = std::move (onChange);
            onChange = [this, choose]
            {
                if (choose != nullptr)
                    choose();

                if (follow != nullptr)
                    follow();
            };
        }

        int width = 0;
        std::function<void()> follow;

    private:
        ChoiceAttachment attachment { *this };

        void tick() override
        {
            attachment.update();

            if (follow != nullptr)
                follow();
        }
    };

    // The views of a device of its own as one list, where their tabs don't fit the header's first row side by side: each by its
    // name, the one chosen shown. A choice here shows its view as its tab's click does (the editor sets onChange).
    class ViewsList : public juce::ComboBox
    {
    public:
        explicit ViewsList (const std::vector<juce::String>& names)
        {
            setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were, as the tabs it stands for
            setTitle (juce::String (words::deviceEditorBase::view));
            setTooltip (words::deviceEditorBase::tooltips::viewShowsAnother);

            for (size_t i = 0; i < names.size(); ++i)
                addItem (names[i], (int) i + 1);

            width = getHeaderListWidth (names);
        }

        int width = 0;
    };

    // The header's More: a switch, drawn as a device's switches are, lit while the More shows; its word followed by a fold's
    // chevron, pointing right while the Main shows and down while the More does. A toggle button to screen readers, on while
    // the More shows; Space and Enter press it, the arrows move along the header (onArrow).
    class MoreButton : public juce::ToggleButton
    {
    public:
        MoreButton()
            : juce::ToggleButton (juce::String (words::deviceEditorBase::more))
        {
            setTitle (getButtonText());
            setButtonIntent (*this, ButtonIntent::toggle);
            setClickingTogglesState (false); // lit while the More shows, which the editor sets
            setToggleable (true);
            setTooltip (words::deviceEditorBase::tooltips::moreShowsTheRest);
            setWantsKeyboardFocus (true);
            setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were: Space still plays
        }

        std::function<void (int)> onArrow;

        // Its word and its chevron, a narrow gap before the word and after the chevron, and none between them beyond the room
        // the chevron's drawing has inside its frame, so that the button and its gap leave the header's first row as much as
        // they can (the multiband's first crossover beside it at a third of the dock).
        int getIdealWidth() const
        {
            const auto words = juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (getFont(), getButtonText())));
            return Space::xs + words + juce::roundToInt (RowMenuButtonTint::arrowSize) + Space::xs;
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.isKeyCode (juce::KeyPress::leftKey) || key.isKeyCode (juce::KeyPress::rightKey))
            {
                if (onArrow != nullptr)
                    onArrow (key.isKeyCode (juce::KeyPress::leftKey) ? -1 : 1);

                return true;
            }

            if (key.isKeyCode (juce::KeyPress::spaceKey) || key.isKeyCode (juce::KeyPress::returnKey))
            {
                triggerClick();
                return true;
            }

            return juce::ToggleButton::keyPressed (key);
        }

        void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
        {
            const auto on = getToggleState();
            getLookAndFeel().drawButtonBackground (g, *this,
                                                   findColour (on ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId),
                                                   isMouseOver, isMouseDown);

            // In a switch's ink, as a device's switch writes its name (LookAndFeel::drawButtonText()).
            const auto ink = isDrawnAsSwitch (*this) ? getLitInk (getLook (*this), getPalette (*this),
                                                                  { .kind = LitKind::switchedOn, .intent = getButtonIntent (*this) })
                                                     : findColour (juce::TextButton::textColourOffId);
            const auto colour = ink.withMultipliedAlpha (isEnabled() ? 1.0f : ButtonTint::disabledAlpha);
            const auto font = getFont();
            const auto words = (float) std::ceil (juce::GlyphArrangement::getStringWidth (font, getButtonText()));
            const auto content = words + RowMenuButtonTint::arrowSize;
            const auto inside = getLocalBounds().toFloat().reduced ((float) Space::xs, 0.0f);
            auto area = inside.withSizeKeepingCentre (std::min (content, inside.getWidth()), inside.getHeight());

            g.setFont (font);
            g.setColour (colour);
            const auto arrow = area.removeFromRight (RowMenuButtonTint::arrowSize)
                                   .withSizeKeepingCentre (RowMenuButtonTint::arrowSize, RowMenuButtonTint::arrowSize);
            g.drawText (getButtonText(), area, juce::Justification::centredLeft, true);
            (on ? expanded : folded).draw (g, arrow, colour);
        }

    private:
        TintedIcon folded { Icon::folded }, expanded { Icon::expanded };

        // The words' font a text button as tall as the header's rows has, as its neighbours there.
        static juce::Font getFont() { return LookAndFeel::getButtonFont (ChoiceTabs::height); }
    };

    // While several views show side by side, their tabs' lines run on as one, from the first's name to the last's: together they
    // are what shows, where a line under each would read as two tabs chosen at once. Over the tabs, in the place that holds them,
    // which repaints as other views show.
    void paintLineAcross (juce::Graphics& g, const std::vector<juce::Component*>& tabs)
    {
        g.setColour (getPalette (*tabs.front()).text); // as paintTab() draws each one's

        for (size_t i = 0; i + 1 < tabs.size(); ++i)
        {
            const auto* tab = dynamic_cast<const PageTab*> (tabs[i]);
            const auto* next = dynamic_cast<const PageTab*> (tabs[i + 1]);

            if (tab != nullptr && next != nullptr && tab->isVisible() && next->isVisible() && tab->getToggleState()
                && next->getToggleState())
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (
                    tab->getBounds().toFloat().getCentreX(), (float) tab->getBottom() - TabTint::line,
                    next->getBounds().toFloat().getCentreX(), (float) tab->getBottom()));
        }
    }

    //==============================================================================
    // In a header moved to a row of a panel's tabs (moveHeaderToRow()): tabs side by side (the views', a gap between them; the
    // modes' choice), or their list where the row gives them less room than they take. Named as a group where a name is given
    // ("Synth's views").
    class TabsOrList : public juce::Component
    {
    public:
        TabsOrList (std::vector<juce::Component*> tabsShown, std::function<int (const juce::Component&)> widthOf, int gapBetween,
                    juce::Component* listOfThem, int listWidthToUse)
            : tabs (std::move (tabsShown)),
              getTabWidth (std::move (widthOf)),
              gap (gapBetween),
              list (listOfThem),
              listWidth (listWidthToUse)
        {
            for (auto* tab : tabs)
                addAndMakeVisible (tab);

            if (list != nullptr)
                addChildComponent (list);
        }

        int getTabsWidth() const
        {
            auto width = 0;

            for (const auto* tab : tabs)
                width += (width > 0 ? gap : 0) + getTabWidth (*tab);

            return width;
        }

        int getLeastWidth() const { return list != nullptr ? std::min (listWidth, getTabsWidth()) : getTabsWidth(); }

        void resized() override
        {
            const auto asList = list != nullptr && getWidth() < getTabsWidth();
            const auto hadKeys = hasKeyboardFocus (true);
            auto area = getLocalBounds();

            for (auto* tab : tabs)
            {
                tab->setVisible (! asList);

                if (! asList)
                {
                    tab->setBounds (area.removeFromLeft (std::min (getTabWidth (*tab), area.getWidth())));
                    area.removeFromLeft (gap);
                }
            }

            if (list != nullptr)
            {
                list->setVisible (asList);
                list->setBounds (getLocalBounds().withWidth (std::min (listWidth, getWidth())));
            }

            // One form in the other's place takes its keys, as they go to the view from what hides (PastToolsTraverser): Enter on
            // a mode that widens the row leaves them on the choice.
            if (hadKeys && ! hasKeyboardFocus (true))
                if (auto* control = findControlForKeys())
                    control->grabKeyboardFocus();
        }

        void paintOverChildren (juce::Graphics& g) override { paintLineAcross (g, tabs); }

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::group);
        }

    private:
        const std::vector<juce::Component*> tabs;
        const std::function<int (const juce::Component&)> getTabWidth;
        const int gap;
        juce::Component* const list;
        const int listWidth;

        // Of the controls that show here, the one chosen, or the first.
        juce::Component* findControlForKeys()
        {
            const auto controls = juce::KeyboardFocusTraverser().getAllComponents (this);
            const auto chosen = std::find_if (controls.begin(), controls.end(),
                                              [] (const juce::Component* control)
                                              {
                                                  const auto* button = dynamic_cast<const juce::Button*> (control);
                                                  return button != nullptr && button->getToggleState();
                                              });
            return chosen != controls.end() ? *chosen : (controls.empty() ? nullptr : controls.front());
        }
    };

    // A value of the header that went into its row's More menu, shown beside the More button (showValueBeside()): a strip
    // that carries its name, worked as in the row.
    class ValueBox : public juce::Component,
                     private DisplayTicker::Display
    {
    public:
        ValueBox (const DeviceHandle& device, devices::DeviceParameter parameter, const devices::ParameterInfo& info,
                  juce::Component& editorOfIt)
            : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
              editor (&editorOfIt),
              strip (phazite::toString (info.name), info.defaultValue)
        {
            strip.setCaption (phazite::toString (info.name));
            showAsParameter (strip, info);
            attachment.setParameter (getParameterOf (device, parameter));
            strip.refreshValue();
            addAndMakeVisible (strip);
            setSize (strip.getPreferredWidth(), ParameterControls::getCellHeight (ParameterControls::Size::strip));
        }

        void resized() override { strip.setBounds (getLocalBounds()); }

    private:
        juce::Component::SafePointer<juce::Component> editor; // whose header's value it is
        ValueStrip strip;
        ParameterAttachment attachment { strip };

        void tick() override
        {
            // Its editor hidden without its being closed (another tab shown by a key): it closes too.
            if (editor == nullptr || ! editor->isShowing())
            {
                if (auto* box = findParentComponentOfClass<juce::CallOutBox>(); box != nullptr && box->isVisible())
                {
                    box->setVisible (false);
                    box->dismiss();
                }

                return;
            }

            attachment.update();
        }
    };

    // A control of the header as the items of a menu, for a row's More menu where it doesn't fit (moveHeaderToRow()), each
    // doing what a click on it does: a choice's options under its name, the one chosen ticked; a switch, ticked while on; a
    // picker of what a sidechain listens to, its menu under its name. None for a control with no such form (a number to drag
    // or type, a name shown), which moveHeaderToRow() gives one.
    std::function<void (juce::PopupMenu&)> makeChoiceMenuForm (ChoiceButtons& choice, const juce::String& name)
    {
        return [safe = juce::Component::SafePointer<ChoiceButtons> (&choice), name] (juce::PopupMenu& menu)
        {
            if (safe == nullptr)
                return;

            juce::PopupMenu options;

            for (int i = 0; i < safe->getNumButtons(); ++i)
            {
                // By the word it shows ("Tape"), its name being under the choice's ("Character"); by its title where it shows
                // none.
                auto& option = safe->getButton (i);
                const auto shown = option.getButtonText().trim();
                options.addItem (shown.isNotEmpty() ? shown : option.getTitle(), option.isEnabled(), option.getToggleState(),
                                 [button = juce::Component::SafePointer<juce::Button> (&option)]
                                 {
                                     if (button != nullptr)
                                         button->triggerClick();
                                 });
            }

            menu.addSubMenu (name, options, safe->isEnabled());
        };
    }

    std::function<void (juce::PopupMenu&)> makeSwitchMenuForm (juce::Button& toggle, const juce::String& name)
    {
        return [safe = juce::Component::SafePointer<juce::Button> (&toggle), name] (juce::PopupMenu& menu)
        {
            if (safe != nullptr)
                menu.addItem (name, safe->isEnabled(), safe->getToggleState(),
                              [safe]
                              {
                                  if (safe != nullptr)
                                      safe->triggerClick();
                              });
        };
    }

    std::function<void (juce::PopupMenu&)> findMenuForm (juce::Component& control)
    {
        auto* picker = dynamic_cast<SidechainButton*> (&control);

        for (auto* child : control.getChildren())
            if (picker == nullptr)
                picker = dynamic_cast<SidechainButton*> (child);

        if (picker != nullptr)
            return [safe = juce::Component::SafePointer<SidechainButton> (picker)] (juce::PopupMenu& menu)
            {
                if (safe != nullptr)
                    menu.addSubMenu (safe->getTitle(), safe->getMenu(), safe->isEnabled());
            };

        if (auto* toggle = dynamic_cast<juce::Button*> (&control); toggle != nullptr && toggle->getClickingTogglesState())
            return makeSwitchMenuForm (*toggle, toggle->getButtonText());

        return {};
    }
} // namespace

//==============================================================================
// The rows along the editor's top: in the first, the modes' tabs or the views' tabs at its left, what the whole device is set
// by after them, and the More button at its right. What doesn't fit there, each at its least width, goes into a row more under
// it, and a third if need be; a choice whose buttons don't fit a row by themselves shows as a list, and so do the modes and the
// views where their tabs don't fit beside the More button.
class DeviceEditorBase::Header : public juce::Component
{
public:
    struct Item
    {
        juce::Component* component = nullptr;
        int width = 0, least = 0, mode = allModes;           // its width, the least it narrows to; in every mode's header, or one's alone
        HeaderList* list = nullptr;                          // a choice's list, where its buttons don't fit a row by themselves
        std::function<void (juce::PopupMenu&)> addToMenu {}; // what it is in a row's More menu (none: it stays in the row)
        int priority = 0;                                    // in a row, the least needed (lowest) goes into its More menu first
    };

    ChoiceTabs* modes = nullptr;
    HeaderList* modesList = nullptr; // the modes where their tabs don't fit beside the More button
    std::vector<PageTab*> viewTabs;
    ViewsList* viewsList = nullptr; // the views where their tabs don't fit beside the More button
    std::vector<Item> items;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::unique_ptr<MoreButton> more;
    std::function<bool (int width)> viewTabsShowAt; // whether the views' tabs show at a width: not while every view shows
    int shownMode = 0;

    static constexpr int rowStep = ChoiceTabs::height + Space::xs;

    // The rows it takes at a width, in the mode that takes most, so that the editor keeps its size from mode to mode.
    int getRowsAt (int width) const
    {
        auto rows = 1;

        for (int mode = 0; mode < (modes != nullptr ? modes->getNumTabs() : 1); ++mode)
            rows = std::max (rows, arrange (width, mode, nullptr));

        return rows;
    }

    // The rows it takes at a width in one mode: the views of the mode shown lie under its own.
    int getRowsIn (int width, int mode) const { return arrange (width, mode, nullptr); }

    void resized() override
    {
        std::vector<Placed> placed;
        arrange (getWidth(), shownMode, &placed);

        for (const auto& item : placed)
            item.component->setBounds (item.bounds);

        // An item of a mode shows in its mode alone, one of every mode as its editor leaves it; of a choice with a list, its
        // buttons or its list, as placed.
        const auto isPlaced = [&placed] (const juce::Component* component)
        { return std::any_of (placed.begin(), placed.end(), [component] (const Placed& item) { return item.component == component; }); };

        if (modesList != nullptr)
        {
            modes->setVisible (isPlaced (modes));
            modesList->setVisible (isPlaced (modesList));
        }

        for (auto* tab : viewTabs)
            tab->setVisible (isPlaced (tab));

        if (viewsList != nullptr)
            viewsList->setVisible (isPlaced (viewsList));

        for (const auto& item : items)
        {
            if (item.mode != allModes || item.list != nullptr)
                item.component->setVisible (isPlaced (item.component));

            if (item.list != nullptr)
                item.list->setVisible (isPlaced (item.list));
        }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (! viewTabs.empty())
            paintLineAcross (g, std::vector<juce::Component*> (viewTabs.begin(), viewTabs.end()));
    }

    // What shows of its items now, the views' tabs or their list among them, each with the least width it keeps whole at (for
    // tests).
    std::vector<std::pair<juce::Component*, int>> getShownItems() const
    {
        std::vector<Placed> placed;
        arrange (getWidth(), shownMode, &placed);
        std::vector<std::pair<juce::Component*, int>> shown;

        for (const auto& item : placed)
            if (item.component != modes && item.component != more.get())
                shown.emplace_back (item.component, item.least);

        return shown;
    }

private:
    struct Placed
    {
        juce::Component* component = nullptr;
        juce::Rectangle<int> bounds {};
        int least = 0;
    };

    // Places what shows in a mode at a width, into placed where given; returns the rows it takes.
    int arrange (int width, int mode, std::vector<Placed>* placed) const
    {
        const auto place = [placed] (juce::Component* component, juce::Rectangle<int> bounds, int least)
        {
            if (placed != nullptr)
                placed->push_back ({ component, bounds, least });
        };

        auto row = 0;
        auto area = juce::Rectangle<int> (0, 0, width, ChoiceTabs::height);
        auto rowEmpty = true;

        // The More button's room is kept in the first row whether it shows or not, so that the rows don't change as it does.
        if (more != nullptr)
        {
            const auto bounds = area.removeFromRight (std::min (more->getIdealWidth(), area.getWidth()));
            area.removeFromRight (Space::m);

            if (more->isVisible())
                place (more.get(), bounds, 0);
        }

        if (modes != nullptr)
        {
            if (modesList != nullptr && modes->getIdealWidth() > area.getWidth())
                place (modesList, area.removeFromLeft (std::min (modesList->width, area.getWidth())), std::min (modesList->width, width));
            else
                place (modes, area.removeFromLeft (std::min (modes->getIdealWidth(), area.getWidth())), 0);

            area.removeFromLeft (Space::m);
            rowEmpty = false;
        }

        // The views' tabs, each whole, where they all fit; else their list in their place; neither while every view shows.
        if (! viewTabs.empty() && (viewTabsShowAt == nullptr || viewTabsShowAt (width)))
        {
            auto tabsWidth = -Space::xs;

            for (const auto* tab : viewTabs)
                tabsWidth += tab->getIdealWidth() + Space::xs;

            if (viewsList != nullptr && tabsWidth > area.getWidth())
            {
                place (viewsList, area.removeFromLeft (std::min (viewsList->width, area.getWidth())), std::min (viewsList->width, width));
                area.removeFromLeft (Space::xs);
            }
            else
            {
                for (auto* tab : viewTabs)
                {
                    place (tab, area.removeFromLeft (std::min (tab->getIdealWidth(), area.getWidth())), tab->getIdealWidth());
                    area.removeFromLeft (Space::xs);
                }
            }

            area.removeFromLeft (Space::s);
            rowEmpty = false;
        }

        for (const auto& item : items)
        {
            const auto shows = item.mode == allModes ? (item.list != nullptr || item.component->isVisible()) : item.mode == mode;

            if (! shows)
                continue;

            // The first in the first row, beside the More button's room: as a list there where its buttons don't fit and the
            // list does, keeping one row; otherwise to a row of its own, which is wider. Anything else that doesn't fit after
            // what is before it goes to a row more.
            const auto besideMore = row == 0 && rowEmpty && area.getWidth() < width;

            // Closer to the More button (Space::xs) only where that alone keeps it in the first row (the Multiband's first
            // crossover at a third of the dock), as a row more would take its height from what the editor shows.
            if (const auto leastOfItem = item.list != nullptr ? std::min (item.least, item.list->width) : item.least;
                besideMore && area.getWidth() < leastOfItem && area.getWidth() + Space::m - Space::xs >= leastOfItem)
                area.setRight (area.getRight() + Space::m - Space::xs);

            const auto asList =
                item.list != nullptr
                && (item.least > width || (besideMore && item.least > area.getWidth() && item.list->width <= area.getWidth()));
            auto* component = asList ? static_cast<juce::Component*> (item.list) : item.component;
            const auto wanted = asList ? item.list->width : item.width;
            const auto least = std::min (asList ? item.list->width : item.least, width);

            if (area.getWidth() < least && (! rowEmpty || besideMore))
            {
                area = juce::Rectangle<int> (0, ++row * rowStep, width, ChoiceTabs::height);
                rowEmpty = true;
            }

            place (component, area.removeFromLeft (std::min (wanted, area.getWidth())), least);
            area.removeFromLeft (Space::s);
            rowEmpty = false;
        }

        return row + 1;
    }

public:
    // The arrows move the keyboard's focus along the views' tabs and the More button, as along a layout's pages' bar.
    void moveFocus (const juce::Component& from, int step)
    {
        std::vector<juce::Component*> bar;

        for (auto* tab : viewTabs)
            if (tab->isVisible())
                bar.push_back (tab);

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

void DeviceEditorBase::addHeaderChoice (devices::DeviceParameter parameter, const std::vector<juce::String>& tooltips, int onlyInMode)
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
    auto list = std::make_unique<HeaderList> (device, parameter, *info);
    head.items.push_back ({ &made, made.getCompactWidth(), made.getCompactWidth(), onlyInMode, list.get(),
                            makeChoiceMenuForm (made, phazite::toString (info->name)) });
    head.addAndMakeVisible (made);
    head.addChildComponent (*list);
    head.owned.push_back (std::move (buttons));
    head.owned.push_back (std::move (list));
}

void DeviceEditorBase::addHeaderSwitch (devices::DeviceParameter parameter, const juce::String& shownName, int atLeastWidth)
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
    const auto width = std::max (made.getPreferredWidth(), atLeastWidth);

    // One made wide to be hit while the song plays (the Delay's Freeze) stays in a row longest.
    head.items.push_back (
        { &made, width, width, allModes, nullptr, makeSwitchMenuForm (made, made.getButtonText()), atLeastWidth > 0 ? 1 : 0 });
    head.addAndMakeVisible (made);
    head.owned.push_back (std::move (toggle));
}

void DeviceEditorBase::addToHeader (juce::Component& component, int width, int leastWidth, int onlyInMode)
{
    auto& head = getOrMakeHeader();
    head.items.push_back ({ &component, width, std::min (leastWidth, width), onlyInMode, nullptr, findMenuForm (component) });
    head.addAndMakeVisible (component);
}

void DeviceEditorBase::refreshControls (const std::vector<float>& deviceValues)
{
    // Those showing: another mode's, or the More while it is hidden, are brought up to date at the tick after they show.
    for (auto* grid : controls)
        if (grid->isShowing())
            grid->refresh (deviceValues);
}

void DeviceEditorBase::nameColumnOf (const juce::Component& content, const juce::String& name)
{
    [[maybe_unused]] auto named = false;

    for (auto& view : views)
    {
        for (auto* layout : { view.layout.get(), view.other.get(), view.beside.get() })
        {
            if (layout == nullptr)
                continue;

            for (int column = 0; column < layout->getNumColumns(); ++column)
            {
                for (int part = 0; part < layout->getNumParts (column); ++part)
                {
                    if (layout->getContent (column, part) == &content)
                    {
                        layout->setColumnName (column, name);
                        named = true;
                    }
                }
            }
        }
    }

    jassert (named); // no part holds that content: set the parts, views or modes first
}

void DeviceEditorBase::setCorner (DeviceLayout::Column column)
{
    cornerLayout = std::make_unique<DeviceLayout> (*this, std::vector<DeviceLayout::Column> { std::move (column) });
}

void DeviceEditorBase::addView (juce::String name, std::vector<DeviceLayout::Column> columns, int mode, bool more,
                                const std::vector<int>& spreadColumns, const std::vector<int>& noteColumns)
{
    View view;
    view.name = std::move (name);
    view.mode = mode;
    view.more = more;

    // Its parts without the device's output, where it holds that, which stands apart while views show side by side.
    std::vector<DeviceLayout::Column> others;
    std::optional<DeviceLayout::Part> output;

    for (const auto& column : columns)
    {
        DeviceLayout::Column left;

        for (const auto& part : column)
        {
            if (part.isOutput)
                output = part;
            else
                left.push_back (part);
        }

        view.besideColumns.push_back (left.empty() ? -1 : (int) others.size());

        if (! left.empty())
            others.push_back (std::move (left));
    }

    if (output.has_value() && ! others.empty())
    {
        jassert (cornerLayout == nullptr); // its corner holds what it puts out already

        if (outputLayout == nullptr)
        {
            outputLayout = std::make_unique<DeviceLayout> (*this, std::vector<DeviceLayout::Column> { { *output } });
            outputLayout->hide();
        }

        view.beside = std::make_unique<DeviceLayout> (*this, std::move (others));
        view.beside->hide();
    }

    view.layout = std::make_unique<DeviceLayout> (*this, std::move (columns));

    const auto setOn = [&view] (const std::vector<int>& chosen, void (DeviceLayout::*set) (int))
    {
        for (const auto column : chosen)
        {
            (*view.layout.*set) (column);

            if (view.beside != nullptr && view.besideColumns[(size_t) column] >= 0)
                (*view.beside.*set) (view.besideColumns[(size_t) column]);
        }
    };

    setOn (spreadColumns, &DeviceLayout::setSpreads);
    setOn (noteColumns, &DeviceLayout::setTakesNotes);

    views.push_back (std::move (view));
}

void DeviceEditorBase::setRowsOf (View& view, const std::vector<int>& firstColumns)
{
    if (firstColumns.empty())
        return;

    view.layout->setRows (firstColumns);

    if (view.beside == nullptr)
        return;

    // A row that the output started starts at the column after it.
    std::vector<int> beside;

    for (const auto first : firstColumns)
        for (auto column = (size_t) first; column < view.besideColumns.size(); ++column)
            if (view.besideColumns[column] >= 0)
            {
                beside.push_back (view.besideColumns[column]);
                break;
            }

    view.beside->setRows (beside);
}

void DeviceEditorBase::showOutputApart (bool apart)
{
    // The form left hidden before the other is laid out, as they show the same parts; nothing where it is as it was, so that a
    // control in use keeps the keyboard's focus as the editor is laid out again.
    if (std::exchange (outputApart, apart) != apart && ! apart)
        outputLayout->hide();

    for (auto& view : views)
    {
        const auto beside = apart && view.beside != nullptr;

        if (view.showsBeside != beside)
        {
            getShownLayout (view).hide();
            view.showsBeside = beside;
        }
    }
}

void DeviceEditorBase::setParts (std::vector<DeviceLayout::Column> columns)
{
    addView ({}, std::move (columns), 0, false);
    finishLayout();
}

void DeviceEditorBase::setParts (std::vector<DeviceLayout::Column> main, std::vector<DeviceLayout::Column> more,
                                 const std::vector<int>& mainRows)
{
    addView ({}, std::move (main), 0, false);
    setRowsOf (views.back(), mainRows);
    addView ({}, std::move (more), 0, true);
    finishLayout();
}

void DeviceEditorBase::setOtherMain (std::vector<DeviceLayout::Column> columns, const std::vector<int>& rows,
                                     std::function<bool()> prefersOther)
{
    jassert (! views.empty() && ! views.front().more); // set the parts first

    auto& main = views.front();
    main.other = std::make_unique<DeviceLayout> (*this, std::move (columns));

    if (! rows.empty())
        main.other->setRows (rows);

    main.other->hide();
    main.prefersOther = std::move (prefersOther);
    resized();
}

bool DeviceEditorBase::showsOtherMain() const noexcept
{
    return std::any_of (views.begin(), views.end(), [] (const View& view) { return view.showsOther; });
}

void DeviceEditorBase::setViews (std::vector<ViewParts> parts)
{
    hasNamedViews = true;

    for (auto& view : parts)
        addView (view.name, std::move (view.columns), 0, false, view.spreadColumns, view.noteColumns);

    finishLayout();
}

void DeviceEditorBase::setModes (devices::DeviceParameter modeParameter, std::vector<std::vector<DeviceLayout::Column>> modes,
                                 const std::vector<juce::String>& tooltips)
{
    std::vector<ModeParts> parts;

    for (auto& columns : modes)
        parts.push_back ({ .main = std::move (columns) });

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

    if (const auto* info = findParameterInfo (device, modeParameter))
    {
        auto list = std::make_unique<HeaderList> (device, modeParameter, *info);
        list->follow = [&tabs] { tabs.refresh(); };
        head.modesList = list.get();
        head.addChildComponent (*list);
        head.owned.push_back (std::move (list));
    }

    for (size_t mode = 0; mode < modes.size(); ++mode)
    {
        addView ({}, std::move (modes[mode].main), (int) mode, false);

        setRowsOf (views.back(), modes[mode].mainRows);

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
            auto tab = std::make_unique<PageTab> (views[i].name);
            tab->setClickingTogglesState (false); // lit while its view shows
            tab->onClick = [this, i] { chooseView ((int) i); };
            tab->onArrow = [this, t = tab.get()] (int step) { header->moveFocus (*t, step); };
            head.addAndMakeVisible (*tab);
            head.viewTabs.push_back (tab.get());
            views[i].tab = std::move (tab);
        }

        std::vector<juce::String> names;

        for (const auto& view : views)
            names.push_back (view.name);

        auto list = std::make_unique<ViewsList> (names);
        list->onChange = [this, l = list.get()] { chooseView (l->getSelectedId() - 1); };
        head.viewsList = list.get();
        head.addChildComponent (*list);
        head.owned.push_back (std::move (list));
        head.viewTabsShowAt = [this] (int width) { return ! showsEveryViewAt (width); };
    }

    if (std::any_of (views.begin(), views.end(), [] (const View& view) { return view.more; }))
    {
        auto& head = getOrMakeHeader();
        head.more = std::make_unique<MoreButton>();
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

void DeviceEditorBase::layOutView (size_t index, juce::Rectangle<int> area)
{
    auto& view = views[index];
    const auto showsWhole = [] (const DeviceLayout& layout)
    {
        for (int column = 0; column < layout.getNumColumns(); ++column)
            if (layout.usesTabs (column))
                return false;

        return ! layout.usesPages();
    };

    // Its own form first, which the other is chosen over by what that shows there; the one not shown hidden before the
    // other is laid out, as they show the same parts.
    if (view.other != nullptr)
        view.other->hide();

    view.showsOther = false;

    if (view.other != nullptr)
        mainFormChosen (false);

    view.layout->layOut (area);

    if (view.other == nullptr || view.prefersOther == nullptr || ! view.prefersOther())
        return;

    view.layout->hide();
    mainFormChosen (true);
    view.other->layOut (area);

    if (showsWhole (*view.other))
    {
        view.showsOther = true;
        return;
    }

    view.other->hide();
    mainFormChosen (false);
    view.layout->layOut (area);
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

std::vector<int> DeviceEditorBase::getGroupFrom (int view, int width) const
{
    const auto candidates = getCandidates();
    const auto fits = [this, width] (const std::vector<int>& group) { return getWidthOf (group, false) <= width; };

    // A Main and its More: both where they fit, else the one chosen.
    if (! hasNamedViews)
        return candidates.size() > 1 && fits (candidates) ? candidates : std::vector<int> { view };

    // Named views: as many as fit from the one chosen, onward and then back.
    std::vector<int> group { view };

    for (auto next = view + 1; next < (int) views.size(); ++next)
    {
        auto wider = group;
        wider.push_back (next);

        if (! fits (wider))
            break;

        group = std::move (wider);
    }

    for (auto before = view - 1; before >= 0; --before)
    {
        auto wider = group;
        wider.insert (wider.begin(), before);

        if (! fits (wider))
            break;

        group = std::move (wider);
    }

    return group;
}

std::vector<int> DeviceEditorBase::getGroupAt (int width) const
{
    // Those from the one chosen; or those showing still, while they hold it, fit and are as many, so that a click on a tab among
    // them moves nothing.
    auto group = getGroupFrom (shownView, width);

    if (hasNamedViews && std::find (shownGroup.begin(), shownGroup.end(), shownView) != shownGroup.end()
        && getWidthOf (shownGroup, false) <= width && shownGroup.size() >= group.size())
        return shownGroup;

    return group;
}

int DeviceEditorBase::getWidthOf (const std::vector<int>& group, bool withOutputApart) const
{
    const auto apart = withOutputApart && outputLayout != nullptr && group.size() > 1;
    auto total = apart ? DeviceLayout::columnGap + outputLayout->getWidth() : 0;

    for (size_t n = 0; n < group.size(); ++n)
    {
        const auto& view = views[(size_t) group[n]];
        total += (n > 0 ? DeviceLayout::columnGap : 0) + (apart && view.beside != nullptr ? *view.beside : *view.layout).getWidth();
    }

    return total;
}

bool DeviceEditorBase::fitsOutputApart (int width) const
{
    // Whichever view is chosen at that width, so that it stays in one place from view to view: never so that fewer views show.
    // (The Synth and the FM at a 1920 by 1080 window's dock, whose views just fit, keep it in its view.)
    if (outputLayout == nullptr)
        return false;

    const auto candidates = getCandidates();
    return std::all_of (candidates.begin(), candidates.end(),
                        [this, width] (int view)
                        {
                            const auto group = getGroupFrom (view, width);
                            return group.size() > 1 && getWidthOf (group, true) <= width;
                        });
}

bool DeviceEditorBase::showsHeaderAt (int width) const
{
    // Moved to a row of its panel's tabs, it takes nothing of the editor's height.
    if (header == nullptr || headerRow != nullptr)
        return false;

    // Its modes or what the whole device is set by, always; its views' tabs while a view is hidden; the More button alone,
    // while the Main and the More don't fit side by side, which hides it.
    if (header->modes != nullptr || ! header->items.empty())
        return true;

    if (! header->viewTabs.empty())
        return ! showsEveryViewAt (width - 2 * margin);

    return header->more != nullptr && getGroupAt (width - 2 * margin - getCornerWidth()).size() == 1;
}

bool DeviceEditorBase::showsEveryViewAt (int headerWidth) const
{
    return hasNamedViews && getGroupAt (headerWidth - getCornerWidth()).size() == views.size();
}

int DeviceEditorBase::getHeaderHeightAt (int width) const
{
    return showsHeaderAt (width) ? header->getRowsAt (width - 2 * margin) * Header::rowStep : 0;
}

int DeviceEditorBase::getShownHeaderHeight() const
{
    return showsHeaderAt (getWidth()) ? header->getRowsIn (getWidth() - 2 * margin, shownMode) * Header::rowStep : 0;
}

std::vector<std::pair<juce::Component*, int>> DeviceEditorBase::getShownHeaderItems() const
{
    return header != nullptr && header->isVisible() ? header->getShownItems() : std::vector<std::pair<juce::Component*, int>>();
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
        std::vector<int> group;

        for (size_t i = 0; i < views.size(); ++i)
            if (hasNamedViews || views[i].mode == mode)
                group.push_back ((int) i);

        // With the output apart, where a window so wide still shows them so.
        const auto apart = getWidthOf (group, true);
        widest = std::max (widest, 2 * margin + getCornerWidth() + apart <= maximumSideBySideWidth ? apart : getWidthOf (group, false));
    }

    return 2 * margin + getCornerWidth() + widest;
}

juce::Rectangle<int> DeviceEditorBase::getViewsArea() const
{
    auto area = getLocalBounds().reduced (margin, marginY).withTrimmedTop (getShownHeaderHeight());

    if (cornerLayout != nullptr)
        area.removeFromRight (getCornerWidth());

    return area;
}

// With modes or views, as wide and as tall as the widest and tallest of them, so that it keeps its size from one to another;
// its header's rows counted as they are at its own width (getWidthForHeight()), in the mode that takes most. Narrower, where
// the header may take more rows, getHeightForWidth() and getMinimumHeightAtWidth() count them at the width given.
int DeviceEditorBase::getMinimumHeight() const
{
    auto height = cornerLayout != nullptr ? cornerLayout->getMinimumHeight() : 0;

    for (const auto& view : views)
        height = std::max (height, view.layout->getMinimumHeight());

    return 2 * marginY + getHeaderHeightAt (getWidthForHeight (height)) + height;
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
        getShownLayout (views[(size_t) view]).paint (g);

    if (const auto* corner = getCorner())
        corner->paint (g);
}

void DeviceEditorBase::lookAndFeelChanged()
{
    applyDeviceTint (*this, device);
    tintHeaderRow();
}

void DeviceEditorBase::tintHeaderRow()
{
    // Its header's values in its colour in its panel's tab row too, which isn't inside the editor.
    if (headerRow != nullptr)
        headerRow->setColour (juce::Slider::rotarySliderFillColourId, getDeviceTint (*this));
}

void DeviceEditorBase::resized()
{
    if (views.empty())
        return;

    auto area = getViewsArea();

    if (cornerLayout != nullptr)
        cornerLayout->layOut (
            getLocalBounds().reduced (margin, marginY).withTrimmedTop (getShownHeaderHeight()).removeFromRight (cornerLayout->getWidth()),
            true);

    // The views that show: the others hidden first, as a part they share shows in the view shown.
    if (auto group = getGroupAt (area.getWidth()); shownGroup != group)
    {
        shownGroup = std::move (group);

        // Their tabs' line runs across those that show (paintLineAcross()).
        if (header != nullptr)
            header->repaint();

        if (viewTabsBar != nullptr)
            viewTabsBar->repaint();
    }

    showOutputApart (shownGroup.size() > 1 && fitsOutputApart (area.getWidth()));

    for (size_t i = 0; i < views.size(); ++i)
    {
        if (views[i].other != nullptr && (! isViewShown ((int) i) || shownGroup.size() > 1))
        {
            views[i].other->hide();
            views[i].showsOther = false;
            mainFormChosen (false);
        }

        if (! isViewShown ((int) i))
            getShownLayout (views[i]).hide();
    }

    if (outputApart)
    {
        outputLayout->layOut (area.removeFromRight (outputLayout->getWidth()), true);
        area.removeFromRight (DeviceLayout::columnGap);
    }

    if (shownGroup.size() == 1)
    {
        layOutView ((size_t) shownGroup.front(), area);
    }
    else
    {
        // Side by side, each at its own width; what is to spare to those that take width, shared, else left at the right.
        std::vector<int> widths;
        auto used = 0, taking = 0;

        for (const auto view : shownGroup)
        {
            widths.push_back (getShownLayout (views[(size_t) view]).getWidth());
            used += (used > 0 ? DeviceLayout::columnGap : 0) + widths.back();
            taking += getShownLayout (views[(size_t) view]).takesWidth() ? 1 : 0;
        }

        auto spare = std::max (0, area.getWidth() - used);

        // A view whose parts spread (DeviceLayout::setSpreads()) takes what shows more of them under their titles first.
        for (size_t n = 0; n < shownGroup.size(); ++n)
        {
            const auto wider = getShownLayout (views[(size_t) shownGroup[n]]).getSpreadWidthWithin (widths[n] + spare) - widths[n];
            widths[n] += wider;
            spare -= wider;
        }

        for (size_t n = 0; n < shownGroup.size() && taking > 0; ++n)
            if (getShownLayout (views[(size_t) shownGroup[n]]).takesWidth())
                widths[n] += spare / taking;

        for (size_t n = 0; n < shownGroup.size(); ++n)
        {
            if (n > 0)
                area.removeFromLeft (DeviceLayout::columnGap);

            getShownLayout (views[(size_t) shownGroup[n]]).layOut (area.removeFromLeft (widths[n]), n > 0);
        }
    }

    // The header: the views' tabs lit while their views show, and the More button lit while the More shows, hidden while it
    // shows beside the Main.
    if (header != nullptr)
    {
        for (size_t i = 0; i < views.size(); ++i)
            if (views[i].tab != nullptr)
                views[i].tab->setToggleState (isViewShown ((int) i), juce::dontSendNotification);

        if (header->viewsList != nullptr)
            header->viewsList->setSelectedId (shownView + 1, juce::dontSendNotification);

        if (header->more != nullptr)
        {
            const auto candidates = getCandidates();
            const auto hasMore =
                std::any_of (candidates.begin(), candidates.end(), [this] (int view) { return views[(size_t) view].more; });
            moreShows = hasMore && shownGroup.size() == 1;
            header->more->setToggleState (views[(size_t) shownView].more, juce::dontSendNotification);

            if (headerRow == nullptr)
                header->more->setVisible (moreShows);
        }

        header->shownMode = shownMode;

        // In its panel's tab row, the row shows what belongs there now (the mode's own, the views' tabs while a view is hidden).
        if (headerRow != nullptr)
        {
            headerRow->update();
            return;
        }

        header->setVisible (showsHeaderAt (getWidth()));
        header->setBounds (getLocalBounds().reduced (margin, marginY).removeFromTop (getShownHeaderHeight() - Space::xs));
        header->resized();
    }
}

ToolRow* DeviceEditorBase::moveHeaderToRow()
{
    if (header == nullptr || headerRow != nullptr)
        return headerRow.get();

    // Its controls in the row's order: the modes' choice, the views' tabs, what the whole device is set by (a control in
    // several modes' headers once, wanted in each of them), and the More button. Where the row narrows, the views' tabs
    // become their list first, then the choices theirs and the pickers their least; then the least needed go into the row's
    // More menu, each as items that do what it does; then the modes become their list; and only where even the lists can't
    // be whole, the views and then the modes go into the menu too, rather than drawn cut.
    headerRow = std::make_unique<ToolRow>();
    tintHeaderRow();
    auto& row = *headerRow;
    auto& head = *header;
    head.setVisible (false);
    auto gap = 0; // before the next control: none before the first

    // The tabs of a choice (the modes', the views'), as a submenu of their names, the one in front ticked.
    const auto makeTabsMenuForm = [] (std::vector<juce::Button*> tabs, const juce::String& name, std::function<bool (int)> isChosen)
    {
        std::vector<juce::Component::SafePointer<juce::Button>> safe (tabs.begin(), tabs.end());
        return [safe, name, isChosen] (juce::PopupMenu& menu)
        {
            juce::PopupMenu options;

            for (size_t i = 0; i < safe.size(); ++i)
                if (auto* tab = safe[i].getComponent())
                    options.addItem (tab->getButtonText(), tab->isEnabled(), isChosen ((int) i),
                                     [button = safe[i]]
                                     {
                                         if (button != nullptr)
                                             button->triggerClick();
                                     });

            menu.addSubMenu (name, options);
        };
    };

    if (head.modes != nullptr)
    {
        auto& modesBar = keep (std::make_unique<TabsOrList> (
            std::vector<juce::Component*> { head.modes },
            [] (const juce::Component& tabs) { return static_cast<const ChoiceTabs&> (tabs).getIdealWidth(); }, 0, head.modesList,
            head.modesList != nullptr ? head.modesList->width : 0));
        const auto name = head.modesList != nullptr ? head.modesList->getTitle() : head.modes->getTitle();
        modesBar.setTitle (name);
        std::vector<juce::Button*> tabs;

        for (int i = 0; i < head.modes->getNumTabs(); ++i)
            tabs.push_back (&head.modes->getTab (i));

        row.add ({ .control = &modesBar,
                   .getWidth = [&modesBar] { return modesBar.getTabsWidth(); },
                   .addToMenu = makeTabsMenuForm (tabs, name, [modes = juce::Component::SafePointer<ChoiceTabs> (head.modes)] (int option)
                                                  { return modes != nullptr && modes->getChosen() == option; }),
                   .priority = 3,
                   .getLeastWidth = [&modesBar] { return modesBar.getLeastWidth(); },
                   .narrows = ToolRow::narrowsLast,
                   .narrowsWhole = true,
                   .leavesLast = true });
        gap = Space::m;
    }

    if (! head.viewTabs.empty())
    {
        std::vector<juce::Component*> tabs (head.viewTabs.begin(), head.viewTabs.end());
        auto& viewsBar = keep (std::make_unique<TabsOrList> (
            tabs, [] (const juce::Component& tab) { return static_cast<const PageTab&> (tab).getIdealWidth(); }, Space::xs, head.viewsList,
            head.viewsList != nullptr ? head.viewsList->width : 0));
        viewTabsBar = &viewsBar;
        viewsBar.setTitle (juce::String (words::deviceEditorBase::viewsOf (getTitle())));
        row.add ({ .control = &viewsBar,
                   .getWidth = [&viewsBar] { return viewsBar.getTabsWidth(); },
                   .addToMenu = makeTabsMenuForm (std::vector<juce::Button*> (head.viewTabs.begin(), head.viewTabs.end()),
                                                  juce::String (words::deviceEditorBase::view),
                                                  [safe = juce::Component::SafePointer<DeviceEditorBase> (this)] (int view)
                                                  { return safe != nullptr && safe->isViewShown (view); }),
                   .priority = 2,
                   .gapBefore = gap,
                   .isWanted = [this] { return ! showsEveryViewAt (getWidth() - 2 * margin); },
                   .getLeastWidth = [&viewsBar] { return viewsBar.getLeastWidth(); },
                   .narrowsWhole = true,
                   .leavesLast = true });
        gap = Space::s;
    }

    // A control with no form of its own in a menu: one that sets a value (the Multiband's crossovers, the Tuner's Reference)
    // as an item that opens the value as a strip beside the More button, to drag or type, since a number in the row without its
    // name says nothing, and in the menu its name stays with it; one that only shows something (the drum kit's name), as
    // that, which nothing chooses.
    const auto makeOwnMenuForm = [this] (juce::Component& control) -> std::function<void (juce::PopupMenu&)>
    {
        const auto* info = device.getInfo();

        for (size_t i = 0; info != nullptr && i < info->parameters.size(); ++i)
        {
            const auto parameter = devices::DeviceParameter::atIndex ((int) i);

            if (auto* found = findControl (parameter); found != nullptr && (found == &control || control.isParentOf (found)))
                return [safe = juce::Component::SafePointer<DeviceEditorBase> (this), parameter,
                        name = phazite::toString (info->parameters[i].name)] (juce::PopupMenu& menu)
                {
                    menu.addItem (juce::String (words::deviceEditorBase::valueOf (name)),
                                  [safe, parameter]
                                  {
                                      if (safe != nullptr)
                                          safe->showValueBeside (parameter);
                                  });
                };
        }

        return [safe = juce::Component::SafePointer<juce::Component> (&control)] (juce::PopupMenu& menu)
        {
            if (safe != nullptr && safe->getTitle().isNotEmpty())
                menu.addItem (safe->getTitle(), false, false, nullptr);
        };
    };

    for (size_t i = 0; i < head.items.size(); ++i)
    {
        const auto& item = head.items[i];
        const auto seenBefore = std::any_of (head.items.begin(), head.items.begin() + (std::ptrdiff_t) i,
                                             [&item] (const Header::Item& before) { return before.component == item.component; });

        if (seenBefore)
            continue;

        std::vector<int> modes;

        for (const auto& each : head.items)
            if (each.component == item.component)
                modes.push_back (each.mode);

        // A choice with a list stands in the row as its buttons or its list, whichever fits. One that takes the room the
        // header leaves (the Drum Sampler's kit's name) is as wide as its least, and fills what the row has spare.
        auto* control = item.component;
        auto width = item.width, least = item.least;
        const auto fills = item.width == std::numeric_limits<int>::max();

        if (fills)
            width = least;

        if (item.list != nullptr)
        {
            auto& choice = keep (std::make_unique<TabsOrList> (
                std::vector<juce::Component*> { item.component }, [width] (const juce::Component&) { return width; }, 0, item.list,
                item.list->width));
            choice.setTitle (item.list->getTitle());
            control = &choice;
            least = choice.getLeastWidth();
        }

        row.add (
            { .control = control,
              .getWidth = [width] { return width; },
              .addToMenu = item.addToMenu != nullptr ? item.addToMenu : makeOwnMenuForm (*item.component),
              .priority = item.priority,
              .gapBefore = gap,
              .isWanted = [this, modes]
              { return std::any_of (modes.begin(), modes.end(), [this] (int mode) { return mode == allModes || mode == shownMode; }); },
              .getLeastWidth = [least] { return least; },
              .narrows = ToolRow::narrowsNext,
              .narrowsWhole = item.list != nullptr,
              .fills = fills });
        gap = Space::s;
    }

    // The More button goes after what the whole device is set by, as a switch ticked while the More shows.
    if (head.more != nullptr)
        row.add ({ .control = head.more.get(),
                   .getWidth = [more = head.more.get()] { return more->getIdealWidth(); },
                   .addToMenu = makeSwitchMenuForm (*head.more, head.more->getButtonText()),
                   .priority = 2,
                   .gapBefore = Space::m,
                   .isWanted = [this] { return moreShows; } });

    resized();
    return headerRow.get();
}

void DeviceEditorBase::showValueBeside (devices::DeviceParameter parameter)
{
    // A value of the header that went into its row's More menu, as a strip that carries its name, beside the More button:
    // dragged, typed and stepped as it is in the row, until a click elsewhere closes it.
    const auto* info = findParameterInfo (device, parameter);

    if (info == nullptr || headerRow == nullptr)
        return;

    closeValueBeside();
    auto* window = headerRow->getTopLevelComponent();
    juce::Component& more = headerRow->getMoreButton();
    auto& anchor = more.isShowing() ? more : static_cast<juce::Component&> (*headerRow);

    if (window == nullptr || ! anchor.isShowing())
        return;

    // Over the window, as its other pop-ups are (Popups.h).
    auto& box = juce::CallOutBox::launchAsynchronously (std::make_unique<ValueBox> (device, parameter, *info, *this),
                                                        window->getLocalArea (&anchor, anchor.getLocalBounds()), window);

    if (findWindowForPopups (*this) != nullptr)
        FrostedGlass::putBehind (box, FrostedGlass::Shape::outlined, false);

    valueBeside = &box;
}

void DeviceEditorBase::closeValueBeside()
{
    // Hidden at once, and deleted by JUCE a message later (CallOutBox::dismiss()), not here: what closes it may be running
    // inside it (a key typed in its strip).
    if (auto* box = valueBeside.getComponent())
    {
        box->setVisible (false);
        box->dismiss();
    }

    valueBeside = nullptr;
}
} // namespace phazite::ui
