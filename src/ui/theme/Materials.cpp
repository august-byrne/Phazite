// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Materials.h"
#include "LookAndFeel.h"
#include "MaterialsLooks.h"
#include "MaterialsShapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace phazite::ui
{
using namespace materialsInternal;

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
} // namespace phazite::ui
