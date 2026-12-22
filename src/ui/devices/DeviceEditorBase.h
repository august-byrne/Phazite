// SPDX-License-Identifier: AGPL-3.0-or-later
// What the editors of Phazite's own devices share (docs/design/devices.md, "What the editors share"): their parts in views,
// each a DeviceLayout (columns of parts, titled or not, that stack, or show one at a time under tabs, so that the editor is as
// wide at any height), the controls of their parameters (ParameterControls), named by the device's enum, and the device's
// colour (DeviceTint), which their knobs and graphs take. A device shows its Main view, and where it has more controls than
// fit there, a More view (the More button at the header's right: a switch, lit while the More shows, its word followed by a
// fold's chevron, right while the Main shows and down while the More does); or a mode's own Main (and More) for a device
// with modes (the compressor's Compress and Duck); or views of its own, named, under tabs (a synth's). Where the width takes
// them, views show side by side, a line between them: Main and More both (the More button then hidden), or as many named
// views as fit from the one chosen, their tabs all lit, and no tabs while every view shows. The header row along the top
// holds the modes or the views' tabs (one list of them where they don't fit), then what the whole device is set by (a choice
// as buttons, a switch as a button, a picker), and the More button; a device with none of them has none, nor one whose
// views' tabs or More button alone it would hold while what they choose among all shows side by side. What it puts out (an
// output's level, its latency) may be its corner at the right, under the header, beside every view and mode, on every page,
// a line between; or a part of a view of its own (an instrument's Level: DeviceLayout::Part::isOutput), which stands in such a
// corner while views show side by side, where that takes none of them away. A device's mix and its switch are its row's in the
// Devices view's column, not its editor's: a window of its own shows the editor, and the row keeps them. What its sidechain
// listens to is its editor's to choose (SidechainMenus.h). In the Devices view the header is in the panel's tab row instead,
// over the editor (moveHeaderToRow()).
#pragma once

#include "DeviceEditors.h"
#include "DeviceLayout.h"
#include "ParameterControls.h"
#include "devices/core/DeviceParameter.h"
#include "model/devices/DeviceHandle.h"
#include "ui/components/ToolRow.h"
#include "ui/theme/DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite::ui
{
class DeviceEditorBase : public juce::Component,
                         public FlexibleHeight
{
public:
    explicit DeviceEditorBase (const DeviceHandle&);
    ~DeviceEditorBase() override;

    const DeviceHandle& getDevice() const noexcept { return device; }

    // A parameter's control, by the device's enum (a Knob, a ChoiceButtons, a juce::ComboBox, a ParameterSwitch...), or nullptr.
    juce::Component* findControl (devices::DeviceParameter) const;

    // The same, by the parameter's ID as projects save it: for tests, which name parameters so. Editors name them by the enum.
    juce::Component* findControlForTests (std::string_view parameterID) const;

    // How the parts of the view chosen are laid out: its Main's, or its More's while that is chosen, its mode's for a device
    // with modes (setModes()), or the named view chosen; Main's other form where it shows that (setOtherMain()).
    DeviceLayout& getLayout() const noexcept { return getShownLayout (views[(size_t) shownView]); }

    // Each mode's Main view's layout, shown or not: one, for a device without modes (for tests).
    int getNumLayouts() const noexcept;
    const DeviceLayout& getModeLayout (int mode) const;

    // For a device with modes: its modes' tabs along its top (nullptr for one without), and the mode whose parts show.
    ChoiceTabs* getModeTabs() const noexcept { return modeTabs; }
    int getShownMode() const noexcept { return shownMode; }

    // Its views, every mode's, in order (for tests): each one's layout, name (empty for a Main) and mode, whether it is a More
    // view, and its tab (nullptr but for named views); the view chosen, and whether a view shows now (with others beside it);
    // another chosen, as its tab's click or the More button chooses it.
    int getNumViews() const noexcept { return (int) views.size(); }
    const DeviceLayout& getViewLayout (int view) const { return getShownLayout (views[(size_t) view]); }

    // Whether Main shows its other form now (setOtherMain()).
    bool showsOtherMain() const noexcept;
    juce::String getViewName (int view) const { return views[(size_t) view].name; }
    int getViewMode (int view) const { return views[(size_t) view].mode; }
    bool isMoreView (int view) const { return views[(size_t) view].more; }
    juce::Button* getViewTab (int view) const;
    int getShownView() const noexcept { return shownView; }
    bool isViewShown (int view) const;
    bool areViewsSideBySide() const noexcept { return shownGroup.size() > 1; }
    void showView (int view);

    // The header's row along its top (nullptr where it has none; hidden where nothing in it shows); its More button, a toggle
    // button to screen readers, on while the More shows (nullptr for a device without a More view); its corner (nullptr for
    // one without).
    juce::Component* getHeader() const noexcept;

    // What shows of the header's items now (the views' tabs or their list, a choice's buttons or its list, a switch, an editor's
    // own), each with the least width it keeps whole at: for tests.
    std::vector<std::pair<juce::Component*, int>> getShownHeaderItems() const;
    juce::Button* getMoreButton() const noexcept;
    const DeviceLayout* getCorner() const noexcept
    {
        return cornerLayout != nullptr || ! outputApart ? cornerLayout.get() : outputLayout.get();
    }

    // Its header as a row of its panel's tab row (the Devices view's, ui/shell/Panels.h), in place of its own: the same
    // controls, drawn as they are here, in one row, which never takes a second. Where the row is too narrow, the views' tabs
    // become their list first, then each choice its list and each picker its least; then the least needed go, one at a time,
    // into the row's More menu (ToolRow), each as items that do what it does (a choice's options, the chosen one ticked; a
    // switch, ticked while on; a picker, its menu; the More button, ticked while the More shows; a value, an item that shows
    // it beside the menu's button); then the modes become their list; and only where even the lists can't be whole, the
    // views and the modes go into the menu too. The editor keeps the row and shows no header of its own from then on, its
    // parts taking that height; its own window's editor keeps its header. nullptr for an editor with no header.
    ToolRow* moveHeaderToRow();
    ToolRow* getHeaderRow() const noexcept { return headerRow.get(); }

    int getMinimumHeight() const override;
    int getWidthForHeight (int) const override;
    int getHeightForWidth (int) const override;
    int getMinimumWidth() const override;
    int getMinimumHeightAtWidth (int) const override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override; // another theme: its device's colour in it

    // Its edge, around its parts: at its sides, and at its top and bottom, less, as the dock is short. And the widest it is at
    // first, in a window of its own: its views side by side, where they are no wider than maximumSideBySideWidth (a window that
    // fits a screen 1440 wide), else its widest view, its parts wrapped into rows where they are wider side by side than
    // maximumWindowWidth.
    static constexpr int margin = Space::s, marginY = Space::xs;
    static constexpr int maximumWindowWidth = 1096, maximumSideBySideWidth = 1376;

    // A view of a device's own (setViews()): its name, its columns, those that spread their parts side by side as the width
    // takes them (DeviceLayout::setSpreads()) and those whose parts may have notes (DeviceLayout::setTakesNotes()).
    struct ViewParts
    {
        juce::String name;
        std::vector<DeviceLayout::Column> columns;
        std::vector<int> spreadColumns = {};
        std::vector<int> noteColumns = {};
    };

    // A mode's views (setModes()): its Main's columns, and its More's, if it has one; and where its Main's columns are in
    // rows (DeviceLayout::setRows()), the columns that start them.
    struct ModeParts
    {
        std::vector<DeviceLayout::Column> main;
        std::vector<DeviceLayout::Column> more = {};
        std::vector<int> mainRows = {};
    };

protected:
    DeviceHandle device;

    // Controls for some parameters, which the editor then places in a part.
    ParameterControls& makeControls (const std::vector<ParameterEntry>& parameters, int columns,
                                     ParameterControls::Size = ParameterControls::Size::compact, const juce::String& dropFromNames = {});

    // A part of controls, as wide and tall as they are, named as ParameterControls names them, or as their entries say. An
    // untitled part has no title's row, and where it shows alone (under tabs, on a page) is named by the name the editor
    // gives it (DeviceLayout::Part::withName()), or without one by its first control's name.
    DeviceLayout::Part makeControlsPart (const juce::String& title, const std::vector<ParameterEntry>& parameters, int columns,
                                         ParameterControls::Size = ParameterControls::Size::compact);

    // A control the editor places itself (a knob in a graph), so that findControl() finds it too; and one moved to other
    // parameters, which findControl() then finds it by in place of those it was found by (a drum pad's key, as the
    // selected pad changes).
    void addControl (devices::DeviceParameter, juce::Component&);
    void setControlParameters (juce::Component&, const std::vector<devices::DeviceParameter>&);

    // A part's on/off switch, for its title's row (DeviceLayout::Part::titleSwitch): a PowerSwitch attached to the parameter
    // that switches the part, which shows the part's content faint while it is off, as Serum greys a section that is off.
    // findControl() finds it by the parameter.
    juce::Component& makePartSwitch (devices::DeviceParameter, juce::Component& partContent);

    // Moves a part's switch that makePartSwitch() made to another parameter, which it then switches and findControl() finds
    // it by: the selected drum pad's, as the pad changes.
    void setPartSwitchParameter (juce::Component& partSwitch, devices::DeviceParameter);

    // A part showing a picture over its controls: the picture as tall as given (shrinking to its least, growing with what the
    // column has to spare), the controls under it at their own size; it takes what width its view has to spare.
    DeviceLayout::Part makePicturePart (const juce::String& title, juce::Component& picture, int pictureHeight, int pictureMinimumHeight,
                                        const std::vector<ParameterEntry>& parameters, int columns,
                                        ParameterControls::Size = ParameterControls::Size::compact);

    // A part of a device's main controls, untitled: some as large knobs in a row, and others, compact, at that row's right end,
    // level with its foot (the reverb's Decay and Size with its Width, the limiter's Gain and Ceiling with its Release); where
    // it is narrower than that, the compact ones under the large ones, at the right. Under tabs and on a page it is named as an
    // untitled part of controls is.
    DeviceLayout::Part makeHeroPart (const std::vector<ParameterEntry>& large, const std::vector<ParameterEntry>& compact);

    // What the whole device is set by, in the header's row after the modes or the views' tabs, in the order added: a choice as
    // buttons across (ChoiceButtons), a switch as a button with its
    // name (ParameterSwitch), or a component of the editor's own (a picker) so wide, narrowing to its least. findControl()
    // finds the choices and the switch by their parameters. For a device with modes, an item may show in one mode's header
    // alone (what that mode alone is set by: the compressor's characters, Duck's key), the next in its place in another's.
    // Where the items don't fit beside the modes, each at its least width, the header takes a row more (and a third if need
    // be); a choice whose buttons don't fit a row by themselves shows as a list. A switch is as wide as its name, and never narrower than atLeastWidth (one to hit while the song
    // plays: the Delay's Freeze). Call before laying out the parts.
    static constexpr int allModes = -1;
    void addHeaderChoice (devices::DeviceParameter, const std::vector<juce::String>& tooltips = {}, int onlyInMode = allModes);
    void addHeaderSwitch (devices::DeviceParameter, const juce::String& shownName = {}, int atLeastWidth = 0);
    void addToHeader (juce::Component&, int width, int leastWidth, int onlyInMode = allModes);

    // Its corner: a column of what the device puts out, at its right, beside every view and mode, on every page. Call before
    // laying out the parts. Not with a part that is its output (DeviceLayout::Part::isOutput).
    void setCorner (DeviceLayout::Column);

    // Shows the device's values, as the editor read them once for this tick (readValues()), in every grid of controls it made
    // (makeControls(), makeControlsPart(), makePicturePart()) that is showing: their controls' values, and each still or not as
    // its test says (ParameterControls::refresh()), so that none reads the device's values again for itself. A grid that shows
    // later (another mode's, the More) is brought up to date at the next tick.
    void refreshControls (const std::vector<float>& deviceValues);

    // Takes a component the editor shows in a part (a graph), keeping it for the editor's life.
    template <typename ComponentType>
    ComponentType& keep (std::unique_ptr<ComponentType> component)
    {
        auto& kept = *component;
        keptComponents.push_back (std::move (component));
        return kept;
    }

    // Lays the parts out: call once, at the end of the editor's constructor, with its Main view's columns, and its More
    // view's where given, and where its Main's columns are in rows (DeviceLayout::setRows()), the columns that start them. The
    // editor's size is then as wide as its views side by side, where that is at most maximumSideBySideWidth, else its widest
    // at the height it wants, at most maximumWindowWidth.
    void setParts (std::vector<DeviceLayout::Column>);
    void setParts (std::vector<DeviceLayout::Column> main, std::vector<DeviceLayout::Column> more, const std::vector<int>& mainRows = {});

    // Main's other form, for an editor whose Main shows a part too small in some areas (the Multiband's curve over its whole
    // table, in the default dock) and better in other columns there (the curve beside the table, a band at a time, over
    // Monitor): the same parts' contents in columns of their own, in rows where they are given. Where Main shows alone, it is
    // laid out in its own form first; where prefersOther() then says so of what that shows, and the other form shows every
    // part on one page with no column under tabs in the same area, Main shows the other form there. The editor's sizes are
    // its own form's. Call after setParts().
    void setOtherMain (std::vector<DeviceLayout::Column>, const std::vector<int>& rows, std::function<bool()> prefersOther);

    // Called before Main is laid out in its own form (false) or its other (true), for a part's content that shows itself
    // otherwise in each (the Multiband's Monitor, its tools in its title's row beside its table). Only with setOtherMain().
    virtual void mainFormChosen (bool /*other*/) {}

    // For a device whose parts are views of its own, named, under tabs in the header (a synth's Sound and Envelopes & LFOs), in
    // place of setParts(): as many show side by side as fit, from the one chosen; a click on a tab shows the views that hold it.
    void setViews (std::vector<ViewParts>);

    // For a device with modes that each show parts of their own (the compressor's Compress and Duck), in place of setParts():
    // each mode's parts, in the order of the choice parameter that picks the mode, under a row of tabs along the top, one a
    // mode (ChoiceTabs, with each mode's tooltip), the mode's parts showing. A click on a tab sets the mode, as one undo step,
    // and shows its parts; the mode set elsewhere (an undo, automation) shows them as the ticker refreshes the tabs. A part
    // may be in several modes (a graph they share). The editor is as wide and as tall as its widest and tallest mode, so that
    // it keeps its size from mode to mode. Each mode's More, where it has one, shows as a Main's More does.
    void setModes (devices::DeviceParameter modeParameter, std::vector<std::vector<DeviceLayout::Column>> modes,
                   const std::vector<juce::String>& tooltips = {});
    void setModes (devices::DeviceParameter modeParameter, std::vector<ModeParts> modes, const std::vector<juce::String>& tooltips = {});

    // Called as a mode's parts show, after they are laid out (and once as setModes() shows the first).
    virtual void modeShown (int) {}

    // A view's layout, to change what it shows of its parts (DeviceLayout::setPartNote()): a view of one form alone, as what
    // is set in one form would be missing from the other (setOtherMain(), DeviceLayout::Part::isOutput).
    DeviceLayout& getLayoutOfView (int view)
    {
        jassert (views[(size_t) view].other == nullptr && views[(size_t) view].beside == nullptr);
        return *views[(size_t) view].layout;
    }

    // Names the column that holds a part's content, in every view and mode that shows it, for its page
    // (DeviceLayout::setColumnName()): a word for all the column holds, where its parts show under tabs. Call after laying out
    // the parts; a content no part holds asserts.
    void nameColumnOf (const juce::Component& content, const juce::String& name);

private:
    struct View
    {
        juce::String name;
        std::unique_ptr<DeviceLayout> layout;
        int mode = -1;
        bool more = false;
        std::unique_ptr<juce::Button> tab;   // a named view's
        std::unique_ptr<DeviceLayout> other; // Main's other form (setOtherMain()), and whether it shows
        std::function<bool()> prefersOther;
        bool showsOther = false;

        // For a view that holds the device's output (DeviceLayout::Part::isOutput): its parts without it, for beside others, where
        // each of its columns went (-1 where the output was all of it), and whether it shows.
        std::unique_ptr<DeviceLayout> beside;
        std::vector<int> besideColumns;
        bool showsBeside = false;
    };

    static DeviceLayout& getShownLayout (const View& view) noexcept
    {
        return view.showsBeside ? *view.beside : view.showsOther ? *view.other : *view.layout;
    }

    class Header;

    std::vector<View> views; // every mode's Main and More, or the named views, in order
    std::vector<std::unique_ptr<juce::Component>> keptComponents;
    std::vector<ParameterControls*> controls;
    std::vector<std::pair<int, juce::Component*>> ownControls; // by their parameters' places
    std::unique_ptr<Header> header;
    std::unique_ptr<ToolRow> headerRow; // its header, moved into its panel's tab row (moveHeaderToRow())
    bool moreShows = false;             // whether the More button belongs in the header now
    std::unique_ptr<DeviceLayout> cornerLayout;
    std::unique_ptr<DeviceLayout> outputLayout; // its output (DeviceLayout::Part::isOutput), and whether it stands apart now, at
    bool outputApart = false;                   // the right end, as views show side by side
    juce::Component* viewTabsBar = nullptr;     // the views' tabs in its panel's tab row
    ChoiceTabs* modeTabs = nullptr;
    int shownMode = 0, shownView = 0;
    std::vector<int> shownGroup; // the views that show now, side by side
    bool hasNamedViews = false;  // views of its own, under tabs

    juce::String getFirstName (const std::vector<ParameterEntry>&) const; // the name its first control shows
    void addView (juce::String name, std::vector<DeviceLayout::Column>, int mode, bool more, const std::vector<int>& spreadColumns = {},
                  const std::vector<int>& noteColumns = {});
    void finishLayout();
    void showMode (int);
    void chooseView (int);
    void layOutView (size_t view, juce::Rectangle<int>); // alone: in its own form, or Main's other
    std::vector<int> getCandidates() const;              // the views that may show now: the mode's, or all of them
    std::vector<int> getGroupAt (int width) const;
    std::vector<int> getGroupFrom (int view, int width) const;                  // as many as fit from a view, whatever shows now
    int getWidthOf (const std::vector<int>& group, bool withOutputApart) const; // of views side by side, or of one alone
    bool fitsOutputApart (int width) const;
    static void setRowsOf (View&, const std::vector<int>& firstColumns);
    void showOutputApart (bool);
    void tintHeaderRow();
    Header& getOrMakeHeader();
    void showValueBeside (devices::DeviceParameter); // a value of its header row's More menu, beside the More button
    void closeValueBeside();                         // that value's box, at once: with the editor, or another value shown

    // The box showValueBeside() opened, while it is open: closed with the editor, so that nothing edits a device no longer
    // shown (Undo by a key, another project opened), as the app closes its menus when another project opens.
    juce::Component::SafePointer<juce::CallOutBox> valueBeside;
    bool showsHeaderAt (int width) const;          // its header's row, at a width of the whole editor: not where nothing in it shows
    bool showsEveryViewAt (int headerWidth) const; // its named views all side by side, at its header's width: no tabs for them
    juce::Rectangle<int> getViewsArea() const;     // inside its margins, under the header, beside the corner
    int getHeaderHeightAt (int width) const;       // its rows in the mode that takes most, for the editor's sizes
    int getShownHeaderHeight() const;              // its rows in the mode shown, at its width: the views lie under them
    int getCornerWidth() const;                    // with the gap before it
    int getAllSideBySideWidth() const;
};
} // namespace phazite::ui
