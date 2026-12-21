// SPDX-License-Identifier: AGPL-3.0-or-later
// Controls for some of a device's parameters, as its editor shows them, in a grid of a given number of columns, in the order
// given (docs/design/devices.md, "What the editors share"). Each by what it is: one that turns, a knob with its name and value
// under it; a choice of two to six options whose buttons fit side by side in three cells, its options as buttons across
// (ChoiceButtons), its name under them (a number's unit left off each, "24" for "24 dB/oct", which their titles keep); one of
// more options, each a number, a knob that steps through them; any other choice, a list as wide as its longest option; a
// switch, a button with its name on it, lit while it is on (ParameterSwitch). An entry may ask for another of these
// (ParameterEntry::Shown). Knobs are compact (compactKnobSize), or large for a device's main controls; a cell is a knob and a
// gap wide, or as wide as its name and the widest value it shows need, so that no name is cut where its editor has its own
// width, and two lines (labelLineHeight) under the knob tall; a grid of no knobs is in short rows, a control and its name's
// line. A name that starts with the part's title drops it ("Filter Cutoff" is "Cutoff" under "Filter"); the control's title,
// which screen readers read, keeps the whole name. The DisplayTicker shows changes made elsewhere (automation, undo). A
// control whose parameter does nothing as the device is set now (ParameterEntry::doesSomething) shows faint and takes no
// drag, click (on its value either, which would type one), wheel or key, but its right-click menu (Automate, Modulate) still
// opens and its tooltip still shows; two parameters may share a cell, one showing at a time (ParameterEntry::swapsWith(): a
// delay's time or its note, by its Sync). A control the mouse holds changes neither until it is let go. Given more width than its
// columns spread; given less (a dense editor's, the multiband's), they narrow, the widest first, each at least as wide as its
// knob, names and values squeezed to fit and a list, buttons or a switch drawn as narrow (the last resort, narrower than the
// dock); a name or a value reaches no further than its edge.
// Narrower than its columns side by side, one whose part makes room for it (wrapWhereNarrow()) wraps into as many columns as
// fit at their own widths where it is given the height for that (getPreferredHeightForWidth()), else as many as their knobs
// fit (a third of the dock), in more rows (getHeightForWidth()); any other narrows only.
// A dense table (a multiband's bands, one to a row) is a grid of value strips (Size::strip; docs/design/devices.md, "Value
// strips"): each knob a ValueStrip with its value on it, each list, buttons or switch drawn as tall (valueStripHeight), each
// column named once above it by its first row's names (a switch's on its buttons), and each row named by a component its
// owner gives at its left (setRowHeads()); such a grid narrows only. Or a row of strips that carry their names (a strip's at its
// left, a list's or buttons' left of them: Size::namedStrip), with no names' line.
#pragma once

#include "devices/core/DeviceParameter.h"
#include "model/devices/DeviceHandle.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PictureList.h"
#include "ui/devices/DeviceLayout.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace phazite::ui
{
// Editors name a device's parameters as devices::DeviceParameter (devices/core/DeviceParameter.h): by the device's enum, or
// what the device's own function gives for one it works out (an EQ band's, a pad's), so that a field's enum or a plain number
// passed for one doesn't compile.

// The parameter at that place among the device's, and its description; nullptr for a place it hasn't.
const devices::ParameterInfo* findParameterInfo (const DeviceHandle&, devices::DeviceParameter);

// A handle to the parameter at that place among the device's; its changes are undo steps named "Change" and its name, or
// undoName. None for a device that isn't there, and none, asserting, for a place the device hasn't.
ParameterHandle getParameterOf (const DeviceHandle&, devices::DeviceParameter, const juce::String& undoName = {});

// Handles to every one of a device's parameters, in its description's order, so that the device's enum indexes them (as many
// with the device gone, each then of nothing); and their values, each its default until readValues() reads it.
std::vector<ParameterHandle> getAllParameters (const DeviceHandle&, const devices::DeviceInfo&);
std::vector<float> getDefaultValues (const devices::DeviceInfo&);

// Each parameter's value as it is now (with its modulation) into values, in the same order: a device's values as one list,
// read once a refresh, which a picture reads by the device's enum. One whose parameter isn't there (its device gone) keeps
// the value it had.
void readValues (const std::vector<ParameterHandle>&, std::vector<float>& values);

// Where controls find the parameters they show, by their places (devices::DeviceParameter): a device's, by its handle; or the
// parameters of what isn't a device (a modulator's), as their descriptions and a handle to each, in the same order.
class ParameterSource
{
public:
    ParameterSource (const DeviceHandle&); // NOLINT(google-explicit-constructor): every device's editor passes its handle
    ParameterSource (std::vector<devices::ParameterInfo>, std::function<ParameterHandle (int place)>);

    const devices::ParameterInfo* findInfo (devices::DeviceParameter) const; // nullptr for a place it hasn't
    ParameterHandle getHandle (devices::DeviceParameter) const;              // none for a place it hasn't
    std::vector<ParameterHandle> getAllHandles() const;                      // in order; none where the device is gone
    std::vector<float> getDefaultValues() const;                             // the same

private:
    std::optional<DeviceHandle> device;
    std::vector<devices::ParameterInfo> infos;
    std::function<ParameterHandle (int)> handleAt;
};

// A parameter in a grid of controls: by the device's enum; the name shown under its control, where not its own (less the
// part's title, getShownName()); and what it does there, where not what its description says (ParameterInfo::help), as a
// sentence's worth without its name or a full stop (empty: nothing). And, where asked: how a choice shows, where not as its
// count says; when it does something, as a test of the device's values (by its enum; none: always); and another parameter
// that shares its cell, with a test of when that one shows in its place.
struct ParameterEntry
{
    enum class Shown
    {
        byCount,       // as ParameterControls says: buttons, a stepped knob or a list
        buttons,       // its options as buttons across (ChoiceButtons)
        list,          // a list
        buttonsByText, // its options as buttons across, each as wide as its text (ChoiceButtons::Direction::acrossByText)
        buttonsDown,   // two options one over the other in a knob's cell, unnamed, each word saying what it is, where a row of
                       // knobs has no room for them across (the Drum Sampler's Trigger and Gate)
        pictures,      // its options as pictures of their sounds: buttons where its cell holds them, else a list with them
                       // (PictureChoice)
    };

    // The device's values, in its description's order (readValues()), which the device's enum indexes.
    using Test = std::function<bool (const std::vector<float>& values)>;

    // From what a parameter is made of (the device's enum, or a DeviceParameter), so that a list of them is a list of the enum's.
    template <typename Named>
        requires std::convertible_to<Named, devices::DeviceParameter>
    ParameterEntry (Named which, juce::String nameShown = {}, std::optional<juce::String> helpThere = {})
        : parameter (which),
          shownName (std::move (nameShown)),
          help (std::move (helpThere))
    {
    }

    // Shown as asked, its buttons with these texts where given (shorter than its options' names, which their titles keep).
    ParameterEntry& showAs (Shown how, std::vector<juce::String> texts = {})
    {
        shown = how;
        buttonTexts = std::move (texts);
        return *this;
    }

    // Its options as buttons across, each drawn as a picture (ChoiceButtons::Picture: a wave's shape, as the FM synth's
    // operators' waves are) in place of its name, which its title keeps, with a tooltip each.
    ParameterEntry& showAsPictures (OptionPicture drawn, std::vector<juce::String> optionTooltips)
    {
        shown = Shown::buttons;
        picture = std::move (drawn);
        tooltips = std::move (optionTooltips);
        return *this;
    }

    // Its options as pictures of their sounds (a wave, a filter's response): buttons, each with its option's name as its
    // tooltip, where its cell holds them; else a list with the pictures (PictureChoice, PictureList). Its cell is as wide as a
    // list of its names, so that the pictures change nothing of where the editor's parts go, and as wide as its buttons
    // where its row has that to spare.
    ParameterEntry& showAsPicturesWhereRoom (OptionPicture drawn)
    {
        shown = Shown::pictures;
        picture = std::move (drawn);
        return *this;
    }

    // A list that shows each option's picture beside its name (PictureList), for a choice of more options than buttons hold
    // (a modulator's eleven waves).
    ParameterEntry& showAsPictureList (OptionPicture drawn)
    {
        shown = Shown::list;
        picture = std::move (drawn);
        return *this;
    }

    // Shown without a name, where its own words say what it is (a choice's buttons: On, Mute, Bypass) and a name would read
    // as the title of what is next to it.
    ParameterEntry& withoutName()
    {
        named = false;
        return *this;
    }

    // Faint and still while the test says it does nothing.
    ParameterEntry& doingSomethingWhile (Test test)
    {
        doesSomething = std::move (test);
        return *this;
    }

    // Shares its cell with another, which shows in its place while the test says so.
    ParameterEntry& swapsWith (ParameterEntry otherEntry, Test showsOtherWhile)
    {
        other = std::make_shared<const ParameterEntry> (std::move (otherEntry));
        showsOther = std::move (showsOtherWhile);
        return *this;
    }

    devices::DeviceParameter parameter;
    juce::String shownName;
    std::optional<juce::String> help;
    Shown shown = Shown::byCount;
    bool named = true;
    std::vector<juce::String> buttonTexts;
    OptionPicture picture;              // its buttons' or its list's pictures, where they are
    std::vector<juce::String> tooltips; // and each button's tooltip
    Test doesSomething;
    std::shared_ptr<const ParameterEntry> other;
    Test showsOther;
};

// The texts a choice's buttons show: each option's name, or where every one is a number and the same unit after it ("12
// dB/oct"), the number alone.
std::vector<juce::String> getOptionTexts (const devices::ParameterInfo&);

class ParameterControls : public juce::Component,
                          private DisplayTicker::Display
{
public:
    enum class Size
    {
        compact,
        large,
        strip,     // value strips in a table, each column named once above it
        namedStrip // value strips that carry their names, in rows
    };

    // The parameters, in a grid of columns (0 for one row of all of them). A name starting with dropFromNames drops it,
    // unless its entry gives the name to show under its control.
    ParameterControls (const ParameterSource&, const std::vector<ParameterEntry>& parameters, int columns = 0, Size = Size::compact,
                       const juce::String& dropFromNames = {});
    ~ParameterControls() override;

    // The size it takes: its grid's.
    int getPreferredWidth() const noexcept { return preferredWidth; }
    int getPreferredHeight() const noexcept { return preferredHeight; }

    // Makes it wrap into more rows where its knobs don't fit side by side (or, with false, narrow only, as it starts): for a
    // part that is as tall as that at the width it is given (DeviceLayout::Part::heightsAt). Placed again where that changes.
    void wrapWhereNarrow (bool shouldWrap = true);

    // Makes a grid of strips that stands in a row of unlike controls (the Synth's oscillator's) spread its columns across a
    // width wider than its own, as a grid of knobs does, its strips as wide as their columns; else (as it starts) a grid of
    // strips keeps its columns at their own widths, at its left, as a table does.
    void spreadStrips (bool shouldSpread = true);

    // Its height at a width: its own, or taller where that width wraps it into more rows (wrapWhereNarrow()), as many columns
    // as their knobs fit; and the height it would rather have there, in as many columns as fit at their own widths, so that
    // no name or control is squeezed. Given that height, it takes those columns.
    int getHeightForWidth (int width) const;
    int getPreferredHeightForWidth (int width) const;

    // Its height at a width where it wraps (as wrapWhereNarrow() makes it), whether or not it does now; and the least width
    // at which it wraps with every control whole, a column of its widest.
    int getHeightWhereWrapped (int width) const;
    int getNarrowestWholeWidth() const;

    // The width at which each choice shown by pictures where there is room (ParameterEntry::showAsPicturesWhereRoom()) shows
    // its buttons, in a grid of one row: its own, each such column as wide as its buttons need (getWidthsAt() grants them
    // that from what the others are given). Its own where it has none: for an editor that lays a row out itself (the EQ's
    // band row), to give the grid that much where the row has it to spare.
    int getWidthShowingButtons() const;

    // At a width and a height, what its last row leaves free at its right, past its last control's cell, in its own bounds:
    // the room to its right edge, the row's height, and the cell of its last column there, under that column of the row above,
    // where a part that stands at the end (DeviceLayout::Part::standsAtEnd, a synth's level) may stand.
    DeviceLayout::EndRoom getRoomAtEnd (int width, int height) const;

    // For a grid under another of as many columns in a part's column, given the same width (Motion's own knobs under its
    // sweep's): where each shows all its columns in one row and each of its columns fits the other's spread there, its columns
    // spread as the other's do, each cell under one of the other's, a column without a control left empty; else spread as its
    // own. The other is its editor's, as it is.
    void alignColumnsWith (const ParameterControls& above);

    // A parameter's control, by the device's enum: a Knob (for a stepped one too), a ChoiceButtons, a juce::ComboBox (a
    // PictureList), a PictureChoice or a ParameterSwitch; nullptr if it has none. Both of a cell two parameters share are
    // found, the one hidden too.
    juce::Component* findControl (devices::DeviceParameter) const;

    // The name this grid shows for one of its controls: its name's line, or in a table the name at its left while that
    // shows; empty for one it names nowhere (a strip's own caption, a switch's words or a table's column name over another
    // row are the control's), or that isn't its.
    juce::String getNameOf (const juce::Component& control) const;

    // Whether a parameter's control is still and faint now, as its entry's test says it does nothing (false for one without).
    bool isStill (devices::DeviceParameter) const;

    // Shows other parameters of the device in the same controls, in the same order, each of the same kind as the one it
    // replaces (the drum sampler's pad shown, say): each control then changes its new parameter, titled after it, named as
    // given where names are given (an EQ band's switch's "Band 3"). A cell's second parameter shows the one given in others
    // at its place, of the same kind too; without one it stays as it was.
    void showParameters (const DeviceHandle&, const std::vector<devices::DeviceParameter>&, const std::vector<juce::String>& names = {},
                         const std::vector<std::optional<devices::DeviceParameter>>& others = {});

    // For a table of strips (or a row of strips that carry their names), what names each row, one to a row, at its left in a
    // column so wide: the owner's components (a band's button), which it places and shows and which the owner keeps for as
    // long as it.
    void setRowHeads (std::vector<juce::Component*> heads, int width);

    // For a table of strips (or a row of strips that carry their names) narrower than its columns (a third of the dock): one
    // row shown alone, or every row (none, the default). Alone, each of the row's controls carries its column's name (a
    // strip's on it, a list's or buttons' at its left, a switch's on its button), wrapped into as many columns as fit whole
    // in its width where it has the height for their lines, the cells sharing what is to spare; shorter, into more columns,
    // each cell narrowed alike, its words squeezed (the last resort), down to a compact knob's width; without the names' line
    // or the heads, which its owner shows otherwise (as tabs that pick the row). And the height that takes at a width, every
    // row's alike as their columns are: with every name whole, and the least.
    void showRowAlone (std::optional<int> row);
    std::optional<int> getRowAlone() const noexcept { return rowAlone; }
    int getRowAloneHeightForWidth (int width) const;
    int getRowAloneMinimumHeightForWidth (int width) const;

    // Shows the values as they are now, and each control still or not as its test says now; the ticker does it.
    void refresh();

    // The same from the device's values given, in its description's order (readValues()), for an editor that reads them
    // once a tick for all its grids: from its first call on, its editor refreshes it at its ticks, and the ticker no longer does.
    void refresh (const std::vector<float>& deviceValues);

    void resized() override;

    // The least cell of a knob so large: the knob and a gap wide, the knob and two lines tall (a strip's: a gap and the least
    // width a strip is narrowed to wide, valueStripHeight tall). And the row of a grid of no knobs: a control and its name's
    // line.
    static int getCellWidth (Size);
    static int getCellHeight (Size);
    static int getShortRowHeight();

private:
    struct Control;
    class Still;

    std::vector<std::unique_ptr<Control>> controls;
    const int columns;
    const Size size;
    std::vector<juce::Component::SafePointer<juce::Component>> rowHeads;
    int rowHeadWidth = 0;
    std::optional<int> rowAlone;
    const ParameterControls* alignedWith = nullptr; // alignColumnsWith()
    int preferredWidth = 0, preferredHeight = 0;
    bool wraps = false, hasKnobs = false, refreshedByOwner = false, stripsSpread = false;
    std::vector<ParameterHandle> allParameters; // every one of the device's, where a control has a test to read them for
    std::vector<float> values;

    std::unique_ptr<Control> makeControl (const ParameterSource&, const ParameterEntry&, const juce::String& dropFromNames,
                                          bool namedAbove = true);
    bool isStrips() const noexcept { return size == Size::strip || size == Size::namedStrip; }
    int getKnobWidth() const noexcept;           // a knob's, or the least a strip is narrowed to
    int getGap() const noexcept;                 // between cells
    int getNamesHeight() const;                  // the names' line over a table of strips, or none
    int getAloneColumnsAt (int width) const;     // as many as fit whole
    int getMostAloneColumnsAt (int width) const; // as many as fit a compact knob's width each
    int getAloneLinesHeight (int numColumns) const;
    void placeRowAlone();
    int getRowHeight() const;
    int getWidthOf (const Control&) const;
    int getDrawnWidth (const Control&, int columnWidth) const; // what it draws of its cell's width
    void placeControl (Control&, juce::Rectangle<int> cell);
    void showStill (Control&, bool still);
    void showValues (const std::vector<float>& deviceValues);
    int getColumnsAt (int width, bool wrapping) const;      // as many as fit there, knob by knob, up to its own
    int getWholeColumnsAt (int width, bool wrapping) const; // as many as fit there at their own widths, up to its own
    int getHeightForWidth (int width, bool wrapping) const;
    int getRowsHeight (int numColumns) const;
    std::vector<int> getWidthsAt (int width, int numColumns) const; // each column's, narrowed or spread to the width
    void grantButtonsWidths (std::vector<int>& widths, const std::vector<int>& own, int holding) const;
    int getColumnsShownAt (int width, int height) const; // as resized() takes: whole where the height holds them, else narrowed
    void tick() override
    {
        if (! refreshedByOwner)
            refresh();
    }
};

// A parameter's name without the words before it that its part's title has already said.
juce::String getShownName (const juce::String& name, const juce::String& partTitle);

// What a parameter's control says in the hint bar (its tooltip): what it does, what it ranges over and where it starts, and
// for a knob how to work it. Every control of a device's parameter says it, the grid's and those an editor places itself.
// What it does is its description's help, or the help given, which stands in for it there (empty: nothing).
juce::String describeParameter (const devices::ParameterInfo&, const ParameterHandle&,
                                const std::optional<juce::String>& help = std::nullopt);

//==============================================================================
// A switch as a button with its text, down while the switch is on, for a row of a part's own controls (an FM operator's
// Fixed, the sampler's Reverse): a click switches it, as one undo step, and a right-click shows its menu (ToggleAttachment).
// Titled with the parameter's name; the DisplayTicker shows changes made elsewhere (automation, undo).
class ParameterSwitch : public juce::TextButton,
                        private DisplayTicker::Display
{
public:
    ParameterSwitch (const ParameterSource&, devices::DeviceParameter, const juce::String& buttonText, const juce::String& tooltip);
    ~ParameterSwitch() override;

    int getPreferredWidth();

    // Switches another parameter of the device, titled after it, with another text.
    void showParameter (const DeviceHandle&, devices::DeviceParameter, const juce::String& buttonText);

private:
    ToggleAttachment attachment { *this };

    void tick() override { attachment.update(); }
};

//==============================================================================
// A choice's options as buttons, side by side, one above another (a switch's positions) or two to a row, in one frame, the one
// chosen on its chip (paintChoiceFrame(), paintChoiceOption()): a click picks one, as one undo step, as a compressor's
// characters and a multiband's band modes are picked; a right-click on any shows the choice's menu (Automate, Modulate:
// makeParameterMenu()). The DisplayTicker shows changes made elsewhere (automation, undo).
class ChoiceButtons : public juce::Component,
                      private DisplayTicker::Display
{
public:
    enum class Direction
    {
        across,
        down,
        twoAcross,   // in rows of two, the first two over the next two
        acrossByText // across, each as wide as its text, where their texts' lengths differ much (a multiband band's modes)
    };

    // What each option draws in place of its name, where it is a picture (a filter type's response: graph::makeFilterTypePicture()):
    // a path in the box given (getOptionPictureBox()), stroked in the colour its name would take (strokeOptionPicture()); its
    // name then its title's alone, and its tooltip's where given.
    using Picture = OptionPicture;

    // Each option's tooltip, in the choice's order, when given; and the text each button shows, where shorter than its
    // choice's name (a slope's "24" for "24 dB"), which the buttons' titles keep; or a picture.
    ChoiceButtons (const ParameterSource&, devices::DeviceParameter, Direction = Direction::across,
                   const std::vector<juce::String>& tooltips = {}, const std::vector<juce::String>& shownTexts = {}, Picture = nullptr);
    ~ChoiceButtons() override;

    juce::Button& getButton (int index) { return *buttons[index]; }
    int getNumButtons() const noexcept { return buttons.size(); }

    // The size it takes: each button as wide as its text needs (a picture as an icon's room and the margins), controlHeight
    // tall. And across, the least that keeps every text whole: each as wide as the widest text and the margins a button's
    // text keeps (across by text, each as wide as its own).
    int getPreferredWidth() const;
    int getPreferredHeight() const;
    int getCompactWidth() const;

    // The least it shows at: with pictures, each whole inside the margin a picture button keeps; else its compact width.
    int getLeastWidth() const;

    // Picks another choice of the device, of as many options, its buttons titled after it.
    void showParameter (const DeviceHandle&, devices::DeviceParameter);

    // The button of the option chosen now lit; the ticker does it.
    void refresh();

    void paint (juce::Graphics&) override; // the frame round the options
    void resized() override;

private:
    ParameterHandle parameter;
    ParameterMenuClicks menuClicks { *this, parameter }; // a right-click on any button shows the choice's menu
    const Direction direction;
    juce::OwnedArray<juce::TextButton> buttons;
    const bool pictures;

    int getTextWidthOf (int index) const; // a button's text and the margins it keeps
    void tick() override { refresh(); }
};

//==============================================================================
// A choice whose options have pictures of their sounds (a wave, a filter's response): its options as picture buttons
// (ChoiceButtons, each with its option's name as its tooltip, its title the choice's and the option's names) where its width
// holds them all whole, at their own width in its middle; else a list with the pictures (PictureList), as wide as it, so that
// no button shows a picture cut off. Each picks as one undo step and shows the parameter's
// menu at a right-click; the DisplayTicker shows changes made elsewhere (automation, undo).
class PictureChoice : public juce::Component,
                      public juce::TooltipClient,
                      private DisplayTicker::Display
{
public:
    PictureChoice (const ParameterSource&, devices::DeviceParameter, OptionPicture);
    ~PictureChoice() override;

    ChoiceButtons& getButtons() noexcept { return *buttons; }
    PictureList& getList() noexcept { return list; }

    // Whether its buttons show now, at its width, rather than its list.
    bool showsButtons() const noexcept { return buttons->isVisible(); }

    // The least width its buttons show at, all whole; and the width its list shows every option's name whole beside its
    // picture at.
    int getButtonsWidth() const;
    int getListWidth() const noexcept { return listWidth; }

    // Picks another choice of the device, of as many options (an EQ's other band's type), titled after it.
    void showParameter (const DeviceHandle&, devices::DeviceParameter);

    // What the choice does: its list's tooltip (which names the option where the list shows its picture alone), and its own
    // where neither of its parts is under the pointer (a still cover's); its buttons' tooltips are their options' names.
    void setTooltip (const juce::String&);
    juce::String getTooltip() override { return list.juce::SettableTooltipClient::getTooltip(); }

    void resized() override;

private:
    std::unique_ptr<ChoiceButtons> buttons;
    PictureList list;
    ChoiceAttachment attachment { list };
    int listWidth = 0;

    void tick() override { attachment.update(); }
};

//==============================================================================
// A choice's options along the top of an editor, each as wide as its name, in one frame, the one chosen on its chip: a device's
// modes (DeviceEditorBase::setModes(); the compressor's Compress and Duck). A mode is a value of the device's sound, of which one
// is in effect, so it is drawn as a choice, not as tabs, though each mode shows parts of its own. A click picks one, as one undo
// step; onChange then says which, as it does for a change made elsewhere (an undo, automation), which the DisplayTicker brings
// in. A right-click on an option shows the choice's menu. Each option is titled with the choice's name and its own.
class ChoiceTabs : public juce::Component,
                   private DisplayTicker::Display
{
public:
    ChoiceTabs (const DeviceHandle&, devices::DeviceParameter, const std::vector<juce::String>& tooltips = {});
    ~ChoiceTabs() override;

    juce::Button& getTab (int index) { return *tabs[index]; }
    int getNumTabs() const noexcept { return tabs.size(); }

    // As wide as its options' names want, side by side.
    int getIdealWidth() const;

    // The option chosen, as it last showed it.
    int getChosen() const noexcept { return chosen; }

    // Called with the option chosen as it changes: by a click, or by a change made elsewhere at the ticker's next refresh.
    std::function<void (int)> onChange;

    static constexpr int height = 24; // as the dock's view tabs' veils are tall

    // Its option chosen now on its chip. The ticker does it.
    void refresh();

    void paint (juce::Graphics&) override; // the frame round the options
    void resized() override;

private:
    ParameterHandle parameter;
    ParameterMenuClicks menuClicks { *this, parameter }; // a right-click on any tab shows the choice's menu
    juce::OwnedArray<juce::Button> tabs;
    int chosen = -1;

    void tick() override { refresh(); }
};
} // namespace phazite::ui
