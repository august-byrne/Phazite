// SPDX-License-Identifier: AGPL-3.0-or-later
// A page of the inspector (Inspector.h): what it shows of one kind of thing selected (docs/design/window.md, "Inspector"). At
// its top the thing's name, typed over in place where the name is the user's, with its colour before it and its switch after
// it, and a line that says what it is and where; these stay as the rest scrolls. Then its settings, a row each: the setting's
// name at the left and its control at the right, each in a column of its own, so that the eye finds a name down the one and
// reads its value beside it. A row that doesn't apply isn't there.
#pragma once

#include "Inspector.h"
#include "model/arrangement/TrackColours.h"
#include "ui/components/ViewTitle.h"
#include "ui/theme/Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
// The title of a page: a title as the side panels' views have (ViewTitle), which a click on types over where the name is the
// user's. Before the name the colour of what is selected, as its mark (ui/theme/Materials.h: drawTrackMark()), where a click
// offers others for a thing that has one of its own, as on a header's in the playlist.
class InspectorTitle : public ViewTitle
{
public:
    InspectorTitle();
    ~InspectorTitle() override;

    void setColour (std::optional<TrackColourKey>); // nothing for none
    const std::optional<TrackColourKey>& getColour() const noexcept { return colour; }

    // A click on the mark offers other colours: what the page shows then, under the mark.
    void letChooseColour (const juce::String& tooltip, std::function<void (juce::Component& mark)>);

    // The name can be typed over: given what was typed as Enter is pressed or the keys go elsewhere, unless it is what the
    // field opened with; Escape leaves the name as it was. Enter and Escape give the keys back to the window's shortcuts, as a
    // press elsewhere does (ui/input/TextFieldRelease.h).
    void letRename (const juce::String& tooltip, std::function<void (const juce::String&)>);

    // The name as it shows; what the field opens with (another where the thing has no name of its own); and what the field
    // shows while it is empty.
    void showName (const juce::String& shown, const juce::String& typed, const juce::String& whenEmpty = {});
    void showName (const juce::String& shown) { showName (shown, shown); }
    bool isNameTyped() const; // while its field has the keys

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

private:
    struct Mark;
    struct NameField;

    std::optional<TrackColourKey> colour;
    std::function<void (juce::Component&)> chooseColour;
    std::function<void (const juce::String&)> rename;
    juce::String editable, opened;    // what the field opens with, and what it opened with this time, which a change is told from
    std::unique_ptr<Mark> mark;       // over the mark, where a click chooses another colour
    std::unique_ptr<NameField> field; // while the name can be typed over: seen only as it has the keys
    bool nameUnderPointer = false;    // a field's box shows round the name then

    TrackMarkSpec getMark() const;
    void nameFocusGained();
    void nameFocusLost();
    void applyName(); // what was typed is the name
    void setNameUnderPointer (bool);
};

// A text of a sentence or two, wrapped to its width, as tall as it then needs.
class Paragraph : public juce::Label
{
public:
    Paragraph();

    int getHeightFor (int width) const;
    void paint (juce::Graphics&) override;

private:
    juce::TextLayout makeLayout (int width) const;
};

class InspectorPage : public juce::Component
{
public:
    explicit InspectorPage (const juce::String& kindName); // "Track", "Clips"

    // The song changed: what it shows, as it is now. Its view alone changed (rows' heights, folders and lanes collapsed), which is
    // no change of what it holds. And at the inspector's ticks, what changes without the song's telling: the faders' and
    // switches' values.
    virtual void refresh() {}
    virtual void viewChanged() {}
    virtual void updateValues() {}

    // Shows what the selection points to now in place of what it showed, if it is of its kind (another track or section, other
    // notes or clips, or points of the same parameter), exactly as a page made for it would: true if it does. (The song's page
    // never has another to take.)
    virtual bool take (const Inspector::Target&) { return false; }

    // "Note" or "Notes", "Clip" or "Clips", as it shows one or several.
    void setKind (const juce::String& kindName);
    const juce::String& getKind() const noexcept { return kind; }

    // Whether one of its controls is in the middle of an edit (a name typed, a field with the keys or dragged), which would go
    // on to act on what is selected now, were the page to take that.
    bool isBeingEdited() const { return hasKeyboardFocus (true) || isMouseButtonDown (true) || title.isNameTyped(); }

    // Called where a row's height changed by itself (an effect removed from its menu), for the inspector to lay the page out.
    std::function<void()> onHeightChanged;

    int getPreferredHeight (int width) const;
    void resized() override;

    // What stays over the rows as they scroll, which the inspector places.
    InspectorTitle title;
    juce::Label about; // what is selected, and where: "MIDI clip on Beat"
    static constexpr int aboutHeight = 16;

protected:
    // A row, after those there are: its name and its control, as tall as given or as it says for its width (a list's, a
    // paragraph's); a row without a name has the control under the one before, or, a paragraph's, across both columns.
    using HeightFor = std::function<int (int width)>;
    void addRow (const juce::String& name, juce::Component& control);
    void addRow (const juce::String& name, juce::Component& control, HeightFor);
    void addRow (const juce::String& name, Paragraph&);
    void addParagraph (Paragraph&);

    // The rows added from here on stand a little apart from those before them.
    void startGroup() { groupStarts = true; }

    // Shows or hides a row, by its control.
    void setRowVisible (juce::Component& control, bool visible);

    // A row's value that is only read, in the text colour where a field's value would start, cut short with dots where it
    // doesn't fit.
    static void setUpValue (juce::Label&);

    void setAbout (const juce::String&);

private:
    struct Row
    {
        std::unique_ptr<juce::Label> name {}; // or none
        juce::Component* control = nullptr;
        HeightFor heightFor {};
        bool startsGroup = false, isParagraph = false, visible = true;
    };

    juce::String kind;
    std::vector<Row> rows;
    bool groupStarts = false;

    int layOut (int width, bool place) const; // where the rows go in so wide a page, placing them or not: how tall they are
};
} // namespace phazite::ui
