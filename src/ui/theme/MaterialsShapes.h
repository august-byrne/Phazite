// SPDX-License-Identifier: AGPL-3.0-or-later
// What the drawings of the materials (Materials.h) share, for Materials.cpp and the looks' files (MaterialsLooks.h) alone: what
// a drawing asks of an area or a theme, the outline a switch's key is drawn by, and what Porcelain and Slate keep between
// paints, with what they draw of it (kept).
#pragma once

#include "DesignTokens.h"
#include "Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <deque>
#include <optional>

namespace phazite::ui::materialsInternal
{
bool isSameArea (juce::Rectangle<float> a, juce::Rectangle<float> b);
bool isLight (const Palette& p);
bool isFilledWhenOn (const Palette& p);
void fillExact (juce::Graphics& g, juce::Rectangle<float> area, float corner, juce::Colour colour);
void fillExactEdge (juce::Graphics& g, juce::Rectangle<float> area, float corner, float width, juce::Colour colour);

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
    inline constexpr float softCornerReach = 1.52866483f; // how far along each side, in radii, a continuous corner reaches

    void addSoftRect (juce::Path& path, juce::Rectangle<float> a, float r, bool tl = true, bool tr = true, bool br = true, bool bl = true);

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
            auto& entry =
                entries.size() < limit
                    ? entries.emplace_back()
                    : *std::min_element (entries.begin(), entries.end(), [] (const Entry& a, const Entry& b) { return a.used < b.used; });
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
            return juce::exactlyEqual (disc, other.disc) && juce::exactlyEqual (drop, other.drop) && juce::exactlyEqual (scale, other.scale)
                   && juce::exactlyEqual (phase.x, other.phase.x) && juce::exactlyEqual (phase.y, other.phase.y) && enabled == other.enabled
                   && look == other.look && raised == other.raised && surface == other.surface && text == other.text
                   && background == other.background;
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

    Kept& getKept();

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

    Placed place (const MaterialShape& shape, juce::Rectangle<float> bounds, float corner, Look look = Look::porcelain,
                  juce::Point<float> origin = {});
    void fillOutline (juce::Graphics& g, const Placed& placed, juce::Colour colour);
    void edgeOutline (juce::Graphics& g, const Placed& placed, juce::Colour colour);
    void fillTop (juce::Graphics& g, const Placed& placed, juce::Colour colour);
    void drawPart (juce::Graphics& g, const Placed& placed, Part part, juce::Colour colour);
    void drawWideFocus (juce::Graphics& g, const Palette& p, const MaterialShape& shape, float corner, Look look);

    //==============================================================================
    // A knob's body and a fader's thumb, raised and lit from above, by a look's numbers (Porcelain's group, Slate's).
    struct RaisedRecipe
    {
        float shadeDark = 0.0f, shadeLight = 0.0f;                        // the shade at its foot
        float topDark = 0.0f, footDark = 0.0f, footLight = 0.0f;          // a knob's face from its top to its foot, toward the text
        float lightDark = 0.0f, lightLight = 0.0f;                        // the light along its top
        float edgeLight = 0.0f;                                           // a knob's edge in the light mode
        float flatDark = 0.0f, flatLight = 0.0f;                          // a knob that can't be turned, flat: toward the text
        float dropShare = 0.0f, dropMost = 0.0f;                          // how far a knob's shade drops: a share of its groove, at most
        float thumbDark = 0.0f, thumbLight = 0.0f, thumbEdgeLight = 0.0f; // a thumb's face, its light, its edge in the light
        float thumbCorner = 0.0f, thumbFocusInset = 0.0f;                 // a thumb's corners, its focus's second line
        Look look = Look::porcelain;
        bool darkFoot = true; // a thumb's foot's shade in the dark mode too (Slate's stone key), else in the light alone
    };

    void drawRaisedKnob (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob, const RaisedRecipe& recipe, Look look);
    void drawRaisedThumb (juce::Graphics& g, const Palette& p, const KeySpec& key, const RaisedRecipe& recipe);
} // namespace kept
} // namespace phazite::ui::materialsInternal
