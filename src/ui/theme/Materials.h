// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ButtonRole.h"
#include "DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
// What the window's controls are made of: the materials a look draws them in (ui::Look). Every place that draws one of them
// calls its function here with what it knows (what the thing is for, its state, its shape, its colours as the place works them
// out), so that a look is one implementation of each function and no call site changes with it.
//
// Classic draws each exactly as the window drew before the looks: one Classic drawing per kind of place (a "face"), kept pixel
// for pixel, near-duplicates included. Porcelain and Slate draw as Classic until they are built.
//
// What a material may draw in: its shape is its outline, and a look may draw outside it (a shadow, a glow) but never outside
// the bounds it is given, which are the component's own: JUCE clips a component's painting to its bounds, so a glow cut off
// there would show its edge.

// The look a component draws in: its look and feel's theme's (Classic where the look and feel isn't Phazite's).
Look getLook (const juce::Component&);

//==============================================================================
// What the drawing place knows of the control's state.
struct MaterialState
{
    bool enabled = true;
    bool over = false;    // under the pointer (where the place counts it: some only while enabled)
    bool down = false;    // held down
    bool on = false;      // its toggle state: on, chosen, set
    bool focused = false; // drawn with the keyboard's focus (ui::isDrawnFocused())
    float alpha = 1.0f;   // how much of it shows: less while disabled, by the place's own measure
};

// An outline: a rounded rectangle, one square on the sides where it joins a neighbour (the two parts of Commit), or round.
// Classic draws each kind with the calls the window drew it with before, so that its pixels stay the same.
struct MaterialShape
{
    enum class Kind
    {
        rounded, // Graphics::fillRoundedRectangle() and drawRoundedRectangle()
        joined,  // a path, its corners square where it joins (Path::addRoundedRectangle() with corners)
        round    // an ellipse in the area
    };

    juce::Rectangle<float> area;
    float corner = 0.0f;
    Kind kind = Kind::rounded;
    bool joinedLeft = false, joinedRight = false;

    static MaterialShape rounded (juce::Rectangle<float> outline, float radius) { return { outline, radius, Kind::rounded }; }
    static MaterialShape joined (juce::Rectangle<float> outline, float radius, bool left, bool right)
    {
        return { outline, radius, Kind::joined, left, right };
    }
    static MaterialShape round (juce::Rectangle<float> outline) { return { outline, 0.0f, Kind::round }; }

    // The same outline (its corners, its joins) on another area: inset for an edge's stroke, or the focus's gap.
    MaterialShape withArea (juce::Rectangle<float> newArea) const
    {
        auto shape = *this;
        shape.area = newArea;
        return shape;
    }

    juce::Path getPath() const;
    void fill (juce::Graphics&) const;
    void stroke (juce::Graphics&, float width) const;
};

//==============================================================================
// The plate: what a group of controls sits on. The window's ground under its bars and panels, and a column of a device's
// editor or of the devices view, parted from the next. Classic: the ground filled in its colour; a column's line beside it, in
// the border colour. The trial's "tiles" (a ground darker than every tile, a plate of its own tone per column, no lines) will
// be its Porcelain; Slate's honed slate the same place.
//
// The panels are cards on the window's ground, and a modal card is raised over the window: each card is drawn in two parts,
// what lies under what it holds and its rim over it, as the window paints them (the ground's component first, the cards'
// overlay or the card's own edge last). A look's shadow under a card (the trial's drawTileShadow()) goes in the first part.
enum class PlateKind
{
    ground,   // a whole component's ground (a bar, the window's shell)
    column,   // a column among others, parted by a line where Classic draws one
    panel,    // a panel's card, under what it holds, drawn by the ground it sits on (Classic: nothing)
    panelRim, // a panel's card's rim, over what it holds: Classic, its corners in the ground's colour (fill), its edge in the border's
    card,     // a card raised over the window (a modal card), under what it holds: Classic, its body in its fill, rounded
    cardEdge  // that card's edge, over what it holds: Classic, in the border colour
};

// The paths a plate is drawn with, kept by the place between its paints (PanelCards keeps one a card, which repaints with
// whatever moves under it): made again only when the plate's look, area or corners change, never while nothing did. In the
// component's own coordinates, so the same at every scale.
struct PlatePaths
{
    std::optional<Look> look;
    juce::Rectangle<float> area;
    float radius = 0.0f;
    juce::Path fill, edge;
};

struct PlateSpec
{
    PlateKind kind = PlateKind::ground;
    juce::Rectangle<float> area;  // the plate's own extent (a column's, a card's); a ground's is the component
    juce::Colour fill;            // a ground's colour, a card's body, a panel's corners, as the place works it out
    juce::Rectangle<int> divider; // a column: Classic's line parting it from its neighbour, or empty where it draws none
    float radius = 0.0f;          // a card's corners
    PlatePaths* paths = nullptr;  // a panel's rim: its paths, kept by the place (made as it is drawn where none is given)
};

void drawPlate (juce::Graphics&, Look, const Palette&, const PlateSpec&);

//==============================================================================
// The key: a button, by what it is for (its intent, ui::ButtonIntent), its state and its shape. Classic draws each face as the
// window always drew it. The trial's "intent" branch (keys by intent: an act raised, a toggle that stays in while on, a pick
// set in a tray, an open with its menu's mark, an add as a slot), "slab" (glazed keys standing up, lit from above), "etched"
// (marks etched into the plate, tiles laid on it) and "slate" (stone keys cut square) are each one implementation of it.
enum class KeyFace
{
    button,       // a text button or an icon button drawn as one (LookAndFeel::drawButtonBackground())
    quiet,        // a button of a toolbar row (an icon button, a row's menu): no border, a wash under the pointer
    toolbar,      // an icon button of the window's toolbars: their own washes, a menu item's corners
    displayPart,  // a button of the transport's display: its text alone on the display's well
    choiceOption, // one option of a choice, in the frame its group paints (a field of kind group)
    filterChip,   // a filter of the browser's: a chip, tinted while set
    tickBox,      // a tick box's box (its tick is the look and feel's)
    radio,        // one of a radio group: a round box, with a dot while chosen
    lampHolder    // the wash around a lamp's light (drawLamp() draws it)
};

// What a key's legend is: words (a text button), or an icon (an icon button, words beside it or not). A look may draw them
// apart: the trial's Porcelain 4 etches an icon button's mark into the plate and lays a text button on it as a tile, Slate cuts
// a text button as a stone key.
enum class KeyLegend
{
    words,
    icon
};

struct KeySpec
{
    std::optional<ButtonIntent> intent; // what the button is for, where it says (ui::getButtonIntent())
    KeyFace face = KeyFace::button;
    KeyLegend legend = KeyLegend::words;
    MaterialState state;
    MaterialShape shape;                          // its outline at its edge
    juce::Rectangle<float> bounds;                // what it may draw in: the component's bounds
    juce::Colour fill;                            // a button's colour (transparent: a clear one); a tick box's or a radio's fill
    juce::Colour edge;                            // a tick box's, a radio's or a chip's edge, as the place works it out
    juce::Colour mark;                            // a radio's dot; a set chip's tint
    juce::Colour joinLine;                        // a filled button joined on its left: the line between the two
    bool lit = false;                             // drawn lit: a switch that is on (ui::isDrawnAsSwitch()), a chosen option
    std::optional<juce::Colour> litFill, litEdge; // a chosen option's chip colours (ui::ChoiceChip), else the palette's switch
};

// A quiet or a toolbar key that is on (state.on) is drawn as a button that is on (KeyFace::button's lit or filled): give it the
// button's shape, fill, join line and lit as drawButtonBackground() would.
void drawKey (juce::Graphics&, Look, const Palette&, const KeySpec&);

//==============================================================================
// Lit: a key that is on, in its colour: a switch that is on, a chosen option's chip. Classic: the fill, the wash under the
// pointer over it, the edge inside its outline. Slate's light from within (the trial's drawLit()) and the etched glaze
// (getGlaze()) are its other looks.
struct LitSpec
{
    MaterialShape shape;           // its fill's outline; its edge is stroked half a pixel inside it
    juce::Rectangle<float> bounds; // what it may draw in: the component's bounds
    juce::Colour fill, edge;
    std::optional<juce::Colour> wash; // the hover's or the selection's wash over it, under its edge
    float alpha = 1.0f;               // of its fill and its edge (not the wash)
};

void drawLit (juce::Graphics&, Look, const Palette&, const LitSpec&);

// Lit's ink: what is written or drawn on a key that is lit (its name, its icon, a chosen wave's line), so that a look's legends
// (Slate's amber ones, the trial's getPickInk()) change here and in no call site. Classic: a switch that is on in switchedOnInk,
// a set filter chip in textBright, else the ink the place works out (a chip's, a filled key's text colour).
enum class LitKind
{
    switchedOn, // a switch that is on (ui::isDrawnAsSwitch()), the status bar's lit item
    chosen,     // the option in effect of a choice, on its chip (ui::ChoiceChip::ink)
    filled,     // a key filled in its on colour: a button that is on, an icon button that is on or accented
    set         // a filter chip that is set
};

struct LitInkSpec
{
    LitKind kind = LitKind::switchedOn;
    std::optional<ButtonIntent> intent; // what the key is for, where it says
    juce::Colour ink;                   // the place's own ink for it (a chip's, a filled key's text colour): chosen and filled
};

juce::Colour getLitInk (Look, const Palette&, const LitInkSpec&);

//==============================================================================
// The field: where a value is typed, read or picked, and the frame a choice's options sit in. Classic: its fill, and its edge
// half a pixel inside its outline. The trial's hollows (drawHollow(), drawSetIn(), getHollowFill()) are its other looks: a
// field set into the surface, the tray of a choice.
enum class FieldKind
{
    text,    // a text editor
    number,  // a number field (a slider drawn as a bar)
    list,    // a list to pick from (a combo box)
    display, // the transport's display: its well, and a readout's focus outline on it
    group,   // the frame a choice's options sit in
    meter    // a meter's well
};

struct FieldSpec
{
    FieldKind kind = FieldKind::text;
    MaterialState state;
    MaterialShape shape;           // its outline
    juce::Rectangle<float> bounds; // what it may draw in: the component's bounds
    juce::Colour fill;             // transparent: none
    juce::Colour edge;             // as the place works it out (the focus's while focused); transparent: none
    float edgeWidth = 1.0f;
};

// A text editor draws its body under its text and its edge over it (JUCE's fillTextEditorBackground() and
// drawTextEditorOutline()): the two parts, and drawField() for both at once.
void drawFieldBody (juce::Graphics&, Look, const Palette&, const FieldSpec&);
void drawFieldEdge (juce::Graphics&, Look, const Palette&, const FieldSpec&);
void drawField (juce::Graphics&, Look, const Palette&, const FieldSpec&);

//==============================================================================
// The lamp: a switch's light (a track's mute, a device's power, a track's arm). Classic: the holder's wash under the pointer,
// the focus outline around it; out, a hollow ring (the arm's, the record sign: a ring with a dot); lit, the light on an edge
// in the background colour that keeps it apart from a tinted header (none for the arm's dot), and the solo's halo. Every
// lamp's mark out (the arm's sign, a track's, a chain's or a device's light out) is one rule: ButtonTint::markEdge wide, in
// the ink of the surface it sits on at TrackTint::markInk (a track header's ink, else the text colour), the full ink under
// the pointer, so that it reads at least 3:1 on a tinted header and a washed strip alike. The trial's round keys with their
// glow (drawRoundKey(), drawGlow()) are its other looks.
enum class LampSign
{
    light, // out: a hollow ring
    record // out: the record sign, a ring with a dot, one colour; lit: the dot alone
};

struct LampSpec
{
    LampSign sign = LampSign::light;
    MaterialState holder;          // the wash's state (over and down as the place counts them)
    MaterialShape holderShape;     // the wash's outline
    juce::Rectangle<float> light;  // the light's own circle
    juce::Rectangle<float> bounds; // what it may draw in: the component's bounds
    juce::Colour colour;           // lit, in this colour
    bool lit = false;
    bool hot = false;                    // out: its ring brighter (under the pointer)
    std::optional<juce::Colour> markInk; // the surface's ink (a track header's), else the text colour: out, its mark in it
    float alpha = 1.0f;                  // of the ring, the edge and the light
    std::optional<juce::Colour> halo;    // a ring around it (soloed)
};

void drawLamp (juce::Graphics&, Look, const Palette&, const LampSpec&);

//==============================================================================
// The slot: an empty place where a new thing will go (the row that adds a track). Classic: a dashed outline. The trial's
// drawSlot() is its other looks (Slate's in the colour of what grows).
struct SlotSpec
{
    MaterialState state;
    MaterialShape shape;           // its outline
    juce::Rectangle<float> bounds; // what it may draw in: the component's bounds
    juce::Colour edge;             // as the place works it out
};

void drawSlot (juce::Graphics&, Look, const Palette&, const SlotSpec&);

//==============================================================================
// A knob's body: what its arcs, its pointer and its rings lie on (ui::getKnobLanes()). Classic has none: a knob is its arcs on
// the surface. A look may give it a disc inside its arcs, and a glow while it is turned, inside its bounds (Slate's lit
// pointer and glow in the knob's value colour).
struct KnobBodySpec
{
    MaterialState state;
    juce::Point<float> centre;
    float disc = 0.0f;             // the inner disc's radius, inside the arcs
    float arc = 0.0f;              // the arcs' radius
    juce::Rectangle<float> bounds; // what it may draw in: the knob's bounds
    juce::Colour value;            // the colour of its value's arc (juce::Slider::rotarySliderFillColourId)
};

void drawKnobBody (juce::Graphics&, Look, const Palette&, const KnobBodySpec&);
} // namespace phazite::ui
