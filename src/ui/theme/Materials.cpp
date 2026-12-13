// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Materials.h"
#include "LookAndFeel.h"

namespace phazite::ui
{
Look getLook (const juce::Component& component)
{
    if (const auto* look = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel()))
        return getLook (look->getTheme());

    return Look::classic;
}

//==============================================================================
juce::Path MaterialShape::getPath() const
{
    juce::Path path;

    if (kind == Kind::round)
        path.addEllipse (area);
    else if (kind == Kind::joined)
        path.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), corner, corner, ! joinedLeft, ! joinedRight,
                                  ! joinedLeft, ! joinedRight);
    else
        path.addRoundedRectangle (area, corner);

    return path;
}

void MaterialShape::fill (juce::Graphics& g) const
{
    if (kind == Kind::rounded)
        g.fillRoundedRectangle (area, corner);
    else if (kind == Kind::round)
        g.fillEllipse (area);
    else
        g.fillPath (getPath());
}

void MaterialShape::stroke (juce::Graphics& g, float width) const
{
    if (kind == Kind::rounded)
        g.drawRoundedRectangle (area, corner, width);
    else if (kind == Kind::round)
        g.drawEllipse (area, width);
    else
        g.strokePath (getPath(), juce::PathStrokeType (width));
}

//==============================================================================
namespace
{
    bool isSameArea (juce::Rectangle<float> a, juce::Rectangle<float> b)
    {
        return juce::exactlyEqual (a.getX(), b.getX()) && juce::exactlyEqual (a.getY(), b.getY())
               && juce::exactlyEqual (a.getWidth(), b.getWidth()) && juce::exactlyEqual (a.getHeight(), b.getHeight());
    }

    // Classic: the window as it was drawn before the looks, one drawing per kind of place, each kept pixel for pixel.
    namespace classic
    {
        void drawPlate (juce::Graphics& g, Look look, const Palette& p, const PlateSpec& plate)
        {
            switch (plate.kind)
            {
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

        // The wash under the pointer of a key drawn clear, in the place's own colours.
        void wash (juce::Graphics& g, const MaterialShape& shape, const MaterialState& state, juce::Colour over, juce::Colour down)
        {
            if (state.over || state.down)
            {
                g.setColour (state.down ? down : over);
                shape.fill (g);
            }
        }

        void drawButton (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            // While it has the keyboard focus, its outline in the focus colour at its edge, and its fill inside it, as VS Code
            // draws its focus outline outside the button.
            const auto& state = key.state;
            const auto fillShape = state.focused ? key.shape.withArea (key.shape.area.reduced (ButtonTint::focusGap)) : key.shape;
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
                // the wash, inside the focus outline while it has the keyboard: where the focus colour is the edge's (the light
                // and the high-contrast themes), the outline alone in its place showed no focus.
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
            {
                g.setColour (p.focus);
                key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, 1.0f);
            }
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
                    {
                        g.setColour (p.focus);
                        key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, 1.0f);
                    }

                    return;
                }

                case KeyFace::choiceOption:
                {
                    // The chip inset from the frame, with a control's corners.
                    if (key.lit)
                        drawLit (g, { .shape = key.shape,
                                      .bounds = key.bounds,
                                      .fill = key.litFill.value_or (p.switchedOn),
                                      .edge = key.litEdge.value_or (p.switchedOnEdge),
                                      .alpha = state.alpha });
                    else if (state.over || state.down)
                    {
                        g.setColour ((state.down ? p.selected : p.hover).withMultipliedAlpha (state.alpha));
                        key.shape.fill (g);
                    }

                    if (state.focused)
                    {
                        g.setColour (p.focus);
                        key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, 1.0f);
                    }

                    return;
                }

                case KeyFace::filterChip:
                {
                    // Tinted while set, washed under the pointer; its edge on its outline (which is inset half a pixel already).
                    if (state.on)
                    {
                        g.setColour (key.mark);
                        key.shape.fill (g);
                    }

                    if (state.over || state.down)
                    {
                        g.setColour (p.hover);
                        key.shape.fill (g);
                    }

                    g.setColour (key.edge);
                    key.shape.stroke (g, 1.0f);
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
                        g.fillEllipse (
                            box.withSizeKeepingCentre (box.getWidth() * ChoiceTint::radioDot, box.getHeight() * ChoiceTint::radioDot));
                    }

                    return;
                }

                case KeyFace::lampHolder:
                    wash (g, key.shape, state, p.surface, p.background);

                    if (state.focused)
                    {
                        g.setColour (p.focus);
                        key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, 1.0f);
                    }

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
            field.shape.withArea (field.shape.area.reduced (field.edgeWidth / 2.0f)).stroke (g, field.edgeWidth);
        }

        void drawLamp (juce::Graphics& g, const Palette& p, const LampSpec& lamp)
        {
            drawKey (g, p, { .face = KeyFace::lampHolder, .state = lamp.holder, .shape = lamp.holderShape, .bounds = lamp.bounds });

            const auto& light = lamp.light;

            // Off, its mark (a hollow ring, the record sign) in the ink of the surface it sits on, muted as a track header's other
            // secondary marks are, so that it reads at least 3:1 on every surface, a tinted header or a washed strip: the header's
            // ink there, else the text colour. Full under the pointer.
            const auto surfaceInk = lamp.markInk.value_or (p.text);
            const auto markInk =
                (lamp.hot ? surfaceInk : surfaceInk.withMultipliedAlpha (TrackTint::markInk)).withMultipliedAlpha (lamp.alpha);

            if (lamp.sign == LampSign::record)
            {
                // Lit: a red dot, as record buttons are; off: its outline with a dot inside, the record sign, so that it isn't
                // the hollow ring of a muted track's light beside it.
                if (lamp.lit)
                {
                    g.setColour (lamp.colour.withMultipliedAlpha (lamp.alpha));
                    g.fillEllipse (light);
                }
                else
                {
                    const auto size = light.getWidth();
                    g.setColour (markInk);
                    g.drawEllipse (light.reduced (ButtonTint::markEdge / 2.0f), ButtonTint::markEdge);
                    g.fillEllipse (light.withSizeKeepingCentre (size * ArmTint::inner, size * ArmTint::inner));
                }
            }
            else if (! lamp.lit)
            {
                g.setColour (markInk);
                g.drawEllipse (light.reduced (ButtonTint::markEdge / 2.0f), ButtonTint::markEdge);
            }
            else
            {
                g.setColour (p.background.withMultipliedAlpha (lamp.alpha));
                g.fillEllipse (light.expanded (SwitchTint::edge));
                g.setColour (lamp.colour.withMultipliedAlpha (lamp.alpha));
                g.fillEllipse (light);
            }

            if (lamp.halo.has_value())
            {
                g.setColour (*lamp.halo);
                g.drawEllipse (light.expanded (SwitchTint::ringGap + SwitchTint::ring / 2.0f), SwitchTint::ring);
            }
        }

        void drawSlot (juce::Graphics& g, const SlotSpec& slot)
        {
            // A dashed outline, as a place for a thing to be.
            g.setColour (slot.edge);
            juce::Path dashed;
            const float dashes[] = { 4.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, slot.shape.getPath(), dashes, 2);
            g.fillPath (dashed);
        }
    } // namespace classic
} // namespace

// Porcelain and Slate draw as Classic until they are built: each function's look is a case of its own here then.
void drawPlate (juce::Graphics& g, Look look, const Palette& p, const PlateSpec& plate)
{
    classic::drawPlate (g, look, p, plate);
}

void drawKey (juce::Graphics& g, Look, const Palette& p, const KeySpec& key)
{
    classic::drawKey (g, p, key);
}

void drawLit (juce::Graphics& g, Look, const Palette&, const LitSpec& lit)
{
    classic::drawLit (g, lit);
}

juce::Colour getLitInk (Look, const Palette& p, const LitInkSpec& lit)
{
    // Classic.
    switch (lit.kind)
    {
        case LitKind::switchedOn:
            return p.switchedOnInk;
        case LitKind::set:
            return p.textBright;
        case LitKind::chosen:
        case LitKind::filled:
            break;
    }

    return lit.ink;
}

void drawFieldBody (juce::Graphics& g, Look, const Palette&, const FieldSpec& field)
{
    classic::drawFieldBody (g, field);
}

void drawFieldEdge (juce::Graphics& g, Look, const Palette&, const FieldSpec& field)
{
    classic::drawFieldEdge (g, field);
}

void drawField (juce::Graphics& g, Look look, const Palette& p, const FieldSpec& field)
{
    drawFieldBody (g, look, p, field);
    drawFieldEdge (g, look, p, field);
}

void drawLamp (juce::Graphics& g, Look, const Palette& p, const LampSpec& lamp)
{
    classic::drawLamp (g, p, lamp);
}

void drawSlot (juce::Graphics& g, Look, const Palette&, const SlotSpec& slot)
{
    classic::drawSlot (g, slot);
}

void drawKnobBody (juce::Graphics&, Look, const Palette&, const KnobBodySpec&)
{
    // Classic: none, a knob is its arcs on the surface.
}
} // namespace phazite::ui
