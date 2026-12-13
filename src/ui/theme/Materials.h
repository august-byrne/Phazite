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
// for pixel, near-duplicates included. Porcelain draws its own (the Porcelain group of the design tokens holds its numbers):
// two matte surfaces, a grey table and the plates on it; what changes the music a thin flat tile laid on a plate, what matters
// less (the workspace's tools, an icon that opens something) etched into it with no body, an add an empty slot; what is on a
// glaze in its colour (the colour translucent), with a rim that keeps it 3:1 from what is off; a field a translucent shade of
// what it sits on; a knob a body lit from above. Slate draws as Classic until it is built.
//
// What Porcelain paints that Classic doesn't is kept between paints, never made at each one: its shapes' paths (a tile's, its
// foot's shade, its edge, a glaze's rim, a focus outline, a slot's dashes) by their size and corners, a knob's body as a picture
// by its size, scale and colours, a plate's shadow as nine pieces by the scale (getMaterialsMade() counts what was made).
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

    juce::Rectangle<float> area {};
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
// The plate: what a group of controls sits on. The window's frame under its bars and panels, a component's ground, and a
// column of a device's editor or of the devices view, parted from the next. Classic: the frame and a ground filled in its
// colour; a column's line beside it, in the border colour. Porcelain: the frame a grey table (the surface a step toward the
// text, Porcelain::table), every card a matte plate on it with continuous corners (Porcelain::plateRadius) and no edge, its
// shadow on the table in the light mode (the dark parts them by tone); a component's ground and a column as Classic's (no plate
// on a plate: a device's parts keep their lines). Slate's honed slate will be another look of the same places.
//
// The panels are cards on the window's ground, and a modal card is raised over the window: each card is drawn in two parts,
// what lies under what it holds and its rim over it, as the window paints them (the ground's component first, the cards'
// overlay or the card's own edge last). A look's shadow under a card (Porcelain's) goes in the first part.
enum class PlateKind
{
    frame,    // the window's frame: its shell and the bars on it (the title bar, the transport's, the status and hint bars)
    ground,   // a whole component's ground inside a card (the activity bar, the devices view)
    column,   // a column among others, parted by a line where Classic draws one
    panel,    // a panel's card, under what it holds, drawn by the ground it sits on (Classic: nothing)
    panelRim, // a panel's card's rim, over what it holds: Classic, its corners in the ground's colour (fill), its edge in the border's
    card,     // a card raised over the window (a modal card), under what it holds: Classic, its body in its fill, rounded
    cardEdge  // that card's edge, over what it holds: Classic, in the border colour
};

// The paths a plate's rim is drawn with, kept by the place between its paints (PanelCards keeps one a card, which repaints
// with whatever moves under it): made again only when the plate's look, area or corners change, never while nothing did. In the
// component's own coordinates, so the same at every scale.
struct PlatePaths
{
    std::optional<Look> look {};
    juce::Rectangle<float> area {};
    float radius = 0.0f;
    juce::Path fill {}, edge {};
};

struct PlateSpec
{
    PlateKind kind = PlateKind::ground;
    juce::Rectangle<float> area {};  // the plate's own extent (a column's, a card's); a ground's is the component
    juce::Colour fill {};            // a ground's colour, a card's body, a panel's corners, as the place works it out
    juce::Rectangle<int> divider {}; // a column: Classic's line parting it from its neighbour, or empty where it draws none
    float radius = 0.0f;             // a card's corners
    PlatePaths* paths = nullptr;     // a panel's rim: its paths, kept by the place (made as it is drawn where none is given)
};

void drawPlate (juce::Graphics&, Look, const Palette&, const PlateSpec&);

// How far outside its area a plate of a kind draws (a look's shadow under a panel's card), in pixels: where it does, the place
// repaints there as the plate moves. Classic: nothing.
int getPlateReach (Look, const Palette&, PlateKind);

// The colour of the window's frame, as a frame plate draws it: what its window's background is, under what the shell paints.
// Classic: the surface; Porcelain: its grey table.
juce::Colour getFrameColour (Look, const Palette&);

//==============================================================================
// The key: a button, by what it is for (its intent, ui::ButtonIntent), its state and its shape. Classic draws each face as the
// window always drew it. Porcelain: a button that changes the music a thin flat tile laid on the plate (its foot's shade, a
// white of the plate's tone, its edge in the light, pressed while held), one filled in its colour that colour on the tile; the
// workspace's quiet and toolbar buttons and an icon that opens something etched into the plate with no body (a veil under the
// pointer); an add an empty slot; on, the glaze of its colour with a rim (getGlaze()); a chosen option and a set filter
// chip glazed in their colours; a fader's thumb raised and lit from above; a tick box, a radio and the display's parts as
// Classic's. Slate's stone keys will be another look.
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
    lampHolder,   // the wash around a lamp's light (drawLamp() draws it)
    thumb         // a fader's thumb: Classic its fill in a rounded box, edged (the focus's while focused, twice as wide)
};

// What a key's legend is: words (a text button), or an icon (an icon button, words beside it or not). A look may draw them
// apart: Porcelain etches an icon button that opens something into the plate and lays a text button on it as a tile.
enum class KeyLegend
{
    words,
    icon
};

struct KeySpec
{
    std::optional<ButtonIntent> intent {}; // what the button is for, where it says (ui::getButtonIntent())
    KeyFace face = KeyFace::button;
    KeyLegend legend = KeyLegend::words;
    MaterialState state {};
    MaterialShape shape {};                             // its outline at its edge
    juce::Rectangle<float> bounds {};                   // what it may draw in: the component's bounds
    juce::Colour fill {};                               // a button's colour (transparent: a clear one); a tick box's or a radio's fill
    juce::Colour edge {};                               // a tick box's, a radio's or a chip's edge, as the place works it out
    juce::Colour mark {};                               // a radio's dot; a set chip's tint
    juce::Colour joinLine {};                           // a filled button joined on its left: the line between the two
    bool lit = false;                                   // drawn lit: a switch that is on (ui::isDrawnAsSwitch()), a chosen option
    bool accented = false;                              // filled in its colour whatever its state: an accented icon button
    std::optional<juce::Colour> litFill {}, litEdge {}; // a chosen option's chip colours (ui::ChoiceChip), else the palette's switch
};

// A quiet or a toolbar key that is on (state.on) is drawn as a button that is on (KeyFace::button's lit or filled): give it the
// button's shape, fill, join line and lit as drawButtonBackground() would.
void drawKey (juce::Graphics&, Look, const Palette&, const KeySpec&);

//==============================================================================
// Lit: a key that is on, in its colour: a switch that is on, the status bar's lit item. Classic: the fill, the wash under the
// pointer over it, the edge inside its outline. Porcelain: the glaze of its edge's colour (getGlaze()), the wash over
// it, its rim inside its outline. Slate's light from within will be another look.
struct LitSpec
{
    MaterialShape shape {};           // its fill's outline; its edge is stroked half a pixel inside it
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour fill {}, edge {};
    std::optional<juce::Colour> wash {}; // the hover's or the selection's wash over it, under its edge
    float alpha = 1.0f;                  // of its fill and its edge (not the wash)
};

void drawLit (juce::Graphics&, Look, const Palette&, const LitSpec&);

// Lit's ink: what is written or drawn on a key that is lit (its name, its icon, a chosen wave's line), so that a look's legends
// (Slate's amber ones) change here and in no call site. Classic: a switch that is on in switchedOnInk,
// a set filter chip in textBright, else the ink the place works out (a chip's, a filled key's text colour). Porcelain: a filled
// key that is on is glazed, not filled, so its ink is its on colour as a lit legend (the switch's ink where that is the accent).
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
    std::optional<ButtonIntent> intent {}; // what the key is for, where it says
    juce::Colour ink {};                   // the place's own ink for it (a chip's, a filled key's text colour): chosen and filled
    juce::Colour onColour {};              // filled: the key's on colour (Porcelain glazes it, so its ink is that colour, lit)
    bool accented = false;                 // filled: filled in its colour whatever its state (an accented icon button), or drawn by
                                           // its role (a tab): its ink the place's in every look
};

juce::Colour getLitInk (Look, const Palette&, const LitInkSpec&);

// The glaze of what is on, in a colour (Porcelain's glaze: the colour translucent, Porcelain::glazeDark/glazeLight); in
// Classic and Slate the colour as it is.
juce::Colour getGlaze (Look, const Palette&, juce::Colour);

//==============================================================================
// The field: where a value is typed, read or picked, and the frame a choice's options sit in. Classic: its fill, and its edge
// half a pixel inside its outline. Porcelain: a text, number or display field and the command search a translucent shade of
// what it sits on, with no rim but the focus's while it has the keys; a list to pick from a tile; a choice's frame and a meter's
// well as Classic's.
enum class FieldKind
{
    text,    // a text editor
    number,  // a number field (a slider drawn as a bar)
    list,    // a list to pick from (a combo box)
    display, // the transport's display: its well, and a readout's focus outline on it
    group,   // the frame a choice's options sit in
    meter,   // a meter's well
    search   // a button drawn as a field (the title bar's command search): Classic, the fill the place gives as its wash under the
             // pointer (transparent: none), its edge
};

struct FieldSpec
{
    FieldKind kind = FieldKind::text;
    MaterialState state {};
    MaterialShape shape {};           // its outline
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour fill {};             // transparent: none
    juce::Colour edge {};             // as the place works it out (the focus's while focused); transparent: none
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
// the pointer, so that it reads at least 3:1 on a tinted header and a washed strip alike. Porcelain: its holder veiled under the
// pointer as an etched mark is, its light as Classic's. Slate's glow will be another look.
enum class LampSign
{
    light, // out: a hollow ring
    record // out: the record sign, a ring with a dot, one colour; lit: the dot alone
};

struct LampSpec
{
    LampSign sign = LampSign::light;
    MaterialState holder {};          // the wash's state (over and down as the place counts them)
    MaterialShape holderShape {};     // the wash's outline
    juce::Rectangle<float> light {};  // the light's own circle
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour colour {};           // lit, in this colour
    bool lit = false;
    bool hot = false;                       // out: its ring brighter (under the pointer)
    std::optional<juce::Colour> markInk {}; // the surface's ink (a track header's), else the text colour: out, its mark in it
    float alpha = 1.0f;                     // of the ring, the edge and the light
    std::optional<juce::Colour> halo {};    // a ring around it (soloed)
};

void drawLamp (juce::Graphics&, Look, const Palette&, const LampSpec&);

//==============================================================================
// The slot: an empty place where a new thing will go (the row that adds a track). Classic: a dashed outline. Porcelain: its
// dashes in the place's colour, fainter (Porcelain::slot), a pixel inside its outline with continuous corners, a veil under the
// pointer.
struct SlotSpec
{
    MaterialState state {};
    MaterialShape shape {};           // its outline
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour edge {};             // as the place works it out
};

void drawSlot (juce::Graphics&, Look, const Palette&, const SlotSpec&);

//==============================================================================
// A knob's body: what its arcs, its pointer and its rings lie on (ui::getKnobLanes()). Classic has none: a knob is its arcs on
// the surface. A look may give it a disc inside its arcs, and a glow while it is turned, inside its bounds (Slate's lit
// pointer and glow in the knob's value colour). Porcelain: its disc lit from above (a round cap), its foot's shade inside the
// groove, never in the arcs' lane; flat while it can't be turned.
struct KnobBodySpec
{
    MaterialState state {};
    juce::Point<float> centre {};
    float disc = 0.0f;                // the inner disc's radius, inside the arcs
    float arc = 0.0f;                 // the arcs' radius
    float line = 0.0f;                // the arcs' width
    juce::Rectangle<float> bounds {}; // what it may draw in: the knob's bounds
    juce::Point<float> origin {};     // the knob's top left in its window (its top-level component), whose pixels a look's
                                      // picture of it lands on whole at every scale (125 %, 150 %: the window's pixels aren't
                                      // the component's); JUCE's Graphics doesn't tell where its origin lies in them
    juce::Colour value {};            // the colour of its value's arc (juce::Slider::rotarySliderFillColourId)
};

void drawKnobBody (juce::Graphics&, Look, const Palette&, const KnobBodySpec&);

// The knob's pointer's ink, on its body: Classic the text colour (the muted text's while it can't be turned); Porcelain the bright
// text's, on its lit body.
juce::Colour getKnobPointerInk (Look, const Palette&, bool enabled);

//==============================================================================
// For tests: how many times a look made what it keeps between paints, each a miss of what it keeps (Porcelain's shapes' outlines,
// its knobs' pictures, its plates' shadows), since the program started.
struct MaterialsMade
{
    int outlines = 0, knobPictures = 0, shadows = 0;
};

MaterialsMade getMaterialsMade();
} // namespace phazite::ui
