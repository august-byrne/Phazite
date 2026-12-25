// SPDX-License-Identifier: AGPL-3.0-or-later
// Classic's drawings of the materials.
#include "DesignTokens.h"
#include "Materials.h"
#include "MaterialsLooks.h"
#include "MaterialsShapes.h"

#include <optional>

// Classic: the window as it was drawn before the looks, one drawing per kind of place, each kept pixel for pixel.
namespace phazite::ui::materialsInternal::classic
{
void drawPlate (juce::Graphics& g, Look look, const Palette& p, const PlateSpec& plate)
{
    switch (plate.kind)
    {
        case PlateKind::frame:
        case PlateKind::ground:
            g.fillAll (plate.fill);
            return;

        case PlateKind::column:
            if (! plate.divider.isEmpty())
            {
                g.setColour (p.border);
                g.fillRect (plate.divider);
            }

            return;

        case PlateKind::panel:
            return;

        case PlateKind::panelRim:
        {
            // Its corners, what lies between its rectangle and its rounded shape, in the ground's colour; its edge in
            // the border's. Their paths made again only when the card moved, changed its corners or the look changed.
            PlatePaths made;
            auto& paths = plate.paths != nullptr ? *plate.paths : made;

            if (paths.look != look || ! isSameArea (paths.area, plate.area) || ! juce::exactlyEqual (paths.radius, plate.radius))
            {
                paths.look = look;
                paths.area = plate.area;
                paths.radius = plate.radius;

                paths.fill.clear();
                paths.fill.addRectangle (plate.area);
                paths.fill.addRoundedRectangle (plate.area, plate.radius);
                paths.fill.setUsingNonZeroWinding (false);

                juce::Path edge;
                edge.addRoundedRectangle (plate.area.reduced (0.5f), plate.radius);
                paths.edge.clear();
                juce::PathStrokeType (1.0f).createStrokedPath (paths.edge, edge);
            }

            g.setColour (plate.fill);
            g.fillPath (paths.fill);
            g.setColour (p.border);
            g.fillPath (paths.edge);
            return;
        }

        case PlateKind::card:
            g.setColour (plate.fill);
            g.fillRoundedRectangle (plate.area, plate.radius);
            return;

        case PlateKind::cardHeader:
        {
            juce::Path band;
            band.addRoundedRectangle (plate.area.getX(), plate.area.getY(), plate.area.getWidth(), plate.area.getHeight(), plate.radius,
                                      plate.radius, true, true, false, false);
            g.setColour (plate.fill);
            g.fillPath (band);
            g.setColour (p.panelBorder);
            g.fillRect (plate.divider.reduced (1, 0)); // inside the card's edge, one pixel each side
            return;
        }

        case PlateKind::cardEdge:
            g.setColour (p.border);
            g.drawRoundedRectangle (plate.area.reduced (0.5f), plate.radius, 1.0f);
            return;
    }
}

void drawLit (juce::Graphics& g, const LitSpec& lit)
{
    g.setColour (lit.fill.withMultipliedAlpha (lit.alpha));
    lit.shape.fill (g);

    if (lit.wash.has_value())
    {
        g.setColour (*lit.wash);
        lit.shape.fill (g);
    }

    g.setColour (lit.edge.withMultipliedAlpha (lit.alpha));
    lit.shape.withArea (lit.shape.area.reduced (0.5f)).stroke (g, 1.0f);
}

namespace
{
    // The wash under the pointer of a key drawn clear, in the place's own colours.
    void wash (juce::Graphics& g, const MaterialShape& shape, const MaterialState& state, juce::Colour over, juce::Colour down)
    {
        if (state.over || state.down)
        {
            g.setColour (state.down ? down : over);
            shape.fill (g);
        }
    }
} // namespace

// A key's shape inside the gap the focus outline leaves while it has the keyboard focus (ButtonTint::focusGap), or as it
// is.
MaterialShape getFocusedFill (const KeySpec& key)
{
    return key.state.focused ? key.shape.withArea (key.shape.area.reduced (ButtonTint::focusGap)) : key.shape;
}

void drawFocus (juce::Graphics& g, const Palette& p, const KeySpec& key)
{
    g.setColour (p.focus);
    key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, 1.0f);
}

void drawButton (juce::Graphics& g, const Palette& p, const KeySpec& key)
{
    // While it has the keyboard focus, its outline in the focus colour at its edge, and its fill inside it, as VS Code
    // draws its focus outline outside the button.
    const auto& state = key.state;
    const auto fillShape = getFocusedFill (key);
    const auto hot = state.enabled && (state.over || state.down);

    if (key.face == KeyFace::displayPart)
    {
        // Its text alone on the display's box, washed under the pointer, outlined while it has the keyboard focus.
        if (hot)
        {
            g.setColour (state.down ? p.selected : p.hover);
            fillShape.fill (g);
        }
    }
    else if (key.lit)
    {
        // A switch that is on: its wash, the hover's or the selection's over it under the pointer, and its edge around
        // the wash, inside the focus outline while it has the keyboard: where the focus colour is the edge's (in every
        // theme but Porcelain's dark one), the outline alone in its place showed no focus.
        drawLit (g, { .shape = fillShape,
                      .bounds = key.bounds,
                      .fill = p.switchedOn,
                      .edge = p.switchedOnEdge,
                      .wash = hot ? std::optional (state.down ? p.selected : p.hover) : std::nullopt,
                      .alpha = state.alpha });
    }
    else if (key.fill.isTransparent())
    {
        // A button that isn't the main one, nor on, as VS Code's secondary ones.
        if (hot)
        {
            g.setColour (state.down ? p.selected : p.hover);
            fillShape.fill (g);
        }

        if (! state.focused)
        {
            g.setColour (p.controlBorder.withMultipliedAlpha (state.alpha));
            key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, 1.0f);
        }
    }
    else
    {
        auto colour = key.fill.withMultipliedAlpha (state.alpha);

        if (hot)
            colour = state.down ? colour.darker (0.1f) : colour.brighter (0.05f);

        g.setColour (colour);
        fillShape.fill (g);

        // Where two filled parts join (Commit and its menu), a faint line between them, as VS Code's split buttons have.
        if (key.shape.joinedLeft)
        {
            g.setColour (key.joinLine);
            g.fillRect (fillShape.area.withWidth (1.0f).reduced (0.0f, (float) Space::xs));
        }
    }

    if (state.focused)
        drawFocus (g, p, key);
}

void drawKey (juce::Graphics& g, const Palette& p, const KeySpec& key)
{
    const auto& state = key.state;

    switch (key.face)
    {
        case KeyFace::button:
        case KeyFace::displayPart:
            drawButton (g, p, key);
            return;

        case KeyFace::quiet:
        case KeyFace::toolbar:
        {
            // As VS Code's toolbars' buttons: no border, the hover wash under the pointer, the focus outline with the
            // keyboard. The window's toolbars have washes of their own.
            // On, it is drawn as a button that is on: lit, or filled in its on colour.
            if (state.on)
            {
                drawButton (g, p, key);
                return;
            }

            const auto toolbar = key.face == KeyFace::toolbar;

            if (state.enabled)
                wash (g, key.shape, state, toolbar ? p.toolbarHover : p.hover, toolbar ? p.toolbarActive : p.selected);

            if (state.focused)
                drawFocus (g, p, key);

            return;
        }

        case KeyFace::choiceOption:
        {
            // The chip inset from the frame, with a control's corners; while it has the keyboard focus, inside the
            // focus outline, as a button's fill is (the focus colour is a chosen chip's edge in every theme but
            // Porcelain's dark one: in its place, the outline showed no focus).
            const auto chip = getFocusedFill (key);

            if (key.lit)
                drawLit (g, { .shape = chip,
                              .bounds = key.bounds,
                              .fill = key.litFill.value_or (p.switchedOn),
                              .edge = key.litEdge.value_or (p.switchedOnEdge),
                              .alpha = state.alpha });
            else if (state.over || state.down)
            {
                g.setColour ((state.down ? p.selected : p.hover).withMultipliedAlpha (state.alpha));
                chip.fill (g);
            }

            if (state.focused)
                drawFocus (g, p, key);

            return;
        }

        case KeyFace::filterChip:
        {
            // Tinted while set (filled in the switch's colour where the theme fills what is on, its switch's colour
            // opaque: high contrast's), washed under the pointer; its edge on its outline (which is inset half a pixel
            // already). While it has the keyboard focus, all of it inside the focus's outline, which takes the edge's
            // place, as a button's fill is, its edge then twice as wide, inside it (a set chip's edge is the focus
            // colour in every theme but Porcelain's dark one, and a pill's inset edge alone reads faintly round its
            // ends).
            const auto chip = getFocusedFill (key);

            if (state.on)
            {
                g.setColour (isFilledWhenOn (p) ? p.switchedOn : key.mark);
                chip.fill (g);
            }

            if (state.over || state.down)
            {
                g.setColour (p.hover);
                chip.fill (g);
            }

            g.setColour (key.edge);

            if (state.focused)
                chip.withArea (chip.area.reduced (ButtonTint::focusWide / 2.0f - 0.5f)).stroke (g, ButtonTint::focusWide);
            else
                chip.stroke (g, 1.0f);

            if (state.focused)
            {
                g.setColour (p.focus);
                key.shape.stroke (g, 1.0f);
            }

            return;
        }

        case KeyFace::tickBox:
            // Its fill and its edge, as every tick box and radio's (one border: ButtonTint::markEdge), at the state's
            // alpha (1: the look and feel draws a disabled one whole, as one layer at ButtonTint::disabledAlpha).
            g.setColour (key.fill.withMultipliedAlpha (state.alpha));
            key.shape.fill (g);
            g.setColour (key.edge.withMultipliedAlpha (state.alpha));
            key.shape.withArea (key.shape.area.reduced (ButtonTint::markEdge / 2.0f)).stroke (g, ButtonTint::markEdge);
            return;

        case KeyFace::radio:
        {
            // A tick box made round: its fill, its edge; chosen, a dot in the mark's colour, with no ring of its own.
            const auto box = key.shape.area;
            g.setColour (key.fill.withMultipliedAlpha (state.alpha));
            g.fillEllipse (box);
            g.setColour (key.edge.withMultipliedAlpha (state.alpha));
            g.drawEllipse (box.reduced (ButtonTint::markEdge / 2.0f), ButtonTint::markEdge);

            if (state.on)
            {
                g.setColour (key.mark.withMultipliedAlpha (state.alpha));
                g.fillEllipse (box.withSizeKeepingCentre (box.getWidth() * ChoiceTint::radioDot, box.getHeight() * ChoiceTint::radioDot));
            }

            return;
        }

        case KeyFace::lampHolder:
            wash (g, key.shape, state, p.surface, p.background);

            if (state.focused)
                drawFocus (g, p, key);

            return;

        case KeyFace::thumb:
            // Its fill in its rounded box; its edge (the focus's while focused, twice as wide) inside it.
            g.setColour (key.fill);
            key.shape.fill (g);
            g.setColour (key.edge);
            key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, state.focused ? ButtonTint::focusWide : 1.0f);
            return;
    }
}

void drawFieldBody (juce::Graphics& g, const FieldSpec& field)
{
    if (field.fill.isTransparent())
        return;

    g.setColour (field.fill);
    field.shape.fill (g);
}

void drawFieldEdge (juce::Graphics& g, const FieldSpec& field)
{
    if (field.edge.isTransparent())
        return;

    g.setColour (field.edge.withMultipliedAlpha (field.state.alpha));

    // The search's edge on its outline, which is inset half a pixel already.
    if (field.kind == FieldKind::search)
        field.shape.stroke (g, field.edgeWidth);
    else
        field.shape.withArea (field.shape.area.reduced (field.edgeWidth / 2.0f)).stroke (g, field.edgeWidth);
}

// A lamp's light and its marks, on its holder.
void drawLight (juce::Graphics& g, const Palette& p, const LampSpec& lamp)
{
    const auto& light = lamp.light;

    // Off, its mark (the record sign) in the ink of the surface it sits on, muted as a track header's other
    // secondary marks are, so that it reads at least 3:1 on every surface, a tinted header or a washed strip: the header's
    // ink there, else the text colour. Full under the pointer.
    const auto surfaceInk = lamp.markInk.value_or (p.text);
    const auto markInk = (lamp.hot ? surfaceInk : surfaceInk.withMultipliedAlpha (TrackTint::markInk)).withMultipliedAlpha (lamp.alpha);

    if (lamp.lit)
    {
        // Lit, a red disc, as record buttons are: as large as its ring out, in its colour, with no edge in the dark
        // mode, where it reads 3:1 alone on every surface it sits on; in the light, its edge a pixel inside it in the
        // colour's own hue, deeper (SwitchTint::litEdge), never an edge in another colour.
        const auto colour = lamp.colour.withMultipliedAlpha (lamp.alpha);
        g.setColour (colour);
        g.fillEllipse (light);

        if (isLight (p))
        {
            g.setColour (lamp.colour.withAlpha (1.0f)
                             .interpolatedWith (juce::Colours::black, SwitchTint::litEdge)
                             .withAlpha (colour.getFloatAlpha()));
            g.drawEllipse (light.reduced (SwitchTint::edge / 2.0f), SwitchTint::edge);
        }
    }
    else
    {
        // Out: the record sign, a ring (ButtonTint::markEdge wide) with a dot inside.
        g.setColour (markInk);
        g.drawEllipse (light.reduced (ButtonTint::markEdge / 2.0f), ButtonTint::markEdge);
        const auto size = light.getWidth();
        g.fillEllipse (light.withSizeKeepingCentre (size * ArmTint::inner, size * ArmTint::inner));
    }
}

void drawLamp (juce::Graphics& g, const Palette& p, const LampSpec& lamp)
{
    drawKey (g, p, { .face = KeyFace::lampHolder, .state = lamp.holder, .shape = lamp.holderShape, .bounds = lamp.bounds });
    drawLight (g, p, lamp);
}

// A slot's outline inside the gap the focus outline leaves while it has the keyboard focus, as a key's fill is
// (getFocusedFill()), and inside the focus line's second pixel (ButtonTint::focusWide), or as it is.
MaterialShape getFocusedSlot (const SlotSpec& slot)
{
    const auto inset = ButtonTint::focusGap + ButtonTint::focusWide - 1.0f;
    return slot.state.focused ? slot.shape.withArea (slot.shape.area.reduced (inset)) : slot.shape;
}

void drawSlot (juce::Graphics& g, const Palette& p, const SlotSpec& slot)
{
    // A dashed outline, as a place for a thing to be; while it has the keyboard focus, inside the focus
    // outline at its edge, as a key's fill is. The outline twice as wide, its outer pixel where the dashes were and
    // its inner one inside them: a pixel's line alone where the dashes were read under 3:1 from them.
    g.setColour (slot.edge);
    juce::Path dashed;
    const float dashes[] = { 4.0f, 3.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (dashed, getFocusedSlot (slot).getPath(), dashes, 2);
    g.fillPath (dashed);

    if (slot.state.focused)
    {
        g.setColour (p.focus);
        slot.shape.withArea (slot.shape.area.reduced (ButtonTint::focusWide / 2.0f)).stroke (g, ButtonTint::focusWide);
    }
}
} // namespace phazite::ui::materialsInternal::classic
