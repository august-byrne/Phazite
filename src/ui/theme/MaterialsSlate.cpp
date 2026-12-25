// SPDX-License-Identifier: AGPL-3.0-or-later
// Slate's drawings of the materials, and what leaves their glows out for a test (GlowsLeftOut).
#include "ButtonRole.h"
#include "DesignTokens.h"
#include "Materials.h"
#include "MaterialsLooks.h"
#include "MaterialsShapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace phazite::ui
{
namespace
{
    // While above 0, no look draws its glows (GlowsLeftOut): a test's.
    int glowsLeftOut = 0;
} // namespace

//==============================================================================
// Slate (the Slate group of the design tokens): cut slate, matte, for what stays still, parted by scored lines; a honed key of
// lighter slate for what changes the music; marks engraved into the slate for the workspace; what is on lit from within, in
// amber (the switch's edge, the accent) or its own colour; fern (the playing colour) for the empty slots and the lamps of
// what plays. Its shapes are cut square, with their own small plain corners, kept as Porcelain's are (getOutline()); its
// blooms and glows are masks kept by their size and scale (GlowKey).
namespace materialsInternal::slate
{
    // The veil of what is under the pointer, on an engraved mark (held down: deeper).
    juce::Colour getVeil (const Palette& p, bool down, float alpha)
    {
        return p.text.withAlpha ((down ? Slate::veilDown : Slate::veilOver) * alpha);
    }

    namespace
    {
        // A bed cut into the slate: a darker shade of what it sits on.
        juce::Colour getBed (const Palette& p, float alpha = 1.0f)
        {
            return juce::Colours::black.withAlpha ((isLight (p) ? Slate::bedLight : Slate::bedDark) * alpha);
        }
    } // namespace

    // A shape's outline in Slate: cut square, its corners its own (small and plain), square where it joins a neighbour.
    Placed cut (const MaterialShape& shape, juce::Rectangle<float> bounds, juce::Point<float> origin)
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

    namespace
    {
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
    } // namespace

    // Lit from within, in its colour: its face tinted in it (Slate::litDark, litLight), the bloom behind it in the dark, the
    // wash under the pointer over it, and its rim a pixel inside its edge (getRim()), which keeps it 3:1 from what is off
    // without the bloom.
    void drawLitFace (juce::Graphics& g, const Palette& p, const MaterialShape& shape, const Placed& placed, juce::Colour colour,
                      LitIn litIn, float alpha, std::optional<juce::Colour> wash)
    {
        fillOutline (g, placed, colour.withMultipliedAlpha ((isLight (p) ? Slate::litLight : Slate::litDark) * alpha));
        drawBloom (g, p, shape, colour, alpha);

        if (wash.has_value())
            fillOutline (g, placed, *wash);

        edgeOutline (g, placed, getRim (p, colour, litIn).withMultipliedAlpha (alpha));
    }

    namespace
    {
        // What a key is lit in while on, and that colour: the switch's where it is drawn as one or is on in the theme's colour
        // (KeySpec::litIn), or has no colour at all.
        std::pair<LitIn, juce::Colour> getOnColour (const Palette& p, const KeySpec& key)
        {
            if (key.lit || key.litIn == LitIn::switchColours || key.fill.isTransparent())
                return { LitIn::switchColours, p.switchedOnEdge };

            return { LitIn::ownColour, key.fill };
        }
    } // namespace

    // A stone key: a honed tile of lighter slate (translucent white, so that the slate's tone shows through), the light along
    // its top arris, the shade of its thickness at its foot (none while held down, never under its face), pressed while held.
    void drawStoneKey (juce::Graphics& g, const Palette& p, const Placed& placed, bool hot, bool down, float alpha)
    {
        const auto light = isLight (p);

        if (! down)
            drawPart (g, placed, Part::foot, juce::Colours::black.withAlpha ((light ? Slate::keyFootLight : Slate::keyFootDark) * alpha));

        const auto white =
            light ? (hot ? Slate::keyFaceLightOver : Slate::keyFaceLight) : (hot ? Slate::keyFaceDarkOver : Slate::keyFaceDark);
        fillOutline (g, placed, juce::Colours::white.withAlpha (white * alpha));
        fillTop (g, placed, juce::Colours::white.withAlpha ((light ? Slate::keyArrisLight : Slate::keyArrisDark) * alpha));

        if (down)
            fillOutline (g, placed, juce::Colours::black.withAlpha ((light ? Slate::keyPressLight : Slate::keyPressDark) * alpha));
    }

    namespace
    {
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

                if (! field.ground.isTransparent())
                    fillOutline (g, placed, field.ground);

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
                drawStoneKey (g, p, cut (field.shape.withArea (area), field.bounds, field.origin), field.state.enabled && field.state.over,
                              false, field.state.alpha);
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
} // namespace materialsInternal::slate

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
