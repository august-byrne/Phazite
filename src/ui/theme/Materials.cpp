// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Materials.h"
#include "LookAndFeel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
Look getLook (const juce::Component& component)
{
    if (const auto* look = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel()))
        return getLook (look->getTheme());

    return Look::classic;
}

juce::Point<float> getWindowOrigin (const juce::Component& component)
{
    if (const auto* top = component.getTopLevelComponent(); top != nullptr && top != &component)
        return top->getLocalPoint (&component, juce::Point<float>());

    return {};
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

    bool isLight (const Palette& p)
    {
        return p.background.getPerceivedBrightness() > 0.5f;
    }

    // Whether a theme fills what is on rather than washing it: its switch's colour opaque (high contrast's yellow, its ink black,
    // as its chosen tool is filled in the accent), so that a set filter chip, which is tinted in its own mark elsewhere, is filled
    // in it too, its words in the switch's ink.
    bool isFilledWhenOn (const Palette& p)
    {
        return p.switchedOn.isOpaque();
    }

    // Classic: the window as it was drawn before the looks, one drawing per kind of place, each kept pixel for pixel.
    namespace classic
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
                    band.addRoundedRectangle (plate.area.getX(), plate.area.getY(), plate.area.getWidth(), plate.area.getHeight(),
                                              plate.radius, plate.radius, true, true, false, false);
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

        // The wash under the pointer of a key drawn clear, in the place's own colours.
        void wash (juce::Graphics& g, const MaterialShape& shape, const MaterialState& state, juce::Colour over, juce::Colour down)
        {
            if (state.over || state.down)
            {
                g.setColour (state.down ? down : over);
                shape.fill (g);
            }
        }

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
                        g.fillEllipse (
                            box.withSizeKeepingCentre (box.getWidth() * ChoiceTint::radioDot, box.getHeight() * ChoiceTint::radioDot));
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
            const auto markInk =
                (lamp.hot ? surfaceInk : surfaceInk.withMultipliedAlpha (TrackTint::markInk)).withMultipliedAlpha (lamp.alpha);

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
    } // namespace classic

    // While above 0, no look draws its glows (GlowsLeftOut): a test's.
    int glowsLeftOut = 0;

    // A switch's key, its edges, its ring and its focus outline, in every look, drawn the same moved by whole pixels. JUCE's
    // rounded rectangle puts its corners' control points 0.45 of the radius in (Path::addRoundedRectangle(),
    // juce_graphics/geometry/juce_Path.cpp), a number of every bit a float holds, and its renderers add where it is drawn to
    // them before they flatten its curves (EdgeTable, juce_graphics/geometry/juce_EdgeTable.cpp) and work out a stroke's
    // edges (PathStrokeType); so a corner's pixels came out a little otherwise above and below 512 pixels down the window,
    // where a float's last bit doubles (the playlist's rows scrolled by whole pixels, 2026-12-20:
    // tests/ScrollingFrameTests.cpp). Its outline here lies on a grid of quarter pixels, its control points 7/16 of the radius
    // in, and an edge or a ring is the band between two such outlines, filled, never stroked: with so few bits after the
    // point, its points moved by whole pixels are exact, and so are their pixels. JUCE workaround 77
    // (docs/juce-workarounds.md)
    juce::Path getExactRoundedRect (juce::Rectangle<float> area, float corner)
    {
        const auto onGrid = [] (float v) { return std::round (v * 4.0f) / 4.0f; };
        const auto x = onGrid (area.getX()), y = onGrid (area.getY()), r = onGrid (area.getRight()), b = onGrid (area.getBottom());
        const auto c = std::clamp (onGrid (corner), 0.0f, std::floor (std::min (r - x, b - y) * 2.0f) / 4.0f);
        const auto k = c * (7.0f / 16.0f);
        juce::Path path;
        path.startNewSubPath (x, y + c);
        path.cubicTo (x, y + k, x + k, y, x + c, y);
        path.lineTo (r - c, y);
        path.cubicTo (r - k, y, r, y + k, r, y + c);
        path.lineTo (r, b - c);
        path.cubicTo (r, b - k, r - k, b, r - c, b);
        path.lineTo (x + c, b);
        path.cubicTo (x + k, b, x, b - k, x, b - c);
        path.closeSubPath();
        return path;
    }

    void fillExact (juce::Graphics& g, juce::Rectangle<float> area, float corner, juce::Colour colour)
    {
        g.setColour (colour);
        g.fillPath (getExactRoundedRect (area, corner));
    }

    // The band so wide just inside the outline, as a stroke of that width along an outline half of it further in draws it.
    void fillExactEdge (juce::Graphics& g, juce::Rectangle<float> area, float corner, float width, juce::Colour colour)
    {
        auto band = getExactRoundedRect (area, corner);
        band.addPath (getExactRoundedRect (area.reduced (width), std::max (0.0f, corner - width)));
        band.setUsingNonZeroWinding (false);
        g.setColour (colour);
        g.fillPath (band);
    }

    //==============================================================================
    // What Porcelain and Slate keep between paints (Kept), and the drawings both make of it. Every shape they add is made once
    // for its size and corners and kept (getOutline()), a knob's lit body once for its size, scale and colours, a plate's shadow
    // once for the scale in nine pieces, Slate's blooms and glows once for their size, kind, strength and scale (a mask, which
    // a paint fills in its colour): a paint fills what is kept, moved where it goes. A shape that is a plain rounded rectangle
    // or an ellipse, as most keys, fields and thumbs are, is filled and edged as one (fillOutline(), edgeOutline()), which
    // Direct2D draws as it is; its kept paths are for its parts (its foot, its crown, an empty slot's dashes) and for a shape
    // joined to a neighbour.
    namespace kept
    {
        // A rectangle with continuous corners, as Apple's (a plate's, a modal card's): the curve eases into the straight edge
        // (its corners reach 1.53 radii along each side), not a quarter circle's sudden start; the corners smaller where the
        // rectangle is too small for them.
        // Square where a corner's flag is false.
        constexpr float softCornerReach = 1.52866483f; // how far along each side, in radii, a continuous corner reaches

        void addSoftRect (juce::Path& path, juce::Rectangle<float> a, float r, bool tl = true, bool tr = true, bool br = true,
                          bool bl = true)
        {
            constexpr float k = softCornerReach;
            r = std::max (0.0f, std::min (r, std::min (a.getWidth(), a.getHeight()) / (2.0f * k)));

            struct Corner
            {
                juce::Point<float> c {}, e1 {}, e2 {}; // the corner, the way along the edge into it, the way along the edge out of it
                bool round = false;
            };

            const Corner corners[] = { { a.getTopRight(), { 1.0f, 0.0f }, { 0.0f, 1.0f }, tr },
                                       { a.getBottomRight(), { 0.0f, 1.0f }, { -1.0f, 0.0f }, br },
                                       { a.getBottomLeft(), { -1.0f, 0.0f }, { 0.0f, -1.0f }, bl },
                                       { a.getTopLeft(), { 0.0f, -1.0f }, { 1.0f, 0.0f }, tl } };
            const auto at = [r] (const Corner& c, float u, float v) { return c.c - c.e1 * (u * r) + c.e2 * (v * r); };
            const auto& last = corners[3];
            path.startNewSubPath (last.round && r > 0.0f ? at (last, 0.0f, k) : last.c);

            for (const auto& c : corners)
            {
                if (! c.round || r <= 0.0f)
                {
                    path.lineTo (c.c);
                    continue;
                }

                path.lineTo (at (c, k, 0.0f));
                path.cubicTo (at (c, 1.08849323f, 0.0f), at (c, 0.86840689f, 0.0f), at (c, 0.66993427f, 0.06549600f));
                path.lineTo (at (c, 0.63149399f, 0.07491100f));
                path.cubicTo (at (c, 0.37282392f, 0.16905899f), at (c, 0.16906013f, 0.37282401f), at (c, 0.07491176f, 0.63149399f));
                path.cubicTo (at (c, 0.0f, 0.86840701f), at (c, 0.0f, 1.08849299f), at (c, 0.0f, k));
            }

            path.closeSubPath();
        }

        //==============================================================================
        // What Porcelain and Slate keep between paints, made the first time it is drawn: each kind up to a limit, past which the one used
        // longest ago is made again as the new one (a window draws a few dozen shapes, a few sizes of knob, one shadow a scale, so
        // the limits are reached only as a window is resized through many sizes). An entry held stays where it is as others are
        // added, and the one used last is never the one made again, so a drawing may hold two at once.
        template <typename Entry>
        struct KeptKind
        {
            std::deque<Entry> entries {};
            size_t limit = 0;
            int made = 0; // how many times one was made: a test's count of the kind's misses

            template <typename Key, typename Make>
            const Entry& find (const Key& key, juce::uint64 now, Make&& make)
            {
                for (auto& entry : entries)
                {
                    if (entry.key == key)
                    {
                        entry.used = now;
                        return entry;
                    }
                }

                ++made;
                auto& entry = entries.size() < limit
                                  ? entries.emplace_back()
                                  : *std::min_element (
                                        entries.begin(), entries.end(), [] (const Entry& a, const Entry& b) { return a.used < b.used; });
                entry = make();
                entry.used = now;
                return entry;
            }
        };

        //==============================================================================
        // A shape's outline at the origin and what is drawn of it, kept by its size and corners (quarter circles, square where
        // it joins a neighbour), and its look, whose dashes an empty slot of it has.
        struct OutlineKey
        {
            float width = 0.0f, height = 0.0f, corner = 0.0f;
            bool round = false, joinedLeft = false, joinedRight = false;
            float footLimit = 0.0f; // how far down its foot's shade may reach: no further than the bounds it may draw in
            Look look = Look::porcelain;

            bool operator== (const OutlineKey& other) const
            {
                return juce::exactlyEqual (width, other.width) && juce::exactlyEqual (height, other.height)
                       && juce::exactlyEqual (corner, other.corner) && round == other.round && joinedLeft == other.joinedLeft
                       && joinedRight == other.joinedRight && juce::exactlyEqual (footLimit, other.footLimit) && look == other.look;
            }
        };

        struct Outline
        {
            OutlineKey key {};
            juce::Path fill {};  // the shape (drawn as one where it is no plain rounded rectangle: fillOutline())
            juce::Path foot {};  // the shade of its thickness: the pixel below its lower half, none under the shape itself
            juce::Path crown {}; // the light catching its upper half: the pixel inside its outline there, the foot's mirror
            juce::Path top {};   // the light along its top: its first pixel down (as fill, fillTop())
            // A line a pixel wide just inside its edge: a tile's edge, a glaze's rim, the focus's outline (edgeOutline()).
            juce::Path inset {};
            mutable std::optional<juce::Path> dashes {}; // an empty slot's dashed outline, just inside its edge, made as one is drawn
            juce::uint64 used = 0;
        };

        juce::Path makeOutlinePath (const OutlineKey& key, juce::Rectangle<float> area)
        {
            juce::Path path;

            if (key.round)
                path.addEllipse (area);
            else
                path.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), key.corner, key.corner,
                                          ! key.joinedLeft, ! key.joinedRight, ! key.joinedLeft, ! key.joinedRight);

            return path;
        }

        // The run of a closed convex polygon on one side of a level (below it, or above it), with the points where it crosses it.
        std::vector<juce::Point<float>> getRun (const std::vector<juce::Point<float>>& points, bool below, float level)
        {
            std::vector<juce::Point<float>> run;
            const auto count = points.size();

            if (count < 3)
                return run;

            const auto inside = [below, level] (juce::Point<float> point) { return below ? point.y >= level : point.y <= level; };
            const auto start = (size_t) std::distance (
                points.begin(), below ? std::min_element (points.begin(), points.end(), [] (auto a, auto b) { return a.y < b.y; })
                                      : std::max_element (points.begin(), points.end(), [] (auto a, auto b) { return a.y < b.y; }));

            if (inside (points[start]))
                return run;

            for (size_t i = 0; i < count; ++i)
            {
                const auto a = points[(start + i) % count], b = points[(start + i + 1) % count];

                if (inside (a))
                    run.push_back (a);

                if (inside (a) != inside (b))
                    run.push_back (a + (b - a) * ((level - a.y) / (b.y - a.y)));
            }

            return run;
        }

        Outline makeOutline (const OutlineKey& key)
        {
            Outline outline { .key = key };
            const auto area = juce::Rectangle<float> (key.width, key.height);
            outline.fill = makeOutlinePath (key, area);

            std::vector<juce::Point<float>> points;

            for (juce::PathFlatteningIterator i (outline.fill, {}, 0.05f); i.next();)
                points.push_back ({ i.x1, i.y1 });

            // The foot: between its lower half and the same a pixel lower, no lower than it may draw.
            if (const auto run = getRun (points, true, key.height / 2.0f); run.size() > 1)
            {
                outline.foot.startNewSubPath (run.front());

                for (size_t i = 1; i < run.size(); ++i)
                    outline.foot.lineTo (run[i]);

                for (auto i = run.rbegin(); i != run.rend(); ++i)
                    outline.foot.lineTo (i->x, std::min (i->y + 1.0f, key.footLimit));

                outline.foot.closeSubPath();
            }

            // The crown: between its upper half and the same a pixel lower, inside it.
            if (const auto run = getRun (points, false, key.height / 2.0f); run.size() > 1)
            {
                outline.crown.startNewSubPath (run.front());

                for (size_t i = 1; i < run.size(); ++i)
                    outline.crown.lineTo (run[i]);

                for (auto i = run.rbegin(); i != run.rend(); ++i)
                    outline.crown.lineTo (i->x, std::min (i->y + 1.0f, key.height / 2.0f));

                outline.crown.closeSubPath();
            }

            // The top: what of it is no more than a pixel down.
            if (const auto run = getRun (points, false, std::min (1.0f, key.height / 2.0f)); run.size() > 2)
            {
                outline.top.startNewSubPath (run.front());

                for (size_t i = 1; i < run.size(); ++i)
                    outline.top.lineTo (run[i]);

                outline.top.closeSubPath();
            }

            juce::PathStrokeType (1.0f).createStrokedPath (outline.inset, makeOutlinePath (key, area.reduced (0.5f)));
            return outline;
        }

        // A key's outline dashed, for an empty slot: made the first time a slot of its size is drawn, in its look's dashes.
        const juce::Path& getDashes (const Outline& outline)
        {
            if (! outline.dashes.has_value())
            {
                const auto inside =
                    makeOutlinePath (outline.key, juce::Rectangle<float> (outline.key.width, outline.key.height).reduced (0.5f));
                const auto porcelainDashes = outline.key.look == Look::porcelain;
                const float lengths[] = { porcelainDashes ? Porcelain::slotDash : Slate::slotDash,
                                          porcelainDashes ? Porcelain::slotGap : Slate::slotGap };
                juce::Path dashes;
                juce::PathStrokeType (1.0f).createDashedStroke (dashes, inside, lengths, 2);
                outline.dashes = std::move (dashes);
            }

            return *outline.dashes;
        }

        //==============================================================================
        // A knob's body, lit from above: drawn once for its size, its scale, its place in its first pixel and its colours into a
        // picture, which a paint draws.
        struct KnobKey
        {
            float disc = 0.0f, drop = 0.0f, scale = 1.0f;
            juce::Point<float> phase {}; // where in its first pixel the disc begins, so that the picture lands on whole pixels
            bool enabled = true;
            Look look = Look::porcelain;
            juce::uint32 raised = 0, surface = 0, text = 0, background = 0;

            bool operator== (const KnobKey& other) const
            {
                return juce::exactlyEqual (disc, other.disc) && juce::exactlyEqual (drop, other.drop)
                       && juce::exactlyEqual (scale, other.scale) && juce::exactlyEqual (phase.x, other.phase.x)
                       && juce::exactlyEqual (phase.y, other.phase.y) && enabled == other.enabled && look == other.look
                       && raised == other.raised && surface == other.surface && text == other.text && background == other.background;
            }
        };

        struct KnobPicture
        {
            KnobKey key {};
            juce::Image image {};
            juce::uint64 used = 0;
        };

        //==============================================================================
        // A plate's shadow on the table, in nine pieces made once for a scale: its corners as they are, its edges stretched along
        // them, its middle none (the plate covers it, and nothing of the shadow is drawn inside the plate's outline). Cut from
        // the shadow of a plate just big enough that its edges run straight between its corners' pieces, so that a plate's
        // shadow costs the same to draw whatever its size, and nothing is made again as it moves or grows.
        struct ShadowKey
        {
            float scale = 1.0f, radius = 0.0f;

            bool operator== (const ShadowKey& other) const
            {
                return juce::exactlyEqual (scale, other.scale) && juce::exactlyEqual (radius, other.radius);
            }
        };

        struct Shadow
        {
            ShadowKey key {};
            std::array<juce::Image, 9> pieces {}; // by row then column: the top left corner, the top edge, the top right corner...
            juce::uint64 used = 0;
        };

        //==============================================================================
        // A part of a shape that is no shape Direct2D draws as it is (its foot, its crown, an empty slot's dashes), in its
        // colour, drawn once into a picture for its outline, its colour, the scale and its place within its first pixel of the
        // window (in quarters of a pixel), which a paint draws on the window's whole pixels: Direct2D makes a path into a
        // geometry afresh at every fill, and tessellates it.
        enum class Part
        {
            foot,
            crown,
            dashes
        };

        const juce::Path& getPartPath (const Outline& outline, Part part)
        {
            return part == Part::foot ? outline.foot : part == Part::crown ? outline.crown : getDashes (outline);
        }

        struct PartKey
        {
            OutlineKey outline {};
            Part part = Part::foot;
            juce::uint32 colour = 0;
            float scale = 1.0f;
            juce::Point<float> phase {};

            bool operator== (const PartKey& other) const
            {
                return outline == other.outline && part == other.part && colour == other.colour && juce::exactlyEqual (scale, other.scale)
                       && juce::exactlyEqual (phase.x, other.phase.x) && juce::exactlyEqual (phase.y, other.phase.y);
            }
        };

        struct PartPicture
        {
            PartKey key {};
            juce::Image image {};
            juce::Point<int> offset {}; // where its picture starts, in the screen's pixels from the shape's first
            juce::uint64 used = 0;
        };

        //==============================================================================
        // Slate's light: a soft spot of it, brightest in its middle, fading to nothing at its edge, as a mask (its strength at
        // each pixel) that a paint fills with the light's colour: a lamp's glow, a circle as wide as its mask, or a bloom behind
        // a lit face, an ellipse a pixel inside its mask, which is the face's size, so that all of it fades out inside the face.
        // Kept by its size in the screen's pixels, so that a face that grows by less than one finds its mask again, its kind,
        // its strength halfway and the scale, whatever its colour.
        struct GlowKey
        {
            int width = 0, height = 0; // its mask's size, in the screen's pixels
            float scale = 1.0f;        // the screen's pixels in one of the window's
            bool bloom = false;        // a bloom (an ellipse a pixel of the window inside its mask), else a glow (a circle)
            float middle = 0.0f;       // its strength halfway out (a bloom's) or at Slate::glowMiddleAt (a glow's)

            bool operator== (const GlowKey& other) const
            {
                return width == other.width && height == other.height && juce::exactlyEqual (scale, other.scale) && bloom == other.bloom
                       && juce::exactlyEqual (middle, other.middle);
            }
        };

        struct GlowPicture
        {
            GlowKey key {};
            juce::Image mask {};
            juce::uint64 used = 0;
        };

        //==============================================================================
        // What Porcelain and Slate keep (KeptKind): one keeper for the program, made at its first paint, deleted as JUCE shuts
        // down, before its leak detector counts what is left. Used on the message thread alone, as every paint is.
        class Kept final : private juce::DeletedAtShutdown
        {
        public:
            Kept()
            {
                outlines.limit = 256;
                knobs.limit = 64;
                shadows.limit = 4;
                glows.limit = 64;
                parts.limit = 256;
            }

            ~Kept() override { clearSingletonInstance(); }

            juce::uint64 now() { return ++clock; }

            KeptKind<Outline> outlines {};
            KeptKind<KnobPicture> knobs {};
            KeptKind<Shadow> shadows {};
            KeptKind<GlowPicture> glows {};
            KeptKind<PartPicture> parts {};

            JUCE_DECLARE_SINGLETON_SINGLETHREADED_INLINE (Kept, false)

        private:
            juce::uint64 clock = 0;
        };

        Kept& getKept()
        {
            JUCE_ASSERT_MESSAGE_THREAD
            return *Kept::getInstance();
        }

        // The outline of a shape this size.
        const Outline& getOutline (const OutlineKey& key)
        {
            auto& kept = getKept();
            return kept.outlines.find (key, kept.now(), [&key] { return makeOutline (key); });
        }

        // A key's outline: its corners as given, square where it joins a neighbour; round where it is round. Where it is drawn:
        // its area's top left; and where its outline is a plain rounded rectangle (its four corners round, one radius, no more
        // than half its shorter side) or an ellipse, that, which a paint draws as Direct2D's own shape (fillOutline()).
        struct Placed
        {
            const Outline& outline;
            juce::AffineTransform at {};
            juce::Rectangle<float> area {};
            // Its corners' radius; its shorter side over the most they may be (getCornerFit()).
            float corner = 0.0f, fit = 2.0f;
            bool plain = false, round = false;
            juce::Point<float> origin {}; // its component's top left in its window, which its parts' pictures land on (drawPart())
            // Filled and edged, where it is a plain rounded rectangle, from an outline that draws the same pixels moved by whole
            // pixels (getExactRoundedRect(): a switch's key, which rows scrolled by whole pixels carry), not as Direct2D's own
            // rounded rectangle. JUCE workaround 77 (docs/juce-workarounds.md)
            bool exact = false;
        };

        // How many of a shape's corners fit along its shorter side, the most they may be: two, where they would meet; in
        // Porcelain as many as a continuous corner as large did, which reached 1.53 radii along a side (softCornerReach), so
        // that a short key's corners are no rounder than they were (a quarter circle meets a continuous corner of its radius
        // halfway round, and lies within a tenth of a pixel of it at Porcelain's corners).
        float getCornerFit (Look look)
        {
            return look == Look::porcelain ? 2.0f * softCornerReach : 2.0f;
        }

        Placed place (const MaterialShape& shape, juce::Rectangle<float> bounds, float corner, Look look = Look::porcelain,
                      juce::Point<float> origin = {})
        {
            const auto& area = shape.area;
            const auto joined = shape.kind == MaterialShape::Kind::joined;
            // Its foot reaches a pixel below it, or less where its bounds end sooner, in quarters of a pixel and never past them:
            // a fader's thumb that moves keeps a few outlines, not one at every place.
            constexpr float footSteps = 4.0f;
            const auto room = std::clamp (bounds.getBottom() - area.getBottom(), 0.0f, 1.0f);
            const auto fit = getCornerFit (look);
            const OutlineKey key { .width = area.getWidth(),
                                   .height = area.getHeight(),
                                   .corner = std::min (corner, std::min (area.getWidth(), area.getHeight()) / fit),
                                   .round = shape.kind == MaterialShape::Kind::round,
                                   .joinedLeft = joined && shape.joinedLeft,
                                   .joinedRight = joined && shape.joinedRight,
                                   .footLimit = area.getHeight() + std::floor (room * footSteps) / footSteps,
                                   .look = look };
            return { .outline = getOutline (key),
                     .at = juce::AffineTransform::translation (area.getX(), area.getY()),
                     .area = area,
                     .corner = key.corner,
                     .fit = fit,
                     .plain = ! key.joinedLeft && ! key.joinedRight,
                     .round = key.round,
                     .origin = origin };
        }

        void fill (juce::Graphics& g, const juce::Path& path, const juce::AffineTransform& at, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillPath (path, at);
        }

        // A shape filled: as Direct2D's own ellipse or rounded rectangle where it is one, which Direct2D draws as it is (a path
        // it makes into a geometry afresh at every fill, and tessellates); else its kept path.
        void fillOutline (juce::Graphics& g, const Placed& placed, juce::Colour colour)
        {
            g.setColour (colour);

            if (placed.round)
                g.fillEllipse (placed.area);
            else if (placed.plain && placed.exact)
                g.fillPath (getExactRoundedRect (placed.area, placed.corner));
            else if (placed.plain)
                g.fillRoundedRectangle (placed.area, placed.corner);
            else
                g.fillPath (placed.outline.fill, placed.at);
        }

        // The line a pixel wide just inside a shape's edge, on its corners (Outline::inset), as fillOutline() fills it.
        void edgeOutline (juce::Graphics& g, const Placed& placed, juce::Colour colour)
        {
            g.setColour (colour);
            const auto inside = placed.area.reduced (0.5f);
            const auto corner = std::min (placed.corner, std::min (inside.getWidth(), inside.getHeight()) / placed.fit);

            if (placed.round)
                g.drawEllipse (inside, 1.0f);
            else if (placed.plain && placed.exact) // the band the stroke below covers: its outer corner half a pixel rounder
                fillExactEdge (g, placed.area, corner + 0.5f, 1.0f, colour);
            else if (placed.plain)
                g.drawRoundedRectangle (inside, corner, 1.0f);
            else
                g.fillPath (placed.outline.inset, placed.at);
        }

        // The light along a shape's top, its first pixel down (Outline::top): where its top lies on a whole pixel, the shape filled
        // (fillOutline()) in the row it begins on, cut there.
        void fillTop (juce::Graphics& g, const Placed& placed, juce::Colour colour)
        {
            const auto top = placed.area.getY();

            if (! placed.plain || placed.round || ! juce::exactlyEqual (top, std::floor (top)) || placed.area.getHeight() < 2.0f)
            {
                fill (g, placed.outline.top, placed.at, colour);
                return;
            }

            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (placed.area.getSmallestIntegerContainer().withHeight (1));
            fillOutline (g, placed, colour);
        }

        PartPicture makePartPicture (const Outline& outline, const PartKey& key)
        {
            // Its bounds in the screen's pixels, from the whole pixel the shape starts in, a pixel round them for its edges.
            const auto& path = getPartPath (outline, key.part);
            const auto bounds = path.getBounds();
            const auto x = (int) std::floor (bounds.getX() * key.scale + key.phase.x) - 1;
            const auto y = (int) std::floor (bounds.getY() * key.scale + key.phase.y) - 1;
            const auto right = (int) std::ceil (bounds.getRight() * key.scale + key.phase.x) + 1;
            const auto bottom = (int) std::ceil (bounds.getBottom() * key.scale + key.phase.y) + 1;
            PartPicture picture { .key = key, .offset = { x, y } };

            if (path.isEmpty() || right <= x || bottom <= y)
                return picture;

            juce::Image image (juce::Image::ARGB, right - x, bottom - y, true, juce::SoftwareImageType());

            {
                juce::Graphics g (image);
                g.setColour (juce::Colour (key.colour));
                g.fillPath (path, juce::AffineTransform::scale (key.scale).translated (key.phase.x - (float) x, key.phase.y - (float) y));
            }

            picture.image = juce::NativeImageType().convert (image);
            return picture;
        }

        // A shape's foot, its crown or its dashes in a colour, as its picture (PartKey), on the screen's whole pixels.
        void drawPart (juce::Graphics& g, const Placed& placed, Part part, juce::Colour colour)
        {
            const auto& path = getPartPath (placed.outline, part);

            if (path.isEmpty() || colour.isTransparent())
                return;

            // Where its shape starts in its window's pixels, by its component's place in the window (Placed::origin), as JUCE's
            // Graphics doesn't say where its origin lies in them, which at 125 % and 150 % isn't on a whole one: the whole pixel
            // it starts in, and its place within it in quarters of a pixel, so that a thumb that moves keeps a few pictures, not
            // one at every place. Drawn there, the picture lands on whole pixels of the window. JUCE workaround W75
            // (docs/juce-workarounds.md).
            constexpr float steps = 4.0f;
            const auto scale = std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
            const auto at = (placed.origin + placed.area.getTopLeft()) * scale;
            // Rounded to the nearest quarter, a pixel on where it rounds up to the next whole one: within an eighth of a pixel of
            // its place, which a shade or a dash a pixel wide doesn't show, and at most four places a side at any scale, which a
            // view scrolled at an odd one walks through (finer steps make sixteen at 1.5625: one kind could fill the pictures).
            const auto whole = juce::Point<float> (std::floor (at.x * steps + 0.5f), std::floor (at.y * steps + 0.5f)) / steps;
            const auto first = juce::Point<float> (std::floor (whole.x), std::floor (whole.y));
            const auto phase = whole - first;
            const PartKey key { .outline = placed.outline.key, .part = part, .colour = colour.getARGB(), .scale = scale, .phase = phase };
            auto& kept = getKept();
            const auto& picture = kept.parts.find (key, kept.now(), [&] { return makePartPicture (placed.outline, key); });

            if (picture.image.isValid())
                g.drawImageTransformed (picture.image, juce::AffineTransform::translation (first.x + (float) picture.offset.x,
                                                                                           first.y + (float) picture.offset.y)
                                                           .scaled (1.0f / scale)
                                                           .translated (-placed.origin));
        }

        // A focus outline twice as wide (ButtonTint::focusWide) just inside a shape's outline: two lines a pixel wide, the
        // second a pixel inside the first, its corners a pixel less round, so that both keep one centre.
        void drawWideFocus (juce::Graphics& g, const Palette& p, const MaterialShape& shape, float corner, Look look)
        {
            for (auto inset = 0.0f; inset < ButtonTint::focusWide; inset += 1.0f)
                edgeOutline (g, place (shape.withArea (shape.area.reduced (inset)), shape.area, std::max (0.0f, corner - inset), look),
                             p.focus);
        }

        //==============================================================================
        // A knob's body and a fader's thumb, raised and lit from above, by a look's numbers (Porcelain's group, Slate's).
        struct RaisedRecipe
        {
            float shadeDark = 0.0f, shadeLight = 0.0f;               // the shade at its foot
            float topDark = 0.0f, footDark = 0.0f, footLight = 0.0f; // a knob's face from its top to its foot, toward the text
            float lightDark = 0.0f, lightLight = 0.0f;               // the light along its top
            float edgeLight = 0.0f;                                  // a knob's edge in the light mode
            float flatDark = 0.0f, flatLight = 0.0f;                 // a knob that can't be turned, flat: toward the text
            float dropShare = 0.0f, dropMost = 0.0f;                 // how far a knob's shade drops: a share of its groove, at most
            float thumbDark = 0.0f, thumbLight = 0.0f, thumbEdgeLight = 0.0f; // a thumb's face, its light, its edge in the light
            float thumbCorner = 0.0f, thumbFocusInset = 0.0f;                 // a thumb's corners, its focus's second line
            Look look = Look::porcelain;
            bool darkFoot = true; // a thumb's foot's shade in the dark mode too (Slate's stone key), else in the light alone
        };

        juce::Image makeKnobPicture (const Palette& p, const KnobKey& key, const RaisedRecipe& recipe)
        {
            // Room around a knob's disc in its picture: its shade below it, and a pixel.
            const auto margin = recipe.dropMost + 1.0f;
            const auto side = std::max (1, (int) std::ceil ((key.disc + margin) * 2.0f * key.scale) + 1);
            juce::Image image (juce::Image::ARGB, side, side, true);
            juce::Graphics g (image);
            g.addTransform (juce::AffineTransform::scale (key.scale));

            const auto light = isLight (p);
            const auto body = juce::Rectangle<float> (key.disc * 2.0f, key.disc * 2.0f).translated (margin, margin) + key.phase / key.scale;
            juce::Path disc;
            disc.addEllipse (body);

            if (! key.enabled) // one that can't be turned doesn't stand up: flat, with no light on it
            {
                g.setColour (light ? p.surface.interpolatedWith (p.text, recipe.flatLight)
                                   : p.surfaceRaised.interpolatedWith (p.text, recipe.flatDark));
                g.fillPath (disc);
            }
            else
            {
                g.setColour (juce::Colours::black.withAlpha (light ? recipe.shadeLight : recipe.shadeDark));
                g.fillPath (disc, juce::AffineTransform::translation (0.0f, key.drop));
                const auto top = light ? juce::Colours::white : p.surfaceRaised.interpolatedWith (p.text, recipe.topDark);
                const auto bottom = light ? p.surface.interpolatedWith (p.text, recipe.footLight)
                                          : p.surfaceRaised.interpolatedWith (p.text, recipe.footDark);
                g.setGradientFill (
                    juce::ColourGradient (top, body.getCentreX(), body.getY(), bottom, body.getCentreX(), body.getBottom(), false));
                g.fillPath (disc);

                juce::Graphics::ScopedSaveState state (g);
                g.reduceClipRegion (disc);
                g.setColour (juce::Colours::white.withAlpha (light ? recipe.lightLight : recipe.lightDark));
                g.fillRect (body.withHeight (1.0f));
            }

            if (light)
            {
                g.setColour (juce::Colours::black.withAlpha (recipe.edgeLight));
                g.drawEllipse (body.reduced (0.5f), 1.0f);
            }

            return image;
        }

        void drawRaisedKnob (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob, const RaisedRecipe& recipe, Look look)
        {
            if (knob.disc <= 0.0f)
                return;

            // Its foot's shade inside the groove, never in the arcs' lane: a share of the groove down, and no further than a
            // pixel.
            const auto margin = recipe.dropMost + 1.0f;
            const auto groove = knob.arc - knob.line / 2.0f - knob.disc;
            const auto drop = std::clamp (groove * recipe.dropShare, 0.0f, recipe.dropMost);
            const auto scale = std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
            // Drawn on whole pixels of its window at the window's scale: where it goes in them, the whole pixel it starts in, and
            // its place within that pixel in the picture. JUCE's Graphics doesn't say where its origin lies in its window's
            // pixels, which at 125 % and 150 % isn't on a whole one: the knob's place in its window does. JUCE workaround W75
            // (docs/juce-workarounds.md).
            const auto at = (knob.origin + knob.centre - juce::Point<float> (knob.disc + margin, knob.disc + margin)) * scale;
            const auto whole = juce::Point<float> (std::floor (at.x), std::floor (at.y));
            const KnobKey key { .disc = knob.disc,
                                .drop = drop,
                                .scale = scale,
                                .phase = at - whole,
                                .enabled = knob.state.enabled,
                                .look = look,
                                .raised = p.surfaceRaised.getARGB(),
                                .surface = p.surface.getARGB(),
                                .text = p.text.getARGB(),
                                .background = p.background.getARGB() };
            auto& kept = getKept();
            const auto& picture =
                kept.knobs.find (key, kept.now(), [&] { return KnobPicture { .key = key, .image = makeKnobPicture (p, key, recipe) }; });
            g.drawImageTransformed (picture.image, juce::AffineTransform::scale (1.0f / scale).translated (whole / scale - knob.origin));
        }

        // A fader's thumb, raised, lit from above: its shade at its foot (all that shows of a shade under its opaque face; in the
        // dark mode only where the look keeps it, as Porcelain's tiles stand apart by their tone there), its face, a line of
        // light along its top, its edge in the light; with the keyboard's focus, its edge the focus's, twice as wide: a second
        // line inside the first, with one centre.
        void drawRaisedThumb (juce::Graphics& g, const Palette& p, const KeySpec& key, const RaisedRecipe& recipe)
        {
            const auto light = isLight (p);
            const auto placed = place (key.shape, key.bounds, recipe.thumbCorner, recipe.look, key.origin);

            if (light || recipe.darkFoot)
                drawPart (g, placed, Part::foot, juce::Colours::black.withAlpha (light ? recipe.shadeLight : recipe.shadeDark));

            fillOutline (g, placed, light ? juce::Colours::white : p.surfaceRaised.interpolatedWith (p.text, recipe.thumbDark));
            fillTop (g, placed,
                     juce::Colours::white.withAlpha (std::min (1.0f, (light ? recipe.lightLight : recipe.lightDark) * recipe.thumbLight)));

            if (key.state.focused)
            {
                const auto inner = place (key.shape.withArea (key.shape.area.reduced (recipe.thumbFocusInset)), key.bounds,
                                          std::max (0.0f, recipe.thumbCorner - recipe.thumbFocusInset), recipe.look);
                edgeOutline (g, placed, p.focus);
                edgeOutline (g, inner, p.focus);
            }
            else if (light)
                edgeOutline (g, placed, juce::Colours::black.withAlpha (recipe.thumbEdgeLight));
        }
    } // namespace kept

    //==============================================================================
    // Porcelain (the Porcelain group of the design tokens), as the look's trial approved it (Porcelain 4).
    namespace porcelain
    {
        using namespace kept;

        // The grey table the plates lie on: a step from them toward mid-grey, lighter than they are in the dark, darker in the light.
        juce::Colour getTable (const Palette& p)
        {
            return p.surface.interpolatedWith (p.text, Porcelain::table);
        }

        juce::Colour getGlaze (const Palette& p, juce::Colour colour)
        {
            return colour.withAlpha (isLight (p) ? Porcelain::glazeLight : Porcelain::glazeDark);
        }

        // The veil of what is under the pointer (held down: deeper).
        juce::Colour getVeil (const Palette& p, bool down, float alpha = 1.0f)
        {
            return p.text.withAlpha ((down ? Porcelain::veilDown : Porcelain::veilOver) * alpha);
        }

        // A field: a translucent shade of what it sits on.
        juce::Colour getFieldShade (const Palette& p, float alpha = 1.0f)
        {
            return juce::Colours::black.withAlpha ((isLight (p) ? Porcelain::fieldLight : Porcelain::fieldDark) * alpha);
        }

        // A knob's body and a fader's thumb, raised.
        constexpr RaisedRecipe raised { .shadeDark = Porcelain::knobShadeDark,
                                        .shadeLight = Porcelain::knobShadeLight,
                                        .topDark = Porcelain::knobTopDark,
                                        .footDark = Porcelain::knobFootDark,
                                        .footLight = Porcelain::knobFootLight,
                                        .lightDark = Porcelain::knobLightDark,
                                        .lightLight = Porcelain::knobLightLight,
                                        .edgeLight = Porcelain::knobEdgeLight,
                                        .flatDark = Porcelain::knobFlatDark,
                                        .flatLight = Porcelain::knobFlatLight,
                                        .dropShare = Porcelain::knobDropShare,
                                        .dropMost = Porcelain::knobDropMost,
                                        .thumbDark = Porcelain::thumbDark,
                                        .thumbLight = Porcelain::thumbLight,
                                        .thumbEdgeLight = Porcelain::thumbEdgeLight,
                                        .thumbCorner = Porcelain::thumbCorner,
                                        .thumbFocusInset = Porcelain::thumbFocusInset,
                                        .look = Look::porcelain,
                                        .darkFoot = false };

        // The keyboard's focus: an outline just inside the bounds, its corners as given (a tile's: Porcelain::focusCornerGrowth
        // rounder than the tile's inside it, one centre for both).
        void drawFocus (juce::Graphics& g, const Palette& p, const KeySpec& key, float corner)
        {
            edgeOutline (g, place (key.shape.withArea (key.bounds), key.bounds, corner), p.focus);
        }

        // On: the glaze in its colour (the colour translucent), its rim a pixel inside its edge, 3:1 from what is off.
        void drawGlaze (juce::Graphics& g, const Palette& p, const Placed& placed, juce::Colour colour, float alpha)
        {
            fillOutline (g, placed, getGlaze (p, colour).withMultipliedAlpha (alpha));
            edgeOutline (g, placed, colour.withMultipliedAlpha (Porcelain::glazeRim * alpha));
        }

        // A mark etched into the plate: nothing at rest, a veil under the pointer, the glaze while on.
        void drawEtched (juce::Graphics& g, const Palette& p, const Placed& placed, std::optional<juce::Colour> on, bool hot, bool down,
                         float alpha)
        {
            if (on.has_value())
                drawGlaze (g, p, placed, *on, alpha);

            if (hot || down)
                fillOutline (g, placed, getVeil (p, down, alpha));
        }

        // A tile laid on the plate: flat, translucent white so that the plate's tone shows through; in the light mode its
        // thickness a pixel of shade at its foot, in the dark (where a shade under it read as a hard black lip, and tone alone
        // parts it from the plate, as it parts the plates) a crown, light catching the inside of its upper half; neither while
        // held down. While on, the glaze over it.
        void drawTile (juce::Graphics& g, const Palette& p, const Placed& placed, std::optional<juce::Colour> on, bool hot, bool down,
                       float alpha)
        {
            const auto light = isLight (p);

            if (light && ! down)
                drawPart (g, placed, Part::foot, juce::Colours::black.withAlpha (Porcelain::footLight * alpha));

            const auto white =
                light ? (hot ? Porcelain::tileLightOver : Porcelain::tileLight) : (hot ? Porcelain::tileDarkOver : Porcelain::tileDark);
            fillOutline (g, placed, juce::Colours::white.withAlpha (white * alpha));

            if (! light && ! down)
                drawPart (g, placed, Part::crown, juce::Colours::white.withAlpha (Porcelain::crownDark * alpha));

            if (light) // its edge, so that a white tile shows on a white plate
                edgeOutline (g, placed, juce::Colours::black.withAlpha (Porcelain::tileEdgeLight * alpha));

            if (on.has_value())
                drawGlaze (g, p, placed, *on, alpha);

            if (down)
                fillOutline (g, placed, juce::Colours::black.withAlpha ((light ? Porcelain::pressLight : Porcelain::pressDark) * alpha));
        }

        // A key that changes the music: a tile; one filled in its colour (the main button, an accented one) that colour on the
        // tile; on, the glaze of its on colour; what adds, an empty slot; an icon that opens something, etched.
        void drawButton (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            const auto& state = key.state;
            const auto shape = classic::getFocusedFill (key);
            const auto placed = place (shape, key.bounds, Porcelain::tileCorner, Look::porcelain, key.origin);
            const auto hot = state.enabled && state.over, down = state.enabled && state.down;
            const auto joined = key.shape.kind == MaterialShape::Kind::joined && (key.shape.joinedLeft || key.shape.joinedRight);
            const auto on = state.on && ! key.accented;
            const auto onColour = key.lit || key.fill.isTransparent() ? p.switchedOnEdge : key.fill;

            if (key.intent == ButtonIntent::add)
            {
                drawPart (g, placed, Part::dashes, p.textMuted.withMultipliedAlpha (Porcelain::slot * state.alpha));
                drawEtched (g, p, placed, std::nullopt, hot, down, 1.0f);
            }
            else if (key.intent == ButtonIntent::open && key.legend == KeyLegend::icon && ! joined)
                drawEtched (g, p, placed, on ? std::optional (onColour) : std::nullopt, hot, down, state.alpha);
            else
            {
                drawTile (g, p, placed, on ? std::optional (onColour) : std::nullopt, hot, down, state.alpha);

                // Filled in its colour whatever its state: the main button, as Classic's, one that asks for attention, an
                // accented one. One in the raised surface (a dialog's other buttons) is the tile itself: Porcelain's raised surface.
                if (key.accented || (! state.on && ! key.lit && ! key.fill.isTransparent() && key.fill != p.surfaceRaised))
                {
                    auto colour = (key.accented ? p.accent : key.fill).withMultipliedAlpha (state.alpha);

                    if (hot || down)
                        colour = down ? colour.darker (Porcelain::fillDown) : colour.brighter (Porcelain::fillOver);

                    fillOutline (g, placed, colour);

                    if (key.shape.joinedLeft) // Commit and its menu: the line between them
                    {
                        g.setColour (key.joinLine);
                        g.fillRect (shape.area.withWidth (1.0f).reduced (0.0f, (float) Space::xs));
                    }
                }
            }

            if (state.focused)
                drawFocus (g, p, key, Porcelain::tileCorner + Porcelain::focusCornerGrowth);
        }

        void drawKey (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            const auto& state = key.state;

            switch (key.face)
            {
                case KeyFace::button:
                    drawButton (g, p, key);
                    return;

                case KeyFace::quiet:
                case KeyFace::toolbar:
                {
                    // The workspace's tools, a panel's buttons: etched into the plate, the glaze while on (in the accent where
                    // the key has no colour of its own, or is a switch), filled in the accent while accented. One joined to a
                    // neighbour is a tile, as the buttons beside it.
                    const auto joined = key.shape.kind == MaterialShape::Kind::joined && (key.shape.joinedLeft || key.shape.joinedRight);

                    if (joined)
                    {
                        drawButton (g, p, key);
                        return;
                    }

                    // While it has the keyboard focus, all of it inside the focus outline, as a tile is: the glaze's rim lies
                    // on its outline, where the focus would be drawn over it in its colour (the same in the light mode). Its
                    // corners a tile's, or the place's where larger: a key in a corner of its panel's card, concentric with it.
                    const auto corner = std::max (Porcelain::tileCorner, key.shape.corner);
                    const auto placed = place (classic::getFocusedFill (key), key.bounds, corner);
                    const auto onColour = key.lit || key.fill.isTransparent() ? p.accent : key.fill;

                    if (key.accented)
                        fillOutline (g, placed, p.accent.withMultipliedAlpha (state.alpha));

                    drawEtched (g, p, placed, state.on && ! key.accented ? std::optional (onColour) : std::nullopt,
                                state.enabled && state.over, state.enabled && state.down, state.alpha);

                    if (state.focused)
                        drawFocus (g, p, key, corner + Porcelain::focusCornerGrowth);

                    return;
                }

                case KeyFace::choiceOption:
                {
                    // The chip in its frame's corners: the glaze of the group's colour while chosen, with its rim; the veil under
                    // the pointer; all of it inside the focus outline while it has the keyboard, as Classic's.
                    const auto chip = classic::getFocusedFill (key);

                    if (key.lit)
                    {
                        const auto colour = key.litEdge.value_or (p.switchedOnEdge);
                        g.setColour (getGlaze (p, colour).withMultipliedAlpha (state.alpha));
                        chip.fill (g);
                        g.setColour (colour.withMultipliedAlpha (Porcelain::glazeRim * state.alpha));
                        chip.withArea (chip.area.reduced (0.5f)).stroke (g, 1.0f);
                    }

                    if (state.over || state.down)
                    {
                        g.setColour (getVeil (p, state.down, state.alpha));
                        chip.fill (g);
                    }

                    if (state.focused)
                        classic::drawFocus (g, p, key);

                    return;
                }

                case KeyFace::filterChip:
                {
                    // Its edge as Classic's (it says set or not); the glaze of its tint while set, the veil under the pointer;
                    // all of it inside the focus outline while it has the keyboard, as Classic's.
                    const auto chip = classic::getFocusedFill (key);

                    if (state.on)
                    {
                        g.setColour (getGlaze (p, key.mark.withAlpha (1.0f)));
                        chip.fill (g);
                    }

                    if (state.over || state.down)
                    {
                        g.setColour (getVeil (p, state.down));
                        chip.fill (g);
                    }

                    g.setColour (key.edge);
                    chip.stroke (g, 1.0f);

                    if (state.focused)
                    {
                        g.setColour (p.focus);
                        key.shape.stroke (g, 1.0f);
                    }

                    return;
                }

                case KeyFace::lampHolder:
                    // The veil under the pointer, as an etched mark's.
                    if (state.over || state.down)
                    {
                        g.setColour (getVeil (p, state.down));
                        key.shape.fill (g);
                    }

                    if (state.focused)
                        classic::drawFocus (g, p, key);

                    return;

                case KeyFace::thumb:
                    drawRaisedThumb (g, p, key, raised);
                    return;

                case KeyFace::tickBox:
                case KeyFace::radio:
                {
                    // A small field: its inset shade, as a field's (getFieldShade()), a tick box's corners a field's scaled to its
                    // size, a radio round; its edge every look's one border (ButtonTint::markEdge, the place's
                    // colour), a pixel inside its outline; chosen, a radio's dot, as Classic's. At the state's alpha (1: the
                    // look and feel draws a disabled one whole, as one layer).
                    const auto corner = Porcelain::tileCorner * key.shape.area.getHeight() / (float) controlHeight;
                    const auto placed = place (key.shape, key.bounds, corner);
                    fillOutline (g, placed, getFieldShade (p, state.alpha));
                    edgeOutline (g, placed, key.edge.withMultipliedAlpha (state.alpha));

                    if (key.face == KeyFace::radio && state.on)
                    {
                        const auto& box = key.shape.area;
                        g.setColour (key.mark.withMultipliedAlpha (state.alpha));
                        g.fillEllipse (
                            box.withSizeKeepingCentre (box.getWidth() * ChoiceTint::radioDot, box.getHeight() * ChoiceTint::radioDot));
                    }

                    return;
                }

                case KeyFace::displayPart:
                    // The display's text on its well, as Classic's.
                    classic::drawKey (g, p, key);
                    return;
            }
        }

        // How far a plate's shadow reaches outside it: its far shadow's softness and drop, and a pixel.
        int getShadowMargin()
        {
            return (int) std::ceil (Porcelain::shadowFarRadius + Porcelain::shadowFarDrop) + 1;
        }

        // How far into a plate its corner's piece of shadow reaches (its continuous corner, the softness and the drop of its
        // shadows, and a pixel): beyond it, along its edges, the shadow is the same all the way.
        int getShadowCorner()
        {
            return (int) std::ceil (Porcelain::plateRadius * softCornerReach
                                    + std::max (Porcelain::shadowFarRadius, Porcelain::shadowNearRadius)
                                    + std::max (Porcelain::shadowFarDrop, Porcelain::shadowNearDrop))
                   + 1;
        }

        Shadow makeShadow (const ShadowKey& key)
        {
            // A plate of the corners' size either side of a short straight edge, its columns and rows cut at its corners' pieces
            // and that edge's ends. Drawn by JUCE's software renderer, the same on every platform, in the shadow's colour (black,
            // as strong as it is), then made the platform's own kind of picture once, which a paint draws as it is, without
            // converting it: a picture of the shadow's strength alone, filled in its colour, Direct2D draws through a layer it
            // pushes for each.
            constexpr float edge = 8.0f; // the straight edge's length in the pieces: whole pixels at every scale up to 8
            Shadow shadow { .key = key };
            const auto margin = (float) getShadowMargin(), corner = (float) getShadowCorner();
            const auto plate = juce::Rectangle<float> (margin, margin, 2.0f * corner + edge, 2.0f * corner + edge);
            const float cuts[] = { 0.0f, margin + corner, margin + corner + edge, 2.0f * (margin + corner) + edge };
            juce::Path outline, outside;
            addSoftRect (outline, plate, key.radius);
            outside.addRectangle (plate.expanded (margin));
            addSoftRect (outside, plate, key.radius);
            outside.setUsingNonZeroWinding (false);

            for (int row = 0; row < 3; ++row)
            {
                for (int column = 0; column < 3; ++column)
                {
                    if (row == 1 && column == 1)
                        continue; // its middle: inside the plate, where none of it is drawn

                    const auto x = juce::roundToInt (cuts[column] * key.scale), y = juce::roundToInt (cuts[row] * key.scale);
                    const auto width = std::max (1, juce::roundToInt (cuts[column + 1] * key.scale) - x);
                    const auto height = std::max (1, juce::roundToInt (cuts[row + 1] * key.scale) - y);
                    juce::Image piece (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());

                    {
                        juce::Graphics g (piece);
                        g.addTransform (juce::AffineTransform::scale (key.scale).translated ((float) -x, (float) -y));
                        g.reduceClipRegion (outside);
                        juce::DropShadow (juce::Colours::black.withAlpha (Porcelain::shadowFar),
                                          juce::roundToInt (Porcelain::shadowFarRadius), { 0, juce::roundToInt (Porcelain::shadowFarDrop) })
                            .drawForPath (g, outline);
                        juce::DropShadow (juce::Colours::black.withAlpha (Porcelain::shadowNear),
                                          juce::roundToInt (Porcelain::shadowNearRadius),
                                          { 0, juce::roundToInt (Porcelain::shadowNearDrop) })
                            .drawForPath (g, outline);
                    }

                    shadow.pieces[(size_t) (row * 3 + column)] = juce::NativeImageType().convert (piece);
                }
            }

            return shadow;
        }

        // A plate's shadow on the table around its area, from the pieces kept for the scale it is drawn at: nothing where all the
        // clip lies inside the plate (a meter's or the playhead's repaint inside a card), where none of it shows.
        void drawShadow (juce::Graphics& g, juce::Rectangle<float> plate)
        {
            if (plate.reduced (Porcelain::plateRadius * softCornerReach).contains (g.getClipBounds().toFloat()))
                return;

            auto& kept = getKept();
            const ShadowKey key { .scale = std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor()),
                                  .radius = Porcelain::plateRadius };
            const auto& shadow = kept.shadows.find (key, kept.now(), [&key] { return makeShadow (key); });

            // Where its pieces go: its corners as big as made, its edges between them. A plate narrower or shorter than two
            // corners (the activity bar's card) has no edge between them there: each corner is drawn whole, cut off at the plate's
            // middle, where the other one meets it.
            const auto margin = (float) getShadowMargin(), corner = (float) getShadowCorner();
            const float xs[] = { plate.getX() - margin, plate.getX() + corner, plate.getRight() - corner, plate.getRight() + margin };
            const float ys[] = { plate.getY() - margin, plate.getY() + corner, plate.getBottom() - corner, plate.getBottom() + margin };
            const auto narrow = xs[1] > xs[2], low = ys[1] > ys[2];
            const auto middle = plate.getCentre().roundToInt();
            g.setOpacity (1.0f);

            for (int row = 0; row < 3; ++row)
            {
                for (int column = 0; column < 3; ++column)
                {
                    const auto& piece = shadow.pieces[(size_t) (row * 3 + column)];
                    const auto area = juce::Rectangle<float>::leftTopRightBottom (xs[column], ys[row], xs[column + 1], ys[row + 1]);

                    if (piece.isNull() || area.getWidth() <= 0.0f || area.getHeight() <= 0.0f)
                        continue;

                    // Where its corners meet, the half of the plate's surround this piece covers.
                    auto shown = area.getSmallestIntegerContainer();

                    if (narrow)
                        shown = column == 0 ? shown.withRight (middle.x) : shown.withLeft (middle.x);

                    if (low)
                        shown = row == 0 ? shown.withBottom (middle.y) : shown.withTop (middle.y);

                    if (! g.clipRegionIntersects (shown))
                        continue;

                    const auto draw = [&]
                    {
                        g.drawImageTransformed (piece, juce::AffineTransform::scale (area.getWidth() / (float) piece.getWidth(),
                                                                                     area.getHeight() / (float) piece.getHeight())
                                                           .translated (area.getX(), area.getY()));
                    };

                    if (! narrow && ! low)
                    {
                        draw();
                        continue;
                    }

                    // Cut at the middle alone: the rest of the clip as it is, its outer sides not rounded in.
                    const juce::Graphics::ScopedSaveState state (g);
                    auto cut = g.getClipBounds();

                    if (narrow)
                        cut = column == 0 ? cut.withRight (middle.x) : cut.withLeft (middle.x);

                    if (low)
                        cut = row == 0 ? cut.withBottom (middle.y) : cut.withTop (middle.y);

                    if (g.reduceClipRegion (cut))
                        draw();
                }
            }
        }

        //==============================================================================
        void drawPlate (juce::Graphics& g, const Palette& p, const PlateSpec& plate)
        {
            switch (plate.kind)
            {
                case PlateKind::frame:
                    g.fillAll (getTable (p));
                    return;

                case PlateKind::panel:
                    // In the light mode, its shadow on the table (two, near and far); in the dark, none: tone alone parts the
                    // plates from the table.
                    if (isLight (p))
                        drawShadow (g, plate.area);

                    return;

                case PlateKind::panelRim:
                {
                    // Its corners, between its rectangle and its continuous corners, in the table's colour; no edge.
                    PlatePaths made;
                    auto& paths = plate.paths != nullptr ? *plate.paths : made;
                    const auto radius = getPanelCorner (Look::porcelain);

                    if (paths.look != Look::porcelain || ! isSameArea (paths.area, plate.area)
                        || ! juce::exactlyEqual (paths.radius, radius))
                    {
                        paths.look = Look::porcelain;
                        paths.area = plate.area;
                        paths.radius = radius;
                        paths.fill.clear();
                        paths.fill.addRectangle (plate.area);
                        addSoftRect (paths.fill, plate.area, radius);
                        paths.fill.setUsingNonZeroWinding (false);
                        paths.edge.clear();
                    }

                    g.setColour (getTable (p));
                    g.fillPath (paths.fill);

                    // In the light mode, its shadow over them, as round them: the shadow under the panel (PlateKind::panel) lay
                    // there too, and the panel hid it, which left each corner's table flat and edged by the card's straight
                    // sides. Round the card's own area (PlatePaths::card), as the shadow under it is, where a paint meets a
                    // corner.
                    if (isLight (p))
                    {
                        const auto reach = Porcelain::plateRadius * softCornerReach;
                        const auto& box = plate.area;
                        const juce::Rectangle<float> corners[] = {
                            box.withSize (reach, reach),
                            box.withLeft (box.getRight() - reach).withHeight (reach),
                            box.withTop (box.getBottom() - reach).withWidth (reach),
                            box.withLeft (box.getRight() - reach).withTop (box.getBottom() - reach),
                        };

                        if (std::any_of (std::begin (corners), std::end (corners), [&g] (const auto& corner)
                                         { return g.clipRegionIntersects (corner.getSmallestIntegerContainer()); }))
                        {
                            const juce::Graphics::ScopedSaveState state (g);
                            g.reduceClipRegion (paths.fill);
                            drawShadow (g, paths.card.isEmpty() ? plate.area : paths.card);
                        }
                    }

                    return;
                }

                case PlateKind::card:
                {
                    // A plate raised over the dimmed window: in the light mode the panels' shadow round it (near and far), in the
                    // dark none, tone alone parting it as it parts the panels; its body with the plates' continuous corners.
                    if (isLight (p))
                        drawShadow (g, plate.area);

                    juce::Path body;
                    addSoftRect (body, plate.area, Porcelain::plateRadius);
                    g.setColour (plate.fill);
                    g.fillPath (body);
                    return;
                }

                case PlateKind::cardHeader:
                    // On the card's plate, no band of its own, parted from its body by a hairline in the border colour.
                    g.setColour (p.border);
                    g.fillRect (plate.divider);
                    return;

                case PlateKind::cardEdge:
                    // No edge, as a panel's plate has none.
                    return;

                case PlateKind::ground:
                case PlateKind::column:
                    // A component's ground and a column inside a plate (no plate on a plate: a device's parts keep their lines),
                    // as Classic's.
                    classic::drawPlate (g, Look::porcelain, p, plate);
                    return;
            }
        }

        //==============================================================================
        void drawFieldBody (juce::Graphics& g, const Palette& p, const FieldSpec& field)
        {
            switch (field.kind)
            {
                case FieldKind::text:
                case FieldKind::number:
                case FieldKind::display:
                {
                    // A translucent shade of what it sits on, with a tile's corners, or the shape's where larger (a field in a
                    // corner of its panel's card, concentric with it).
                    if (field.fill.isTransparent())
                        return;

                    const auto placed = place (field.shape, field.bounds, std::max (Porcelain::tileCorner, field.shape.corner));
                    fillOutline (g, placed, getFieldShade (p, field.state.enabled ? 1.0f : ButtonTint::disabledAlpha));
                    return;
                }

                case FieldKind::search:
                {
                    // A field: its shade, the wash under the pointer over it.
                    const auto placed = place (field.shape.withArea (field.bounds), field.bounds, Porcelain::tileCorner);
                    fillOutline (g, placed, getFieldShade (p));

                    if (! field.fill.isTransparent())
                        fillOutline (g, placed, field.fill);

                    return;
                }

                case FieldKind::list:
                {
                    // A list to pick from is a tile, its foot inside its bounds.
                    const auto area = field.shape.area.reduced (0.0f, 0.5f).withTrimmedBottom (0.5f);
                    const auto placed =
                        place (field.shape.withArea (area), field.bounds, Porcelain::tileCorner, Look::porcelain, field.origin);
                    drawTile (g, p, placed, std::nullopt, field.state.enabled && field.state.over, false, field.state.alpha);
                    return;
                }

                case FieldKind::group:
                case FieldKind::meter:
                    classic::drawFieldBody (g, field);
                    return;
            }
        }

        void drawFieldEdge (juce::Graphics& g, const FieldSpec& field)
        {
            switch (field.kind)
            {
                case FieldKind::text:
                case FieldKind::number:
                case FieldKind::display:
                case FieldKind::list:
                case FieldKind::search:
                {
                    // Edged only while it has the keyboard (its edge then the focus's), as a field set in has no rim.
                    if (! field.state.focused || field.edge.isTransparent())
                        return;

                    const auto shape = field.kind == FieldKind::search ? field.shape.withArea (field.bounds) : field.shape;
                    const auto placed = place (shape, field.bounds, std::max (Porcelain::tileCorner, field.shape.corner));
                    edgeOutline (g, placed, field.edge.withMultipliedAlpha (field.state.alpha));
                    return;
                }

                case FieldKind::group:
                case FieldKind::meter:
                    classic::drawFieldEdge (g, field);
                    return;
            }
        }

        void drawKnobBody (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob)
        {
            drawRaisedKnob (g, p, knob, raised, Look::porcelain);
        }
    } // namespace porcelain

    //==============================================================================
    // Slate (the Slate group of the design tokens): cut slate, matte, for what stays still, parted by scored lines; a honed key of
    // lighter slate for what changes the music; marks engraved into the slate for the workspace; what is on lit from within, in
    // amber (the switch's edge, the accent) or its own colour; fern (the playing colour) for the empty slots and the lamps of
    // what plays. Its shapes are cut square, with their own small plain corners, kept as Porcelain's are (getOutline()); its
    // blooms and glows are masks kept by their size and scale (GlowKey).
    namespace slate
    {
        using namespace kept;

        // The veil of what is under the pointer, on an engraved mark (held down: deeper).
        juce::Colour getVeil (const Palette& p, bool down, float alpha = 1.0f)
        {
            return p.text.withAlpha ((down ? Slate::veilDown : Slate::veilOver) * alpha);
        }

        // A bed cut into the slate: a darker shade of what it sits on.
        juce::Colour getBed (const Palette& p, float alpha = 1.0f)
        {
            return juce::Colours::black.withAlpha ((isLight (p) ? Slate::bedLight : Slate::bedDark) * alpha);
        }

        // A shape's outline in Slate: cut square, its corners its own (small and plain), square where it joins a neighbour.
        Placed cut (const MaterialShape& shape, juce::Rectangle<float> bounds, juce::Point<float> origin = {})
        {
            return place (shape, bounds, shape.corner, Look::slate, origin);
        }

        // A colour at the alpha whose line over a surface reads with the contrast given, found by halving (WCAG's ratio grows
        // with the alpha): a finer grid line (getGridInk()), an empty slot at rest. The last few are kept, so that a paint finds
        // its colours without the search.
        juce::Colour getFadedInk (juce::Colour surface, juce::Colour colour, double contrast)
        {
            struct FadedInk
            {
                juce::uint32 surface = 0, colour = 0;
                double contrast = 0.0;
                juce::Colour ink {};
            };

            JUCE_ASSERT_MESSAGE_THREAD
            static std::array<FadedInk, 12> faded {};
            static std::size_t next = 0;

            for (const auto& ink : faded)
                if (ink.surface == surface.getARGB() && ink.colour == colour.getARGB() && juce::exactlyEqual (ink.contrast, contrast))
                    return ink.ink;

            auto low = 0.0f, high = colour.getFloatAlpha();

            for (int i = 0; i < 20; ++i)
            {
                const auto middle = (low + high) / 2.0f;

                if (getContrastRatio (surface.overlaidWith (colour.withAlpha (middle)), surface) < contrast)
                    low = middle;
                else
                    high = middle;
            }

            auto& made = faded[next];
            next = (next + 1) % faded.size();
            made = { .surface = surface.getARGB(), .colour = colour.getARGB(), .contrast = contrast, .ink = colour.withAlpha (high) };
            return made.ink;
        }

        float getScale (juce::Graphics& g)
        {
            return std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        }

        // A soft spot of light's mask (GlowKey), in the screen's pixels: its strength 1 in its middle, middle halfway out (a
        // bloom's) or at Slate::glowMiddleAt (a glow's), none at its edge. A bloom is an ellipse a pixel of the window inside its
        // mask, as the face's rim is, so that it has faded to nothing inside the face wherever its pixels fall, and no clip cuts
        // it while it still shows (an ellipse inside the face's box lies inside its rounded or round outline too). Drawn by
        // JUCE's software renderer, then made the platform's own kind of picture once, as a shadow's pieces are.
        juce::Image makeGlowMask (const GlowKey& key)
        {
            juce::Image mask (juce::Image::SingleChannel, std::max (1, key.width), std::max (1, key.height), true,
                              juce::SoftwareImageType());
            const auto area = mask.getBounds().toFloat();
            const auto spot = key.bloom ? area.reduced (key.scale) : area;

            if (spot.getWidth() > 0.0f && spot.getHeight() > 0.0f)
            {
                juce::Graphics g (mask);
                const auto centre = area.getCentre();
                const auto reach = spot.getWidth() / 2.0f;
                g.addTransform (juce::AffineTransform::scale (1.0f, spot.getHeight() / spot.getWidth(), centre.x, centre.y));
                juce::ColourGradient gradient (juce::Colours::white, centre.x, centre.y, juce::Colours::transparentWhite, centre.x + reach,
                                               centre.y, true);
                gradient.addColour (key.bloom ? 0.5 : (double) Slate::glowMiddleAt, juce::Colours::white.withAlpha (key.middle));
                g.setGradientFill (gradient);
                g.fillEllipse (juce::Rectangle<float> (reach * 2.0f, reach * 2.0f).withCentre (centre));
            }

            return juce::NativeImageType().convert (mask);
        }

        // The mask of a spot of light this size, made the first time it is drawn.
        const GlowPicture& getGlow (const GlowKey& key)
        {
            auto& kept = getKept();
            return kept.glows.find (key, kept.now(), [&key] { return GlowPicture { .key = key, .mask = makeGlowMask (key) }; });
        }

        // A spot of light drawn in its colour at its strength (the colour's alpha), its middle at a place.
        void drawMask (juce::Graphics& g, const GlowPicture& glow, juce::Point<float> centre, juce::Colour colour)
        {
            const auto scale = glow.key.scale;
            const auto at = centre - juce::Point ((float) glow.key.width, (float) glow.key.height) / (2.0f * scale);
            g.setColour (colour);
            g.drawImageTransformed (glow.mask, juce::AffineTransform::scale (1.0f / scale).translated (at), true);
        }

        // A lit lamp's glow: light spreading from its middle in its colour, fading to nothing a pixel inside the bounds it may
        // draw in (as it is drawn between pixels); its reach in halves of the screen's pixels, so that a lamp that moves keeps a
        // few masks, not one at every place. None in the light mode (Slate::glowLight), nor while a GlowsLeftOut lives.
        void drawGlow (juce::Graphics& g, const Palette& p, juce::Point<float> centre, float radius, juce::Rectangle<float> bounds,
                       juce::Colour colour, float alpha = 1.0f)
        {
            const auto strength = (isLight (p) ? Slate::glowLight : Slate::glowDark) * alpha;
            const auto scale = getScale (g);
            const auto room = std::min ({ centre.x - bounds.getX(), bounds.getRight() - centre.x, centre.y - bounds.getY(),
                                          bounds.getBottom() - centre.y })
                              - 1.0f;
            const auto width = (int) std::floor (std::min (radius, room) * scale * 2.0f);

            if (glowsLeftOut > 0 || strength <= 0.0f || (float) width < 2.0f * scale)
                return;

            // The key named, not a temporary: what getGlow() returns is the keeper's, which GCC can't tell from the key's.
            const GlowKey key { .width = width, .height = width, .scale = scale, .middle = Slate::glowMiddle };
            const auto& glow = getGlow (key);
            drawMask (g, glow, centre, colour.withAlpha (strength));
        }

        // A bloom behind a lit face, brightest in its middle, where the lamp behind it is, fading out a pixel inside the face (a
        // mask the face's size, to the screen's whole pixel below, in its middle): in the dark mode alone (Slate::bloomLight),
        // never while a GlowsLeftOut lives.
        void drawBloom (juce::Graphics& g, const Palette& p, const MaterialShape& shape, juce::Colour colour, float alpha)
        {
            const auto light = isLight (p);
            const auto most = light ? Slate::bloomLight : Slate::bloomDark;
            const auto& area = shape.area;

            if (glowsLeftOut > 0 || most * alpha <= 0.0f || area.getWidth() < 3.0f || area.getHeight() < 3.0f)
                return;

            const auto scale = getScale (g);
            const GlowKey key { .width = (int) std::floor (area.getWidth() * scale),
                                .height = (int) std::floor (area.getHeight() * scale),
                                .scale = scale,
                                .bloom = true,
                                .middle = (light ? Slate::bloomLightHalf : Slate::bloomDarkHalf) / most };
            const auto& bloom = getGlow (key);
            drawMask (g, bloom, area.getCentre(), colour.withMultipliedAlpha (most * alpha));
        }

        // The rim of what is lit: its colour, but in the light mode, where amber is ochre, the switch's ink for what is lit in the
        // switch's colours, as its legend is: the ochre reads 3:1 against an unlit key and not against its own tinted face, which
        // the focus moves the rim onto.
        juce::Colour getRim (const Palette& p, juce::Colour colour, LitIn litIn)
        {
            return isLight (p) && litIn == LitIn::switchColours ? p.switchedOnInk : colour;
        }

        // Lit from within, in its colour: its face tinted in it (Slate::litDark, litLight), the bloom behind it in the dark, the
        // wash under the pointer over it, and its rim a pixel inside its edge (getRim()), which keeps it 3:1 from what is off
        // without the bloom.
        void drawLitFace (juce::Graphics& g, const Palette& p, const MaterialShape& shape, const Placed& placed, juce::Colour colour,
                          LitIn litIn, float alpha, std::optional<juce::Colour> wash = std::nullopt)
        {
            fillOutline (g, placed, colour.withMultipliedAlpha ((isLight (p) ? Slate::litLight : Slate::litDark) * alpha));
            drawBloom (g, p, shape, colour, alpha);

            if (wash.has_value())
                fillOutline (g, placed, *wash);

            edgeOutline (g, placed, getRim (p, colour, litIn).withMultipliedAlpha (alpha));
        }

        // What a key is lit in while on, and that colour: the switch's where it is drawn as one or is on in the theme's colour
        // (KeySpec::litIn), or has no colour at all.
        std::pair<LitIn, juce::Colour> getOnColour (const Palette& p, const KeySpec& key)
        {
            if (key.lit || key.litIn == LitIn::switchColours || key.fill.isTransparent())
                return { LitIn::switchColours, p.switchedOnEdge };

            return { LitIn::ownColour, key.fill };
        }

        // A stone key: a honed tile of lighter slate (translucent white, so that the slate's tone shows through), the light along
        // its top arris, the shade of its thickness at its foot (none while held down, never under its face), pressed while held.
        void drawStoneKey (juce::Graphics& g, const Palette& p, const Placed& placed, bool hot, bool down, float alpha)
        {
            const auto light = isLight (p);

            if (! down)
                drawPart (g, placed, Part::foot,
                          juce::Colours::black.withAlpha ((light ? Slate::keyFootLight : Slate::keyFootDark) * alpha));

            const auto white =
                light ? (hot ? Slate::keyFaceLightOver : Slate::keyFaceLight) : (hot ? Slate::keyFaceDarkOver : Slate::keyFaceDark);
            fillOutline (g, placed, juce::Colours::white.withAlpha (white * alpha));
            fillTop (g, placed, juce::Colours::white.withAlpha ((light ? Slate::keyArrisLight : Slate::keyArrisDark) * alpha));

            if (down)
                fillOutline (g, placed, juce::Colours::black.withAlpha ((light ? Slate::keyPressLight : Slate::keyPressDark) * alpha));
        }

        // An engraved mark's veil under the pointer.
        void drawVeil (juce::Graphics& g, const Palette& p, const Placed& placed, bool hot, bool down, float alpha)
        {
            if (hot || down)
                fillOutline (g, placed, getVeil (p, down, alpha));
        }

        // The keyboard's focus: a line a pixel wide just inside the key's outline, its corners the key's, as Classic's.
        void drawFocus (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            edgeOutline (g, cut (key.shape, key.bounds), p.focus);
        }

        // An empty slot: its dashes in the fern of what plays, a pixel inside its outline; at rest as strong against the raised
        // surface it stands on (a strip, a chain) as Classic's slot outline is against its own (Slate::slotDark, slotLight), as
        // a place to add repeats in every strip and chain and is no content; whole under the pointer.
        void drawEmpty (juce::Graphics& g, const Palette& p, const Placed& placed, const MaterialState& state)
        {
            const auto hot = state.enabled && (state.over || state.down);
            const auto ink = hot ? p.playing : getFadedInk (p.surfaceRaised, p.playing, isLight (p) ? Slate::slotLight : Slate::slotDark);
            drawPart (g, placed, Part::dashes, ink.withMultipliedAlpha (state.alpha));
        }

        // A key that changes the music: a stone key; one filled in its colour (the main button, an accented one) that colour on
        // the key; on, lit from within in its on colour; what adds, an empty slot in fern; an icon that opens something, engraved.
        void drawButton (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            const auto& state = key.state;
            const auto shape = classic::getFocusedFill (key);
            const auto placed = cut (shape, key.bounds, key.origin);
            const auto hot = state.enabled && state.over, down = state.enabled && state.down;
            const auto joined = key.shape.kind == MaterialShape::Kind::joined && (key.shape.joinedLeft || key.shape.joinedRight);
            const auto on = state.on && ! key.accented;
            const auto [litIn, onColour] = getOnColour (p, key);

            if (key.intent == ButtonIntent::add)
                drawEmpty (g, p, placed, state);
            else if (key.intent == ButtonIntent::open && key.legend == KeyLegend::icon && ! joined)
            {
                if (on)
                    drawLitFace (g, p, shape, placed, onColour, litIn, state.alpha);

                drawVeil (g, p, placed, hot, down, state.alpha);
            }
            else
            {
                drawStoneKey (g, p, placed, hot, down, state.alpha);

                if (on)
                    drawLitFace (g, p, shape, placed, onColour, litIn, state.alpha);

                // Filled in its colour whatever its state: the main button, as Classic's, one that asks for attention, an
                // accented one. One in the raised surface (a dialog's other buttons) is the stone key itself.
                if (key.accented || (! state.on && ! key.lit && ! key.fill.isTransparent() && key.fill != p.surfaceRaised))
                {
                    auto colour = (key.accented ? p.accent : key.fill).withMultipliedAlpha (state.alpha);

                    if (hot || down)
                        colour = down ? colour.darker (Slate::fillDown) : colour.brighter (Slate::fillOver);

                    fillOutline (g, placed, colour);

                    if (key.shape.joinedLeft) // Commit and its menu: the line between them
                    {
                        g.setColour (key.joinLine);
                        g.fillRect (shape.area.withWidth (1.0f).reduced (0.0f, (float) Space::xs));
                    }
                }
            }

            if (state.focused)
                drawFocus (g, p, key);
        }

        // A knob's body and a fader's thumb, raised: a round cap of stone, and a stone key standing up, lit from above.
        constexpr RaisedRecipe raised { .shadeDark = Slate::knobShadeDark,
                                        .shadeLight = Slate::knobShadeLight,
                                        .topDark = Slate::knobTopDark,
                                        .footDark = Slate::knobFootDark,
                                        .footLight = Slate::knobFootLight,
                                        .lightDark = Slate::knobLightDark,
                                        .lightLight = Slate::knobLightLight,
                                        .edgeLight = Slate::knobEdgeLight,
                                        .flatDark = Slate::knobFlatDark,
                                        .flatLight = Slate::knobFlatLight,
                                        .dropShare = Slate::knobDropShare,
                                        .dropMost = Slate::knobDropMost,
                                        .thumbDark = Slate::thumbDark,
                                        .thumbLight = Slate::thumbLight,
                                        .thumbEdgeLight = Slate::thumbEdgeLight,
                                        .thumbCorner = Slate::thumbCorner,
                                        .thumbFocusInset = Slate::thumbFocusInset,
                                        .look = Look::slate,
                                        .darkFoot = true };

        void drawKey (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            const auto& state = key.state;

            switch (key.face)
            {
                case KeyFace::button:
                    drawButton (g, p, key);
                    return;

                case KeyFace::quiet:
                case KeyFace::toolbar:
                {
                    // The workspace's tools, a panel's buttons: engraved into the slate, lit from within while on (in amber where
                    // the key has no colour of its own, or is a switch), filled in the accent while accented; all of it inside
                    // the focus outline while it has the keyboard. One joined to a neighbour is a stone key, as those beside it.
                    if (key.shape.kind == MaterialShape::Kind::joined && (key.shape.joinedLeft || key.shape.joinedRight))
                    {
                        drawButton (g, p, key);
                        return;
                    }

                    const auto shape = classic::getFocusedFill (key);
                    const auto placed = cut (shape, key.bounds);

                    if (key.accented)
                        fillOutline (g, placed, p.accent.withMultipliedAlpha (state.alpha));
                    else if (state.on)
                    {
                        const auto [litIn, onColour] = getOnColour (p, key);
                        drawLitFace (g, p, shape, placed, onColour, litIn, state.alpha);
                    }

                    drawVeil (g, p, placed, state.enabled && state.over, state.enabled && state.down, state.alpha);

                    if (state.focused)
                        drawFocus (g, p, key);

                    return;
                }

                case KeyFace::choiceOption:
                {
                    // The chip in its frame: lit from within in the group's colour while chosen; the veil under the pointer; all of
                    // it inside the focus outline while it has the keyboard, as Classic's.
                    const auto chip = classic::getFocusedFill (key);
                    const auto placed = cut (chip, key.bounds);

                    if (key.lit)
                        drawLitFace (g, p, chip, placed, key.litEdge.value_or (p.switchedOnEdge),
                                     key.litEdge.has_value() ? LitIn::ownColour : LitIn::switchColours, state.alpha);

                    drawVeil (g, p, placed, state.over, state.down, state.alpha);

                    if (state.focused)
                        drawFocus (g, p, key);

                    return;
                }

                case KeyFace::filterChip:
                {
                    // As Classic's (its edge says set or not), set with resin of its tint (Slate::inlayDark, inlayLight), its edge
                    // then a lit rim's (getRim()).
                    auto chip = key;
                    chip.mark = key.mark.withAlpha (isLight (p) ? Slate::inlayLight : Slate::inlayDark);

                    if (state.on)
                        chip.edge = getRim (p, key.edge, LitIn::switchColours);

                    classic::drawKey (g, p, chip);
                    return;
                }

                case KeyFace::lampHolder:
                    // The veil under the pointer, as an engraved mark's.
                    drawVeil (g, p, cut (key.shape, key.bounds), state.over, state.down, 1.0f);

                    if (state.focused)
                        drawFocus (g, p, key);

                    return;

                case KeyFace::thumb:
                    drawRaisedThumb (g, p, key, raised);
                    return;

                case KeyFace::displayPart:
                case KeyFace::tickBox:
                case KeyFace::radio:
                    // The display's text on its bed, a tick box and a radio as Classic's: a chosen radio shows by its dot alone,
                    // its edge and fill an unchosen one's (the owner's rule of one border, tests/ControlsTests.cpp), so no glow.
                    classic::drawKey (g, p, key);
                    return;
            }
        }

        //==============================================================================
        void drawPlate (juce::Graphics& g, const Palette& p, const PlateSpec& plate)
        {
            // Slate lies flat: no shadow under a panel's card, whose corners are cut square (getPanelCorner()), its edge a
            // scored line in the border colour; the rest as Classic's (no plate on a plate: a device's parts keep their lines).
            if (plate.kind == PlateKind::panelRim)
            {
                auto rim = plate;
                rim.radius = getPanelCorner (Look::slate);
                classic::drawPlate (g, Look::slate, p, rim);
                return;
            }

            classic::drawPlate (g, Look::slate, p, plate);
        }

        //==============================================================================
        void drawFieldBody (juce::Graphics& g, const Palette& p, const FieldSpec& field)
        {
            switch (field.kind)
            {
                case FieldKind::text:
                case FieldKind::number:
                case FieldKind::display:
                {
                    // A bed cut into the slate; the display's warmed by its own light (Slate::displayWarmDark, displayWarmLight).
                    if (field.fill.isTransparent())
                        return;

                    const auto placed = cut (field.shape, field.bounds);
                    fillOutline (g, placed, getBed (p, field.state.enabled ? 1.0f : ButtonTint::disabledAlpha));

                    if (field.kind == FieldKind::display)
                        fillOutline (g, placed, p.accent.withAlpha (isLight (p) ? Slate::displayWarmLight : Slate::displayWarmDark));

                    return;
                }

                case FieldKind::search:
                {
                    // A bed, the wash under the pointer over it.
                    const auto placed = cut (field.shape.withArea (field.bounds), field.bounds);
                    fillOutline (g, placed, getBed (p));

                    if (! field.fill.isTransparent())
                        fillOutline (g, placed, field.fill);

                    return;
                }

                case FieldKind::list:
                {
                    // A list to pick from is a stone key, its foot inside its bounds.
                    const auto area = field.shape.area.reduced (0.0f, 0.5f).withTrimmedBottom (0.5f);
                    drawStoneKey (g, p, cut (field.shape.withArea (area), field.bounds, field.origin),
                                  field.state.enabled && field.state.over, false, field.state.alpha);
                    return;
                }

                case FieldKind::group:
                {
                    // A choice's frame: a bed its options sit in, its line as Classic's.
                    const auto placed = cut (field.shape, field.bounds);
                    fillOutline (g, placed, getBed (p, field.state.alpha));
                    return;
                }

                case FieldKind::meter:
                    classic::drawFieldBody (g, field);
                    return;
            }
        }

        void drawFieldEdge (juce::Graphics& g, const FieldSpec& field)
        {
            switch (field.kind)
            {
                case FieldKind::text:
                case FieldKind::number:
                case FieldKind::display:
                case FieldKind::list:
                case FieldKind::search:
                {
                    // Edged only while it has the keyboard (its edge then the focus's): a bed cut into the slate has no rim.
                    if (! field.state.focused || field.edge.isTransparent())
                        return;

                    const auto shape = field.kind == FieldKind::search ? field.shape.withArea (field.bounds) : field.shape;
                    const auto placed = cut (shape, field.bounds);
                    edgeOutline (g, placed, field.edge.withMultipliedAlpha (field.state.alpha));
                    return;
                }

                case FieldKind::group:
                case FieldKind::meter:
                    classic::drawFieldEdge (g, field);
                    return;
            }
        }

        //==============================================================================
        void drawLamp (juce::Graphics& g, const Palette& p, const LampSpec& lamp)
        {
            // Its holder veiled as an engraved mark is; lit in an opaque colour at full strength, its glow round it (in the
            // dark), inside its bounds; then its light and marks as Classic's over the glow, so that their edges and its ring stay
            // crisp.
            drawKey (g, p, { .face = KeyFace::lampHolder, .state = lamp.holder, .shape = lamp.holderShape, .bounds = lamp.bounds });

            if (lamp.lit && lamp.colour.isOpaque() && lamp.alpha >= 1.0f)
                drawGlow (g, p, lamp.light.getCentre(), lamp.light.getWidth() * Slate::lampGlow, lamp.bounds, lamp.colour);

            classic::drawLight (g, p, lamp);
        }

        void drawSlot (juce::Graphics& g, const Palette& p, const SlotSpec& slot)
        {
            // Its dashes inside the focus outline while it has the keyboard, as an add key's are (drawButton()), the outline
            // twice as wide, as Classic's.
            drawEmpty (g, p, cut (classic::getFocusedSlot (slot), slot.bounds, slot.origin), slot.state);

            if (slot.state.focused)
                drawWideFocus (g, p, slot.shape, slot.shape.corner, Look::slate);
        }

        void drawKnobBody (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob)
        {
            drawRaisedKnob (g, p, knob, raised, Look::slate);
        }
    } // namespace slate

    // The whole pixels of the window that the panel under a rim fills, in the place's own coordinates (Materials.h): what the
    // paint shows of its edges read from the clip JUCE makes for its area, which is the panel's own, and its other edges where
    // the paints that last showed them found them (kept with the rim's paths). JUCE's Graphics tells neither its transform nor
    // where a clip lies within a unit, so the clip is read at a fine unit, as getClipBounds() rounds it out to whole ones: an
    // edge of the clip on or outside the card's is the edge of the pixels the panel fills there (the only edge of a pixel
    // within one of the card's), and one inside it the paint's own, as a playhead's strip is (an edge at whole units inside the
    // card, a pixel or more in at any scale from 100 %). JUCE workaround W75 (docs/juce-workarounds.md).
    juce::Rectangle<float> findPanelPixels (juce::Graphics& g, juce::Rectangle<float> area, PlatePaths& kept)
    {
        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();

        if (! isSameArea (kept.card, area) || ! juce::exactlyEqual (kept.pixelScale, scale))
        {
            kept.card = area;
            kept.pixelScale = scale;
            kept.pixels = area;
        }

        const auto card = area.getSmallestIntegerContainer();
        const auto shown = g.getClipBounds(); // in whole units, round the paint's clip: none of the card's edges where it is inside them

        if (shown.getX() > card.getX() && shown.getY() > card.getY() && shown.getRight() < card.getRight()
            && shown.getBottom() < card.getBottom())
            return kept.pixels;

        constexpr auto fine = 1024.0f; // the unit the clip is read at, a power of two
        juce::Rectangle<float> clip;

        {
            const juce::Graphics::ScopedSaveState state (g);

            if (! g.reduceClipRegion (card))
                return kept.pixels;

            g.addTransform (juce::AffineTransform::scale (1.0f / fine));
            clip = g.getClipBounds().toFloat() / fine;
        }

        // A fine unit's leeway for the rounding of the clip read back.
        constexpr auto leeway = 1.0f / fine;
        auto& pixels = kept.pixels;

        if (clip.getX() <= area.getX() + leeway)
            pixels.setLeft (clip.getX());

        if (clip.getY() <= area.getY() + leeway)
            pixels.setTop (clip.getY());

        if (clip.getRight() >= area.getRight() - leeway)
            pixels.setRight (clip.getRight());

        if (clip.getBottom() >= area.getBottom() - leeway)
            pixels.setBottom (clip.getBottom());

        return pixels;
    }
} // namespace

//==============================================================================
// Each function's look a case of its own.
void drawPlate (juce::Graphics& g, Look look, const Palette& p, const PlateSpec& plate)
{
    // A panel's rim round the whole pixels of its window that the panel fills (Materials.h, findPanelPixels()).
    auto onPixels = plate;
    PlatePaths made; // a rim's, where the place keeps none

    if (plate.kind == PlateKind::panelRim)
    {
        onPixels.paths = plate.paths != nullptr ? plate.paths : &made;
        onPixels.area = findPanelPixels (g, plate.area, *onPixels.paths);
    }

    if (look == Look::porcelain)
        porcelain::drawPlate (g, p, onPixels);
    else if (look == Look::slate)
        slate::drawPlate (g, p, onPixels);
    else
        classic::drawPlate (g, look, p, onPixels);
}

int getPlateReach (Look look, const Palette& p, PlateKind kind)
{
    if (look != Look::porcelain || (kind != PlateKind::panel && kind != PlateKind::card) || ! isLight (p))
        return 0;

    return porcelain::getShadowMargin();
}

juce::Path getCardOutline (Look look, juce::Rectangle<float> area, float radius)
{
    juce::Path outline;

    if (look == Look::porcelain)
        kept::addSoftRect (outline, area, Porcelain::plateRadius);
    else
        outline.addRoundedRectangle (area, radius);

    return outline;
}

bool hasOwnCardShadow (Look look)
{
    return look == Look::porcelain;
}

juce::Colour getFrameColour (Look look, const Palette& p)
{
    return look == Look::porcelain ? porcelain::getTable (p) : p.surface;
}

float getPanelCorner (Look look)
{
    switch (look)
    {
        case Look::porcelain:
            return Porcelain::plateRadius;
        case Look::slate:
            return Slate::plateCorner;
        case Look::classic:
            break;
    }

    return cardCornerRadius;
}

void drawKey (juce::Graphics& g, Look look, const Palette& p, const KeySpec& key)
{
    if (look == Look::porcelain)
        porcelain::drawKey (g, p, key);
    else if (look == Look::slate)
        slate::drawKey (g, p, key);
    else
        classic::drawKey (g, p, key);
}

void drawLit (juce::Graphics& g, Look look, const Palette& p, const LitSpec& lit)
{
    if (look == Look::slate)
    {
        // Lit from within in its edge's colour: its face tinted, the bloom behind it in the dark, the wash, its rim.
        slate::drawLitFace (g, p, lit.shape, slate::cut (lit.shape, lit.bounds), lit.edge, lit.litIn, lit.alpha, lit.wash);
        return;
    }

    if (look != Look::porcelain)
    {
        classic::drawLit (g, lit);
        return;
    }

    // The glaze of its edge's colour, the wash over it, its rim.
    g.setColour (porcelain::getGlaze (p, lit.edge).withMultipliedAlpha (lit.alpha));
    lit.shape.fill (g);

    if (lit.wash.has_value())
    {
        g.setColour (*lit.wash);
        lit.shape.fill (g);
    }

    g.setColour (lit.edge.withMultipliedAlpha (Porcelain::glazeRim * lit.alpha));
    lit.shape.withArea (lit.shape.area.reduced (0.5f)).stroke (g, 1.0f);
}

juce::Colour getLitInk (Look look, const Palette& p, const LitInkSpec& lit)
{
    switch (lit.kind)
    {
        case LitKind::switchedOn:
            return p.switchedOnInk;
        case LitKind::set:
            // Slate lights a set chip as all it lights, in the switch's ink; a theme that fills what is on fills it in the
            // switch's colour, its ink the switch's.
            return look == Look::slate || isFilledWhenOn (p) ? p.switchedOnInk : p.textBright;
        case LitKind::chosen:
            return lit.ink;
        case LitKind::filled:
            break;
    }

    // Porcelain glazes a key that is on rather than filling it, and Slate lights it from within: its ink its colour, as a lit
    // legend (the accent's, the switch's ink); one filled whatever its state (accented) keeps the place's.
    if (look != Look::classic && ! lit.accented)
    {
        const auto light = isLight (p);
        const auto lift = look == Look::slate ? (light ? Slate::litInkLiftLight : Slate::litInkLiftDark)
                                              : (light ? Porcelain::litInkLiftLight : Porcelain::litInkLiftDark);
        const auto colour = lit.onColour.isTransparent() ? p.accent : lit.onColour.withAlpha (1.0f);
        return colour == p.accent ? p.switchedOnInk : colour.interpolatedWith (p.textBright, lift);
    }

    return lit.ink;
}

juce::Colour getGlaze (Look look, const Palette& p, juce::Colour colour)
{
    return look == Look::porcelain ? porcelain::getGlaze (p, colour) : colour;
}

void drawFieldBody (juce::Graphics& g, Look look, const Palette& p, const FieldSpec& field)
{
    if (look == Look::porcelain)
        porcelain::drawFieldBody (g, p, field);
    else if (look == Look::slate)
        slate::drawFieldBody (g, p, field);
    else
        classic::drawFieldBody (g, field);
}

void drawFieldEdge (juce::Graphics& g, Look look, const Palette&, const FieldSpec& field)
{
    if (look == Look::porcelain)
        porcelain::drawFieldEdge (g, field);
    else if (look == Look::slate)
        slate::drawFieldEdge (g, field);
    else
        classic::drawFieldEdge (g, field);
}

void drawField (juce::Graphics& g, Look look, const Palette& p, const FieldSpec& field)
{
    drawFieldBody (g, look, p, field);
    drawFieldEdge (g, look, p, field);
}

float getShapeCorner (Look look, float corner)
{
    return look == Look::slate ? corner * Slate::shapeCut : corner;
}

float getShapeCorner (const juce::Component& component, float corner)
{
    return getShapeCorner (getLook (component), corner);
}

float getNestedCorner (Look look, float gap)
{
    switch (look)
    {
        case Look::porcelain:
            return std::max (cornerRadius, Porcelain::plateRadius - gap);
        case Look::slate:
            return std::max (getShapeCorner (look, cornerRadius), Slate::plateCorner - gap);
        case Look::classic:
            break;
    }

    return cornerRadius;
}

namespace
{
    // A mark's corners: Porcelain's half its width, round; Classic's and Slate's their own, no rounder than that.
    float getTrackMarkCorner (Look look, juce::Rectangle<float> area)
    {
        const auto across = std::min (area.getWidth(), area.getHeight());
        return std::min (across / 2.0f, look == Look::porcelain ? across / 2.0f : getShapeCorner (look, TrackStrip::corner));
    }

    // The rounded rectangle a mark is drawn as: its area, run on past each end that runs on by more than its corners, so that
    // cut at its area there (getTrackMarkCut()) its end is square.
    juce::Rectangle<float> getTrackMarkBox (const TrackMarkSpec& mark, juce::Rectangle<float> area, float corner)
    {
        const auto down = mark.area.getHeight() >= mark.area.getWidth();
        const auto past = corner + 2.0f * SwitchTint::edge;
        auto box = area;

        if (mark.runsOnBefore)
            box = down ? box.withTop (mark.area.getY() - past) : box.withLeft (mark.area.getX() - past);

        if (mark.runsOnAfter)
            box = down ? box.withBottom (mark.area.getBottom() + past) : box.withRight (mark.area.getRight() + past);

        return box;
    }

    // Where a mark that runs on is cut: its area, on the whole units round it (a row's).
    juce::Rectangle<int> getTrackMarkCut (const TrackMarkSpec& mark)
    {
        return mark.area.getSmallestIntegerContainer();
    }

    // A track's colour mixed toward black (light) or white (dark) by this share at least, or further, a step at a time: the
    // least that reads 3:1 on its ground (WCAG 2.2, 1.4.11).
    juce::Colour deepenUntilItReads (const Palette& p, juce::Colour colour, juce::Colour ground, float leastShare)
    {
        constexpr auto least = 3.0;  // WCAG 2.2, 1.4.11
        constexpr auto step = 0.05f; // how much further each try mixes it
        const auto toward = isLight (p) ? juce::Colours::black : juce::Colours::white;
        auto share = leastShare;
        auto mixed = colour.interpolatedWith (toward, share);

        while (getContrastRatio (mixed, ground) < least && share < 1.0f)
        {
            share = std::min (1.0f, share + step);
            mixed = colour.interpolatedWith (toward, share);
        }

        return mixed;
    }
} // namespace

std::optional<juce::Colour> getTrackMarkEdge (const Palette& p, juce::Colour colour, juce::Colour ground)
{
    if (! isLight (p) && getContrastRatio (colour, ground) >= 3.0) // WCAG 2.2, 1.4.11
        return {};

    // Its own hue, mixed by the lit lights' edge's share at least, so that an edge reads as one round the mark.
    return deepenUntilItReads (p, colour, ground, SwitchTint::litEdge);
}

juce::Colour getTrackMarkInk (const Palette& p, juce::Colour colour, juce::Colour ground)
{
    // Its own hue where it reads, else deepened no further than it must: the mark stays the colour the notes are filled in.
    return isLight (p) ? deepenUntilItReads (p, colour, ground, 0.0f) : colour;
}

void fillTrackMark (juce::Graphics& g, Look look, const TrackMarkSpec& mark, juce::Colour colour)
{
    if (mark.area.isEmpty() || ! g.clipRegionIntersects (getTrackMarkCut (mark)))
        return;

    const juce::Graphics::ScopedSaveState state (g);

    if (mark.runsOnBefore || mark.runsOnAfter)
        g.reduceClipRegion (getTrackMarkCut (mark));

    const auto corner = getTrackMarkCorner (look, mark.area);
    g.setColour (colour);
    g.fillRoundedRectangle (getTrackMarkBox (mark, mark.area, corner), corner);
}

void drawTrackMark (juce::Graphics& g, Look look, const Palette& p, const TrackMarkSpec& mark)
{
    if (mark.area.isEmpty() || ! g.clipRegionIntersects (getTrackMarkCut (mark)))
        return;

    // Its fill, then its edge a pixel inside its outline, on its own corners. An end that runs on into the next row has no
    // edge across it: the edge goes on past the area there, and is cut at it, as the fill is; inside the area the edge lies
    // inside the fill, so that cut at the area is cut at the fill's outline.
    fillTrackMark (g, look, mark, mark.colour);

    if (const auto edge = getTrackMarkEdge (p, mark.colour, mark.ground))
    {
        const juce::Graphics::ScopedSaveState state (g);

        if (mark.runsOnBefore || mark.runsOnAfter)
            g.reduceClipRegion (getTrackMarkCut (mark));

        const auto inside = mark.area.reduced (SwitchTint::edge / 2.0f);
        const auto corner = getTrackMarkCorner (look, inside);
        g.setColour (*edge);
        g.drawRoundedRectangle (getTrackMarkBox (mark, inside, corner), corner, SwitchTint::edge);
    }
}

void drawRowWash (juce::Graphics& g, Look look, juce::Rectangle<float> area, juce::Colour colour, std::optional<juce::Colour> edge)
{
    if (area.isEmpty())
        return;

    const auto wanted = look == Look::porcelain ? Porcelain::tileCorner : getShapeCorner (look, cornerRadius);
    const auto corner = std::min (wanted, std::min (area.getWidth(), area.getHeight()) / 2.0f);
    g.setColour (colour);
    g.fillRoundedRectangle (area, corner);

    if (edge.has_value())
    {
        g.setColour (*edge);
        g.drawRoundedRectangle (area.reduced (0.5f), corner, 1.0f);
    }
}

void drawGroove (juce::Graphics& g, Look look, const Palette& p, const GrooveSpec& groove)
{
    const auto corner = std::min (groove.groove.getWidth(), groove.groove.getHeight()) / 2.0f;
    g.setColour (look == Look::porcelain ? juce::Colours::black.withAlpha (isLight (p) ? Porcelain::grooveLight : Porcelain::grooveDark)
                                         : p.controlBorder);
    g.fillRoundedRectangle (groove.groove, corner);
    g.setColour (groove.colour);
    g.fillRoundedRectangle (groove.value, corner);
}

juce::Rectangle<float> getLampLight (juce::Rectangle<float> bounds)
{
    const auto size = std::min ({ bounds.getWidth(), bounds.getHeight(), (float) SwitchTint::trackHitSize }) * SwitchTint::light;
    return bounds.withSizeKeepingCentre (size, size);
}

void drawLamp (juce::Graphics& g, Look look, const Palette& p, const LampSpec& lamp)
{
    if (look == Look::slate)
    {
        slate::drawLamp (g, p, lamp);
        return;
    }

    if (look != Look::porcelain)
    {
        classic::drawLamp (g, p, lamp);
        return;
    }

    // Porcelain: its holder veiled as an etched mark is, its light as Classic's (the approved pictures' lamps).
    porcelain::drawKey (g, p, { .face = KeyFace::lampHolder, .state = lamp.holder, .shape = lamp.holderShape, .bounds = lamp.bounds });
    classic::drawLight (g, p, lamp);
}

namespace
{
    juce::Colour workOutSwitchLitFill (Look look, const Palette& p, SwitchLight lit, std::optional<juce::Colour> ground)
    {
        // The key at rest on the surface, on the raised surface (a strip's, a device's) and on its own ground: Classic's
        // clear, Porcelain's tile and Slate's stone translucent white over it.
        const auto light = isLight (p);
        const auto white = look == Look::porcelain ? (light ? Porcelain::tileLight : Porcelain::tileDark)
                           : look == Look::slate   ? (light ? Slate::keyFaceLight : Slate::keyFaceDark)
                                                   : 0.0f;
        const auto onSurface = p.surface.interpolatedWith (juce::Colours::white, white);
        const auto onRaised = p.surfaceRaised.interpolatedWith (juce::Colours::white, white);
        // On a ground of its own, against the ground itself too, which its edge meets where the key's face is paler.
        const auto bare = ground.has_value() ? ground->withAlpha (1.0f) : onSurface;
        const auto onGround = bare.interpolatedWith (juce::Colours::white, ground.has_value() ? white : 0.0f);
        const auto leastContrast = [&] (juce::Colour c)
        {
            return std::min ({ getContrastRatio (c, onSurface), getContrastRatio (c, onRaised), getContrastRatio (c, onGround),
                               getContrastRatio (c, bare) });
        };
        const auto reads = [&] (juce::Colour c) { return leastContrast (c) >= (double) SwitchTint::litContrast; };
        // Where no step reads (a theme file whose grounds leave no room), black or white, whichever reads better on them.
        const auto fallback = [&]
        {
            return leastContrast (juce::Colours::black) >= leastContrast (juce::Colours::white) ? juce::Colours::black
                                                                                                : juce::Colours::white;
        };
        // On: its hue kept and its saturation lowered (but in a theme that fills what is on in full, high contrast), so that
        // a column of lit keys reads calm. Soloed: the exception, at its full strength.
        const auto calm = lit == SwitchLight::on && ! isFilledWhenOn (p);
        const auto colour = (lit == SwitchLight::soloed ? p.soloed : p.playing).withAlpha (1.0f);
        const auto opaque = calm ? colour.withMultipliedSaturation (SwitchTint::litSaturation) : colour;
        const auto takesWhite = [lit] (juce::Colour c)
        { return lit == SwitchLight::soloed || getContrastRatio (juce::Colours::white, c) >= (double) SwitchTint::litInkContrast; };
        constexpr auto steps = 40;

        if (light)
        {
            // Deeper (its hue kept, as black scales it) until it reads, and, on, until its white symbol does.
            for (int i = 0; i <= steps; ++i)
                if (const auto c = opaque.interpolatedWith (juce::Colours::black, (float) i / (float) steps); reads (c) && takesWhite (c))
                    return c;

            return fallback();
        }

        // In the dark: brighter first, where the colour alone falls short; then, on, but in a theme that fills what is on in
        // full (high contrast), as far toward the key's face as still reads.
        auto shown = opaque;

        for (int i = 1; i <= steps && ! reads (shown); ++i)
            shown = opaque.interpolatedWith (juce::Colours::white, (float) i / (float) steps);

        if (! reads (shown))
            return fallback();

        if (! calm)
            return shown;

        auto calmest = shown;

        for (int i = 1; i <= steps; ++i)
        {
            const auto c = shown.interpolatedWith (onSurface, (float) i / (float) steps);

            if (! reads (c))
                break;

            calmest = c;
        }

        return calmest;
    }
} // namespace

juce::Colour getSwitchLitFill (Look look, const Palette& p, SwitchLight lit, std::optional<juce::Colour> ground)
{
    // Kept: a search of up to 41 steps, each against four grounds, for every lit switch a paint draws (a scroll repaints a
    // column of headers every frame). Its key is all of the palette the search reads; a fixed few, made over in turn, so that
    // a paint allocates nothing.
    struct Kept
    {
        Look look {};
        SwitchLight lit {};
        bool light = false, filled = false, onGround = false;
        juce::uint32 surface = 0, raised = 0, colour = 0, ground = 0;
        juce::Colour fill {};
        bool made = false;
    };

    JUCE_ASSERT_MESSAGE_THREAD
    static std::array<Kept, 64> fills {};
    static std::size_t next = 0;
    const Kept wanted { .look = look,
                        .lit = lit,
                        .light = isLight (p),
                        .filled = isFilledWhenOn (p),
                        .onGround = ground.has_value(),
                        .surface = p.surface.getARGB(),
                        .raised = p.surfaceRaised.getARGB(),
                        .colour = (lit == SwitchLight::soloed ? p.soloed : p.playing).getARGB(),
                        .ground = ground.has_value() ? ground->getARGB() : 0u };
    const auto same = [&wanted] (const Kept& k)
    {
        return k.made && k.look == wanted.look && k.lit == wanted.lit && k.light == wanted.light && k.filled == wanted.filled
               && k.onGround == wanted.onGround && k.surface == wanted.surface && k.raised == wanted.raised && k.colour == wanted.colour
               && k.ground == wanted.ground;
    };

    for (const auto& k : fills)
        if (same (k))
            return k.fill;

    auto& made = fills[next];
    next = (next + 1) % fills.size();
    made = wanted;
    made.fill = workOutSwitchLitFill (look, p, lit, ground);
    made.made = true;
    return made.fill;
}

juce::Colour getSwitchLitInk (Look look, const Palette& p, SwitchLight lit, std::optional<juce::Colour> ground)
{
    // Soloed: black, as yellow takes dark ink; on, white in the light mode, else whichever of black and white reads better;
    // each where it reads SwitchTint::litInkContrast on the fill (on a track's wash a soloed fill is deepened past where
    // black does), else whichever reads better.
    const auto fill = getSwitchLitFill (look, p, lit, ground);
    const auto preferred = lit == SwitchLight::soloed ? juce::Colours::black : isLight (p) ? juce::Colours::white : getInkFor (fill);
    return getContrastRatio (preferred, fill) >= (double) SwitchTint::litInkContrast ? preferred : getInkFor (fill);
}

void drawSwitchKey (juce::Graphics& g, Look look, const Palette& p, const SwitchKeySpec& key)
{
    const auto& state = key.state;
    const auto hot = state.enabled && state.over, down = state.enabled && state.down;
    // Its corners scaled with its size from the look's at SwitchTint::key, so that a smaller key keeps its shape.
    const auto scale = key.shape.area.getWidth() / (float) SwitchTint::key;
    auto shape = key.shape;
    shape.corner *= scale;
    const auto tileCorner = Porcelain::tileCorner * scale;
    // Drawn as it is unfocused, whole: the focus is an outline of its own outside it, so that a small key's fill and its symbol
    // keep their room while it has the keyboard focus.
    const KeySpec asKey {
        .intent = ButtonIntent::toggle,
        .face = KeyFace::button,
        .legend = KeyLegend::icon,
        .state = { .enabled = state.enabled, .over = state.over, .down = state.down, .focused = false, .alpha = state.alpha },
        .shape = shape,
        .bounds = key.bounds,
        .origin = key.origin
    };
    const auto fill = key.lit.has_value()
                          ? std::optional (getSwitchLitFill (look, p, *key.lit, key.ground).withMultipliedAlpha (state.alpha))
                          : std::nullopt;
    auto focusShape = shape.withArea (shape.area.expanded (key.focusOut));
    focusShape.corner += key.focusOut;

    if (look == Look::porcelain)
    {
        auto placed = porcelain::place (shape, key.bounds, tileCorner, Look::porcelain, key.origin);
        placed.exact = true; // JUCE workaround 77 (docs/juce-workarounds.md)
        porcelain::drawTile (g, p, placed, std::nullopt, hot && ! fill, down && ! fill, state.alpha);

        if (fill.has_value())
        {
            kept::fillOutline (g, placed, *fill);

            if (hot || down)
                kept::fillOutline (g, placed, porcelain::getVeil (p, down, state.alpha));
        }
    }
    else if (look == Look::slate)
    {
        auto placed = slate::cut (shape, key.bounds, key.origin);
        placed.exact = true; // JUCE workaround 77 (docs/juce-workarounds.md)
        slate::drawStoneKey (g, p, placed, hot && ! fill, down && ! fill, state.alpha);

        if (fill.has_value())
        {
            kept::fillOutline (g, placed, *fill);
            kept::fillTop (g, placed,
                           juce::Colours::white.withAlpha ((isLight (p) ? Slate::keyArrisLight : Slate::keyArrisDark) * state.alpha));

            if (hot || down)
                kept::fillOutline (g, placed, slate::getVeil (p, down, state.alpha));
        }
    }
    else if (shape.kind == MaterialShape::Kind::rounded)
    {
        // Classic: a clear key in its border, as a toggle's key is drawn; lit, filled, washed under the pointer and edged in
        // its fill; each drawn the same wherever it is (getExactRoundedRect()).
        const auto wash = hot || down ? std::optional (down ? p.selected : p.hover) : std::nullopt;

        if (fill.has_value())
        {
            fillExact (g, shape.area, shape.corner, *fill);

            if (wash.has_value())
                fillExact (g, shape.area, shape.corner, *wash);

            fillExactEdge (g, shape.area, shape.corner + 0.5f, 1.0f, *fill);
        }
        else
        {
            if (wash.has_value())
                fillExact (g, shape.area, shape.corner, *wash);

            fillExactEdge (g, shape.area, shape.corner + 0.5f, 1.0f, p.controlBorder.withMultipliedAlpha (state.alpha));
        }
    }
    else
    {
        // Classic, a shape of another kind: a clear key in its border; lit, filled, edged in its fill, and washed under the
        // pointer.
        classic::drawButton (g, p, asKey);

        if (fill.has_value())
            classic::drawLit (g, { .shape = shape,
                                   .bounds = key.bounds,
                                   .fill = *fill,
                                   .edge = *fill,
                                   .wash = hot || down ? std::optional (down ? p.selected : p.hover) : std::nullopt });
    }

    // Ringed (soloed): a ring SwitchTint::ringGap outside the key, in the soloed fill, lit or out (muted too), so
    // that a soloed key differs from a playing one by more than its hue (green and yellow are the pair most who see colours
    // poorly confuse); the focus outline over it where the bounds leave no room past it.
    if (key.ringed)
    {
        const auto out = SwitchTint::ringGap + SwitchTint::ring;
        fillExactEdge (g, shape.area.expanded (out), shape.corner + out, SwitchTint::ring,
                       getSwitchLitFill (look, p, SwitchLight::soloed, key.ground).withMultipliedAlpha (state.alpha));
    }

    if (state.focused)
    {
        // Each drawn the same moved by whole pixels (Placed::exact, fillExactEdge()). JUCE workaround 77
        // (docs/juce-workarounds.md)
        if (look == Look::porcelain || look == Look::slate)
        {
            auto placed = look == Look::porcelain
                              ? porcelain::place (focusShape, key.bounds, tileCorner + key.focusOut, Look::porcelain, key.origin)
                              : slate::cut (focusShape, key.bounds, key.origin);
            placed.exact = true;
            kept::edgeOutline (g, placed, p.focus);
        }
        else
        {
            // As a stroke a pixel wide along the outline half a pixel in: its outer corner half a pixel rounder.
            fillExactEdge (g, focusShape.area, focusShape.corner + 0.5f, 1.0f, p.focus);
        }
    }
}

void drawSlot (juce::Graphics& g, Look look, const Palette& p, const SlotSpec& slot)
{
    if (look == Look::slate)
    {
        slate::drawSlot (g, p, slot);
        return;
    }

    if (look != Look::porcelain)
    {
        classic::drawSlot (g, p, slot);
        return;
    }

    // Its dashes in the place's colour, fainter, just inside its outline, on a tile's corners; the veil under the
    // pointer; all of it inside the focus outline while it has the keyboard, as an add key's is, the outline on the
    // slot's edge, twice as wide, as Classic's.
    const auto placed = kept::place (classic::getFocusedSlot (slot), slot.bounds, Porcelain::tileCorner, Look::porcelain, slot.origin);
    kept::drawPart (g, placed, kept::Part::dashes, slot.edge.withMultipliedAlpha (Porcelain::slot * slot.state.alpha));

    if (slot.state.enabled && (slot.state.over || slot.state.down))
        kept::fillOutline (g, placed, porcelain::getVeil (p, slot.state.down));

    if (slot.state.focused)
        kept::drawWideFocus (g, p, slot.shape, Porcelain::tileCorner + Porcelain::focusCornerGrowth, Look::porcelain);
}

void drawKnobBody (juce::Graphics& g, Look look, const Palette& p, const KnobBodySpec& knob)
{
    // Classic: none, a knob is its arcs on the surface.
    if (look == Look::porcelain)
        porcelain::drawKnobBody (g, p, knob);
    else if (look == Look::slate)
        slate::drawKnobBody (g, p, knob);
}

juce::Colour getKnobPointerInk (Look look, const Palette& p, bool enabled, juce::Colour value)
{
    if (! enabled)
        return p.textMuted;

    if (look == Look::slate)
        return value.withAlpha (1.0f).interpolatedWith (p.textBright, isLight (p) ? Slate::pointerLiftLight : Slate::pointerLiftDark);

    return look == Look::porcelain ? p.textBright : p.text;
}

DisplayInks getDisplayInks (Look look, const Palette& p)
{
    if (look == Look::slate)
        return { .digits = p.switchedOnInk, .divider = p.textMuted.withAlpha (Slate::displayDivider) };

    return { .digits = std::nullopt, .divider = p.border };
}

juce::Colour getGridInk (Look look, GridLineType level, juce::Colour lane, juce::Colour bar, juce::Colour classic)
{
    if (look != Look::slate)
        return classic;

    if (level == GridLineType::bar)
        return bar;

    // Each level finer, the bar's contrast with the lane times the ratio once more: a beat's once, a step's twice.
    const auto times = level == GridLineType::beat ? 1.0 : 2.0;
    return slate::getFadedInk (lane, bar, getContrastRatio (lane.overlaidWith (bar), lane) * std::pow ((double) Slate::gridFade, times));
}

MaterialsMade getMaterialsMade()
{
    const auto& kept = kept::getKept();
    return { .outlines = kept.outlines.made,
             .knobPictures = kept.knobs.made,
             .shadows = kept.shadows.made,
             .glows = kept.glows.made,
             .partPictures = kept.parts.made };
}

GlowsLeftOut::GlowsLeftOut()
{
    JUCE_ASSERT_MESSAGE_THREAD
    ++glowsLeftOut;
}

GlowsLeftOut::~GlowsLeftOut()
{
    JUCE_ASSERT_MESSAGE_THREAD
    --glowsLeftOut;
}
} // namespace phazite::ui
