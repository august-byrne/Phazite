// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ButtonRole.h"
#include "DesignTokens.h"
#include "model/arrangement/GridSettings.h"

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
// what it sits on; a knob a body lit from above. Slate draws its own (the Slate group holds its numbers): cut slate, matte and
// cut square, for what stays still, parted by scored lines; what changes the music a honed key of lighter slate, what matters
// less engraved into it with no body, an add an empty slot in fern; what is on lit from within (its face tinted in its colour
// and rimmed in it, 3:1 from what is off alone, and in the dark a bloom behind it), its legend in amber; a field a darker bed
// cut into the slate; a lit lamp glowing in its colour; a knob a round cap of stone lit from above.
//
// What Porcelain and Slate paint that Classic doesn't is kept between paints, never made at each one: their shapes' paths (a
// key joined to a neighbour) by their size and corners, a shape's foot's shade, its crown and a slot's dashes as pictures by
// its size, colour, scale and place in its window's pixels (getWindowOrigin()), a knob's body as a picture by its size, scale
// and colours, a plate's shadow as nine pieces by the scale, in its colour, Slate's blooms and glows as masks by their size
// and scale, drawn in their colour (getMaterialsMade() counts what was made). A shape that is a plain rounded rectangle or
// an ellipse, as most keys, fields and thumbs are, is filled and edged as one, which Direct2D draws as it is: a path it
// makes into a geometry at every fill.
//
// What a material may draw in: its shape is its outline, and a look may draw outside it (a shadow, a glow) but never outside
// the bounds it is given, which are the component's own: JUCE clips a component's painting to its bounds, so a glow cut off
// there would show its edge. A glow fades out inside them.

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
// on a plate: a device's parts keep their lines); a modal card one of its plates raised over the window, its corners the
// plates', in the light mode the panels' shadow round it, in the dark tone alone, its header on the plate over a hairline. Slate:
// the frame and the panels slate, parted by scored lines (the border colour, lighter than the slate) as Classic's, a panel's
// card cut square (Slate::plateCorner) and no shadow; a component's ground, a column and a modal card as Classic's.
//
// The panels are cards on the window's ground, and a modal card is raised over the window: each card is drawn in two parts,
// what lies under what it holds and its rim over it, as the window paints them (the ground's component first, the cards'
// overlay or the card's own edge last). A look's shadow under a card (Porcelain's) goes in the first part.
enum class PlateKind
{
    frame,      // the window's frame: its shell and the bars on it (the title bar, the transport's, the status and hint bars)
    ground,     // a whole component's ground inside a card (the activity bar, the devices view)
    column,     // a column among others, parted by a line where Classic draws one
    panel,      // a panel's card, under what it holds, drawn by the ground it sits on (Classic: nothing)
    panelRim,   // a panel's card's rim, over what it holds: Classic, its corners in the ground's colour (fill), its edge in the border's
    card,       // a card raised over the window (a modal card), under what it holds: Classic, its body in its fill, rounded
    cardHeader, // that card's header (the area), with its line under it (the divider, the card's whole width): Classic, a band
                // in its fill, its top corners rounded (radius), its line inside the card's edge in the panel border's colour
    cardEdge    // that card's edge, over what it holds: Classic, in the border colour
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

    // The whole pixels of the window that the panel under the rim fills, as the paints that showed its edges found them
    // (drawPlate()), for the card (its own area, round which Porcelain's light rim draws the shadow in its corners) and the
    // window's scale they were found at: a paint inside the card, which shows none of its edges, draws its corners where the
    // last one that showed them did.
    juce::Rectangle<float> card {}, pixels {};
    float pixelScale = 0.0f;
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

// A panel's rim is drawn round the whole pixels of its window that its area touches: what the panel holds fills each of
// them, as JUCE clips a component to the whole pixels round it, so where a card's edge falls inside a pixel (at 125 % and
// 150 %), its corners are filled from that pixel's outer edge and nothing of what it holds shows past them. Those pixels are
// read from the clip JUCE makes for the card's area, the same as the panel's (a panel's rim's area is on whole units of its
// place, as a card is), at the window's own scales across and down, which differ a little where the window's size in pixels
// isn't its size in units times the scale.
void drawPlate (juce::Graphics&, Look, const Palette&, const PlateSpec&);

// How far outside its area a plate of a kind draws (a look's shadow under a panel's card or a modal card), in pixels: where it
// does, the place repaints there as the plate moves. Classic: nothing.
int getPlateReach (Look, const Palette&, PlateKind);

// A card raised over the window (a modal card) in a look: its outline on an area, its corners as its card plate draws them
// (Classic and Slate rounded by the radius given, Porcelain its plates' continuous corners), so that its place knows which of
// its rows and columns its corners cut into; and whether the look draws the card's shadow with its body (Porcelain: its panels'
// shadow, in the light mode alone), where Classic and Slate leave the place to draw its own.
juce::Path getCardOutline (Look, juce::Rectangle<float> area, float radius);
bool hasOwnCardShadow (Look);

// The colour of the window's frame, as a frame plate draws it: what its window's background is, under what the shell paints.
// Classic and Slate: the surface; Porcelain: its grey table.
juce::Colour getFrameColour (Look, const Palette&);

// The corner of a panel's card in a look, round which its rim is drawn (PlateKind::panelRim; ui/shell/PanelLayout.h:
// PanelCards): Classic's cards' (cardCornerRadius), Porcelain's plates' continuous ones (Porcelain::plateRadius), Slate's cut
// square (Slate::plateCorner).
float getPanelCorner (Look);

//==============================================================================
// The key: a button, by what it is for (its intent, ui::ButtonIntent), its state and its shape. Classic draws each face
// as the window always drew it. Porcelain: a button that changes the music a thin flat tile laid on the plate (a white
// of the plate's tone; in the light its foot's shade and its edge, in the dark a crown of light along the inside of its
// upper half; pressed while held), one filled in its colour that colour on the tile; the workspace's quiet and toolbar
// buttons and an icon that opens something etched into the plate with no body (a veil under the pointer, with a tile's
// corners, or the shape's where they are larger: a quiet key in a corner of its panel's card, concentric with it); an add an
// empty slot; on, the glaze of its colour with a rim (getGlaze()); a chosen option and a set filter chip glazed in
// their colours; a fader's thumb raised and lit from above; a tick box and a radio small fields (a field's inset shade,
// a tick box's corners a field's scaled to its size, a radio round) in the one border every look gives them; the
// display's parts as Classic's. Slate: a button that changes the music a stone key (a honed tile of lighter slate cut
// square: light along its top arris, its foot's shade, never under its face), one filled in its colour that colour on
// the key; the workspace's quiet and toolbar buttons and an icon that opens something engraved with no body (a veil
// under the pointer); an add an empty slot in fern; on, lit from within in its colour (drawLit()); a chosen option lit,
// a set filter chip set with resin of the accent; a fader's thumb a stone key standing up; a tick box, a radio and the
// display's parts as Classic's (a chosen radio shows by its dot alone, with no glow, by the rule of one border).
enum class KeyFace
{
    button,       // a text button or an icon button drawn as one (LookAndFeel::drawButtonBackground())
    quiet,        // a button of a toolbar row (an icon button, a row's menu): no border, a wash under the pointer
    toolbar,      // an icon button of the window's toolbars: their own washes, a menu item's corners
    displayPart,  // a button of the transport's display: its text alone on the display's well
    choiceOption, // one option of a choice, in the frame its group paints (a field of kind group)
    filterChip,   // a filter of the browser's: a chip, tinted while set and edged then in the switch's edge (switchedOnEdge)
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

// What a lit thing is lit in, which Slate's rim follows in the light: the palette's switch colours (switchedOn, switchedOnEdge),
// whose amber edge is rimmed in switchedOnInk there, or colours of its own, rimmed in themselves.
enum class LitIn
{
    ownColour,    // a colour the button sets itself (a band's, record's), a group's chip
    switchColours // a switch that is on, the status bar's lit item, a key on in the theme's on colour (a tool that is on)
};

// Where a component's top left lies in its window (its top-level component): the pictures a look keeps of what it draws (a
// shape's foot, its crown, a slot's dashes, a knob's body) land on whole pixels of the window by it at every scale, as at
// 125 % and 150 % a component may start between two of them, and JUCE's Graphics doesn't tell where its origin lies in
// them. Each spec that may draw one carries it (KeySpec, FieldSpec, SlotSpec, KnobBodySpec): a place that leaves it at the
// origin draws them a little soft at those scales, never misplaced. JUCE workaround W75 (docs/juce-workarounds.md).
juce::Point<float> getWindowOrigin (const juce::Component&);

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
    LitIn litIn = LitIn::ownColour;                     // what fill is while on (ui::isOnInOwnColour())
    std::optional<juce::Colour> litFill {}, litEdge {}; // a chosen option's chip colours where its own (ui::ChoiceChip), else
                                                        // the palette's switch
    juce::Point<float> origin {};                       // its component's top left in its window (getWindowOrigin())
};

// A quiet or a toolbar key that is on (state.on) is drawn as a button that is on (KeyFace::button's lit or filled): give it the
// button's shape, fill, join line, lit and litIn as drawButtonBackground() would.
void drawKey (juce::Graphics&, Look, const Palette&, const KeySpec&);

//==============================================================================
// Lit: a key that is on, in its colour: a switch that is on, the status bar's lit item. Classic: the fill, the wash under the
// pointer over it, the edge inside its outline. Porcelain: the glaze of its edge's colour (getGlaze()), the wash over
// it, its rim inside its outline. Slate: lit from within in its edge's colour, its face tinted in it (Slate::litDark,
// litLight) with its rim inside its outline, which keep it 3:1 from what is off alone (in the light, an amber rim in the
// darker ochre ink, switchedOnInk, as the ochre itself reads 2.6:1 on its tinted face), and in the dark a bloom behind the
// face inside the rim (a picture, left out while a GlowsLeftOut lives); the wash over the face, under the rim.
struct LitSpec
{
    MaterialShape shape {};           // its fill's outline; its edge is stroked half a pixel inside it
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour fill {}, edge {};
    LitIn litIn = LitIn::ownColour;      // what fill and edge are
    std::optional<juce::Colour> wash {}; // the hover's or the selection's wash over it, under its edge
    float alpha = 1.0f;                  // of its fill and its edge (not the wash)
};

void drawLit (juce::Graphics&, Look, const Palette&, const LitSpec&);

// Lit's ink: what is written or drawn on a key that is lit (its name, its icon, a chosen wave's line), so that a look's legends
// (Slate's amber ones) change here and in no call site. Classic: a switch that is on in switchedOnInk,
// a set filter chip in textBright, else the ink the place works out (a chip's, a filled key's text colour). Porcelain: a filled
// key that is on is glazed, not filled, so its ink is its on colour as a lit legend (the switch's ink where that is the accent).
// Slate: as Porcelain's, its key lit rather than filled, and a set filter chip's in the switch's ink, as all it lights.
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
// what it sits on, with no rim but the focus's while it has the keys, its corners a tile's or the shape's where larger (a
// field in a corner of its panel's card, concentric with it); a list to pick from a tile; a choice's frame and a meter's
// well as Classic's. Slate: a text, number or display field, the command search and a choice's frame a darker bed cut into the
// slate (Slate::bedDark, bedLight), the display's warmed by its own light; no rim but the focus's while it has the keys (a
// choice's frame keeps its line); a list to pick from a stone key; a meter's well as Classic's.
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
    juce::Point<float> origin {}; // its component's top left in its window (getWindowOrigin())
};

// A text editor draws its body under its text and its edge over it (JUCE's fillTextEditorBackground() and
// drawTextEditorOutline()): the two parts, and drawField() for both at once.
void drawFieldBody (juce::Graphics&, Look, const Palette&, const FieldSpec&);
void drawFieldEdge (juce::Graphics&, Look, const Palette&, const FieldSpec&);
void drawField (juce::Graphics&, Look, const Palette&, const FieldSpec&);

//==============================================================================
// The lamp: the arm's light (ui/components/ArmButton.h), as large as a track's switch's key beside it (getLampLight();
// PowerSwitch.h: getSwitchKey()). Classic: the holder's wash under the pointer, the focus outline around it; out, the record
// sign, a ring with a dot, ButtonTint::markEdge wide, in the ink of the surface it sits on at TrackTint::markInk (a track
// header's ink, else the text colour), the full ink under the pointer, so that it reads at least 3:1 on a header's wash and a
// washed strip alike; lit, a disc as large as the ring in its colour, with no edge in the dark mode and in the light edged a
// pixel inside it in its own hue, deeper (SwitchTint::litEdge), never in another colour. Porcelain: its holder veiled under
// the pointer as an etched mark is, its light as Classic's. Slate: its holder veiled as an engraved mark is, its light and
// marks as Classic's; lit in an opaque colour at full strength, a glow of its colour round it (a picture, in the dark), which
// fades out inside its bounds.
struct LampSpec
{
    MaterialState holder {};          // the wash's state (over and down as the place counts them)
    MaterialShape holderShape {};     // the wash's outline
    juce::Rectangle<float> light {};  // the light's own circle
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour colour {};           // lit, in this colour
    bool lit = false;
    bool hot = false;                       // out: its ring brighter (under the pointer)
    std::optional<juce::Colour> markInk {}; // the surface's ink (a track header's), else the text colour: out, its mark in it
    float alpha = 1.0f;                     // of the ring, the edge and the light
};

// The arm's light (LampSpec::light): a circle in the middle of its bounds, SwitchTint::light of their smaller side (and of no
// more than SwitchTint::trackHitSize), so that it and a switch's key given bounds as large are a pair (getSwitchKey()).
juce::Rectangle<float> getLampLight (juce::Rectangle<float> bounds);

void drawLamp (juce::Graphics&, Look, const Palette&, const LampSpec&);

//==============================================================================
// The key of an on/off switch (ui/components/PowerSwitch.h), its symbol drawn by the place over it: the look's key for a small
// toggle at rest (Classic a clear key in its border, Porcelain a tile, Slate a stone key); lit, its face filled in its colour
// made deep enough to differ from the key at rest by brightness, not by hue alone (getSwitchLitFill()), and nothing that glows,
// so that a column of lit keys reads calm and the one out stands out as a gap: Classic edged in that colour, Porcelain's tile
// filled, Slate's stone filled with the light along its top arris still on it. Under the pointer the look's wash or veil over
// it; the focus outline while it is drawn with the keyboard's focus. Its corners the look's for a key SwitchTint::key large,
// scaled with its size, so that a smaller key is the same rounded square and never a dot.

// What a switch's key is lit as: on (a device on, a track playing), in the playing colour, the state many keys share at once,
// calmed; soloed, in the solo colour, the rare exception, at its full strength.
enum class SwitchLight
{
    on,
    soloed
};

struct SwitchKeySpec
{
    MaterialState state {};                // over, down, enabled, focused; alpha of all of it (a disabled switch's)
    MaterialShape shape {};                // its outline
    juce::Rectangle<float> bounds {};      // what it may draw in: the component's bounds
    std::optional<SwitchLight> lit {};     // lit, as on or soloed (getSwitchLitFill())
    std::optional<juce::Colour> ground {}; // what it sits on where that is a tint of its own (getSwitchLitFill())
    bool ringed = false;                   // ringed in the soloed fill, lit or out (a soloed track's)
    juce::Point<float> origin {};          // its component's top left in its window (getWindowOrigin())
    float focusOut = 0.0f;                 // its focus outline's gap outside the key (and outside a soloed key's ring)
};

// What a switch's key lit is filled with: its colour (the palette's playing or soloed), opaque, read against the look's key at
// rest on the surface, on the raised surface and on ground where it sits on a tint of its own (a selected track header's
// wash), each SwitchTint::litContrast (3:1 with room, for those who see red and green alike as for anyone). On: less saturated
// (SwitchTint::litSaturation; not in high contrast, which fills what is on in full); in the dark mode then taken toward that
// key's face as far as it still reads so, the calmest that does; in the light taken toward black until it reads and a white
// symbol reads SwitchTint::litInkContrast on it. Soloed: at its full saturation, taken toward white in the dark mode or toward
// black in the light only as far as it must read; where nothing between reads, black or white, whichever reads better. A soloed
// track's ring is drawn in its fill. Worked out once for a look, a palette's colours and a ground, and kept (a few dozen, on the
// message thread), so that painting a switch allocates nothing and searches nothing.
juce::Colour getSwitchLitFill (Look, const Palette&, SwitchLight, std::optional<juce::Colour> ground = std::nullopt);

// The symbol on a switch's key lit: soloed, black, as yellow takes dark ink (a warning sign's); on, white in the light mode
// (on the fill deepened for it), in the dark black or white, whichever reads better on the fill; each where it reads
// SwitchTint::litInkContrast on the fill (a soloed fill deepened on a track's wash can take white), else whichever reads better.
juce::Colour getSwitchLitInk (Look, const Palette&, SwitchLight, std::optional<juce::Colour> ground = std::nullopt);

void drawSwitchKey (juce::Graphics&, Look, const Palette&, const SwitchKeySpec&);

//==============================================================================
// The corner of a shape a device's editor paints itself (a graph's well and its ranges, a pad, a meter, a badge, a box), which
// a corner token rounds: Classic and Porcelain as given; Slate cut squarer, its corners Slate::shapeCut of it, as its panels'
// are cut from Classic's. A ring round such a shape adds its gap to the cut corner, so that both keep one centre.
float getShapeCorner (Look, float corner);
float getShapeCorner (const juce::Component&, float corner); // in the component's look

// The corners of a plate laid within a panel's card (a mixer's strip in the mixer's), so far from the card's edge: nested in
// the card's, as Apple nests corners, the card's corner less the gap, so that both curves keep one centre, and never less
// than a control's (cornerRadius). Porcelain from its plate's (Porcelain::plateRadius); Slate from its card's, cut square
// (Slate::plateCorner), never less than a control's cut as its shapes are (getShapeCorner()); Classic a control's, as its
// cards have none. Quarter circles, which Direct2D draws as a rounded rectangle.
float getNestedCorner (Look, float gap);

//==============================================================================
// A track's colour as one mark: a capsule in the colour (a track's, a folder's, a channel's), down its area or across it, the
// same in every look but its ends: round in Porcelain (half its width), cut in Slate (Classic's corner cut squarer,
// getShapeCorner()), square with a small corner in Classic (TrackStrip::corner). A mark that runs down several rows (a
// track's down its automation lanes, a folder's rail down its tracks) is drawn a part by each row, its end square and at the
// area's edge where it runs on into the next row, so that the parts meet as one.
//
// It reads at least 3:1 on what it sits on (WCAG 2.2, 1.4.11), its fill always the track's own colour, as its clips are: in
// the light mode every mark has an edge a pixel inside its outline in its own hue, deepened (mixed toward black by
// SwitchTint::litEdge, as a lit light's edge is, or further where that doesn't reach 3:1 on its ground: the least that does),
// so that the marks are one family, as the light themes' paler hues alone read under 2:1 on their near-white surfaces; in
// the dark mode a mark whose colour alone reads 3:1 has none, and one that doesn't (a blue on a strip washed in the accent)
// an edge in its hue made paler the same way (toward white).
struct TrackMarkSpec
{
    juce::Rectangle<float> area {}; // down where it is taller than wide, else across
    juce::Colour colour {};
    juce::Colour ground {};    // what it sits on, opaque: the surface, a mixer strip's raised surface and its wash
    bool runsOnBefore = false; // it runs on past its area's top (left, across): no end there
    bool runsOnAfter = false;  // past its foot (right)
};

// The mark, and its outline filled in a colour (its fill; a header's mark lit under the pointer, a level strip's trough and
// level). Drawn as rounded rectangles (Direct2D draws them as they are, where it makes a path into a geometry afresh at
// every fill), an end that runs on drawn past its area and cut square at it, so that no paint makes a path; a mark whose
// area meets nothing of what is painted draws nothing.
void fillTrackMark (juce::Graphics&, Look, const TrackMarkSpec&, juce::Colour);
void drawTrackMark (juce::Graphics&, Look, const Palette&, const TrackMarkSpec&);

// A mark's edge on its ground (drawTrackMark()): its colour, or nothing where the mark's own colour reads 3:1 there in the dark
// mode.
std::optional<juce::Colour> getTrackMarkEdge (const Palette&, juce::Colour colour, juce::Colour ground);

// A track's colour drawn as a line or a dot on a ground (the piano roll's lane under the notes: a velocity's stem and ball, a
// controller's steps and dots): in the dark mode the colour as it is; in the light mode, where the paler hues read under 2:1 on
// a near-white ground, its own hue deepened by the same rule as a mark's edge (getTrackMarkEdge()) but from none: no further
// than it must to read 3:1, so a hue that reads already stays the colour the notes are filled in.
juce::Colour getTrackMarkInk (const Palette&, juce::Colour colour, juce::Colour ground);

// The wash of a row that is chosen, in its own colour (a selected track's header): inset from its column's edges by the place,
// its corners the look's: Classic a control's (cornerRadius), Porcelain a tile's (Porcelain::tileCorner), Slate
// a control's cut squarer (getShapeCorner()).
void drawRowWash (juce::Graphics&, Look, juce::Rectangle<float> area, juce::Colour, std::optional<juce::Colour> edge = std::nullopt);

//==============================================================================
// The groove a fader's thumb runs in (a mixer strip's volume, any vertical or horizontal fader), and its value's part of it, from
// its bottom (or its left) to the thumb, both rounded at their ends. Classic and Slate: the groove in the control border, its
// value part in its colour. Porcelain: the groove an inset shade, as its fields have, deeper in the light mode
// (Porcelain::grooveDark, grooveLight), its value part lit in its colour, as a knob's value arc is.
struct GrooveSpec
{
    juce::Rectangle<float> groove {}; // the whole groove
    juce::Rectangle<float> value {};  // its value's part of it
    juce::Colour colour {};           // the value's: the accent, the muted text's while the fader can't be moved
};

void drawGroove (juce::Graphics&, Look, const Palette&, const GrooveSpec&);

//==============================================================================
// The slot: an empty place where a new thing will go (the row that adds a track). Classic: a dashed outline. Porcelain: its
// dashes in the place's colour, fainter (Porcelain::slot), a pixel inside its outline on a tile's corners, a veil under the
// pointer. Slate: its dashes in the fern of what plays (the playing colour), a pixel inside its outline, cut square: at rest as
// strong against the raised surface as Classic's outline is against its own (Slate::slotDark, slotLight), whole under the pointer.
// Every look: while it has the keyboard's focus (state.focused), the focus outline on its outline twice as wide
// (ButtonTint::focusWide), its outer pixel where the dashes were and its inner one inside them, and its dashes inside the
// outline's gap (ButtonTint::focusGap) and its second pixel.
struct SlotSpec
{
    MaterialState state {};
    MaterialShape shape {};           // its outline
    juce::Rectangle<float> bounds {}; // what it may draw in: the component's bounds
    juce::Colour edge {};             // as the place works it out
    juce::Point<float> origin {};     // its component's top left in its window (getWindowOrigin())
};

void drawSlot (juce::Graphics&, Look, const Palette&, const SlotSpec&);

//==============================================================================
// A knob's body: what its arcs, its pointer and its rings lie on (ui::getKnobLanes()). Classic has none: a knob is its arcs on
// the surface. A look may give it a disc inside its arcs, inside its bounds. Porcelain and Slate (each by its own group of
// tokens): its disc lit from above (a round cap), its foot's shade inside the groove, never in the arcs' lane; flat while it
// can't be turned.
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
};

void drawKnobBody (juce::Graphics&, Look, const Palette&, const KnobBodySpec&);

// The knob's pointer's ink, on its body: Classic the text colour (the muted text's while it can't be turned); Porcelain the bright
// text's, on its lit body; Slate a lit line in its value arc's colour (value), toward the bright text (Slate::pointerLiftDark).
juce::Colour getKnobPointerInk (Look, const Palette&, bool enabled, juce::Colour value);

//==============================================================================
// The transport's display (the top bar's one display: the tempo, the time signature, the playhead's place and time), its inks:
// its readouts' digits (none: the readout's own text colour, Classic's and Porcelain's) and the lines between its readouts
// (Classic and Porcelain: the border colour). Slate: its digits amber, as a tube's (the switch's ink), its lines the muted
// text, faint (Slate::displayDivider). Its box is a field of the display kind.
struct DisplayInks
{
    std::optional<juce::Colour> digits {};
    juce::Colour divider {};
};

DisplayInks getDisplayInks (Look, const Palette&);

//==============================================================================
// A line of the time line's grid at its level (GridLineType: a bar's, a beat's, a step's), drawn over its lane (the colour
// under it), from the bar's line's colour (bar) and Classic's colour for this level (classic): Classic and Porcelain draw
// Classic's. Slate fades the bar's line by one ratio a level, as a fern's leaflets shrink (Slate::gridFade): a line's strength
// its contrast with its lane (WCAG 2.2's ratio), the bar's as Classic's, a beat's that times the ratio, a step's times its
// square (the bar's colour, translucent). The rulers' ticks of bars and beats are lines of the same levels.
juce::Colour getGridInk (Look, GridLineType level, juce::Colour lane, juce::Colour bar, juce::Colour classic);

//==============================================================================
// For tests: how many times a look made what it keeps between paints, each a miss of what it keeps (Porcelain's and Slate's
// shapes' outlines, their knobs' pictures, Porcelain's plates' shadows, Slate's blooms and glows), since the program started.
struct MaterialsMade
{
    int outlines = 0, knobPictures = 0, shadows = 0, glows = 0, partPictures = 0;
};

MaterialsMade getMaterialsMade();

// For tests: while one lives, no look draws its glows (Slate's bloom behind a lit face and its lit lamps' glows), so that a
// test can show that what is on reads apart from what is off without them (WCAG 2.2, 1.4.11). On the message thread, as every
// paint.
class GlowsLeftOut
{
public:
    GlowsLeftOut();
    ~GlowsLeftOut();

    JUCE_DECLARE_NON_COPYABLE (GlowsLeftOut)
};
} // namespace phazite::ui
