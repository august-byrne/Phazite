// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Materials.h"
#include "LookAndFeel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <optional>
#include <vector>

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
                    // Tinted while set, washed under the pointer; its edge on its outline (which is inset half a pixel already).
                    // While it has the keyboard focus, all of it inside the focus's outline, which takes the edge's place, as
                    // a button's fill is (a set chip's edge is the focus colour in every theme but Porcelain's dark one).
                    const auto chip = getFocusedFill (key);

                    if (state.on)
                    {
                        g.setColour (key.mark);
                        chip.fill (g);
                    }

                    if (state.over || state.down)
                    {
                        g.setColour (p.hover);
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
                    key.shape.withArea (key.shape.area.reduced (0.5f)).stroke (g, state.focused ? 2.0f : 1.0f);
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

        void drawLamp (juce::Graphics& g, const Palette& p, const LampSpec& lamp)
        {
            drawKey (g, p, { .face = KeyFace::lampHolder, .state = lamp.holder, .shape = lamp.holderShape, .bounds = lamp.bounds });
            drawLight (g, p, lamp);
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

    //==============================================================================
    // Porcelain (the Porcelain group of the design tokens), as the look's trial approved it (Porcelain 4). Every shape it adds
    // is made once for its size and corners and kept (getOutline()), a knob's lit body once for its size, scale and colours, a
    // plate's shadow once for the scale in nine pieces (Kept): a paint fills what is kept, moved where it goes.
    namespace porcelain
    {
        bool isLight (const Palette& p)
        {
            return p.background.getPerceivedBrightness() > 0.5f;
        }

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

        // A rectangle with continuous corners, as Apple's: the curve eases into the straight edge (its corners reach 1.53 radii
        // along each side), not a quarter circle's sudden start; the corners smaller where the rectangle is too small for them.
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
        // What Porcelain keeps between paints, made the first time it is drawn: each kind up to a limit, past which the one used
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
        // A shape's outline at the origin and what is drawn of it, kept by its size and corners.
        struct OutlineKey
        {
            float width = 0.0f, height = 0.0f, corner = 0.0f;
            bool round = false, joinedLeft = false, joinedRight = false;
            float footLimit = 0.0f; // how far down its foot's shade may reach: no further than the bounds it may draw in

            bool operator== (const OutlineKey& other) const
            {
                return juce::exactlyEqual (width, other.width) && juce::exactlyEqual (height, other.height)
                       && juce::exactlyEqual (corner, other.corner) && round == other.round && joinedLeft == other.joinedLeft
                       && joinedRight == other.joinedRight && juce::exactlyEqual (footLimit, other.footLimit);
            }
        };

        struct Outline
        {
            OutlineKey key {};
            juce::Path fill {};  // the shape
            juce::Path foot {};  // the shade of its thickness: the pixel below its lower half, none under the shape itself
            juce::Path top {};   // the light along its top: its first pixel down
            juce::Path inset {}; // a line a pixel wide just inside its edge: a tile's edge, a glaze's rim, the focus's outline
            mutable std::optional<juce::Path> dashes {}; // an empty slot's dashed outline, just inside its edge, made as one is drawn
            juce::uint64 used = 0;
        };

        juce::Path makeOutlinePath (const OutlineKey& key, juce::Rectangle<float> area)
        {
            juce::Path path;

            if (key.round)
                path.addEllipse (area);
            else
                addSoftRect (path, area, key.corner, ! key.joinedLeft, ! key.joinedRight, ! key.joinedRight, ! key.joinedLeft);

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

        // A key's outline dashed, for an empty slot: made the first time a slot of its size is drawn.
        const juce::Path& getDashes (const Outline& outline)
        {
            if (! outline.dashes.has_value())
            {
                const auto inside =
                    makeOutlinePath (outline.key, juce::Rectangle<float> (outline.key.width, outline.key.height).reduced (0.5f));
                const float lengths[] = { Porcelain::slotDash, Porcelain::slotGap };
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
            juce::uint32 raised = 0, surface = 0, text = 0, background = 0;

            bool operator== (const KnobKey& other) const
            {
                return juce::exactlyEqual (disc, other.disc) && juce::exactlyEqual (drop, other.drop)
                       && juce::exactlyEqual (scale, other.scale) && juce::exactlyEqual (phase.x, other.phase.x)
                       && juce::exactlyEqual (phase.y, other.phase.y) && enabled == other.enabled && raised == other.raised
                       && surface == other.surface && text == other.text && background == other.background;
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
        // What Porcelain keeps (KeptKind): one keeper for the program, made at its first paint, deleted as JUCE shuts down, before
        // its leak detector counts what is left. Used on the message thread alone, as every paint is.
        class Kept final : private juce::DeletedAtShutdown
        {
        public:
            Kept()
            {
                outlines.limit = 256;
                knobs.limit = 64;
                shadows.limit = 4;
            }

            ~Kept() override { clearSingletonInstance(); }

            juce::uint64 now() { return ++clock; }

            KeptKind<Outline> outlines {};
            KeptKind<KnobPicture> knobs {};
            KeptKind<Shadow> shadows {};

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

        // A key's outline in Porcelain: continuous corners (Porcelain::tileCorner, or the corner given), square where it joins a
        // neighbour; round where it is round. Where it is drawn: its area's top left.
        struct Placed
        {
            const Outline& outline;
            juce::AffineTransform at {};
        };

        Placed place (const MaterialShape& shape, juce::Rectangle<float> bounds, float corner)
        {
            const auto& area = shape.area;
            const auto joined = shape.kind == MaterialShape::Kind::joined;
            // Its foot reaches a pixel below it, or less where its bounds end sooner, in quarters of a pixel and never past them:
            // a fader's thumb that moves keeps a few outlines, not one at every place.
            constexpr float footSteps = 4.0f;
            const auto room = std::clamp (bounds.getBottom() - area.getBottom(), 0.0f, 1.0f);
            const OutlineKey key { .width = area.getWidth(),
                                   .height = area.getHeight(),
                                   .corner = corner,
                                   .round = shape.kind == MaterialShape::Kind::round,
                                   .joinedLeft = joined && shape.joinedLeft,
                                   .joinedRight = joined && shape.joinedRight,
                                   .footLimit = area.getHeight() + std::floor (room * footSteps) / footSteps };
            return { getOutline (key), juce::AffineTransform::translation (area.getX(), area.getY()) };
        }

        void fill (juce::Graphics& g, const juce::Path& path, const juce::AffineTransform& at, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillPath (path, at);
        }

        // The keyboard's focus: an outline just inside the bounds, its corners as given (a tile's: Porcelain::focusCornerGrowth
        // rounder than the tile's inside it, one centre for both).
        void drawFocus (juce::Graphics& g, const Palette& p, const KeySpec& key, float corner)
        {
            const auto [outline, at] = place (key.shape.withArea (key.bounds), key.bounds, corner);
            fill (g, outline.inset, at, p.focus);
        }

        // On: the glaze in its colour (the colour translucent), its rim a pixel inside its edge, 3:1 from what is off.
        void drawGlaze (juce::Graphics& g, const Palette& p, const Placed& placed, juce::Colour colour, float alpha)
        {
            fill (g, placed.outline.fill, placed.at, getGlaze (p, colour).withMultipliedAlpha (alpha));
            fill (g, placed.outline.inset, placed.at, colour.withMultipliedAlpha (Porcelain::glazeRim * alpha));
        }

        // A mark etched into the plate: nothing at rest, a veil under the pointer, the glaze while on.
        void drawEtched (juce::Graphics& g, const Palette& p, const Placed& placed, std::optional<juce::Colour> on, bool hot, bool down,
                         float alpha)
        {
            if (on.has_value())
                drawGlaze (g, p, placed, *on, alpha);

            if (hot || down)
                fill (g, placed.outline.fill, placed.at, getVeil (p, down, alpha));
        }

        // A tile laid on the plate: flat, translucent white so that the plate's tone shows through, its thickness a pixel of shade
        // at its foot (none while held down); while on, the glaze over it.
        void drawTile (juce::Graphics& g, const Palette& p, const Placed& placed, std::optional<juce::Colour> on, bool hot, bool down,
                       float alpha)
        {
            const auto light = isLight (p);
            const auto& outline = placed.outline;

            if (! down)
                fill (g, outline.foot, placed.at,
                      juce::Colours::black.withAlpha ((light ? Porcelain::footLight : Porcelain::footDark) * alpha));

            const auto white =
                light ? (hot ? Porcelain::tileLightOver : Porcelain::tileLight) : (hot ? Porcelain::tileDarkOver : Porcelain::tileDark);
            fill (g, outline.fill, placed.at, juce::Colours::white.withAlpha (white * alpha));

            if (light) // its edge, so that a white tile shows on a white plate
                fill (g, outline.inset, placed.at, juce::Colours::black.withAlpha (Porcelain::tileEdgeLight * alpha));

            if (on.has_value())
                drawGlaze (g, p, placed, *on, alpha);

            if (down)
                fill (g, outline.fill, placed.at,
                      juce::Colours::black.withAlpha ((light ? Porcelain::pressLight : Porcelain::pressDark) * alpha));
        }

        // A key that changes the music: a tile; one filled in its colour (the main button, an accented one) that colour on the
        // tile; on, the glaze of its on colour; what adds, an empty slot; an icon that opens something, etched.
        void drawButton (juce::Graphics& g, const Palette& p, const KeySpec& key)
        {
            const auto& state = key.state;
            const auto shape = classic::getFocusedFill (key);
            const auto placed = place (shape, key.bounds, Porcelain::tileCorner);
            const auto hot = state.enabled && state.over, down = state.enabled && state.down;
            const auto joined = key.shape.kind == MaterialShape::Kind::joined && (key.shape.joinedLeft || key.shape.joinedRight);
            const auto on = state.on && ! key.accented;
            const auto onColour = key.lit || key.fill.isTransparent() ? p.switchedOnEdge : key.fill;

            if (key.intent == ButtonIntent::add)
            {
                fill (g, getDashes (placed.outline), placed.at, p.textMuted.withMultipliedAlpha (Porcelain::slot * state.alpha));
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

                    fill (g, placed.outline.fill, placed.at, colour);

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
                    // on its outline, where the focus would be drawn over it in its colour (the same in the light mode).
                    const auto placed = place (classic::getFocusedFill (key), key.bounds, Porcelain::tileCorner);
                    const auto onColour = key.lit || key.fill.isTransparent() ? p.accent : key.fill;

                    if (key.accented)
                        fill (g, placed.outline.fill, placed.at, p.accent.withMultipliedAlpha (state.alpha));

                    drawEtched (g, p, placed, state.on && ! key.accented ? std::optional (onColour) : std::nullopt,
                                state.enabled && state.over, state.enabled && state.down, state.alpha);

                    if (state.focused)
                        drawFocus (g, p, key, Porcelain::tileCorner + Porcelain::focusCornerGrowth);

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
                {
                    // Raised, lit from above: its shade at its foot (all that shows of a shade under its opaque face), its face,
                    // a line of light along its top, its edge in the light.
                    const auto light = isLight (p);
                    const auto placed = place (key.shape, key.bounds, Porcelain::thumbCorner);
                    const auto& outline = placed.outline;
                    fill (g, outline.foot, placed.at,
                          juce::Colours::black.withAlpha (light ? Porcelain::knobShadeLight : Porcelain::knobShadeDark));
                    fill (g, outline.fill, placed.at,
                          light ? juce::Colours::white : p.surfaceRaised.interpolatedWith (p.text, Porcelain::thumbDark));
                    fill (g, outline.top, placed.at,
                          juce::Colours::white.withAlpha (
                              std::min (1.0f, (light ? Porcelain::knobLightLight : Porcelain::knobLightDark) * Porcelain::thumbLight)));

                    if (state.focused) // its edge the focus's, twice as wide: a second line inside the first, with one centre
                    {
                        const auto inner = place (key.shape.withArea (key.shape.area.reduced (Porcelain::thumbFocusInset)), key.bounds,
                                                  std::max (0.0f, Porcelain::thumbCorner - Porcelain::thumbFocusInset));
                        fill (g, outline.inset, placed.at, p.focus);
                        fill (g, inner.outline.inset, inner.at, p.focus);
                    }
                    else if (light)
                        fill (g, outline.inset, placed.at, juce::Colours::black.withAlpha (Porcelain::thumbEdgeLight));

                    return;
                }

                case KeyFace::displayPart:
                case KeyFace::tickBox:
                case KeyFace::radio:
                    // The display's text on its well, a tick box and a radio, as Classic's.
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
            // and that edge's ends. Drawn by JUCE's software renderer, the same on every platform, then made the platform's own
            // kind of picture once, which a paint draws without converting it.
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
                    juce::Image piece (juce::Image::SingleChannel, width, height, true, juce::SoftwareImageType());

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
            g.setColour (juce::Colours::black);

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
                        g.drawImageTransformed (piece,
                                                juce::AffineTransform::scale (area.getWidth() / (float) piece.getWidth(),
                                                                              area.getHeight() / (float) piece.getHeight())
                                                    .translated (area.getX(), area.getY()),
                                                true);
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

                    if (paths.look != Look::porcelain || ! isSameArea (paths.area, plate.area)
                        || ! juce::exactlyEqual (paths.radius, Porcelain::plateRadius))
                    {
                        paths.look = Look::porcelain;
                        paths.area = plate.area;
                        paths.radius = Porcelain::plateRadius;
                        paths.fill.clear();
                        paths.fill.addRectangle (plate.area);
                        addSoftRect (paths.fill, plate.area, Porcelain::plateRadius);
                        paths.fill.setUsingNonZeroWinding (false);
                        paths.edge.clear();
                    }

                    g.setColour (getTable (p));
                    g.fillPath (paths.fill);
                    return;
                }

                case PlateKind::ground:
                case PlateKind::column:
                case PlateKind::card:
                case PlateKind::cardEdge:
                    // A component's ground and a column inside a plate (no plate on a plate: a device's parts keep their lines),
                    // and a modal card (its edge over the dimmed window, its shadow's corners its own), as Classic's.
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
                    // A translucent shade of what it sits on.
                    if (field.fill.isTransparent())
                        return;

                    const auto placed = place (field.shape, field.bounds, Porcelain::tileCorner);
                    fill (g, placed.outline.fill, placed.at, getFieldShade (p, field.state.enabled ? 1.0f : ButtonTint::disabledAlpha));
                    return;
                }

                case FieldKind::search:
                {
                    // A field: its shade, the wash under the pointer over it.
                    const auto placed = place (field.shape.withArea (field.bounds), field.bounds, Porcelain::tileCorner);
                    fill (g, placed.outline.fill, placed.at, getFieldShade (p));

                    if (! field.fill.isTransparent())
                        fill (g, placed.outline.fill, placed.at, field.fill);

                    return;
                }

                case FieldKind::list:
                {
                    // A list to pick from is a tile, its foot inside its bounds.
                    const auto area = field.shape.area.reduced (0.0f, 0.5f).withTrimmedBottom (0.5f);
                    const auto placed = place (field.shape.withArea (area), field.bounds, Porcelain::tileCorner);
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
                    const auto placed = place (shape, field.bounds, Porcelain::tileCorner);
                    fill (g, placed.outline.inset, placed.at, field.edge.withMultipliedAlpha (field.state.alpha));
                    return;
                }

                case FieldKind::group:
                case FieldKind::meter:
                    classic::drawFieldEdge (g, field);
                    return;
            }
        }

        //==============================================================================
        // Room around a knob's disc in its picture: its shade below it, and a pixel.
        constexpr float knobMargin = Porcelain::knobDropMost + 1.0f;

        juce::Image makeKnobPicture (const Palette& p, const KnobKey& key)
        {
            const auto side = std::max (1, (int) std::ceil ((key.disc + knobMargin) * 2.0f * key.scale) + 1);
            juce::Image image (juce::Image::ARGB, side, side, true);
            juce::Graphics g (image);
            g.addTransform (juce::AffineTransform::scale (key.scale));

            const auto light = isLight (p);
            const auto body =
                juce::Rectangle<float> (key.disc * 2.0f, key.disc * 2.0f).translated (knobMargin, knobMargin) + key.phase / key.scale;
            juce::Path disc;
            disc.addEllipse (body);

            if (! key.enabled) // one that can't be turned doesn't stand up: flat, with no light on it
            {
                g.setColour (light ? p.surface.interpolatedWith (p.text, Porcelain::knobFlatLight)
                                   : p.surfaceRaised.interpolatedWith (p.text, Porcelain::knobFlatDark));
                g.fillPath (disc);
            }
            else
            {
                g.setColour (juce::Colours::black.withAlpha (light ? Porcelain::knobShadeLight : Porcelain::knobShadeDark));
                g.fillPath (disc, juce::AffineTransform::translation (0.0f, key.drop));
                const auto top = light ? juce::Colours::white : p.surfaceRaised.interpolatedWith (p.text, Porcelain::knobTopDark);
                const auto bottom = light ? p.surface.interpolatedWith (p.text, Porcelain::knobFootLight)
                                          : p.surfaceRaised.interpolatedWith (p.text, Porcelain::knobFootDark);
                g.setGradientFill (
                    juce::ColourGradient (top, body.getCentreX(), body.getY(), bottom, body.getCentreX(), body.getBottom(), false));
                g.fillPath (disc);

                juce::Graphics::ScopedSaveState state (g);
                g.reduceClipRegion (disc);
                g.setColour (juce::Colours::white.withAlpha (light ? Porcelain::knobLightLight : Porcelain::knobLightDark));
                g.fillRect (body.withHeight (1.0f));
            }

            if (light)
            {
                g.setColour (juce::Colours::black.withAlpha (Porcelain::knobEdgeLight));
                g.drawEllipse (body.reduced (0.5f), 1.0f);
            }

            return image;
        }

        void drawKnobBody (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob)
        {
            if (knob.disc <= 0.0f)
                return;

            // Its foot's shade inside the groove, never in the arcs' lane: a share of the groove down, and no further than a
            // pixel.
            const auto groove = knob.arc - knob.line / 2.0f - knob.disc;
            const auto drop = std::clamp (groove * Porcelain::knobDropShare, 0.0f, Porcelain::knobDropMost);
            const auto scale = std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
            // Drawn on whole pixels of its window at the window's scale: where it goes in them, the whole pixel it starts in, and
            // its place within that pixel in the picture. JUCE's Graphics doesn't say where its origin lies in its window's
            // pixels, which at 125 % and 150 % isn't on a whole one: the knob's place in its window does. JUCE workaround W75
            // (docs/juce-workarounds.md).
            const auto at = (knob.origin + knob.centre - juce::Point<float> (knob.disc + knobMargin, knob.disc + knobMargin)) * scale;
            const auto whole = juce::Point<float> (std::floor (at.x), std::floor (at.y));
            const KnobKey key { .disc = knob.disc,
                                .drop = drop,
                                .scale = scale,
                                .phase = at - whole,
                                .enabled = knob.state.enabled,
                                .raised = p.surfaceRaised.getARGB(),
                                .surface = p.surface.getARGB(),
                                .text = p.text.getARGB(),
                                .background = p.background.getARGB() };
            auto& kept = getKept();
            const auto& picture =
                kept.knobs.find (key, kept.now(), [&] { return KnobPicture { .key = key, .image = makeKnobPicture (p, key) }; });
            g.drawImageTransformed (picture.image, juce::AffineTransform::scale (1.0f / scale).translated (whole / scale - knob.origin));
        }
    } // namespace porcelain
} // namespace

//==============================================================================
// Each function's look a case of its own; Slate draws as Classic until it is built.
void drawPlate (juce::Graphics& g, Look look, const Palette& p, const PlateSpec& plate)
{
    if (look == Look::porcelain)
        porcelain::drawPlate (g, p, plate);
    else
        classic::drawPlate (g, look, p, plate);
}

int getPlateReach (Look look, const Palette& p, PlateKind kind)
{
    if (look != Look::porcelain || kind != PlateKind::panel || ! porcelain::isLight (p))
        return 0;

    return porcelain::getShadowMargin();
}

juce::Colour getFrameColour (Look look, const Palette& p)
{
    return look == Look::porcelain ? porcelain::getTable (p) : p.surface;
}

void drawKey (juce::Graphics& g, Look look, const Palette& p, const KeySpec& key)
{
    if (look == Look::porcelain)
        porcelain::drawKey (g, p, key);
    else
        classic::drawKey (g, p, key);
}

void drawLit (juce::Graphics& g, Look look, const Palette& p, const LitSpec& lit)
{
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
            return p.textBright;
        case LitKind::chosen:
            return lit.ink;
        case LitKind::filled:
            break;
    }

    // Porcelain glazes a key that is on rather than filling it: its ink its colour, as a lit legend (the accent's, the switch's
    // ink); one filled whatever its state (accented) keeps the place's.
    if (look == Look::porcelain && ! lit.accented)
    {
        const auto colour = lit.onColour.isTransparent() ? p.accent : lit.onColour.withAlpha (1.0f);
        return colour == p.accent ? p.switchedOnInk
                                  : colour.interpolatedWith (p.textBright, porcelain::isLight (p) ? Porcelain::litInkLiftLight
                                                                                                  : Porcelain::litInkLiftDark);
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
    else
        classic::drawFieldBody (g, field);
}

void drawFieldEdge (juce::Graphics& g, Look look, const Palette&, const FieldSpec& field)
{
    if (look == Look::porcelain)
        porcelain::drawFieldEdge (g, field);
    else
        classic::drawFieldEdge (g, field);
}

void drawField (juce::Graphics& g, Look look, const Palette& p, const FieldSpec& field)
{
    drawFieldBody (g, look, p, field);
    drawFieldEdge (g, look, p, field);
}

void drawLamp (juce::Graphics& g, Look look, const Palette& p, const LampSpec& lamp)
{
    if (look != Look::porcelain)
    {
        classic::drawLamp (g, p, lamp);
        return;
    }

    // Porcelain: its holder veiled as an etched mark is, its light as Classic's (the approved pictures' lamps).
    porcelain::drawKey (g, p, { .face = KeyFace::lampHolder, .state = lamp.holder, .shape = lamp.holderShape, .bounds = lamp.bounds });
    classic::drawLight (g, p, lamp);
}

void drawSlot (juce::Graphics& g, Look look, const Palette& p, const SlotSpec& slot)
{
    if (look != Look::porcelain)
    {
        classic::drawSlot (g, slot);
        return;
    }

    // Its dashes in the place's colour, fainter, just inside its outline, with continuous corners; the veil under the pointer.
    const auto placed = porcelain::place (slot.shape, slot.bounds, Porcelain::tileCorner);
    porcelain::fill (g, porcelain::getDashes (placed.outline), placed.at,
                     slot.edge.withMultipliedAlpha (Porcelain::slot * slot.state.alpha));

    if (slot.state.enabled && (slot.state.over || slot.state.down))
        porcelain::fill (g, placed.outline.fill, placed.at, porcelain::getVeil (p, slot.state.down));
}

void drawKnobBody (juce::Graphics& g, Look look, const Palette& p, const KnobBodySpec& knob)
{
    // Classic: none, a knob is its arcs on the surface.
    if (look == Look::porcelain)
        porcelain::drawKnobBody (g, p, knob);
}

juce::Colour getKnobPointerInk (Look look, const Palette& p, bool enabled)
{
    if (! enabled)
        return p.textMuted;

    return look == Look::porcelain ? p.textBright : p.text;
}

MaterialsMade getMaterialsMade()
{
    const auto& kept = porcelain::getKept();
    return { .outlines = kept.outlines.made, .knobPictures = kept.knobs.made, .shadows = kept.shadows.made };
}
} // namespace phazite::ui
