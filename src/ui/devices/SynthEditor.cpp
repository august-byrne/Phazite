// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SynthEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "ParameterControls.h"
#include "WavePicture.h"
#include "devices/core/Values.h"
#include "devices/synth/Synth.h"
#include "devices/wavetable/FactoryWavetables.h"
#include "model/base/RealPath.h"
#include "model/base/Utf8.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/StepButton.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Synth;

    constexpr int pointsPerWave = 72;               // where each slice's wave is drawn through
    constexpr int playedPoints = 4 * pointsPerWave; // and the one it plays, through its warp (sync's repeats among them)

    // A table's drawing: its name's strip a pill inset in its top, Space::s in from its sides and top, floating over the
    // slices, which take the drawing's whole height under it: the back ones rise to the strip's foot, and every slice's wave,
    // the one played at any depth among them, stays whole under it.
    juce::Rectangle<int> getNameStrip (juce::Rectangle<int> drawing)
    {
        return drawing.reduced (Space::s).removeFromTop (WavetableTint::nameHeight);
    }

    constexpr int stripFoot = Space::s + WavetableTint::nameHeight;

    // How far a slice's wave reaches from its box's middle, up and down, as a part of the box's height: the box's top a
    // little above its highest peak.
    constexpr float waveReach = 0.45f;

    juce::String getOscillatorName (int osc)
    {
        return words::synthEditor::oscillators::name (osc + 1);
    }

    // An oscillator's table's name with the menu's chevron after it, which opens the menu of the tables: a sound file's name cut
    // with an ellipsis where it is wider than the room it has. It takes the whole strip between the arrows, so that a click
    // anywhere on the pill between them opens the menu, and draws its name, its hover and its focus centred in it, as wide as
    // the name. Space clicks it, as Enter does.
    class TableName : public juce::Button
    {
    public:
        explicit TableName (const juce::String& oscillator)
            : juce::Button (words::synthEditor::oscillators::wavetableChoice (oscillator))
        {
            setButtonIntent (*this, ButtonIntent::open); // a menu of the tables
            setTitle (getName());
        }

        // Its name, and its tooltip: what it does, or a sound file's whole name, which the button may cut.
        void show (const juce::String& name, bool isFile)
        {
            setButtonText (name);
            setTooltip (isFile ? juce::String (words::synthEditor::tooltips::tableFile (name))
                               : juce::String (words::synthEditor::tooltips::choosesTheTableThis));
        }

        // As wide as its name and its chevron, between margins.
        int getIdealWidth() const
        {
            return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (getFont(), getButtonText()))) + 2 * Space::xs
                   + (int) RowMenuButtonTint::arrowGap + (int) RowMenuButtonTint::arrowSize;
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.isKeyCode (juce::KeyPress::spaceKey))
            {
                triggerClick();
                return true;
            }

            return juce::Button::keyPressed (key);
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto& p = getPalette (*this);
            const auto bounds = getLocalBounds().toFloat();
            const auto area = bounds.withSizeKeepingCentre (std::min ((float) getIdealWidth(), bounds.getWidth()), bounds.getHeight());

            if (over || down)
            {
                g.setColour (p.hover);
                g.fillRoundedRectangle (area, getShapeCorner (*this, cornerRadius));
            }

            if (isDrawnFocused (*this))
            {
                g.setColour (p.focus);
                g.drawRoundedRectangle (area.reduced (0.5f), getShapeCorner (*this, cornerRadius), 1.0f);
            }

            auto inside = area.reduced ((float) Space::xs, 0.0f);
            const auto colour = over ? p.textBright : p.text;
            chevron.draw (g, inside.removeFromRight (RowMenuButtonTint::arrowSize), colour);
            inside.removeFromRight ((float) RowMenuButtonTint::arrowGap);
            g.setColour (colour);
            g.setFont (getFont());
            g.drawText (getButtonText(), inside, juce::Justification::centred, true);
        }

    private:
        TintedIcon chevron { Icon::expanded };

        static juce::Font getFont() { return juce::Font (juce::FontOptions (TextSize::small)); }
    };

    // An oscillator's part: its table's drawing over its controls in one row, in their order (the Position knob; Pitch over Fine,
    // strips that carry their names; the Warp's list over its amount's strip, named Warp, as the list's words say what it
    // is; the Level knob), or where the part is narrower than that row (a third of the dock), two over two in the same order.
    // The drawing takes the height left over.
    class OscillatorContent : public juce::Component
    {
    public:
        OscillatorContent (juce::Component& table, std::array<ParameterControls*, 4> controls)
            : picture (table),
              cells (controls)
        {
            addAndMakeVisible (picture);

            for (size_t cell = 0; cell < cells.size(); ++cell)
            {
                if (! isKnob (cell))
                    cells[cell]->spreadStrips(); // its strips as wide as the cell placeRow() gives them

                addAndMakeVisible (*cells[cell]);
            }
        }

        // The cells side by side, each at its own width (each holds the gap after it).
        int getRowWidth() const { return widthOf (0) + widthOf (1) + widthOf (2) + widthOf (3); }

        // A row is as tall as a knob with its name and value; two over two, two rows, one on the other as a grid's are.
        static int getRowHeight() { return ParameterControls::getCellHeight (ParameterControls::Size::compact); }
        int getControlsHeightAt (int width) const { return (width >= getRowWidth() ? 1 : 2) * getRowHeight(); }

        // Whether its controls are in one row now.
        bool isInOneRow() const { return getWidth() >= getRowWidth(); }

        void resized() override
        {
            auto area = getLocalBounds();
            auto controls = area.removeFromBottom (getControlsHeightAt (getWidth()));
            area.removeFromBottom (Space::xs);
            picture.setBounds (area);

            if (isInOneRow())
            {
                placeRow (controls, { 0, 1, 2, 3 });
                return;
            }

            placeRow (controls.removeFromTop (getRowHeight()), { 0, 1 });
            placeRow (controls, { 2, 3 });
        }

    private:
        juce::Component& picture;                // the editor's
        std::array<ParameterControls*, 4> cells; // the editor's: Position, Pitch and Fine, Warp and Amount, Level

        int widthOf (size_t cell) const { return cells[cell]->getPreferredWidth(); }
        static bool isKnob (size_t cell) { return cell == 0 || cell == 3; }

        // The widest a cell grows to: a knob's its own, a strip's ValueStripTint::widest with its gap (or its own, if wider).
        int widestOf (size_t cell) const
        {
            return isKnob (cell) ? widthOf (cell) : std::max (widthOf (cell), ValueStripTint::widest + Space::xs);
        }

        // Cells side by side, each as tall as it is, in the row's middle. Where the row has width to spare, the strips' cells
        // take it first, alike, each up to its widest, and the gaps between the cells what is left, alike, so that the row
        // spans the drawing; where the row is narrower than they are, the strips' cells narrowed alike, the knobs' whole.
        void placeRow (juce::Rectangle<int> row, std::initializer_list<size_t> which)
        {
            std::array<int, 4> widths {};
            auto used = 0, numStrips = 0;

            for (const auto cell : which)
            {
                widths[cell] = widthOf (cell);
                used += widths[cell];
                numStrips += isKnob (cell) ? 0 : 1;
            }

            // Short: the strips narrowed alike. Spare: a pixel at a time to each strip in turn that is short of its widest.
            if (const auto shortBy = used - row.getWidth(); shortBy > 0 && numStrips > 0)
            {
                auto narrowed = 0;

                for (const auto cell : which)
                    if (! isKnob (cell))
                        widths[cell] -= shortBy / numStrips + (narrowed++ < shortBy % numStrips ? 1 : 0);

                used = row.getWidth();
            }

            for (auto grew = true; grew && used < row.getWidth();)
            {
                grew = false;

                for (const auto cell : which)
                    if (used < row.getWidth() && widths[cell] < widestOf (cell))
                    {
                        ++widths[cell];
                        ++used;
                        grew = true;
                    }
            }

            const auto spare = std::max (0, row.getWidth() - used);
            const auto numGaps = (int) which.size() - 1;
            auto spread = 0;

            for (const auto cell : which)
            {
                const auto width = widths[cell];
                cells[cell]->setBounds (row.removeFromLeft (width).withSizeKeepingCentre (width, cells[cell]->getPreferredHeight()));

                if (spare > 0 && spread < numGaps)
                    row.removeFromLeft (spare / numGaps + (spread++ < spare % numGaps ? 1 : 0));
            }
        }
    };

    // The sub and the noise, a row each: the two levels in one column at the left, so that the eye reads the mix down one
    // line, and after each its other controls in their order, the sub's Octave and Shape, the noise's Color. Where a row's
    // controls don't fit beside its level in one line (beside Osc 1 on the dock's page), they wrap in order, each line after
    // the levels' column; where one is wider than the room after that column (the Shape's four pictures at a third of the
    // dock), it takes a line of its own under the level, from the part's left edge, whole.
    class SubAndNoiseContent : public juce::Component
    {
    public:
        // The sub's level, Octave and Shape; the noise's level and Color.
        explicit SubAndNoiseContent (std::array<ParameterControls*, 5> controls)
            : cells (controls)
        {
            for (auto* cell : cells)
                addAndMakeVisible (*cell);
        }

        // Each row in one line; and the least width each control is still whole at, the Shape under the sub's level if it
        // must be.
        int getOneLineWidth() const { return levelWidth() + std::max (widthOf (octave) + widthOf (shape), widthOf (colour)); }
        int getWrappedWidth() const { return std::max (levelWidth() + std::max (widthOf (octave), widthOf (colour)), widthOf (shape)); }

        int getHeightAt (int width) const
        {
            auto height = 0;

            for (const auto& row : rows)
                height += placeRow (row, { 0, height, width, 0 }, false);

            return height;
        }

        void resized() override
        {
            auto top = 0;

            for (const auto& row : rows)
                top += placeRow (row, { 0, top, getWidth(), 0 }, true);
        }

    private:
        enum Cell : size_t
        {
            subLevel,
            octave,
            shape,
            noiseLevel,
            colour
        };

        struct Row
        {
            Cell level;
            std::vector<Cell> others;
        };

        const std::array<ParameterControls*, 5> cells; // the editor's
        const std::vector<Row> rows { { subLevel, { octave, shape } }, { noiseLevel, { colour } } };

        int widthOf (Cell cell) const { return cells[cell]->getPreferredWidth(); }
        int heightOf (Cell cell) const { return cells[cell]->getPreferredHeight(); }
        int levelWidth() const { return std::max (widthOf (subLevel), widthOf (noiseLevel)); }

        // A row at the top of the area, its level at the left and the others after it in lines, each as wide as it is; one
        // wider than the room after the levels' column on a line of its own under the level, from the area's left edge (no
        // wider than the area). Returns its height, and places its controls if asked.
        int placeRow (const Row& row, juce::Rectangle<int> area, bool place) const
        {
            const auto left = area.getX() + levelWidth();
            const auto room = std::max (0, area.getRight() - left);
            auto x = left, lineTop = area.getY(), lineHeight = 0;

            for (const auto cell : row.others)
            {
                const auto width = widthOf (cell);

                if (width > room)
                {
                    lineTop = std::max (lineTop + lineHeight, area.getY() + heightOf (row.level));

                    if (place)
                        cells[cell]->setBounds (area.getX(), lineTop, std::min (width, area.getWidth()), heightOf (cell));

                    lineTop += heightOf (cell);
                    lineHeight = 0;
                    x = left;
                    continue;
                }

                if (x > left && x + width > left + room)
                {
                    lineTop += lineHeight;
                    lineHeight = 0;
                    x = left;
                }

                if (place)
                    cells[cell]->setBounds (x, lineTop, width, heightOf (cell));

                x += width;
                lineHeight = std::max (lineHeight, heightOf (cell));
            }

            if (place)
                cells[row.level]->setBounds (area.getX(), area.getY(), widthOf (row.level), heightOf (row.level));

            return std::max (heightOf (row.level), lineTop + lineHeight - area.getY());
        }
    };

    // The filter's part: its response over its controls, four to a row where they fit whole (the dock's page); narrower (at a
    // maximized window's dock, where the filter's column is as narrow as the oscillators' rows let it be, and at a third of
    // the dock where it is tall enough), in as many columns as fit whole, in more rows, the response lower, down to its least,
    // so that no name or control is squeezed; where the height doesn't hold those rows (a third of the default dock), in as
    // many columns as their knobs fit, narrowed. Beside an oscillator's drawing, its top on the same line (a maximized
    // window's dock), the response is no taller than that drawing, so that the two end on one line too; the controls stay
    // where they are, at its foot, the room it gives under the response.
    class FilterContent : public juce::Component,
                          private juce::ComponentListener
    {
    public:
        FilterContent (juce::Component& response, ParameterControls& filterControls)
            : picture (response),
              controls (filterControls)
        {
            controls.wrapWhereNarrow();
            addAndMakeVisible (picture);
            addAndMakeVisible (controls);
        }

        ~FilterContent() override
        {
            if (beside != nullptr)
                beside->removeComponentListener (this);
        }

        // The oscillator's drawing it lines its response up with, wherever the two stand side by side.
        void lineUpWith (juce::Component& drawing)
        {
            beside = &drawing;
            drawing.addComponentListener (this);
        }

        // The response's height, as the FM synth's and the Sampler's filters draw theirs (SynthEditorBase::makeFilterPart()),
        // wanted and least, over the controls' rows at a width: in whole columns where it is that tall, else narrowed.
        static constexpr int pictureHeight = 70, pictureMinimumHeight = 40;

        DeviceLayout::Part::Heights getHeightsAt (int width) const
        {
            return { .height = pictureHeight + Space::xs + controls.getPreferredHeightForWidth (width),
                     .minimum = pictureMinimumHeight + Space::xs + controls.getHeightForWidth (width) };
        }

        // At a width and height, what its controls' last row, at its foot, leaves free at its right (the level's room).
        DeviceLayout::EndRoom getRoomAtEnd (int width, int height) const
        {
            const auto controlsHeight = getControlsHeightAt (width, height);
            const auto room = controls.getRoomAtEnd (width, controlsHeight);
            const auto offset = juce::Point<int> (0, height - controlsHeight);
            return { room.room + offset, room.cell + offset };
        }

        void resized() override
        {
            auto area = getLocalBounds();
            controls.setBounds (area.removeFromBottom (getControlsHeightAt (getWidth(), getHeight())));
            area.removeFromBottom (Space::xs);
            picture.setBounds (area.withHeight (std::min (area.getHeight(), getLinedUpHeight())));
        }

    private:
        juce::Component& picture;    // the editor's
        ParameterControls& controls; // the editor's
        juce::Component::SafePointer<juce::Component> beside;

        // The height of the oscillator's drawing beside it, where both show and their tops are on one line, and it is no
        // shorter than the response's least; else no limit.
        int getLinedUpHeight() const
        {
            constexpr int none = std::numeric_limits<int>::max();

            if (beside == nullptr || ! beside->isShowing() || ! isShowing())
                return none;

            const auto drawing = getLocalArea (beside->getParentComponent(), beside->getBounds());
            return drawing.getY() == 0 && drawing.getHeight() >= pictureMinimumHeight ? drawing.getHeight() : none;
        }

        // The drawing moved, grew or showed (laid out after it, or on another page): placed again.
        void componentMovedOrResized (juce::Component&, bool, bool) override { resized(); }
        void componentVisibilityChanged (juce::Component&) override { resized(); }

        // Its controls' rows at a width and height: in whole columns where the response keeps its least over them, else
        // narrowed.
        int getControlsHeightAt (int width, int height) const
        {
            const auto whole = controls.getPreferredHeightForWidth (width);
            return height - Space::xs - whole >= pictureMinimumHeight ? whole : controls.getHeightForWidth (width);
        }
    };
} // namespace

//==============================================================================
class SynthEditor::TableView : public juce::Component,
                               public juce::SettableTooltipClient,
                               public juce::DragAndDropTarget,
                               public juce::FileDragAndDropTarget
{
public:
    TableView (SynthEditor& e, int index, ParameterHandle positionHandle)
        : editor (e),
          osc (index),
          position (std::move (positionHandle)),
          name (getOscillatorName (index)),
          previous (words::synthEditor::oscillators::previousTable (getOscillatorName (index)), StepButton::Direction::back,
                    words::synthEditor::tooltips::playsTheTableBefore),
          next (words::synthEditor::oscillators::nextTable (getOscillatorName (index)), StepButton::Direction::forward,
                words::synthEditor::tooltips::playsTheNextTable)
    {
        setTitle (words::synthEditor::oscillators::wavetable (getOscillatorName (osc)));
        setTooltip (words::synthEditor::tooltips::dragRightOrUp);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        drag.onCancelled = [this] { repaint(); };

        // All of it under its name's strip's foot: the position, by a drag alone (no double-click or menu of the grammar's, which its
        // knob has). Under the pointer, what a drag moves lights up: the frame it plays.
        drag.makeHandles = []
        {
            return std::vector<graph::Handle> { { .shape = graph::Handle::Shape::area,
                                                  .up = { (float) stripFoot, graph::Handle::everywhere.getEnd() },
                                                  .cursor = juce::MouseCursor::DraggingHandCursor,
                                                  .revertsOnDoubleClick = false } };
        };

        // Along its top: the table's name, which opens the menu of the tables under it, between arrows that step through the
        // factory tables.
        name.onClick = [this] { editor.getTableMenu (osc).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&name)); };
        previous.onClick = [this] { editor.stepTable (osc, -1); };
        next.onClick = [this] { editor.stepTable (osc, 1); };

        for (auto* button : std::initializer_list<juce::Button*> { &previous, &name, &next })
            addAndMakeVisible (button);
    }

    juce::Button& getNameButton() noexcept { return name; }
    juce::Button& getStep (bool forward) noexcept { return forward ? next : previous; }

    // The table it draws, and its name: a factory table's, or a sound file's.
    void setTable (std::shared_ptr<const devices::Wavetable> newTable, const juce::String& tableName, bool isFile)
    {
        if (tableName != name.getButtonText() || isFile != nameIsFile)
        {
            nameIsFile = isFile;
            name.show (tableName, isFile);
            setDescription (tableName);
            placeStrip();
        }

        if (newTable == table)
            return;

        table = std::move (newTable);
        rebuild();
        repaint();
    }

    // Where it plays in its table, whether it is on, and its warp at the amount it plays it at: it repaints only when one
    // moved.
    void setPlayed (float newPosition, bool isOn, Synth::Warp newWarp, float newAmount)
    {
        if (std::abs (newPosition - played) > 0.0005f || isOn != on || newWarp != warp || std::abs (newAmount - warpAmount) > 0.0005f)
        {
            played = newPosition;
            on = isOn;
            warp = newWarp;
            warpAmount = newAmount;
            repaint();
        }
    }

    float getPlayedPosition() const noexcept { return played; }
    int getNumSlicesDrawn() const noexcept { return (int) slices.size(); }

    // The slices drawn, from the front: each one's position in the table (0 to 1), its box, and the wave it draws there, the
    // oscillator's at that position (readSlice()); and the box the frame it plays is drawn in.
    float getSlicePosition (int slice) const { return positions[(size_t) slice]; }
    juce::Rectangle<float> getSliceBox (int slice) const { return placeSlice (positions[(size_t) slice]); }
    std::vector<float> getSliceValuesAt (float place) const { return readSlice (place); }
    juce::Rectangle<float> getPlayedBox() const { return placeSlice (std::clamp (played, 0.0f, 1.0f)); }

    // The frame it plays as the oscillator reads it, at playedPoints + 1 places across its cycle, from its start to its end:
    // through its warp at its amount (Synth::readWarped(), the synth's own mapping), each place read from the frames drawn
    // as readSlice() reads them. FM and ring modulation, which depend on the other oscillator's sound, the frame as it is.
    std::vector<float> getPlayedWave() const
    {
        std::vector<float> wave;

        if (table == nullptr)
            return wave;

        const auto place = std::clamp (played, 0.0f, 1.0f) * (float) (table->getNumFrames() - 1);
        const auto first = std::min ((int) place, table->getNumFrames() - 1);
        const auto from = table->getFrameForDrawing (first);
        const auto to = table->getFrameForDrawing (std::min (first + 1, table->getNumFrames() - 1));
        const auto morph = place - (float) first;
        const auto read = [&] (float at) { return readDrawn (from, at) + morph * (readDrawn (to, at) - readDrawn (from, at)); };
        const auto shape = Synth::getWarpShape (warp, warpAmount);

        for (int i = 0; i <= playedPoints; ++i)
            wave.push_back (Synth::readWarped (warp, shape, (float) i / (float) playedPoints, read));

        return wave;
    }

    // What its readout says: for a warp that the other oscillator's sound makes (FM, ring modulation), which the drawing
    // can't show, its name; otherwise nothing.
    juce::String getReadout() const
    {
        if (warp != Synth::Warp::fm && warp != Synth::Warp::ringMod)
            return {};

        const auto warpName = Synth::info.parameters[(size_t) Synth::getParameter (osc, Synth::oscWarp)].choices[(size_t) warp];
        return phazite::toString (warpName);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& palette = getPalette (*this);
        const auto area = getLocalBounds().toFloat();
        graph::paintBackground (g, palette, getLook (*this), area); // the inlay the device's other graphs are drawn in

        g.setColour (dropping ? palette.accent : palette.border);
        g.drawRoundedRectangle (area.reduced (0.5f), getShapeCorner (*this, cornerRadius), 1.0f);

        // Its name's strip, a pill a shade lighter than the inlay, inset in its top, over which no slice's wave runs.
        g.setColour (palette.text.withAlpha (WavetableTint::nameBand));
        g.fillRoundedRectangle (getNameStrip (getLocalBounds()).toFloat(), getShapeCorner (*this, WavetableTint::nameCorner));

        // The slices, the back ones first, so that those in front cover them, each fainter the further back it is.
        const auto alpha = on ? 1.0f : GraphTint::partOff;

        for (auto k = slices.size(); k-- > 0;)
        {
            g.setColour (palette.text.withAlpha (
                (WavetableTint::frontSlice + positions[k] * (WavetableTint::backSlice - WavetableTint::frontSlice)) * alpha));
            g.strokePath (slices[k], juce::PathStrokeType (WavetableTint::lineWidth));
        }

        // The one it plays, at its own place in the stack, as its warp reads it, which a drag moves, over a wash down to its
        // zero line, on a halo of the inlay's colour that parts it from the slices behind: ringed in the text colour instead
        // under the pointer and while dragged.
        if (table != nullptr)
        {
            const auto box = getPlayedBox();
            const auto wave = makePath (getPlayedWave(), box);
            auto wash = wave;
            wash.lineTo (box.getRight(), box.getCentreY());
            wash.lineTo (box.getX(), box.getCentreY());
            wash.closeSubPath();
            g.setColour (getDeviceTint (*this).withAlpha (WavetableTint::playedWash * alpha));
            g.fillPath (wash);
            const auto lit = drag.getLit().has_value();
            g.setColour (lit ? palette.text.withAlpha (alpha) : palette.background);
            g.strokePath (wave,
                          juce::PathStrokeType (lit ? WavetableTint::playedWidth + 2.0f * GraphTint::litGap : WavetableTint::haloWidth,
                                                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            g.setColour (getDeviceTint (*this).withAlpha (alpha));
            g.strokePath (wave, juce::PathStrokeType (WavetableTint::playedWidth));
        }

        if (const auto readout = getReadout(); readout.isNotEmpty())
            graph::paintReadout (g, getPalette (*this), area.withTrimmedTop ((float) (stripFoot + Space::xs)).reduced ((float) Space::xs),
                                 readout, juce::Justification::topLeft);

        // Where a sound dropped on it would go: a wash over everything.
        if (dropping)
        {
            g.setColour (palette.accent.withAlpha (WavetableTint::dropWash));
            g.fillRoundedRectangle (area, getShapeCorner (*this, cornerRadius));
        }
    }

    // The strip: the name between its arrows, the three in the middle as one, the name as wide as it is, and cut where the
    // strip is narrower than the three.
    void resized() override
    {
        placeStrip();
        rebuild();
    }

    // A drag across it moves the oscillator's position: the width of the drawing, right or up, is the whole table.
    // From the position set by hand, not where its modulation plays it now (graph::HandleDrag).
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
            drag.take ({ &position }, handle->id);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag.isTaken())
            return;

        const auto moved = (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) / (float) std::max (1, getWidth());
        drag.set (0, std::clamp (drag.getStart (0) + moved, 0.0f, 1.0f));
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

    // From the browser: a sound file (never an SFZ instrument, which a Sampler plays).
    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        const auto file = getDraggedFile (details.description);
        return file.has_value() && ! isInstrumentFile (*file);
    }
    void itemDragEnter (const SourceDetails&) override { setDropping (true); }
    void itemDragExit (const SourceDetails&) override { setDropping (false); }

    void itemDropped (const SourceDetails& details) override
    {
        setDropping (false);

        if (const auto file = getDraggedFile (details.description); file.has_value() && editor.dropFile (osc, *file))
            markPlaced (details.description);
    }

    // From Explorer.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return files.size() == 1 && ! isInstrumentFile (juce::File (files[0]));
    }
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropping (true); }
    void fileDragExit (const juce::StringArray&) override { setDropping (false); }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        setDropping (false);
        editor.dropFile (osc, getRealPath (juce::File (files[0])));
    }

private:
    SynthEditor& editor;
    const int osc;
    ParameterHandle position;
    TableName name;
    bool nameIsFile = false; // whether the name shown is a sound file's, whose tooltip says so
    StepButton previous, next;
    graph::HandleDrag drag { *this }; // after the handle it moves
    std::shared_ptr<const devices::Wavetable> table;
    std::vector<juce::Path> slices; // those drawn, from the front
    std::vector<float> positions;   // and each one's position in the table, from 0 (its first frame, at the front) to 1
    float played = 0.0f;
    Synth::Warp warp = Synth::Warp::none;
    float warpAmount = 0.0f;
    bool on = true, dropping = false;

    // A frame's wave drawn at a place in its cycle, from 0 to 1: its nearest sample.
    static float readDrawn (std::span<const float> samples, float along)
    {
        return samples.empty() ? 0.0f : samples[std::min (samples.size() - 1, (size_t) (along * (float) samples.size()))];
    }

    // A wave's values, evenly across a box.
    static juce::Path makePath (const std::vector<float>& values, juce::Rectangle<float> box)
    {
        juce::Path wave;

        for (size_t i = 0; i < values.size(); ++i)
        {
            const auto along = values.size() > 1 ? (float) i / (float) (values.size() - 1) : 0.0f;
            const juce::Point<float> point (box.getX() + along * box.getWidth(),
                                            box.getCentreY() - waveReach * values[i] * box.getHeight());

            if (i == 0)
                wave.startNewSubPath (point);
            else
                wave.lineTo (point);
        }

        return wave;
    }

    void placeStrip()
    {
        auto strip = getNameStrip (getLocalBounds());
        previous.setBounds (strip.removeFromLeft (StepButtonTint::width));
        next.setBounds (strip.removeFromRight (StepButtonTint::width));
        name.setBounds (strip);
    }

    void setDropping (bool now)
    {
        dropping = now;
        repaint();
    }

    // Where a slice at a position (0 to 1) is drawn: the first at the front, at the bottom left, and the last at the back, at
    // the top right, all of one size, the back one's highest peak Space::xs under its name's strip's foot, so that the one it
    // plays is whole at any depth, and the front one's box Space::xs above the drawing's bottom; the back one standing
    // WavetableTint::rise of that height higher than the front one. Where the drawing is wider than its height keeps a
    // wave's shape (the dock's page), the slices are no wider than WavetableTint::boxAspect times their height and the
    // depth's step to the right takes the width left, up to a slice's own width, as if seen from lower down; the surface in
    // the middle of what it doesn't fill. Where that would leave the surface less than WavetableTint::leastSurface of the
    // width (a third of the dock), the slices take their usual share instead.
    juce::Rectangle<float> placeSlice (float depth) const
    {
        const auto area = getLocalBounds().toFloat().withTrimmedBottom ((float) Space::xs).reduced ((float) Space::s, 0.0f);
        const auto highestPeak = (float) (stripFoot + Space::xs);
        const auto above = 0.5f - waveReach; // a box's height over its highest peak, as a part of it

        // The box's height h, and the rise r h / (1 - r) above it: the back box's top (its peak less above h) and the front
        // box's bottom span the room.
        const auto height = std::max (1.0f, (area.getBottom() - highestPeak) / (1.0f / (1.0f - WavetableTint::rise) - above));
        const auto rise = height * WavetableTint::rise / (1.0f - WavetableTint::rise);
        const auto backTop = highestPeak - above * height;
        auto width = std::min (area.getWidth() * (1.0f - WavetableTint::shift), height * WavetableTint::boxAspect);
        auto shift = std::min (area.getWidth() - width, width);

        if (width + shift < area.getWidth() * WavetableTint::leastSurface)
        {
            width = area.getWidth() * (1.0f - WavetableTint::shift);
            shift = area.getWidth() * WavetableTint::shift;
        }

        const auto left = area.getCentreX() - (width + shift) / 2.0f;
        return { left + depth * shift, backTop + (1.0f - depth) * rise, width, height };
    }

    // The wave the oscillator plays at a position in its table (0 to 1), at pointsPerWave + 1 places across its cycle: as
    // Synth::place() reads it, the two frames either side of it mixed by how far it is between them.
    std::vector<float> readSlice (float place) const
    {
        std::vector<float> values;

        if (table == nullptr)
            return values;

        const auto lastFrame = table->getNumFrames() - 1;
        const auto frame = std::clamp (place, 0.0f, 1.0f) * (float) lastFrame;
        const auto firstFrame = std::min ((int) frame, lastFrame);
        const auto from = table->getFrameForDrawing (firstFrame), to = table->getFrameForDrawing (std::min (firstFrame + 1, lastFrame));
        const auto morph = frame - (float) firstFrame;
        values.reserve ((size_t) pointsPerWave + 1);

        for (int i = 0; i <= pointsPerWave; ++i)
        {
            const auto along = (float) i / (float) pointsPerWave;
            values.push_back (readDrawn (from, along) + morph * (readDrawn (to, along) - readDrawn (from, along)));
        }

        return values;
    }

    // The slices drawn, as many as its height takes (one for each WavetableTint::sliceSpacing, within its least and most),
    // evenly spaced in position from the table's first frame to its last, whatever its count of frames: a surface whose
    // depth is the position, each slice the wave played there, as one with a few frames morphs between them.
    void rebuild()
    {
        slices.clear();
        positions.clear();

        if (table == nullptr || getWidth() <= 0)
            return;

        const auto shown = std::clamp (getHeight() / WavetableTint::sliceSpacing, WavetableTint::leastSlices, WavetableTint::mostSlices);

        for (int k = 0; k < shown; ++k)
        {
            const auto place = (float) k / (float) (shown - 1);
            slices.push_back (makePath (readSlice (place), placeSlice (place)));
            positions.push_back (place);
        }
    }
};

//==============================================================================
// The modulation matrix: each slot a row, its source and target picked from lists, and its amount a knob.
class SynthEditor::Matrix : public juce::Component,
                            private DisplayTicker::Display
{
public:
    explicit Matrix (const DeviceHandle& device)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this))
    {
        setTitle (words::synthEditor::titles::modulationMatrix);

        for (int slot = 0; slot < Synth::numModSlots; ++slot)
        {
            auto& row = rows.emplace_back (std::make_unique<Row>());
            const auto& amount = Synth::info.parameters[(size_t) Synth::getModParameter (slot, Synth::modAmount)];

            row->source.setTitle (words::synthEditor::modSlots::source (slot + 1));
            row->target.setTitle (words::synthEditor::modSlots::target (slot + 1));
            row->sourceAttachment.setParameter (getParameterOf (device, Synth::getModParameter (slot, Synth::modSource)));
            row->targetAttachment.setParameter (getParameterOf (device, Synth::getModParameter (slot, Synth::modTarget)));

            // A slot can't move its own amount: shown in its list, but not to be chosen (the item IDs are the choices from 1).
            row->target.setItemEnabled ((int) Synth::getAmountTarget (slot) + 1, false);
            row->amount = std::make_unique<Knob> (phazite::toString (amount.name), amount.defaultValue);
            showAsParameter (*row->amount, amount);
            row->amountAttachment = std::make_unique<ParameterAttachment> (*row->amount);
            row->amountAttachment->setParameter (getParameterOf (device, Synth::getModParameter (slot, Synth::modAmount)));
            row->number.setText (juce::String (slot + 1), juce::dontSendNotification);
            row->number.setFont (juce::FontOptions (TextSize::small));
            setThemeColour (row->number, juce::Label::textColourId, &Palette::textMuted);

            for (auto* control : std::initializer_list<juce::Component*> { &row->number, &row->source, &row->target, row->amount.get() })
                addAndMakeVisible (control);
        }

        tick();
    }

    juce::Component* findControl (devices::DeviceParameter parameter)
    {
        for (int slot = 0; slot < Synth::numModSlots; ++slot)
        {
            auto& row = *rows[(size_t) slot];

            if (parameter == Synth::getModParameter (slot, Synth::modSource))
                return &row.source;

            if (parameter == Synth::getModParameter (slot, Synth::modTarget))
                return &row.target;

            if (parameter == Synth::getModParameter (slot, Synth::modAmount))
                return row.amount.get();
        }

        return nullptr;
    }

    // A row: its number, its source's and its target's lists, and its amount's knob.
    static constexpr int rowHeight = 24, numberWidth = 16, listWidth = 92;
    static int getPreferredHeight() { return Synth::numModSlots * rowHeight; }
    static int getPreferredWidth() { return numberWidth + 2 * listWidth + rowHeight + 2 * Space::xs; }

    void resized() override
    {
        auto area = getLocalBounds();

        for (auto& row : rows)
        {
            auto line = area.removeFromTop (rowHeight).reduced (0, 1);
            row->number.setBounds (line.removeFromLeft (numberWidth));
            row->amount->setBounds (line.removeFromRight (line.getHeight()));
            line.removeFromRight (Space::xs);
            const auto half = (line.getWidth() - Space::xs) / 2;
            row->source.setBounds (line.removeFromLeft (half));
            line.removeFromLeft (Space::xs);
            row->target.setBounds (line);
        }
    }

private:
    struct Row
    {
        juce::Label number;
        juce::ComboBox source, target;
        ChoiceAttachment sourceAttachment { source }, targetAttachment { target };
        std::unique_ptr<Knob> amount;
        std::unique_ptr<ParameterAttachment> amountAttachment;
    };

    std::vector<std::unique_ptr<Row>> rows;

    void tick() override
    {
        for (auto& row : rows)
        {
            row->sourceAttachment.update();
            row->targetAttachment.update();
            row->amountAttachment->update();
        }
    }
};

//==============================================================================
SynthEditor::SynthEditor (const DeviceHandle& handle)
    : SynthEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    const auto shown = [this]() -> const Synth::Shown*
    {
        auto* synth = findProcessor<Synth> (device);
        return synth != nullptr ? &synth->getShown() : nullptr;
    };

    // Sound, in the order the sound goes. The oscillators: each its table, its name in a strip along the drawing's top, over a
    // row of its controls, its switch in its title's row.
    std::vector<DeviceLayout::Part> oscillatorParts;
    auto oscillatorWidth = 0;

    for (int osc = 0; osc < numOscillators; ++osc)
    {
        auto& table =
            keep (std::make_unique<TableView> (*this, osc, getParameterOf (device, Synth::getParameter (osc, Synth::oscPosition))));
        views[(size_t) osc] = &table;

        const auto field = [osc] (Synth::OscillatorField f) { return Synth::getParameter (osc, f); };
        const auto name = getOscillatorName (osc);
        using Size = ParameterControls::Size;
        auto& content = keep (std::make_unique<OscillatorContent> (
            table, std::array<ParameterControls*, 4> {
                       &makeControls ({ { field (Synth::oscPosition), words::synthEditor::texts::position } }, 1, Size::compact, name),
                       &makeControls ({ { field (Synth::oscPitch), words::synthEditor::texts::pitch },
                                        { field (Synth::oscFine), words::synthEditor::texts::fine } },
                                      1, Size::namedStrip, name),
                       &makeControls ({ ParameterEntry (field (Synth::oscWarp), words::synthEditor::texts::warp).withoutName(),
                                        { field (Synth::oscWarpAmount), words::synthEditor::texts::warp } },
                                      1, Size::namedStrip, name),
                       &makeControls ({ { field (Synth::oscLevel), words::synthEditor::texts::level } }, 1, Size::compact, name) }));
        content.setTitle (name);

        // As wide as its row of controls, two over two only where the frame gives it less (a third of the dock); the drawing
        // as tall as given (shrinking to its least, growing with what the column has to spare) over them, and taking what
        // width its view has to spare.
        const auto heightsAt = [&content] (int width) -> DeviceLayout::Part::Heights
        {
            const auto below = Space::xs + content.getControlsHeightAt (width);
            const auto least = width >= content.getRowWidth() ? WavetableTint::minimumHeight : WavetableTint::narrowMinimumHeight;
            return { .height = WavetableTint::height + below, .minimum = least + below };
        };
        oscillatorWidth = content.getRowWidth();
        const auto own = heightsAt (oscillatorWidth);
        DeviceLayout::Part part { .title = name,
                                  .content = &content,
                                  .width = oscillatorWidth,
                                  .height = own.height,
                                  .minimumHeight = own.minimum,
                                  .grows = true,
                                  .heightsAt = heightsAt,
                                  .takesWidth = true };
        part.titleSwitch = &makePartSwitch (field (Synth::oscOn), content);
        oscillatorParts.push_back (part);
    }
    // The sub, an octave or two under the note, and the noise: the sub's level, its octave's two buttons and its shapes as
    // pictures of their waves; under them the noise's level and its colour.
    const juce::String subAndNoiseTitle = words::synthEditor::texts::subAndNoise;
    const auto one = [this, &subAndNoiseTitle] (ParameterEntry entry) -> ParameterControls*
    { return &makeControls ({ std::move (entry) }, 1, ParameterControls::Size::compact, subAndNoiseTitle); };
    auto& subAndNoiseContent = keep (std::make_unique<SubAndNoiseContent> (std::array<ParameterControls*, 5> {
        one ({ Synth::subLevel, words::synthEditor::texts::sub }),
        one (ParameterEntry (Synth::subOctave, words::synthEditor::texts::octave)
                 .showAs (ParameterEntry::Shown::buttons,
                          { words::synthEditor::texts::oneOctaveDown, words::synthEditor::texts::twoOctavesDown })),
        one (ParameterEntry (Synth::subShape, words::synthEditor::texts::shape)
                 .showAsPictures (getWavePictures (WaveSet::oscillator),
                                  { words::synthEditor::tooltips::subSine, words::synthEditor::tooltips::subTriangle,
                                    words::synthEditor::tooltips::subSaw, words::synthEditor::tooltips::subSquare })),
        one ({ Synth::noiseLevel, words::synthEditor::texts::noise }), one ({ Synth::noiseColor, words::synthEditor::texts::color }) }));
    subAndNoiseContent.setTitle (subAndNoiseTitle);
    const auto subAndNoiseHeights = [&subAndNoiseContent] (int width) -> DeviceLayout::Part::Heights
    {
        const auto height = subAndNoiseContent.getHeightAt (width);
        return { .height = height, .minimum = height };
    };
    const DeviceLayout::Part subAndNoise { .title = subAndNoiseTitle,
                                           .content = &subAndNoiseContent,
                                           .width = subAndNoiseContent.getOneLineWidth(),
                                           .height = subAndNoiseContent.getHeightAt (subAndNoiseContent.getOneLineWidth()),
                                           .minimumHeight = subAndNoiseContent.getHeightAt (subAndNoiseContent.getOneLineWidth()),
                                           .heightsAt = subAndNoiseHeights,
                                           .wrapsTo = subAndNoiseContent.getWrappedWidth() };

    // The unison: how many copies, a stepped knob, how far apart in pitch and across the stereo field; then where they stack,
    // how far each wanders, and how far apart in the table.
    const auto unison = makeControlsPart (words::synthEditor::texts::unison,
                                          { ParameterEntry (Synth::unisonVoices, words::synthEditor::texts::voices),
                                            { Synth::unisonDetune, words::synthEditor::texts::detune },
                                            { Synth::unisonSpread, words::synthEditor::texts::spread },
                                            { Synth::unisonStack, words::synthEditor::texts::stack },
                                            { Synth::unisonDrift, words::synthEditor::texts::drift },
                                            { Synth::unisonPosition, words::synthEditor::texts::position } },
                                          3);

    // The filter: its response, then its controls, the drive and the character after them, which drives the types a slope
    // shapes and leaves the others clean.
    const FilterParameters filterParameters {
        .on = Synth::filterOn,
        .type = Synth::filterType,
        .cutoff = Synth::cutoff,
        .resonance = Synth::resonance,
        .keyTracking = Synth::keyTracking,
        .slope = Synth::filterSlope,
        .more = { { Synth::drive, words::synthEditor::texts::drive },
                  ParameterEntry (Synth::filterCharacter).doingSomethingWhile (isClassicType (Synth::filterType)) }
    };
    auto& filterView = makeFilterView (filterParameters, Synth::info, Synth::getFilterMagnitude,
                                       [shown] { return shown() != nullptr ? shown()->cutoff.get() : 0.0f; });
    filter = &filterView;
    filterView.setReadoutWord (
        [] (const std::vector<float>& values)
        {
            return values.size() > (size_t) Synth::quality && Synth::isDriven (values) ? juce::String (words::synthEditor::texts::driven)
                                                                                       : juce::String();
        });
    // Narrower than its controls' four to a row, a gap narrower than an oscillator, so that at a maximized window's dock
    // (1192 by 398) the oscillators, each its row of controls wide, and it fit beside Envelopes & LFOs: its controls in three
    // whole columns there, and its response lower.
    auto& filterContent = keep (
        std::make_unique<FilterContent> (filterView, makeControls (getFilterControls (filterParameters), 4,
                                                                   ParameterControls::Size::compact, words::synthParts::texts::filter)));
    const auto filterHeights = filterContent.getHeightsAt (oscillatorWidth - Space::s);
    DeviceLayout::Part filterPart { .title = words::synthParts::texts::filter,
                                    .content = &filterContent,
                                    .width = oscillatorWidth - Space::s,
                                    .height = filterHeights.height,
                                    .minimumHeight = filterHeights.minimum,
                                    .grows = true,
                                    .heightsAt = [&filterContent] (int width) { return filterContent.getHeightsAt (width); },
                                    .takesWidth = true,
                                    .freeAtEnd = [&filterContent] (int width, int height)
                                    { return filterContent.getRoomAtEnd (width, height); } };
    filterPart.titleSwitch = &makePartSwitch (Synth::filterOn, filterContent);
    filterContent.lineUpWith (*views[1]);

    // Its level, last: a knob alone, untitled, as its name says what it is, at the right end of its column; under a tab (a
    // third of the dock), the Output names it.
    auto level =
        makeControlsPart ({}, { { Synth::level, words::synthEditor::texts::level } }, 1).withName (words::synthEditor::parts::output);
    level.standsAtEnd = true;
    level.isOutput = true;

    // Envelopes & LFOs: the amp's envelope, then the others, which the matrix's slots use.
    DeviceLayout::Column modulation;

    for (int envelope = 0; envelope < 3; ++envelope)
    {
        const auto field = [envelope] (Synth::EnvelopeField f) { return Synth::getEnvelopeParameter (envelope, f); };
        const auto made = makeEnvelopePart (
            { .title = envelope == 0 ? juce::String (words::synthEditor::envelopes::amp)
                                     : juce::String (words::synthEditor::envelopes::name (envelope + 1)),
              .pictureTitle = words::synthEditor::envelopes::name (envelope + 1),
              .attack = field (Synth::envAttack),
              .decay = field (Synth::envDecay),
              .sustain = field (Synth::envSustain),
              .release = field (Synth::envRelease),
              .attackCurve = field (Synth::envAttackCurve),
              .decayCurve = field (Synth::envDecayCurve),
              .releaseCurve = field (Synth::envReleaseCurve),
              .level = [shown, envelope] { return shown() != nullptr ? shown()->envelopes[(size_t) envelope].get() : 0.0f; },
              .pictureHeight = 64,
              .pictureMinimumHeight = 36 });
        envelopes[(size_t) envelope] = &made.view;
        modulation.push_back (made.part);
    }

    for (int lfo = 0; lfo < 2; ++lfo)
    {
        // The wheel for its rate, or its note value while synced; it has no depth of its own (the matrix's slots have).
        const auto field = [lfo] (Synth::LfoField f) { return Synth::getLfoParameter (lfo, f); };
        modulation.push_back (
            makeLfoPart ({ .title = words::synthEditor::lfos::name (lfo + 1),
                           .pictureTitle = words::synthEditor::lfos::name (lfo + 1),
                           .shape = field (Synth::lfoShape),
                           .rate = field (Synth::lfoRate),
                           .phase = [shown, lfo] { return shown() != nullptr ? shown()->lfoPhases[(size_t) lfo].get() : -1.0f; },
                           .sync = field (Synth::lfoSync),
                           .division = field (Synth::lfoDivision),
                           .more = { { field (Synth::lfoRetrigger), words::synthEditor::texts::retrigger },
                                     { field (Synth::lfoFadeIn), words::synthEditor::texts::fadeIn } },
                           .pictureHeight = 64,
                           .pictureMinimumHeight = 36 }));
    }

    // Matrix & Voice: the matrix, and how it plays.
    auto& matrix = keep (std::make_unique<Matrix> (device));

    for (int slot = 0; slot < Synth::numModSlots; ++slot)
        for (const auto field : { Synth::modSource, Synth::modTarget, Synth::modAmount })
            if (auto* control = matrix.findControl (Synth::getModParameter (slot, field)))
                addControl (Synth::getModParameter (slot, field), *control);

    const DeviceLayout::Part matrixPart { .title = words::synthEditor::texts::matrix,
                                          .content = &matrix,
                                          .width = Matrix::getPreferredWidth(),
                                          .height = Matrix::getPreferredHeight(),
                                          .minimumHeight = Matrix::getPreferredHeight() };
    const auto voice = makeVoicePart (
        { .mode = Synth::voiceMode,
          .glide = Synth::glide,
          .glideMode = Synth::glideMode,
          .bend = Synth::bendRange,
          .more = { { Synth::velocity, words::synthEditor::texts::velocity },
                    ParameterEntry (Synth::phase, words::synthEditor::texts::phase).showAs (ParameterEntry::Shown::buttons),
                    ParameterEntry (Synth::quality, words::synthEditor::texts::quality).showAs (ParameterEntry::Shown::buttons) } });

    // Sound as its sound goes, the oscillators over the sub and noise and the unison, and the filter with the level beside its
    // controls where the width takes them, else under tabs; the envelopes and LFOs spread side by side as far as the width
    // takes them, the amp's first, the others under tabs beside it or all under tabs; the matrix beside how it plays. Where
    // Sound's columns show their parts under tabs (a third of the dock, the dock), the Source 1, the Source 2 and the Tone
    // name their pages, words none of their tabs says.
    setViews (
        { { .name = words::synthEditor::views::sound,
            .columns = { { oscillatorParts[0], subAndNoise }, { oscillatorParts[1], unison }, { filterPart, level } },
            .spreadColumns = { 2 } },
          { .name = words::synthEditor::views::envelopesAndLfos, .columns = { modulation }, .spreadColumns = { 0 }, .noteColumns = { 0 } },
          { .name = words::synthEditor::views::matrixAndVoice, .columns = { { matrixPart }, { voice } } } });
    nameColumnOf (*oscillatorParts[0].content, words::synthEditor::parts::source1);
    nameColumnOf (*oscillatorParts[1].content, words::synthEditor::parts::source2);
    nameColumnOf (*filterPart.content, words::synthEditor::parts::tone);
    findRingKnobs();
    refresh();
}

SynthEditor::~SynthEditor() = default;

juce::Component& SynthEditor::getTableView (int osc) const
{
    return *views[(size_t) std::clamp (osc, 0, numOscillators - 1)];
}

juce::Button& SynthEditor::getTableButton (int osc) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getNameButton();
}

juce::Button& SynthEditor::getTableStep (int osc, bool forward) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getStep (forward);
}

int SynthEditor::getNumSlicesDrawn (int osc) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getNumSlicesDrawn();
}

float SynthEditor::getSlicePosition (int osc, int slice) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getSlicePosition (slice);
}

juce::Rectangle<float> SynthEditor::getSliceBox (int osc, int slice) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getSliceBox (slice);
}

std::vector<float> SynthEditor::getSliceValuesAt (int osc, float position) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getSliceValuesAt (position);
}

juce::Rectangle<float> SynthEditor::getPlayedBox (int osc) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getPlayedBox();
}

std::optional<int> SynthEditor::findFactoryTable (int osc) const
{
    if (device.hasWavetableFile (osc))
        return std::nullopt;

    const auto current = device.getWavetableName (osc);
    const auto names = devices::getFactoryWavetableNames();

    for (int index = 0; index < (int) names.size(); ++index)
        if (phazite::toString (names[(size_t) index]) == current)
            return index;

    return std::nullopt;
}

void SynthEditor::stepTable (int osc, int steps)
{
    const auto count = (int) devices::getFactoryWavetableNames().size();
    const auto current = findFactoryTable (osc);
    const auto index = current.has_value() ? ((*current + steps) % count + count) % count : (steps > 0 ? 0 : count - 1);
    device.setFactoryWavetable (osc, index);
    refresh();
}

juce::PopupMenu SynthEditor::getTableMenu (int osc)
{
    juce::PopupMenu menu;
    const auto playing = findFactoryTable (osc);
    const juce::Component::SafePointer<SynthEditor> safe (this);

    // A sound file of the user's, ticked while it plays.
    if (device.hasWavetableFile (osc))
    {
        menu.addItem (device.getWavetableName (osc), false, true, nullptr);
        menu.addSeparator();
    }

    const auto names = devices::getFactoryWavetableNames();

    for (int index = 0; index < (int) names.size(); ++index)
    {
        menu.addItem (phazite::toString (names[(size_t) index]), true, playing == index,
                      [safe, osc, index]
                      {
                          if (safe != nullptr)
                          {
                              safe->device.setFactoryWavetable (osc, index);
                              safe->refresh();
                          }
                      });
    }

    menu.addSeparator();
    menu.addItem (words::synthEditor::menu::loadWavetableFile,
                  [safe, osc]
                  {
                      if (safe != nullptr)
                          safe->chooseFile (osc);
                  });
    return menu;
}

bool SynthEditor::dropFile (int osc, const juce::File& file)
{
    const auto put = device.setWavetableFile (osc, file);
    refresh();
    return put;
}

void SynthEditor::chooseFile (int osc)
{
    // not user text: the chooser's pattern of file names, which no one reads as words
    const juce::String pattern ("*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser = std::make_unique<juce::FileChooser> (juce::String (words::synthEditor::oscillators::chooseFile (getOscillatorName (osc))),
                                                   juce::File(), pattern);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<SynthEditor> (this), osc] (const juce::FileChooser& chosen)
                          {
                              if (safe != nullptr && chosen.getResult() != juce::File())
                                  safe->dropFile (osc, getRealPath (chosen.getResult()));
                          });
}

void SynthEditor::refresh()
{
    auto* synth = findProcessor<Synth> (device);

    for (int osc = 0; osc < numOscillators; ++osc)
    {
        views[(size_t) osc]->setTable (findPlayedWavetable (device, osc), device.getWavetableName (osc), device.hasWavetableFile (osc));

        const auto on = devices::isOn (getParameterOf (device, Synth::getParameter (osc, Synth::oscOn)).getValue());
        const auto position = synth != nullptr ? synth->getPlayedPosition (osc)
                                               : getParameterOf (device, Synth::getParameter (osc, Synth::oscPosition)).getValue();

        // Its warp at the knob's amount, or while a note plays at the amount the newest note plays it at (its modulation's).
        const auto warp = devices::choice<Synth::Warp> (getParameterOf (device, Synth::getParameter (osc, Synth::oscWarp)).getValue());
        const auto amount = synth != nullptr && synth->getActiveVoices() > 0
                                ? synth->getShown().warpAmounts[(size_t) osc].get()
                                : getParameterOf (device, Synth::getParameter (osc, Synth::oscWarpAmount)).getValue();
        views[(size_t) osc]->setPlayed (position, on, warp, amount);
    }

    showOwnModulation();
}

std::vector<float> SynthEditor::getPlayedWave (int osc) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getPlayedWave();
}

juce::String SynthEditor::getTableReadout (int osc) const
{
    return views[(size_t) std::clamp (osc, 0, numOscillators - 1)]->getReadout();
}

namespace
{
    // Where a slot's source moves, at its least and most: the envelopes, velocity, the mod wheel and Random from 0 to 1, the
    // LFOs and Drift from -1 to 1, the note from the lowest key to the highest (an octave each side of middle C for each
    // 0.25).
    std::pair<float, float> getSourceRange (Synth::ModSource source)
    {
        switch (source)
        {
            case Synth::ModSource::envelope2:
            case Synth::ModSource::envelope3:
            case Synth::ModSource::velocity:
            case Synth::ModSource::modWheel:
            case Synth::ModSource::random:
                return { 0.0f, 1.0f };
            case Synth::ModSource::lfo1:
            case Synth::ModSource::lfo2:
            case Synth::ModSource::drift:
                return { -1.0f, 1.0f };
            case Synth::ModSource::note:
                return { -60.0f / 48.0f, 67.0f / 48.0f };
            case Synth::ModSource::none:
                break;
        }

        return { 0.0f, 0.0f };
    }

    // How a slot's move shows on a target's knob: added (a part of the knob's range: positions, levels, amounts), as
    // semitones (24 for 100 %), as an octave's twelfths of the cutoff (96 semitones for 100 %), as cents (100 for 100 %),
    // or as the volume's gain, on the Level knob in decibels. As Synth::render() moves each.
    enum class Moves
    {
        plainly,
        semitones,
        cutoff,
        cents,
        volume
    };

    struct RingTarget
    {
        Synth::ModTarget target;
        devices::DeviceParameter parameter; // its knob's
        Moves moves;
    };

    // Every target with a knob of its own (Pan has none); Pitch moves both oscillators' Pitch knobs, with theirs.
    constexpr RingTarget ringTargets[] = {
        { Synth::ModTarget::osc1Position, Synth::getParameter (0, Synth::oscPosition), Moves::plainly },
        { Synth::ModTarget::osc1Warp, Synth::getParameter (0, Synth::oscWarpAmount), Moves::plainly },
        { Synth::ModTarget::osc1Pitch, Synth::getParameter (0, Synth::oscPitch), Moves::semitones },
        { Synth::ModTarget::osc1Level, Synth::getParameter (0, Synth::oscLevel), Moves::plainly },
        { Synth::ModTarget::osc2Position, Synth::getParameter (1, Synth::oscPosition), Moves::plainly },
        { Synth::ModTarget::osc2Warp, Synth::getParameter (1, Synth::oscWarpAmount), Moves::plainly },
        { Synth::ModTarget::osc2Pitch, Synth::getParameter (1, Synth::oscPitch), Moves::semitones },
        { Synth::ModTarget::osc2Level, Synth::getParameter (1, Synth::oscLevel), Moves::plainly },
        { Synth::ModTarget::subLevel, Synth::subLevel, Moves::plainly },
        { Synth::ModTarget::noiseLevel, Synth::noiseLevel, Moves::plainly },
        { Synth::ModTarget::noiseColor, Synth::noiseColor, Moves::plainly },
        { Synth::ModTarget::cutoff, Synth::cutoff, Moves::cutoff },
        { Synth::ModTarget::resonance, Synth::resonance, Moves::plainly },
        { Synth::ModTarget::volume, Synth::level, Moves::volume },
        { Synth::ModTarget::unisonDetune, Synth::unisonDetune, Moves::cents },
        { Synth::ModTarget::slot1Amount, Synth::getModParameter (0, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot2Amount, Synth::getModParameter (1, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot3Amount, Synth::getModParameter (2, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot4Amount, Synth::getModParameter (3, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot5Amount, Synth::getModParameter (4, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot6Amount, Synth::getModParameter (5, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot7Amount, Synth::getModParameter (6, Synth::modAmount), Moves::plainly },
        { Synth::ModTarget::slot8Amount, Synth::getModParameter (7, Synth::modAmount), Moves::plainly },
    };

    // A knob's value moved by a slot's move.
    double getMovedValue (Moves moves, double value, float move, double lowest)
    {
        switch (moves)
        {
            case Moves::plainly:
                return value + move;
            case Moves::semitones:
                return value + 24.0 * move;
            case Moves::cutoff:
                return value * std::exp2 (8.0 * move);
            case Moves::cents:
                return value + 100.0 * move;
            case Moves::volume:
            {
                const auto gain = std::clamp (1.0 + move, 0.0, 2.0);
                return gain > 0.0 ? value + 20.0 * std::log10 (gain) : lowest;
            }
        }

        return value;
    }

    // Every knob in a component and what it holds, marked as able to show the device's own modulation.
    void markOwnModulationKnobs (juce::Component& component)
    {
        if (auto* knob = dynamic_cast<Knob*> (&component))
            knob->setCanShowOwnModulation (true);

        for (auto* child : component.getChildren())
            markOwnModulationKnobs (*child);
    }
} // namespace

void SynthEditor::findRingKnobs()
{
    // Once, as the editor is made: every knob it built, the matrix's Amount knobs among them, marked as able to show the
    // device's own modulation, so that each keeps a place for that ring whether a slot moves it or not, and a page's knobs
    // all have pointers of one length (the lane is the device's, not the knob's); then each knob a slot can move.
    markOwnModulationKnobs (*this);

    for (const auto& each : ringTargets)
        ringKnobs.push_back (dynamic_cast<Knob*> (findControl (each.parameter)));
}

void SynthEditor::showWhatIsUsed()
{
    // Envelope 2, Envelope 3 and the LFOs follow the Amp envelope in the view's column, in the sources' order.
    auto& layout = getLayoutOfView (envelopesView);

    for (size_t which = 0; which < used.size(); ++which)
        layout.setPartNote (0, (int) which + 1, used[which] ? juce::String() : juce::String (words::synthEditor::texts::notUsed),
                            words::synthEditor::tooltips::notUsed);
}

void SynthEditor::showOwnModulation()
{
    constexpr auto numTargets = (size_t) Synth::ModTarget::slot8Amount + 1;
    constexpr auto numFields = 3; // a slot's source, target and amount
    auto* synth = findProcessor<Synth> (device);
    const auto playing = synth != nullptr && synth->getActiveVoices() > 0;

    // What the rings are worked out from: the slots, the knobs' values, and what the synth shows of the newest note. Nothing
    // moved since the last tick: nothing to do.
    if (slotParameters.empty())
    {
        for (int slot = 0; slot < Synth::numModSlots; ++slot)
            for (const auto field : { Synth::modSource, Synth::modTarget, Synth::modAmount })
                slotParameters.push_back (getParameterOf (device, Synth::getModParameter (slot, field)));

        ringInputs.resize (slotParameters.size() + ringKnobs.size() + 7);
    }

    {
        auto input = ringInputs.begin();

        for (const auto& parameter : slotParameters)
            *input++ = parameter.getValue();

        for (const auto* knob : ringKnobs)
            *input++ = knob != nullptr ? (float) knob->getValue() : 0.0f;

        const auto* shown = synth != nullptr ? &synth->getShown() : nullptr;
        *input++ = playing ? 1.0f : 0.0f;
        *input++ = playing ? shown->cutoff.get() : 0.0f;
        *input++ = playing ? shown->cutoffCentre.get() : 0.0f;

        for (int osc = 0; osc < numOscillators; ++osc)
        {
            *input++ = playing ? synth->getPlayedPosition (osc) : 0.0f;
            *input++ = playing ? shown->warpAmounts[(size_t) osc].get() : 0.0f;
        }
    }

    if (ringInputs.size() == lastRingInputs.size()
        && std::equal (ringInputs.begin(), ringInputs.end(), lastRingInputs.begin(),
                       [] (float a, float b) { return juce::exactlyEqual (a, b); }))
        return;

    lastRingInputs = ringInputs;

    // Each slot's amount as the slots that move it can move it (each by its own amount as set, the sum held within -1 to 1,
    // as the synth moves it), and each target's least and most move: the sum over the slots on it of each one's amount over
    // its source's range. The velocity's on the cutoff apart: while a note plays, the ring is about the cutoff they make.
    const auto slotValue = [this] (int slot, int field) { return ringInputs[(size_t) (slot * numFields + field)]; };
    const auto sourceOf = [&slotValue] (int slot) { return devices::choice<Synth::ModSource> (slotValue (slot, 0)); };
    const auto targetOf = [&slotValue] (int slot) { return devices::choice<size_t> (slotValue (slot, 1)); };
    const auto aims = [&] (int slot)
    {
        const auto target = targetOf (slot);
        return sourceOf (slot) != Synth::ModSource::none && target > 0 && target < numTargets
               && target != (size_t) Synth::getAmountTarget (slot); // a slot on its own amount does nothing
    };

    // The modulators a slot of the matrix uses: Envelope 2, Envelope 3, LFO 1 and LFO 2 in their order in the sources.
    std::array<bool, 4> usedNow {};

    for (int slot = 0; slot < Synth::numModSlots; ++slot)
        if (const auto source = (int) sourceOf (slot) - (int) Synth::ModSource::envelope2;
            aims (slot) && source >= 0 && source < (int) usedNow.size())
            usedNow[(size_t) source] = true;

    if (usedNow != used || ! usedShown)
    {
        used = usedNow;
        usedShown = true;
        showWhatIsUsed();
    }

    std::array<float, Synth::numModSlots> amountLows {}, amountHighs {};

    for (int slot = 0; slot < Synth::numModSlots; ++slot)
        amountLows[(size_t) slot] = amountHighs[(size_t) slot] = slotValue (slot, 2);

    for (int mover = 0; mover < Synth::numModSlots; ++mover)
    {
        const auto moved = (int) targetOf (mover) - (int) Synth::ModTarget::slot1Amount;

        if (aims (mover) && moved >= 0 && moved < Synth::numModSlots)
        {
            const auto [from, to] = getSourceRange (sourceOf (mover));
            const auto amount = slotValue (mover, 2);
            amountLows[(size_t) moved] += std::min (from * amount, to * amount);
            amountHighs[(size_t) moved] += std::max (from * amount, to * amount);
        }
    }

    std::array<float, numTargets> lows {}, highs {};
    std::array<bool, numTargets> moved {};
    auto velocityLow = 0.0f, velocityHigh = 0.0f; // the velocity's slots' on the cutoff

    for (int slot = 0; slot < Synth::numModSlots; ++slot)
    {
        if (! aims (slot))
            continue;

        const auto target = targetOf (slot);
        const auto [from, to] = getSourceRange (sourceOf (slot));
        const auto movesAmount = target >= (size_t) Synth::ModTarget::slot1Amount;
        const auto low = movesAmount ? slotValue (slot, 2) : std::clamp (amountLows[(size_t) slot], -1.0f, 1.0f);
        const auto high = movesAmount ? slotValue (slot, 2) : std::clamp (amountHighs[(size_t) slot], -1.0f, 1.0f);
        const auto least = std::min ({ from * low, from * high, to * low, to * high });
        const auto most = std::max ({ from * low, from * high, to * low, to * high });
        lows[target] += least;
        highs[target] += most;
        moved[target] = true;

        if (sourceOf (slot) == Synth::ModSource::velocity && target == (size_t) Synth::ModTarget::cutoff)
        {
            velocityLow += least;
            velocityHigh += most;
        }
    }

    // Pitch moves both oscillators.
    for (const auto osc : { Synth::ModTarget::osc1Pitch, Synth::ModTarget::osc2Pitch })
    {
        lows[(size_t) osc] += lows[(size_t) Synth::ModTarget::pitch];
        highs[(size_t) osc] += highs[(size_t) Synth::ModTarget::pitch];
        moved[(size_t) osc] = moved[(size_t) osc] || moved[(size_t) Synth::ModTarget::pitch];
    }

    // Where a note plays now, for what the synth shows of it: the cutoff, the positions and the warp amounts.
    const auto shownAt = ringInputs.size() - 7;
    const auto nowOf = [this, playing, shownAt] (Synth::ModTarget target) -> std::optional<double>
    {
        if (! playing)
            return std::nullopt;

        if (const auto hertz = ringInputs[shownAt + 1]; target == Synth::ModTarget::cutoff && hertz > 0.0f)
            return hertz;

        for (int osc = 0; osc < numOscillators; ++osc)
        {
            if (target == (osc == 0 ? Synth::ModTarget::osc1Position : Synth::ModTarget::osc2Position))
                return ringInputs[shownAt + 3 + 2 * (size_t) osc];

            if (target == (osc == 0 ? Synth::ModTarget::osc1Warp : Synth::ModTarget::osc2Warp))
                return ringInputs[shownAt + 4 + 2 * (size_t) osc];
        }

        return std::nullopt;
    };

    // While a note plays, the Cutoff's ring is about the cutoff its key tracking and velocity make of the knob's, which
    // hold still for the note, and the velocity's slots aren't in its range.
    const auto centre = ringInputs[shownAt + 2];
    const auto centred = playing && centre > 0.0f;

    if (centred)
    {
        lows[(size_t) Synth::ModTarget::cutoff] -= velocityLow;
        highs[(size_t) Synth::ModTarget::cutoff] -= velocityHigh;
    }

    for (size_t index = 0; index < ringKnobs.size(); ++index)
    {
        auto* knob = ringKnobs[index];
        const auto& [target, parameter, moves] = ringTargets[index];

        if (knob == nullptr)
            continue;

        if (! moved[(size_t) target])
        {
            knob->setOwnModulation (std::nullopt);
            continue;
        }

        const auto lowest = knob->getMinimum(), highest = knob->getMaximum();
        const auto proportionOf = [knob, lowest, highest] (double value)
        { return (float) knob->valueToProportionOfLength (std::clamp (value, lowest, highest)); };
        const auto value = target == Synth::ModTarget::cutoff && centred ? (double) centre : knob->getValue();
        const auto now = nowOf (target);
        knob->setOwnModulation (ModulationRange { .low = proportionOf (getMovedValue (moves, value, lows[(size_t) target], lowest)),
                                                  .high = proportionOf (getMovedValue (moves, value, highs[(size_t) target], lowest)),
                                                  .now = now.has_value() ? proportionOf (*now) : 0.0f,
                                                  .isOn = now.has_value() });
    }
}
} // namespace phazite::ui
