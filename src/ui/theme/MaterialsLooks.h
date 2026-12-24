// SPDX-License-Identifier: AGPL-3.0-or-later
// Each look's own drawings of the materials (Materials.h), for Materials.cpp, which picks a look's, and for the looks that
// draw some of theirs with another's. What each draws is told where it is defined: MaterialsClassic.cpp,
// MaterialsPorcelain.cpp, MaterialsSlate.cpp.
#pragma once

#include "DesignTokens.h"
#include "Materials.h"
#include "MaterialsShapes.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui::materialsInternal
{
namespace classic
{
    void drawPlate (juce::Graphics& g, Look look, const Palette& p, const PlateSpec& plate);
    void drawLit (juce::Graphics& g, const LitSpec& lit);
    MaterialShape getFocusedFill (const KeySpec& key);
    void drawFocus (juce::Graphics& g, const Palette& p, const KeySpec& key);
    void drawButton (juce::Graphics& g, const Palette& p, const KeySpec& key);
    void drawKey (juce::Graphics& g, const Palette& p, const KeySpec& key);
    void drawFieldBody (juce::Graphics& g, const FieldSpec& field);
    void drawFieldEdge (juce::Graphics& g, const FieldSpec& field);
    void drawLight (juce::Graphics& g, const Palette& p, const LampSpec& lamp);
    void drawLamp (juce::Graphics& g, const Palette& p, const LampSpec& lamp);
    MaterialShape getFocusedSlot (const SlotSpec& slot);
    void drawSlot (juce::Graphics& g, const Palette& p, const SlotSpec& slot);
} // namespace classic

namespace porcelain
{
    using namespace kept;

    juce::Colour getTable (const Palette& p);
    juce::Colour getGlaze (const Palette& p, juce::Colour colour);
    juce::Colour getVeil (const Palette& p, bool down, float alpha = 1.0f);
    void drawTile (juce::Graphics& g, const Palette& p, const Placed& placed, std::optional<juce::Colour> on, bool hot, bool down,
                   float alpha);
    void drawKey (juce::Graphics& g, const Palette& p, const KeySpec& key);
    int getShadowMargin();
    void drawPlate (juce::Graphics& g, const Palette& p, const PlateSpec& plate);
    void drawFieldBody (juce::Graphics& g, const Palette& p, const FieldSpec& field);
    void drawFieldEdge (juce::Graphics& g, const FieldSpec& field);
    void drawKnobBody (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob);
} // namespace porcelain

namespace slate
{
    using namespace kept;

    juce::Colour getVeil (const Palette& p, bool down, float alpha = 1.0f);
    Placed cut (const MaterialShape& shape, juce::Rectangle<float> bounds, juce::Point<float> origin = {});
    juce::Colour getFadedInk (juce::Colour surface, juce::Colour colour, double contrast);
    void drawLitFace (juce::Graphics& g, const Palette& p, const MaterialShape& shape, const Placed& placed, juce::Colour colour,
                      LitIn litIn, float alpha, std::optional<juce::Colour> wash = std::nullopt);
    void drawStoneKey (juce::Graphics& g, const Palette& p, const Placed& placed, bool hot, bool down, float alpha);
    void drawKey (juce::Graphics& g, const Palette& p, const KeySpec& key);
    void drawPlate (juce::Graphics& g, const Palette& p, const PlateSpec& plate);
    void drawFieldBody (juce::Graphics& g, const Palette& p, const FieldSpec& field);
    void drawFieldEdge (juce::Graphics& g, const FieldSpec& field);
    void drawLamp (juce::Graphics& g, const Palette& p, const LampSpec& lamp);
    void drawSlot (juce::Graphics& g, const Palette& p, const SlotSpec& slot);
    void drawKnobBody (juce::Graphics& g, const Palette& p, const KnobBodySpec& knob);
} // namespace slate
} // namespace phazite::ui::materialsInternal
