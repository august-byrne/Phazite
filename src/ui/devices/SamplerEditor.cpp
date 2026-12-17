// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SamplerEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "SamplerInstrumentView.h"
#include "devices/core/Values.h"
#include "devices/drums/FactoryDrums.h"
#include "devices/sampler/FactorySamples.h"
#include "devices/sampler/SampleAnalysis.h"
#include "devices/sampler/Sampler.h"
#include "model/base/RealPath.h"
#include "model/base/Utf8.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "text/Text.h"
#include "ui/components/ValueText.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Sampler;

    constexpr int sliceStripHeight = 14;   // under the drawing, in Slice mode: a click there adds a slice
    constexpr int smallestWaveHeight = 56; // the drawing's least, and the height it wants
    constexpr int waveHeight = 120;
    constexpr int smallestWrappedWaveHeight = 32; // its least where the mode's controls wrap into two rows (a third of the dock)
    constexpr int sampleWidth = 540, smallestSampleWidth = 400; // the Sample part's, wide enough for Slice mode's controls
    constexpr double snapSeconds = 0.01; // how far a marker looks for a zero crossing to snap to: half a cycle of a low 808
    constexpr float flagSize = 7.0f;     // a marker's flag at its top
    constexpr float auditionVelocity = 0.8f;

    // The words of Instrument mode's button and menu, together.
    constexpr text::Text chooseInstrumentText = words::samplerEditor::texts::chooseAnSfzFile;
    constexpr text::Text instrumentButtonTitle = words::samplerEditor::texts::instrumentChoice;
    constexpr text::Text instrumentButtonTip = words::samplerEditor::texts::choosesTheInstrument;
    constexpr text::Text reloadInstrumentText = words::samplerEditor::texts::reload;
    constexpr text::Text removeInstrumentText = words::samplerEditor::texts::remove;
    constexpr text::Text instrumentChooserTitle = words::samplerEditor::texts::instrumentChooserTitle;

    // The sounds that come with the sampler in a menu: those made to play across the keys (the 808 bass, the sounds made
    // from their spectra), one by one, then each drum kit's sixteen under the kit's name.
    struct FactoryKit
    {
        juce::String name;
        int first = 0, count = 0;
    };

    std::vector<FactoryKit> getFactoryKits()
    {
        std::vector<FactoryKit> kits;
        const auto names = devices::getFactorySampleNames();
        const auto firstDrum = devices::getNumPitchedFactorySamples();

        const auto kitNames = devices::getFactoryKitNames();

        for (int first = firstDrum, kit = 0; first < (int) names.size() && kit < (int) kitNames.size(); first += 16, ++kit)
            kits.push_back ({ toString (kitNames[(size_t) kit]), first, std::min (16, (int) names.size() - first) });

        return kits;
    }
} // namespace

//==============================================================================
// The sound, drawn, with what plays it marked; its markers drag, and it takes a sound dropped on it.
class SamplerEditor::SampleView : public juce::Component,
                                  public juce::TooltipClient,
                                  public juce::DragAndDropTarget,
                                  public juce::FileDragAndDropTarget,
                                  private DisplayTicker::Display
{
public:
    explicit SampleView (SamplerEditor& e)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          editor (e)
    {
        setTitle (words::samplerEditor::titles::sound);
        setDescription (words::samplerEditor::descriptions::theSoundTheSampler);

        handles = getAllParameters (editor.getDevice(), Sampler::info);
        values = getDefaultValues (Sampler::info);
        setButtonIntent (slicesToClip, ButtonIntent::act);
        slicesToClip.setButtonText (words::samplerEditor::buttons::slicesToClip);
        slicesToClip.setTooltip (words::samplerEditor::tooltips::writesTheSlicesAs);
        slicesToClip.onClick = [this] { editor.getDevice().writeSliceNotes(); };
        addChildComponent (slicesToClip);

        // Escape: the markers or the slice as they were, and the drag does nothing more.
        drag.onCancelled = [this]
        {
            target = {};
            draggedTo = -1.0f;
            refresh();
        };

        drag.makeHandles = [this] { return makeHandles(); };
        refresh();
    }

    float value (int parameter) const { return values[(size_t) parameter]; }                     // as it plays, for the drawing
    float setByHand (int parameter) const { return handles[(size_t) parameter].getBaseValue(); } // for a drag's limits
    Sampler::Mode getMode() const { return devices::choice<Sampler::Mode> (value (Sampler::mode)); }

    // The drawing's area, and where a part of the sound is across it.
    juce::Rectangle<float> getWaveArea() const
    {
        auto area = getLocalBounds().toFloat().reduced (2.0f);

        if (getMode() == Sampler::Mode::slice)
            area.removeFromBottom ((float) sliceStripHeight);

        return area;
    }

    float xFor (float fraction) const
    {
        const auto area = getWaveArea();
        return area.getX() + std::clamp (fraction, 0.0f, 1.0f) * area.getWidth();
    }

    float fractionAt (float x) const
    {
        const auto area = getWaveArea();
        return std::clamp ((x - area.getX()) / std::max (1.0f, area.getWidth()), 0.0f, 1.0f);
    }

    float getMarkerX (int parameter) const { return xFor (value (parameter)); }

    std::vector<float> getSliceXs() const
    {
        std::vector<float> xs;
        const auto frames = sound != nullptr ? sound->audio.getNumSamples() : 0;

        for (int i = 1; i < slices.count && frames > 0; ++i)
            xs.push_back (xFor ((float) slices.bounds[(size_t) i] / (float) frames));

        return xs;
    }

    // What it shows, as it is now; repainted where that moved.
    void refresh()
    {
        auto* sampler = editor.getDevice().getProcessor<Sampler>();
        const auto name = editor.getDevice().getSampleName();

        // The sound the engine plays, or else the one the song names (nothing plays the song).
        if (sampler == nullptr && (fallback == nullptr || name != fallbackName))
        {
            fallback = editor.getDevice().getSampleSound();
            fallbackName = name;
        }

        // Held while it shows: hidden, the view isn't refreshed, and the sampler may let go of a sound swapped out meanwhile.
        held = sampler != nullptr ? sampler->holdSound() : fallback;
        sound = held.get();
        manual = sampler != nullptr ? (sampler->getManualSlices() != nullptr ? *sampler->getManualSlices() : Sampler::ManualSlices())
                                    : editor.getDevice().getManualSlices();
        tempo = sampler != nullptr ? (double) sampler->getShown().tempo.get() : 120.0;
        barLength = sampler != nullptr ? (double) sampler->getShown().barLength.get() : 4.0;

        ui::readValues (handles, values);

        slices = sound != nullptr ? Sampler::getSlices (*sound, &manual, values, tempo, barLength) : Sampler::Slices();

        std::vector<float> numbers (values.begin(), values.end());

        for (int i = 0; i <= slices.count; ++i)
            numbers.push_back ((float) slices.bounds[(size_t) i]);

        for (int i = 0; i < Sampler::maxVoices; ++i)
            numbers.push_back (sampler != nullptr ? sampler->getShown().positions[(size_t) i].get() : -1.0f);

        numbers.push_back (sampler != nullptr ? sampler->getShown().slice.get() : -1.0f);
        numbers.push_back (draggedTo);
        numbers.push_back (dropping ? 1.0f : 0.0f);
        numbers.push_back ((float) getWidth());

        if (sound != shownSound)
        {
            shownSound = sound;
            peaksWidth = 0;
            numbers.push_back ((float) ++soundsShown);
        }

        if (drawn.changed (std::move (numbers)))
        {
            slicesToClip.setVisible (getMode() == Sampler::Mode::slice);
            repaint();
        }

        // Its markers or its slices moved: their handles with them.
        if (sound != placedSound || values != placedValues || slices.count != placedSlices.count || slices.bounds != placedSlices.bounds)
            drag.handlesChanged();
    }

    void resized() override
    {
        const auto width = slicesToClip.getBestWidthForHeight (controlHeight - Space::xs);
        slicesToClip.setBounds (getWidth() - width - Space::xs, Space::xs, width, controlHeight - Space::xs);
        peaksWidth = 0;
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

        if (sound == nullptr || sound->audio.getNumSamples() == 0)
            return;

        const auto area = getWaveArea();
        const auto frames = sound->audio.getNumSamples();
        const auto playMode = getMode();
        const auto from = std::min (value (Sampler::start), value (Sampler::end));
        const auto to = std::max (value (Sampler::start), value (Sampler::end));
        updatePeaks ((int) area.getWidth());

        // The loop's band, under the sound.
        if (playMode == Sampler::Mode::classic && devices::isOn (value (Sampler::loopOn)))
        {
            const auto band = juce::Rectangle<float>::leftTopRightBottom (xFor (value (Sampler::loopStart)), area.getY(),
                                                                          xFor (value (Sampler::loopEnd)), area.getBottom());
            g.setColour (p.loop.withAlpha (0.18f));
            g.fillRect (band);

            // Its seam's crossfade, fading out toward the loop's end.
            const auto fadeWidth = band.getWidth() * std::min (0.5f, value (Sampler::loopCrossfade));
            g.setGradientFill (juce::ColourGradient (p.loop.withAlpha (0.0f), band.getRight() - fadeWidth, 0.0f, p.loop.withAlpha (0.3f),
                                                     band.getRight(), 0.0f, false));
            g.fillRect (band.withLeft (band.getRight() - fadeWidth));
        }

        // The sound, each column's lowest to highest, faint outside what plays, from its peaks, which are worked out once for
        // each width (updatePeaks()).
        const auto centre = area.getCentreY(), half = area.getHeight() * 0.5f;

        for (int column = 0; column < (int) peaks.size(); ++column)
        {
            const auto x = area.getX() + (float) column + 0.5f;
            const auto fraction = ((float) column + 0.5f) / (float) std::max<size_t> (1, peaks.size());
            g.setColour (fraction >= from && fraction <= to ? tint : tint.withAlpha (GraphTint::partCurve));
            const auto [low, high] = peaks[(size_t) column];
            g.drawVerticalLine ((int) x, centre - std::min (1.0f, high) * half, centre - std::max (-1.0f, low) * half + 1.0f);
        }

        // One-Shot's fades, as ramps at the ends of what plays.
        if (playMode == Sampler::Mode::oneShot)
        {
            const auto perMillisecond = (float) (sound->sampleRate * 0.001 / frames);
            const auto inEnd = std::min (to, from + value (Sampler::fadeIn) * perMillisecond);
            const auto outStart = std::max (from, to - value (Sampler::fadeOut) * perMillisecond);
            g.setColour (p.text.withAlpha (GraphTint::marker));
            g.drawLine (xFor (from), area.getBottom(), xFor (inEnd), area.getY(), 1.5f);
            g.drawLine (xFor (outStart), area.getY(), xFor (to), area.getBottom(), 1.5f);
        }

        if (playMode == Sampler::Mode::slice)
            paintSlices (g, p, tint, area);

        // The start and end markers, each a line with a flag at its top pointing into what plays.
        paintMarker (g, p.text, xFor (from), area, true);
        paintMarker (g, p.text, xFor (to), area, false);

        if (playMode == Sampler::Mode::classic && devices::isOn (value (Sampler::loopOn)))
        {
            paintMarker (g, p.loop, xFor (value (Sampler::loopStart)), area, true);
            paintMarker (g, p.loop, xFor (value (Sampler::loopEnd)), area, false);
        }

        // Where each voice is as it plays.
        if (auto* sampler = editor.getDevice().getProcessor<Sampler>())
        {
            g.setColour (p.text);

            for (const auto& position : sampler->getShown().positions)
                if (const auto at = position.get(); at >= 0.0f)
                    g.drawVerticalLine (juce::roundToInt (xFor (at)), area.getY(), area.getBottom());
        }

        // Its root key, its length, and whether it plays backward.
        g.setFont (juce::FontOptions (TextSize::small));
        g.setColour (p.textMuted);
        const auto corner = area.reduced ((float) Space::xs);
        const auto seconds = frames / std::max (1.0, sound->sampleRate);
        const auto reversed = devices::isOn (value (Sampler::reverse));

        // Made again only as the length or the direction changes, not at each frame a voice moves.
        if (cornerText.isEmpty() || ! juce::exactlyEqual (seconds, cornerSeconds) || reversed != cornerReversed)
        {
            cornerSeconds = seconds;
            cornerReversed = reversed;
            const juce::String length (units::seconds (juce::String (seconds, 2)));
            cornerText = reversed ? juce::String (words::samplerEditor::reversed (length)) : length;
        }

        g.drawText (cornerText, corner, juce::Justification::bottomRight, false);

        if (playMode != Sampler::Mode::slice)
            g.drawText (
                words::samplerEditor::root (juce::MidiMessage::getMidiNoteName (juce::roundToInt (value (Sampler::root)), true, true, 4)),
                corner, juce::Justification::topLeft, false);

        // What the marker under the pointer, or dragged, is set to.
        graph::paintReadout (g, p, area, drag.getReadout(), juce::Justification::centredTop);

        if (dropping)
        {
            g.setColour (p.accent);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), getShapeCorner (*this, cornerRadius), 2.0f);
        }
    }

    // Markers drag, the loop's band drags whole; in Slice mode a click under the drawing adds a slice; elsewhere a press plays
    // the sound, or the slice under the pointer, while it is held.
    void mouseDown (const juce::MouseEvent& e) override
    {
        // A right-click is the drag's (a marker's menu): it moves nothing and plays nothing.
        if (sound == nullptr || e.mods.isPopupMenu())
            return;

        const auto* handle = drag.findAt (e.position);
        target = handle != nullptr ? getTarget (handle->id) : Target {};

        // A marker or the loop from where it is set by hand, the press changing nothing (graph::HandleDrag); a slice moves as
        // the drag ends. Escape takes either back.
        switch (target.kind)
        {
            case Kind::marker:
            case Kind::loopBand:
                drag.take (*handle);
                startValue = drag.getStart (0);
                return;

            case Kind::slice:
                drag.take (*handle); // nothing, until the drag ends
                startValue = draggedTo = sliceFraction (target.slice);
                return;

            case Kind::strip:
                editor.getDevice().addSlice (snap (fractionAt (e.position.x), e.mods));
                target = {};
                return;

            case Kind::none:
                break;
        }

        // A press on the sound plays it at its root, or the slice under the pointer.
        if (auto* sampler = editor.getDevice().getProcessor<Sampler>())
        {
            auditioned = getMode() == Sampler::Mode::slice ? Sampler::firstSliceNote + findSliceAt (fractionAt (e.position.x))
                                                           : juce::roundToInt (value (Sampler::root));
            sampler->audition (auditioned, auditionVelocity);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (target.kind == Kind::none || sound == nullptr || ! drag.isTaken())
            return;

        // Where the pointer takes it: in fine steps with Shift, on the nearest zero crossing unless Alt places it anywhere.
        const auto area = getWaveArea();
        const auto moved = drag.getMoved (e).x / std::max (1.0f, area.getWidth());
        auto fraction = startValue + moved;

        // Not moved: where it was, not the zero crossing nearest it.
        fraction = juce::exactlyEqual (moved, 0.0f) ? startValue : snap (std::clamp (fraction, 0.0f, 1.0f), e.mods);
        const auto gap = (float) Sampler::samplesApart / (float) std::max (1, sound->audio.getNumSamples());

        switch (target.kind)
        {
            case Kind::marker:
            {
                const auto low = target.parameter == Sampler::end         ? setByHand (Sampler::start) + gap
                                 : target.parameter == Sampler::loopEnd   ? setByHand (Sampler::loopStart) + gap
                                 : target.parameter == Sampler::loopStart ? setByHand (Sampler::start)
                                                                          : 0.0f;
                const auto high = target.parameter == Sampler::start       ? setByHand (Sampler::end) - gap
                                  : target.parameter == Sampler::loopStart ? setByHand (Sampler::loopEnd) - gap
                                  : target.parameter == Sampler::loopEnd   ? setByHand (Sampler::end)
                                                                           : 1.0f;
                drag.set (0, std::clamp (fraction, low, std::max (low, high)));
                break;
            }

            case Kind::loopBand:
            {
                const auto length = drag.getStart (1) - drag.getStart (0);
                const auto at = std::clamp (fraction, setByHand (Sampler::start),
                                            std::max (setByHand (Sampler::start), setByHand (Sampler::end) - length));
                drag.set (0, at);
                drag.set (1, at + length);
                break;
            }

            case Kind::slice:
            {
                const auto frames = (float) sound->audio.getNumSamples();
                const auto before = (float) slices.bounds[(size_t) target.slice - 1] / frames + gap;
                const auto after = (float) slices.bounds[(size_t) target.slice + 1] / frames - gap;
                draggedTo = std::clamp (fraction, before, std::max (before, after));
                break;
            }

            case Kind::strip:
            case Kind::none:
                break;
        }

        refresh();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        // A slice moves once, as the drag ends: one undo step.
        if (target.kind == Kind::slice && drag.isTaken() && std::abs (draggedTo - startValue) > 1.0e-6f)
            editor.getDevice().moveSlice (target.slice, draggedTo);

        drag.end();
        target = {};
        draggedTo = -1.0f;

        if (auditioned >= 0)
            if (auto* sampler = editor.getDevice().getProcessor<Sampler>())
                sampler->stopAudition (auditioned);

        auditioned = -1;
        refresh();
    }

    // A double-click takes a slice away; on a marker or the loop it is the drag's (their defaults).
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
            if (const auto found = getTarget (handle->id); found.kind == Kind::slice)
                editor.getDevice().removeSlice (found.slice);

        refresh();
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    // From the browser: what the sampler takes (DeviceHandle::canTakeDroppedFile()), a sound file or an instrument.
    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        const auto file = getDraggedFile (details.description);
        return file.has_value() && editor.getDevice().canTakeDroppedFile (*file);
    }
    void itemDragEnter (const SourceDetails&) override { setDropping (true); }
    void itemDragExit (const SourceDetails&) override { setDropping (false); }

    void itemDropped (const SourceDetails& details) override
    {
        setDropping (false);

        if (const auto file = getDraggedFile (details.description); file.has_value() && editor.dropFile (*file))
            markPlaced (details.description);
    }

    // From Explorer.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return files.size() == 1 && editor.getDevice().canTakeDroppedFile (juce::File (files[0]));
    }
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropping (true); }
    void fileDragExit (const juce::StringArray&) override { setDropping (false); }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        setDropping (false);
        editor.dropFile (getRealPath (juce::File (files[0])));
    }

private:
    enum class Kind
    {
        none,
        marker,   // the start, the end, or the loop's start or end
        loopBand, // the loop, whole
        slice,    // a slice after the first
        strip     // under the drawing, in Slice mode: where a click adds a slice
    };

    struct Target
    {
        Kind kind = Kind::none;
        int parameter = -1; // a marker's
        int slice = -1;     // a slice's, from 1
    };

    SamplerEditor& editor;
    std::vector<ParameterHandle> handles; // every parameter, in the description's order
    graph::HandleDrag drag { *this };     // after the handles it moves
    std::vector<float> values;
    std::shared_ptr<const Sampler::Sound> held; // what sound points at, kept while it shows
    const Sampler::Sound* sound = nullptr;
    const Sampler::Sound* shownSound = nullptr;
    std::shared_ptr<const Sampler::Sound> fallback; // the song's, while nothing plays it
    juce::String fallbackName;
    Sampler::ManualSlices manual;
    Sampler::Slices slices;
    double tempo = 120.0, barLength = 4.0;      // the song's as the sampler last played, a bar's length in beats
    std::vector<std::pair<float, float>> peaks; // each column's lowest and highest
    int peaksWidth = 0, soundsShown = 0;
    DrawnNumbers drawn;
    juce::String cornerText; // its length, and whether it plays backward, as its corner says them
    double cornerSeconds = -1.0;
    bool cornerReversed = false;
    juce::TextButton slicesToClip;
    Target target;
    const Sampler::Sound* placedSound = nullptr; // what its handles were made for: the sound,
    std::vector<float> placedValues;             // the values,
    Sampler::Slices placedSlices;                // and the slices
    float startValue = 0.0f, draggedTo = -1.0f;
    int auditioned = -1;
    bool dropping = false;

    void tick() override { refresh(); }

    void setDropping (bool now)
    {
        dropping = now;
        refresh();
    }

    void updatePeaks (int width)
    {
        if (sound == nullptr || width <= 0 || width == peaksWidth)
            return;

        peaksWidth = width;
        peaks.assign ((size_t) width, { 0.0f, 0.0f });
        const auto frames = sound->audio.getNumSamples();

        for (int channel = 0; channel < sound->audio.getNumChannels(); ++channel)
        {
            const auto* samples = sound->audio.getReadPointer (channel);

            for (int column = 0; column < width; ++column)
            {
                const auto from = (int) ((juce::int64) column * frames / width);
                const auto to = std::max (from + 1, (int) ((juce::int64) (column + 1) * frames / width));
                auto& [low, high] = peaks[(size_t) column];

                for (int i = from; i < std::min (to, frames); ++i)
                {
                    low = std::min (low, samples[i]);
                    high = std::max (high, samples[i]);
                }
            }
        }
    }

    // Where the pointer places a marker: on the nearest zero crossing, unless Alt places it anywhere.
    float snap (float fraction, const juce::ModifierKeys& mods) const
    {
        if (sound == nullptr || mods.isAltDown())
            return fraction;

        const auto frames = sound->audio.getNumSamples();
        const auto at = devices::findZeroCrossing (sound->audio, (int) std::lround (fraction * (float) frames),
                                                   (int) (snapSeconds * sound->sampleRate));
        return (float) at / (float) std::max (1, frames);
    }

    float sliceFraction (int slice) const
    {
        const auto frames = sound != nullptr ? std::max (1, sound->audio.getNumSamples()) : 1;
        return (float) slices.bounds[(size_t) std::clamp (slice, 0, slices.count)] / (float) frames;
    }

    // The slice under a place in the sound, from 0.
    int findSliceAt (float fraction) const
    {
        auto found = 0;

        for (int i = 1; i < slices.count; ++i)
            if (fraction >= sliceFraction (i))
                found = i;

        return found;
    }

    // What its handles are to the press, by their ids: a marker's its parameter's; the loop's band, the strip and each slice's
    // below 0.
    static constexpr int loopBandID = -1, stripID = -2, firstSliceID = -10;

    static Target getTarget (int handleID)
    {
        if (handleID >= 0)
            return { Kind::marker, handleID, -1 };

        if (handleID == loopBandID)
            return { Kind::loopBand, -1, -1 };

        if (handleID == stripID)
            return { Kind::strip, -1, -1 };

        return { Kind::slice, -1, firstSliceID - handleID };
    }

    // A marker, or the loop's band (its start and end), keeps every graph's grammar; a slice is a thing, which a double-click
    // takes away (mouseDoubleClick()), as is the strip under the drawing in Slice mode, where a click adds one. Within reach of
    // a marker's or a slice's line, the nearest (of two as near, the later); else under the drawing in Slice mode, the strip;
    // else the loop's band, in its top half. The pointer says which way a press there moves.
    std::vector<graph::Handle> makeHandles()
    {
        placedSound = sound;
        placedValues = values;
        placedSlices = slices;
        std::vector<graph::Handle> shown;
        shown.reserve ((size_t) slices.count + 6);

        if (sound == nullptr)
            return shown;

        using Shape = graph::Handle::Shape;
        const auto area = getWaveArea();
        const auto playMode = getMode();
        const auto lineOf = [] (int id, float x, std::vector<ParameterHandle*> moving)
        {
            const auto isThing = moving.empty();
            return graph::Handle { .id = id,
                                   .parameters = std::move (moving),
                                   .shape = Shape::verticalLine,
                                   .at = { x, 0.0f },
                                   .reach = GraphTint::grabDistance * 0.5f,
                                   .rank = 1,
                                   .cursor = juce::MouseCursor::LeftRightResizeCursor,
                                   .revertsOnDoubleClick = ! isThing };
        };

        if (playMode == Sampler::Mode::slice)
        {
            shown.push_back ({ .id = stripID,
                               .shape = Shape::area,
                               .up = { graph::justAfter (area.getBottom()), std::numeric_limits<float>::max() },
                               .revertsOnDoubleClick = false });

            for (int i = 1; i < slices.count; ++i)
                shown.push_back (lineOf (firstSliceID - i, xFor (sliceFraction (i)), {}));
        }

        for (const auto marker : { Sampler::start, Sampler::end })
            shown.push_back (lineOf (marker, getMarkerX (marker), { &handles[(size_t) marker] }));

        if (playMode == Sampler::Mode::classic && devices::isOn (value (Sampler::loopOn)))
        {
            for (const auto marker : { Sampler::loopStart, Sampler::loopEnd })
                shown.push_back (lineOf (marker, getMarkerX (marker), { &handles[(size_t) marker] }));

            // Between its markers, neither on them.
            if (const auto from = graph::justAfter (getMarkerX (Sampler::loopStart)),
                to = graph::justBefore (getMarkerX (Sampler::loopEnd));
                from <= to)
                shown.push_back ({ .id = loopBandID,
                                   .parameters = { &handles[(size_t) Sampler::loopStart], &handles[(size_t) Sampler::loopEnd] },
                                   .shape = Shape::area,
                                   .across = { from, to },
                                   .up = { std::numeric_limits<float>::lowest(), graph::justBefore (area.getCentreY()) },
                                   .fieldAtPointer = true,
                                   .cursor = juce::MouseCursor::DraggingHandCursor });
        }

        return shown;
    }

    void paintMarker (juce::Graphics& g, juce::Colour colour, float x, juce::Rectangle<float> area, bool pointsRight) const
    {
        g.setColour (colour);
        g.drawLine (x, area.getY(), x, area.getBottom(), 1.5f);
        juce::Path flag;
        const auto tip = pointsRight ? x + flagSize : x - flagSize;
        flag.addTriangle (x, area.getY(), tip, area.getY() + flagSize * 0.5f, x, area.getY() + flagSize);
        g.fillPath (flag);
    }

    void paintSlices (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Rectangle<float> area) const
    {
        // The slice playing now, washed; each slice's start a line, those put in by hand in the accent colour, numbered.
        auto* sampler = editor.getDevice().getProcessor<Sampler>();
        const auto playing = sampler != nullptr ? juce::roundToInt (sampler->getShown().slice.get()) : -1;
        const auto frames = (float) std::max (1, sound->audio.getNumSamples());

        if (juce::isPositiveAndBelow (playing, slices.count))
        {
            g.setColour (tint.withAlpha (GraphTint::spectrumFill));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor ((float) slices.bounds[(size_t) playing] / frames), area.getY(),
                                                                    xFor ((float) slices.bounds[(size_t) playing + 1] / frames),
                                                                    area.getBottom()));
        }

        g.setFont (juce::FontOptions (TextSize::small));

        for (int i = 0; i < slices.count; ++i)
        {
            const auto dragged = i == target.slice && target.kind == Kind::slice && draggedTo >= 0.0f;
            const auto x = xFor (dragged ? draggedTo : (float) slices.bounds[(size_t) i] / frames);

            if (i > 0)
            {
                g.setColour (slices.byHand[(size_t) i] ? p.accent : p.text.withAlpha (GraphTint::marker));
                g.drawLine (x, area.getY(), x, area.getBottom() + (float) sliceStripHeight, dragged ? 2.0f : 1.0f);
            }

            g.setColour (p.textMuted);
            g.drawText (juce::String (i + 1), juce::Rectangle<float> (x + 2.0f, area.getY() + 1.0f, 24.0f, 12.0f),
                        juce::Justification::topLeft, false);
        }

        // Under the drawing, where a click adds a slice.
        const auto strip = juce::Rectangle<float> (area.getX(), area.getBottom(), area.getWidth(), (float) sliceStripHeight);
        g.setColour (p.surfaceRaised.withAlpha (0.6f));
        g.fillRect (strip);
        g.setColour (p.textMuted);
        g.drawText (words::samplerEditor::texts::clickHereToAdd, strip, juce::Justification::centred, false);
    }
};

//==============================================================================
// The sound's part: the modes, its name, which opens its menu, and Reverse; the drawing; and under it, in one row, the
// controls of the mode it plays in (in Slice mode, the knob of the way it slices).
class SamplerEditor::SamplePart : public juce::Component
{
public:
    // Which of the controls show: Classic's, One-Shot's, then Slice's for each way to slice, in SliceBy's order; none in
    // Instrument mode (-1), whose instrument takes their place.
    static constexpr int numControls = 6;

    static int getShown (Sampler::Mode mode, int sliceBy)
    {
        switch (mode)
        {
            case Sampler::Mode::classic:
                return 0;
            case Sampler::Mode::oneShot:
                return 1;
            case Sampler::Mode::slice:
                return 2 + std::clamp (sliceBy, 0, 3);
            case Sampler::Mode::instrument:
                break;
        }

        return -1;
    }

    SamplePart (SamplerEditor& e, ChoiceButtons& m, SampleView& v, SamplerInstrumentView& i, ParameterSwitch& r,
                std::array<ParameterControls*, numControls> c)
        : editor (e),
          modes (m),
          view (v),
          instrument (i),
          reverse (r),
          controls (c)
    {
        setButtonIntent (soundButton, ButtonIntent::open);
        soundButton.setTitle (words::samplerEditor::titles::soundChoice);
        soundButton.setTooltip (words::samplerEditor::tooltips::choosesTheSoundThe);
        soundButton.onClick = [this]
        { editor.getSoundMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&soundButton)); };

        // Its menu where it names one; else Choose at once.
        setButtonIntent (instrumentButton, ButtonIntent::open);
        instrumentButton.setTitle (instrumentButtonTitle);
        instrumentButton.setTooltip (instrumentButtonTip);
        instrumentButton.onClick = [this]
        {
            if (editor.getDevice().getInstrumentFile() == juce::File())
                editor.chooseInstrument();
            else
                editor.getInstrumentMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&instrumentButton));
        };

        addAndMakeVisible (soundButton);
        addChildComponent (instrumentButton);
        addAndMakeVisible (modes);
        addAndMakeVisible (view);
        addChildComponent (instrument);
        addAndMakeVisible (reverse);

        for (auto* each : controls)
            addChildComponent (each);
    }

    // At its own width, and at a narrower one, where the mode's controls can wrap into more rows, leaving the drawing less.
    int getPreferredHeight() const { return getPreferredHeight (getPreferredWidth()); }
    int getMinimumHeight() const { return getMinimumHeight (getPreferredWidth()); }
    int getPreferredHeight (int width) const { return controlHeight + Space::xs + waveHeight + Space::xs + getControlsHeight (width); }

    int getMinimumHeight (int width) const
    {
        const auto wraps = getControlsHeight (width) > getControlsHeight (getPreferredWidth());
        return controlHeight + Space::xs + (wraps ? smallestWrappedWaveHeight : smallestWaveHeight) + Space::xs + getControlsHeight (width);
    }

    int getPreferredWidth() const
    {
        auto widest = modes.getPreferredWidth() + Space::s + soundNameLeastWidth + Space::s + reverse.getPreferredWidth();

        for (auto* each : controls)
            widest = std::max (widest, each->getPreferredWidth());

        return widest;
    }

    void show (int shown)
    {
        for (size_t i = 0; i < controls.size(); ++i)
            controls[i]->setVisible ((int) i == shown);
    }

    ParameterControls& getControls (int index) const { return *controls[(size_t) std::clamp (index, 0, numControls - 1)]; }

    void showSound (const juce::String& name)
    {
        if (soundButton.getButtonText() != name)
            soundButton.setButtonText (name);
    }

    // In Instrument mode: its name's button and its part in place of the sound's and the drawing (with the mode's row).
    void showInstrumentMode (bool on, const juce::String& name)
    {
        if (instrumentButton.getButtonText() != name)
            instrumentButton.setButtonText (name);

        if (instrument.isVisible() == on)
            return;

        soundButton.setVisible (! on);
        view.setVisible (! on);
        instrumentButton.setVisible (on);
        instrument.setVisible (on);
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto top = area.removeFromTop (controlHeight);
        // The choices up to their own width, leaving the sound's name its least beside Reverse; never under half the row.
        const auto modesRoom = top.getWidth() - Space::s - soundNameLeastWidth - Space::s - reverse.getPreferredWidth();
        modes.setBounds (top.removeFromLeft (std::min (modes.getPreferredWidth(), std::max (top.getWidth() / 2, modesRoom))));
        top.removeFromLeft (Space::s);
        reverse.setBounds (top.removeFromRight (reverse.getPreferredWidth()));
        top.removeFromRight (Space::s);
        soundButton.setBounds (top);
        instrumentButton.setBounds (top);
        area.removeFromTop (Space::xs);
        instrument.setBounds (area);

        const auto below = getControlsHeight (getWidth());

        for (auto* each : controls)
            each->setBounds (area.withTop (area.getBottom() - below));

        area.removeFromBottom (below + Space::xs);
        view.setBounds (area);
    }

    juce::TextButton soundButton, instrumentButton;

private:
    SamplerEditor& editor;
    ChoiceButtons& modes;
    SampleView& view;
    SamplerInstrumentView& instrument;
    ParameterSwitch& reverse;
    std::array<ParameterControls*, numControls> controls;

    // The tallest mode's, at a width, so that the drawing doesn't move as the mode changes.
    int getControlsHeight (int width) const
    {
        auto tallest = 0;

        for (auto* each : controls)
            tallest = std::max (tallest, each->getHeightForWidth (width));

        return tallest;
    }
};

//==============================================================================
SamplerEditor::SamplerEditor (const DeviceHandle& handle)
    : SynthEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    const auto shown = [this]() -> const Sampler::Shown*
    {
        auto* sampler = device.getProcessor<Sampler>();
        return sampler != nullptr ? &sampler->getShown() : nullptr;
    };

    // The sound: its drawing, the modes, and each mode's controls under it.
    auto& view = keep (std::make_unique<SampleView> (*this));
    sampleView = &view;
    auto& modes = keep (std::make_unique<ChoiceButtons> (
        device, Sampler::mode, ChoiceButtons::Direction::across,
        std::vector<juce::String> { words::samplerEditor::texts::playsTheSoundAcross, words::samplerEditor::texts::playsTheSoundTo,
                                    words::samplerEditor::texts::cutsTheSoundInto, words::samplerEditor::texts::playsAnInstrumentOf }));
    addControl (Sampler::mode, modes);

    // Each mode's controls in one row (two at a third of the dock, the drawing smaller): Classic's markers and loop,
    // One-Shot's markers, playback and fades (each with how far a note's start is random, beside its Start), and Slice's
    // way to slice, with the knob that way has (none by hand), its playback, fades, choke and play-through.
    const auto row = [this] (const std::vector<ParameterEntry>& parameters) -> ParameterControls&
    {
        auto& made = makeControls (parameters, (int) parameters.size());
        made.wrapWhereNarrow();
        return made;
    };

    const std::vector<ParameterEntry> sliceEnd { { Sampler::playback, words::samplerEditor::texts::playback },
                                                 { Sampler::fadeIn, words::samplerEditor::texts::fadeIn },
                                                 { Sampler::fadeOut, words::samplerEditor::texts::fadeOut },
                                                 { Sampler::choke, words::samplerEditor::texts::choke },
                                                 { Sampler::playThrough, words::samplerEditor::texts::through } };
    const auto sliceRow = [&] (std::optional<ParameterEntry> knob) -> ParameterControls&
    {
        std::vector<ParameterEntry> parameters { { Sampler::sliceBy, words::samplerEditor::texts::sliceBy } };

        if (knob.has_value())
            parameters.push_back (*knob);

        parameters.insert (parameters.end(), sliceEnd.begin(), sliceEnd.end());
        return row (parameters);
    };

    std::array<ParameterControls*, SamplePart::numControls> rows {
        &row ({ { Sampler::start, words::samplerEditor::texts::start },
                { Sampler::startRandom, words::samplerEditor::texts::random },
                { Sampler::end, words::samplerEditor::texts::end },
                { Sampler::loopOn, words::samplerEditor::texts::loop },
                { Sampler::loopStart, words::samplerEditor::texts::loopStart },
                { Sampler::loopEnd, words::samplerEditor::texts::loopEnd },
                { Sampler::loopCrossfade, words::samplerEditor::texts::crossfade } }),
        &row ({ { Sampler::start, words::samplerEditor::texts::start },
                { Sampler::startRandom, words::samplerEditor::texts::random },
                { Sampler::end, words::samplerEditor::texts::end },
                { Sampler::playback, words::samplerEditor::texts::playback },
                { Sampler::fadeIn, words::samplerEditor::texts::fadeIn },
                { Sampler::fadeOut, words::samplerEditor::texts::fadeOut } }),
        &sliceRow (ParameterEntry { Sampler::sensitivity, words::samplerEditor::texts::sensitivity }),
        &sliceRow (ParameterEntry { Sampler::sliceDivision, words::samplerEditor::texts::division }),
        &sliceRow (ParameterEntry { Sampler::sliceCount, words::samplerEditor::texts::slices }),
        &sliceRow (std::nullopt),
    };

    auto& reverse = keep (std::make_unique<ParameterSwitch> (device, Sampler::reverse, words::samplerEditor::texts::reverse,
                                                             words::samplerEditor::texts::playsTheSoundBackward));
    addControl (Sampler::reverse, reverse);

    // In Instrument mode, the instrument in the drawing's place.
    auto& instrument = keep (std::make_unique<SamplerInstrumentView> (
        device, [this] { chooseInstrument(); }, [this] (const juce::File& file) { return dropFile (file); }));
    instrumentView = &instrument;

    auto& part = keep (std::make_unique<SamplePart> (*this, modes, view, instrument, reverse, rows));
    samplePart = &part;
    DeviceLayout::Part sample { .title = words::samplerEditor::texts::sample,
                                .content = &part,
                                .width = std::max (sampleWidth, part.getPreferredWidth()),
                                .height = part.getPreferredHeight(),
                                .minimumHeight = part.getMinimumHeight(),
                                .grows = true,
                                .minimumWidth = std::max (smallestSampleWidth, part.getPreferredWidth()),
                                .heightsAt = [&part] (int width) -> DeviceLayout::Part::Heights
                                { return { part.getPreferredHeight (width), part.getMinimumHeight (width) }; } };

    // How it plays: its pitch, and its voices.
    const auto pitch = makeControlsPart (words::samplerEditor::texts::pitch, { Sampler::root, Sampler::transpose, Sampler::fine }, 3);
    const auto voice = makeControlsPart (words::samplerEditor::texts::voice,
                                         { { Sampler::voiceMode, words::samplerEditor::texts::mode },
                                           { Sampler::glide, words::samplerEditor::texts::glide },
                                           { Sampler::bendRange, words::samplerEditor::texts::bend },
                                           { Sampler::velocity, words::samplerEditor::texts::velocity },
                                           { Sampler::level, words::samplerEditor::texts::level } },
                                         5);

    // The amp envelope, Classic's.
    const auto amp = makeEnvelopePart ({ .title = words::samplerEditor::texts::amp,
                                         .pictureTitle = words::samplerEditor::texts::ampEnvelope,
                                         .attack = Sampler::attack,
                                         .decay = Sampler::decay,
                                         .sustain = Sampler::sustain,
                                         .release = Sampler::release,
                                         .attackCurve = Sampler::attackCurve,
                                         .decayCurve = Sampler::decayCurve,
                                         .releaseCurve = Sampler::releaseCurve,
                                         .level = [shown] { return shown() != nullptr ? shown()->amp.get() : 0.0f; },
                                         .more = { { Sampler::keyTime, words::samplerEditor::texts::keyTime } } })
                         .part;
    ampContent = amp.content;

    // The filter, its envelope and the LFO, each switched on at its title.
    const FilterParameters filterParameters { .on = Sampler::filterOn,
                                              .type = Sampler::filterType,
                                              .cutoff = Sampler::cutoff,
                                              .resonance = Sampler::resonance,
                                              .keyTracking = Sampler::keyTracking,
                                              .slope = Sampler::filterSlope,
                                              .more = { { Sampler::filterEnvelope, words::samplerEditor::texts::envelope },
                                                        { Sampler::filterVelocity, words::samplerEditor::texts::velocity } } };
    auto& filterView = makeFilterView (filterParameters, Sampler::info, Sampler::getFilterMagnitude,
                                       [shown] { return shown() != nullptr ? shown()->cutoff.get() : 0.0f; });
    const auto filter = makeFilterPart (filterParameters, filterView);

    const auto filterEnvelope = makeEnvelopePart ({ .title = words::samplerEditor::texts::filterEnvelope,
                                                    .pictureTitle = words::samplerEditor::texts::filterEnvelopePicture,
                                                    .attack = Sampler::filterAttack,
                                                    .decay = Sampler::filterDecay,
                                                    .sustain = Sampler::filterSustain,
                                                    .release = Sampler::filterRelease,
                                                    .attackCurve = Sampler::filterAttackCurve,
                                                    .decayCurve = Sampler::filterDecayCurve,
                                                    .releaseCurve = Sampler::filterReleaseCurve,
                                                    .level = [shown] { return shown() != nullptr ? shown()->filterEnvelope.get() : 0.0f; },
                                                    .partSwitch = Sampler::filterEnvelopeOn })
                                    .part;

    const auto lfo = makeLfoPart ({ .title = words::samplerEditor::texts::lfo,
                                    .pictureTitle = words::samplerEditor::texts::lfoWave,
                                    .shape = Sampler::lfoShape,
                                    .rate = Sampler::lfoRate,
                                    .controls = { { Sampler::lfoShape, words::samplerEditor::texts::shape },
                                                  { Sampler::lfoRate, words::samplerEditor::texts::rate },
                                                  { Sampler::lfoTarget, words::samplerEditor::texts::target },
                                                  { Sampler::lfoDepth, words::samplerEditor::texts::depth } },
                                    .columns = 2,
                                    .phase = [shown] { return shown() != nullptr ? shown()->lfoPhase.get() : -1.0f; },
                                    .depth = Sampler::lfoDepth,
                                    .partSwitch = Sampler::lfoOn });

    // The sound alone on the first page of the default dock, as wide as the dock; then how it plays and the amp; then the filter
    // and its envelope, and the LFO.
    setParts ({ { sample }, { pitch, voice }, { amp }, { filter }, { filterEnvelope }, { lfo } });
    refresh();
}

SamplerEditor::~SamplerEditor() = default;

juce::Component& SamplerEditor::getSampleView() const
{
    return *sampleView;
}

juce::Button& SamplerEditor::getSoundButton() const
{
    return samplePart->soundButton;
}

juce::Component& SamplerEditor::getModeControls (int mode) const
{
    if (static_cast<Sampler::Mode> (mode) == Sampler::Mode::instrument)
        return *instrumentView;

    const auto sliceBy = devices::choice<int> (getParameterOf (device, Sampler::sliceBy).getValue());
    return samplePart->getControls (SamplePart::getShown (static_cast<Sampler::Mode> (mode), sliceBy));
}

float SamplerEditor::getMarkerX (devices::DeviceParameter parameter) const
{
    return sampleView->getMarkerX (parameter);
}

std::vector<float> SamplerEditor::getSliceXs() const
{
    return sampleView->getSliceXs();
}

juce::PopupMenu SamplerEditor::getSoundMenu()
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<SamplerEditor> safe (this);
    const auto factory = device.getFactorySample();

    // A sound file of the user's, ticked while it plays.
    if (device.hasSampleFile())
    {
        menu.addItem (device.getSampleName(), false, true, nullptr);
        menu.addSeparator();
    }

    const auto put = [safe] (int index)
    {
        if (safe != nullptr)
        {
            safe->device.setFactorySample (index);
            safe->refresh();
        }
    };

    const auto names = devices::getFactorySampleNames();

    for (int index = 0; index < devices::getNumPitchedFactorySamples(); ++index)
        menu.addItem (toString (names[(size_t) index]), true, factory == index, [put, index] { put (index); });

    for (const auto& kit : getFactoryKits())
    {
        juce::PopupMenu sounds;

        for (int index = kit.first; index < kit.first + kit.count; ++index)
            sounds.addItem (toString (names[(size_t) index]), true, factory == index, [put, index] { put (index); });

        menu.addSubMenu (kit.name, sounds, true, nullptr, factory >= kit.first && factory < kit.first + kit.count);
    }

    menu.addSeparator();
    menu.addItem (words::samplerEditor::menu::loadSoundFile,
                  [safe]
                  {
                      if (safe != nullptr)
                          safe->chooseFile();
                  });
    menu.addItem (words::samplerEditor::menu::findRootKey,
                  [safe]
                  {
                      if (safe != nullptr)
                          safe->device.findRootKey();
                  });
    return menu;
}

juce::Button& SamplerEditor::getInstrumentButton() const
{
    return samplePart->instrumentButton;
}

SamplerInstrumentView& SamplerEditor::getInstrumentView() const
{
    return *instrumentView;
}

juce::PopupMenu SamplerEditor::getInstrumentMenu()
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<SamplerEditor> safe (this);
    const auto file = device.getInstrumentFile();
    const auto named = file != juce::File();

    menu.addItem (chooseInstrumentText,
                  [safe]
                  {
                      if (safe != nullptr)
                          safe->chooseInstrument();
                  });
    menu.addItem (reloadInstrumentText, named, false,
                  [safe]
                  {
                      if (safe != nullptr)
                      {
                          safe->device.reloadInstrument();
                          safe->refresh();
                      }
                  });
    menu.addItem (getShowInFolderText(), named, false,
                  [file]
                  {
                      if (file.existsAsFile())
                          file.revealToUser();
                      else if (file.getParentDirectory().isDirectory())
                          file.getParentDirectory().revealToUser();
                  });
    menu.addItem (removeInstrumentText, named, false,
                  [safe]
                  {
                      if (safe != nullptr)
                      {
                          safe->device.clearInstrument();
                          safe->refresh();
                      }
                  });
    return menu;
}

bool SamplerEditor::dropFile (const juce::File& file)
{
    // A sound in Instrument mode plays in the mode shown before it (Classic if this editor showed none), as an SFZ file in
    // any other mode plays in Instrument mode: the same step puts it on and sets the mode, which Undo puts back.
    const auto put = isInstrumentFile (file) ? device.setInstrument (file) : device.setSampleFile (file, modeBeforeInstrument);
    refresh();
    return put;
}

void SamplerEditor::chooseInstrument()
{
    const auto put = [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::File& chosen)
    {
        if (safe != nullptr && chosen != juce::File())
            safe->dropFile (chosen);
    };

    if (chooseInstrumentFile != nullptr)
    {
        chooseInstrumentFile (put);
        return;
    }

    const auto current = device.getInstrumentFile();
    chooser = std::make_unique<juce::FileChooser> (instrumentChooserTitle,
                                                   current != juce::File() ? current.getParentDirectory() : juce::File(), "*.sfz");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [put] (const juce::FileChooser& chosen) { put (getRealPath (chosen.getResult())); });
}

void SamplerEditor::chooseFile()
{
    // not user text: the chooser's pattern of file names, which no one reads as words
    const juce::String pattern ("*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser = std::make_unique<juce::FileChooser> (words::samplerEditor::chooseSound, juce::File(), pattern);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& chosen)
                          {
                              if (safe != nullptr && chosen.getResult() != juce::File())
                                  safe->dropFile (getRealPath (chosen.getResult()));
                          });
}

void SamplerEditor::refresh()
{
    // The sound's name, the mode's controls, and the parts the mode doesn't use faint: the amp envelope outside Classic, the
    // root key and the voices' mode and glide in Slice mode, where each slice plays at its own pitch and choke cuts them; in
    // Instrument mode, the instrument in the drawing's place, its regions' own keys taking the root's place and Reverse
    // unused (docs/design/devices/sampler.md).
    const auto playMode = devices::choice<Sampler::Mode> (getParameterOf (device, Sampler::mode).getValue());
    const auto instrumentMode = playMode == Sampler::Mode::instrument;

    if (! instrumentMode)
        modeBeforeInstrument = playMode;

    samplePart->showSound (device.getSampleName());
    samplePart->show (SamplePart::getShown (playMode, devices::choice<int> (getParameterOf (device, Sampler::sliceBy).getValue())));

    // The instrument's view asks the model only when its load moved on, so its name is read from what it shows.
    if (instrumentMode)
        instrumentView->refresh();
    else
        sampleView->refresh();

    const auto& instrumentName = instrumentView->getShown().name;
    samplePart->showInstrumentMode (instrumentMode, instrumentName.isNotEmpty() ? instrumentName : juce::String (chooseInstrumentText));

    const auto faintUnless = [] (juce::Component* control, bool used)
    {
        if (control != nullptr)
            control->setAlpha (used ? 1.0f : SwitchTint::partOff);
    };

    faintUnless (ampContent, playMode == Sampler::Mode::classic);
    faintUnless (findControl (Sampler::root), playMode != Sampler::Mode::slice && ! instrumentMode);
    faintUnless (findControl (Sampler::voiceMode), playMode != Sampler::Mode::slice);
    faintUnless (findControl (Sampler::glide), playMode != Sampler::Mode::slice);
    faintUnless (findControl (Sampler::reverse), ! instrumentMode);
}
} // namespace phazite::ui
