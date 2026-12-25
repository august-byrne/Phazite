// SPDX-License-Identifier: AGPL-3.0-or-later
// Porcelain's drawings of the materials.
#include "ButtonRole.h"
#include "DesignTokens.h"
#include "Materials.h"
#include "MaterialsLooks.h"
#include "MaterialsShapes.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

//==============================================================================
// Porcelain (the Porcelain group of the design tokens), as the look's trial approved it (Porcelain 4).
namespace phazite::ui::materialsInternal::porcelain
{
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
juce::Colour getVeil (const Palette& p, bool down, float alpha)
{
    return p.text.withAlpha ((down ? Porcelain::veilDown : Porcelain::veilOver) * alpha);
}

namespace
{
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
} // namespace

// A tile laid on the plate: flat, translucent white so that the plate's tone shows through; in the light mode its
// thickness a pixel of shade at its foot, in the dark (where a shade under it read as a hard black lip, and tone alone
// parts it from the plate, as it parts the plates) a crown, light catching the inside of its upper half; neither while
// held down. While on, the glaze over it.
void drawTile (juce::Graphics& g, const Palette& p, const Placed& placed, std::optional<juce::Colour> on, bool hot, bool down, float alpha)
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

namespace
{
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
} // namespace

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

            drawEtched (g, p, placed, state.on && ! key.accented ? std::optional (onColour) : std::nullopt, state.enabled && state.over,
                        state.enabled && state.down, state.alpha);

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
                g.fillEllipse (box.withSizeKeepingCentre (box.getWidth() * ChoiceTint::radioDot, box.getHeight() * ChoiceTint::radioDot));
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

namespace
{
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
                    juce::DropShadow (juce::Colours::black.withAlpha (Porcelain::shadowFar), juce::roundToInt (Porcelain::shadowFarRadius),
                                      { 0, juce::roundToInt (Porcelain::shadowFarDrop) })
                        .drawForPath (g, outline);
                    juce::DropShadow (juce::Colours::black.withAlpha (Porcelain::shadowNear),
                                      juce::roundToInt (Porcelain::shadowNearRadius), { 0, juce::roundToInt (Porcelain::shadowNearDrop) })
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
} // namespace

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

            if (paths.look != Look::porcelain || ! isSameArea (paths.area, plate.area) || ! juce::exactlyEqual (paths.radius, radius))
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

                if (std::any_of (std::begin (corners), std::end (corners),
                                 [&g] (const auto& corner) { return g.clipRegionIntersects (corner.getSmallestIntegerContainer()); }))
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

            if (! field.ground.isTransparent())
                fillOutline (g, placed, field.ground);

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
            const auto placed = place (field.shape.withArea (area), field.bounds, Porcelain::tileCorner, Look::porcelain, field.origin);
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
} // namespace phazite::ui::materialsInternal::porcelain
