// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InspectorPage.h"
#include "StripParts.h"
#include "ui/input/TextFieldRelease.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

namespace
{
    constexpr int markInset = SideBar::titleInset;                          // the mark's left edge, over the rows' names'
    constexpr int nameAfterMark = markInset + TrackStrip::width + Space::s; // the name's, after it
    constexpr int fieldInset = Space::xs + 2;                               // the name field's edges, round its words

    constexpr int namesWidth = 76;                       // the column of the rows' names, with the gap after it
    constexpr int leastControlWidth = 116;               // a narrower page has each name over its control instead
    constexpr int rowGap = Space::xs + 2, groupGap = 14; // between two rows, and two groups of them
    constexpr int stackedNameHeight = 16;
} // namespace

//==============================================================================
// Over the colour's mark, which the title draws, where a click offers others: the mark lit under the pointer, or ringed with the
// keyboard's focus.
struct InspectorTitle::Mark : public juce::Button
{
    explicit Mark (InspectorTitle& t)
        : juce::Button (words::inspector::texts::color),
          title (t)
    {
        setButtonIntent (*this, ButtonIntent::open);
        setTitle (words::inspector::texts::color);
        onClick = [this] { title.chooseColour (*this); };
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool) override
    {
        const auto& p = getPalette (*this);

        if (isHighlighted)
            fillTrackMark (g, getLook (*this), title.getMark(), p.textBright.withAlpha (TrackStrip::hoverWash));

        if (hasKeyboardFocus (false))
        {
            g.setColour (p.focus);
            g.drawRoundedRectangle (title.getMark().area.expanded (3.0f), cornerRadius, 1.0f);
        }
    }

    InspectorTitle& title;
};

// The name's field, over the name: unseen until it has the keys, as the title draws the name (cut short with dots where it is
// long, which a field doesn't), with a field's box round it under the pointer.
struct InspectorTitle::NameField : public juce::TextEditor
{
    explicit NameField (InspectorTitle& t)
        : title (t)
    {
        setTitle (words::inspector::titles::name);
        setFont (juce::FontOptions (TextSize::title, juce::Font::bold));
        setJustification (juce::Justification::centredLeft);
        setBorder ({ 0, 0, 0, 0 });
        setIndents (fieldInset, 0);
        setSelectAllWhenFocused (true);
        setAlpha (0.0f);
        addMouseListener (&hover, true);
    }

    ~NameField() override { removeMouseListener (&hover); }

    void focusGained (FocusChangeType cause) override
    {
        juce::TextEditor::focusGained (cause);
        title.nameFocusGained();
    }

    // At once, not in juce::TextEditor's onFocusLost, which comes a message later: a press on another strip of the mixer selects
    // its track in a message between the two, and what was typed was lost with the page's track.
    void focusLost (FocusChangeType cause) override
    {
        juce::TextEditor::focusLost (cause);
        title.nameFocusLost();
    }

    // The title draws the box round the name under the pointer.
    struct Hover : public juce::MouseListener
    {
        explicit Hover (InspectorTitle& t)
            : title (t)
        {
        }

        void mouseEnter (const juce::MouseEvent&) override { title.setNameUnderPointer (true); }
        void mouseExit (const juce::MouseEvent&) override { title.setNameUnderPointer (false); }

        InspectorTitle& title;
    };

    InspectorTitle& title;
    Hover hover { title };
};

InspectorTitle::InspectorTitle()
    : ViewTitle ({}),
      mark (std::make_unique<Mark> (*this))
{
    addChildComponent (*mark);
}

InspectorTitle::~InspectorTitle()
{
    // What was typed goes with it: a page that goes while its name is typed shows something else (Inspector::showTarget()).
    rename = nullptr;
}

void InspectorTitle::setColour (std::optional<TrackColourKey> newColour)
{
    if (std::exchange (colour, newColour) == newColour)
        return;

    mark->setVisible (colour.has_value() && chooseColour != nullptr);
    setNameInset (colour.has_value() ? nameAfterMark : SideBar::titleInset);
    repaint();
}

TrackMarkSpec InspectorTitle::getMark() const
{
    const auto area = getLocalBounds().withTrimmedLeft (markInset).withWidth (TrackStrip::width).reduced (0, Space::s).toFloat();
    return { .area = area,
             .colour = colour.has_value() ? getTrackHue (*colour, *this) : juce::Colour(),
             .ground = getPalette (*this).surface };
}

void InspectorTitle::letChooseColour (const juce::String& tooltip, std::function<void (juce::Component&)> choose)
{
    chooseColour = std::move (choose);
    mark->setTooltip (tooltip);
    mark->setVisible (colour.has_value() && chooseColour != nullptr);
}

void InspectorTitle::letRename (const juce::String& tooltip, std::function<void (const juce::String&)> apply)
{
    rename = std::move (apply);

    if (rename == nullptr)
    {
        field = nullptr;
        nameUnderPointer = false;
        setNameDrawn (true);
        return;
    }

    if (field == nullptr)
    {
        // Enter and Escape give the keys back, Escape with what the field opened with in it.
        const auto release = [this]
        {
            clearSelection (*field);
            field->giveAwayKeyboardFocus();
        };

        field = std::make_unique<NameField> (*this);
        field->onReturnKey = [this, release]
        {
            applyName();
            release();
        };
        field->onEscapeKey = [this, release]
        {
            field->setText (opened, juce::dontSendNotification);
            release();
        };

        addAndMakeVisible (*field);
        lookAndFeelChanged();
        resized();
    }

    field->setTooltip (tooltip);
}

void InspectorTitle::setNameUnderPointer (bool isUnder)
{
    if (std::exchange (nameUnderPointer, isUnder) != isUnder)
        repaint();
}

void InspectorTitle::nameFocusGained()
{
    opened = field->getText();
    field->setAlpha (1.0f);
    setNameDrawn (false);
    repaint();
}

void InspectorTitle::applyName()
{
    if (const auto text = field->getText(); std::exchange (opened, text) != text && rename != nullptr)
        rename (text); // the page then shows the name as it is
}

void InspectorTitle::nameFocusLost()
{
    applyName();
    field->setText (editable, juce::dontSendNotification); // one refused (a section's empty name) as it was
    field->setAlpha (0.0f);
    setNameDrawn (true);
    repaint();
}

void InspectorTitle::showName (const juce::String& shown, const juce::String& typed, const juce::String& whenEmpty)
{
    setText (shown);
    editable = typed;

    if (field == nullptr)
        return;

    field->setTextToShowWhenEmpty (whenEmpty, getPalette (*this).textMuted);

    if (! isNameTyped())
    {
        field->setText (editable, juce::dontSendNotification);
        opened = editable;
    }
}

bool InspectorTitle::isNameTyped() const
{
    return field != nullptr && field->hasKeyboardFocus (true);
}

void InspectorTitle::paint (juce::Graphics& g)
{
    if (colour.has_value())
        drawTrackMark (g, getLook (*this), getPalette (*this), getMark());

    if (field != nullptr && ! isNameTyped() && nameUnderPointer)
    {
        const auto area = field->getBounds().toFloat();
        const auto& p = getPalette (*this);
        drawField (g, getLook (*this), p,
                   { .kind = FieldKind::text,
                     .shape = MaterialShape::rounded (area, cornerRadius),
                     .bounds = area,
                     .fill = p.background,
                     .edge = p.controlBorder });
    }

    ViewTitle::paint (g);
}

void InspectorTitle::resized()
{
    ViewTitle::resized();
    mark->setBounds (0, 0, nameAfterMark - fieldInset, getHeight());

    if (field != nullptr)
    {
        auto area = getNameArea();
        area.setLeft (area.getX() - fieldInset); // its words where the name's are
        field->setBounds (area.withSizeKeepingCentre (area.getWidth(), SideBar::controlHeight));
    }
}

void InspectorTitle::lookAndFeelChanged()
{
    if (field != nullptr)
    {
        field->setColour (juce::TextEditor::backgroundColourId, getPalette (*this).background);
        field->applyColourToAllText (getPalette (*this).text);
    }
}

//==============================================================================
Paragraph::Paragraph()
{
    setFont (juce::FontOptions (TextSize::body));
    setBorderSize ({});
}

juce::TextLayout Paragraph::makeLayout (int width) const
{
    juce::AttributedString text;
    text.append (getText(), getFont(), findColour (juce::Label::textColourId));
    juce::TextLayout layout;
    layout.createLayout (text, (float) std::max (1, width - getBorderSize().getLeftAndRight()));
    return layout;
}

int Paragraph::getHeightFor (int width) const
{
    return (int) std::ceil (makeLayout (width).getHeight()) + getBorderSize().getTopAndBottom();
}

void Paragraph::paint (juce::Graphics& g)
{
    makeLayout (getWidth()).draw (g, getBorderSize().subtractedFrom (getLocalBounds()).toFloat());
}

//==============================================================================
InspectorPage::InspectorPage (const juce::String& kindName)
    : kind (kindName)
{
    setTitle (kindName);
    about.setFont (juce::FontOptions (TextSize::small));
    about.setBorderSize ({ 0, SideBar::titleInset, 0, Space::xs });
    about.setMinimumHorizontalScale (1.0f);
    about.setInterceptsMouseClicks (false, false);
    setThemeColour (about, juce::Label::textColourId, &Palette::textMuted);
}

void InspectorPage::setKind (const juce::String& kindName)
{
    kind = kindName;
    setTitle (kindName);
}

void InspectorPage::setAbout (const juce::String& text)
{
    about.setText (text, juce::dontSendNotification);
}

void InspectorPage::setUpValue (juce::Label& label)
{
    label.setFont (juce::FontOptions (TextSize::body));
    label.setBorderSize ({ 0, getFieldTextInset(), 0, 0 });
    label.setMinimumHorizontalScale (1.0f);
}

void InspectorPage::addRow (const juce::String& name, juce::Component& control)
{
    addRow (name, control, [] (int) { return strip::rowHeight; });
}

void InspectorPage::addRow (const juce::String& name, juce::Component& control, HeightFor heightFor)
{
    Row row { .control = &control, .heightFor = std::move (heightFor), .startsGroup = std::exchange (groupStarts, false) };

    if (name.isNotEmpty())
    {
        row.name = std::make_unique<juce::Label> (juce::String(), name);
        row.name->setFont (juce::FontOptions (TextSize::small));
        row.name->setBorderSize ({});
        row.name->setMinimumHorizontalScale (0.9f);
        row.name->setInterceptsMouseClicks (false, false);
        setThemeColour (*row.name, juce::Label::textColourId, &Palette::textMuted);
        addAndMakeVisible (*row.name);
    }

    addAndMakeVisible (control);
    rows.push_back (std::move (row));
}

void InspectorPage::addRow (const juce::String& name, Paragraph& text)
{
    // Its first line beside its name, where a value of one line would be.
    text.setBorderSize ({ 2, getFieldTextInset(), 2, 0 });
    addRow (name, text, [&text] (int width) { return std::max (strip::rowHeight, text.getHeightFor (width)); });
}

void InspectorPage::addParagraph (Paragraph& text)
{
    addRow ({}, text, [&text] (int width) { return text.getHeightFor (width); });
    rows.back().isParagraph = true;
}

void InspectorPage::setRowVisible (juce::Component& control, bool visible)
{
    for (auto& row : rows)
    {
        if (row.control != &control || row.visible == visible)
            continue;

        row.visible = visible;
        control.setVisible (visible);

        if (row.name != nullptr)
            row.name->setVisible (visible);
    }
}

int InspectorPage::layOut (int width, bool place) const
{
    // A narrow page has each name over its control, so that the control has the whole width.
    auto area = juce::Rectangle<int> (std::max (1, width), 1 << 20).reduced (Space::m, 0);
    const auto stacked = area.getWidth() < namesWidth + leastControlWidth;
    const auto top = area.getY();
    auto isFirst = true, startsGroup = false;

    for (const auto& row : rows)
    {
        startsGroup = startsGroup || row.startsGroup; // a group whose first row isn't there starts with the next

        if (! row.visible)
            continue;

        if (! std::exchange (isFirst, false))
            area.removeFromTop (startsGroup ? groupGap : rowGap);

        startsGroup = false;
        const auto named = row.name != nullptr;

        if (stacked && named)
        {
            const auto line = area.removeFromTop (stackedNameHeight);

            if (place)
                row.name->setBounds (line);
        }

        const auto controlWidth = stacked || row.isParagraph ? area.getWidth() : area.getWidth() - namesWidth;
        auto line = area.removeFromTop (row.heightFor (controlWidth));

        if (place)
        {
            if (! stacked && named)
                row.name->setBounds (line.withWidth (namesWidth - Space::xs).withHeight (strip::rowHeight));

            row.control->setBounds (line.removeFromRight (controlWidth));
        }
    }

    return area.getY() - top;
}

int InspectorPage::getPreferredHeight (int width) const
{
    return layOut (width, false) + Space::m;
}

void InspectorPage::resized()
{
    layOut (getWidth(), true);
}
} // namespace phazite::ui
