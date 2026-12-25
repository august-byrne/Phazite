// SPDX-License-Identifier: AGPL-3.0-or-later
// The shapes that the looks' drawings share (MaterialsShapes.h).
#include "MaterialsShapes.h"
#include "DesignTokens.h"
#include "Materials.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
#include <vector>

namespace phazite::ui::materialsInternal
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

namespace
{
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
} // namespace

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

namespace kept
{
    void addSoftRect (juce::Path& path, juce::Rectangle<float> a, float r, bool tl, bool tr, bool br, bool bl)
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

    namespace
    {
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

        const juce::Path& getPartPath (const Outline& outline, Part part)
        {
            return part == Part::foot ? outline.foot : part == Part::crown ? outline.crown : getDashes (outline);
        }
    } // namespace

    Kept& getKept()
    {
        JUCE_ASSERT_MESSAGE_THREAD
        return *Kept::getInstance();
    }

    namespace
    {
        // The outline of a shape this size.
        const Outline& getOutline (const OutlineKey& key)
        {
            auto& kept = getKept();
            return kept.outlines.find (key, kept.now(), [&key] { return makeOutline (key); });
        }

        // How many of a shape's corners fit along its shorter side, the most they may be: two, where they would meet; in
        // Porcelain as many as a continuous corner as large did, which reached 1.53 radii along a side (softCornerReach), so
        // that a short key's corners are no rounder than they were (a quarter circle meets a continuous corner of its radius
        // halfway round, and lies within a tenth of a pixel of it at Porcelain's corners).
        float getCornerFit (Look look)
        {
            return look == Look::porcelain ? 2.0f * softCornerReach : 2.0f;
        }
    } // namespace

    Placed place (const MaterialShape& shape, juce::Rectangle<float> bounds, float corner, Look look, juce::Point<float> origin)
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

    namespace
    {
        void fill (juce::Graphics& g, const juce::Path& path, const juce::AffineTransform& at, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillPath (path, at);
        }
    } // namespace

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

    namespace
    {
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
    } // namespace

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
            g.drawImageTransformed (
                picture.image, juce::AffineTransform::translation (first.x + (float) picture.offset.x, first.y + (float) picture.offset.y)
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

    namespace
    {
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
    } // namespace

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
} // namespace phazite::ui::materialsInternal
