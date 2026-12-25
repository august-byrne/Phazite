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
#include "player/devices/InstrumentLoads.h"
#include "player/devices/PlayedDevice.h"
#include "text/Text.h"
#include "ui/components/ValueText.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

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

    constexpr int sliceStripHeight = 14; // under the drawing, in Slice mode: a click there adds a slice
    constexpr int waveInset = 2;         // the drawing's area within its edges
    // The drawing's height, so that Main's two rows of controls fit under it in the default dock (552 x 260), and its least;
    // its width, which it takes more of where its row has more.
    constexpr int waveHeight = 84, smallestWaveHeight = 48, sampleWidth = 400;
    constexpr int instrumentHeight = 152, smallestInstrumentHeight = 100; // the instrument's part, under its button
    // The filter envelope's picture at its least, lower than the shared block's, so that More's column of it and the LFO
    // stacks whole under tabs at a third of the dock.
    constexpr int smallestFilterEnvelopeHeight = 20;
    // The least the sound's name narrows to in the drawing's corner before the root's chip and Find Root Key go under it.
    constexpr int cornerNameLeastWidth = soundNameLeastWidth - 2 * Space::l;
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
// The root key, as a note chip ("C2") in the drawing's corner: a press plays the sound at it, as it is, while held; dragged up
// or down, the wheel and the arrow keys set it a semitone a step, each one undo step; a double-click puts it back, and a
// right-click shows its menu (Type a Value..., Automate, Modulate).
class SamplerEditor::RootChip : public NumberField
{
public:
    explicit RootChip (SamplerEditor& e)
        : NumberField (getRootName (e.getDevice()), 0.0, 127.0, 1.0, getRootDefault (e.getDevice())),
          editor (e)
    {
        auto handle = getParameterOf (editor.getDevice(), Sampler::root);

        if (const auto* info = findParameterInfo (editor.getDevice(), Sampler::root))
            setTooltip (describeParameter (*info, handle, juce::String (words::samplerEditor::tooltips::theNoteTheSound)));

        setTextBoxIsEditable (false); // a click plays it; a value is typed from its menu
        setDoubleClickReturnValue (true, getRootDefault (editor.getDevice()));
        attachment.setParameter (std::move (handle));
        attachment.showDeviceText();
    }

    ~RootChip() override { stop(); }

    void update() { attachment.update(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = false;

        if (e.mods.isPopupMenu())
            NumberField::mouseDown (e); // its menu
        else if (isEnabled())
            play();
    }

    // A press plays and changes nothing: the root moves only once the pointer has really moved (JUCE's threshold, so that a
    // hand's jitter while listening retunes nothing; not mouseWasDraggedSinceMouseDown(), which a press held for 300 ms
    // turns on as well), from where it was then, and what played at the old root stops.
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        if (! dragging)
        {
            if (! e.source.hasMovedSignificantlySincePressed())
                return;

            stop();
            dragging = true;
            NumberField::mouseDown (e); // the drag begins here
        }

        NumberField::mouseDrag (e);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        stop();

        if (dragging || e.mods.isPopupMenu())
            NumberField::mouseUp (e);

        dragging = false;
    }

private:
    SamplerEditor& editor;
    ParameterAttachment attachment { *this };
    int playing = -1;
    bool dragging = false; // past the drag's threshold, moving the root

    static juce::String getRootName (const DeviceHandle& device)
    {
        const auto* info = findParameterInfo (device, Sampler::root);
        return info != nullptr ? toString (info->name) : juce::String();
    }

    static double getRootDefault (const DeviceHandle& device)
    {
        const auto* info = findParameterInfo (device, Sampler::root);
        return info != nullptr ? (double) info->defaultValue : 0.0;
    }

    void play()
    {
        stop();

        if (auto* sampler = findProcessor<Sampler> (editor.getDevice()))
        {
            playing = juce::roundToInt (getValue());
            sampler->audition (playing, auditionVelocity);
        }
    }

    void stop()
    {
        if (playing >= 0)
            if (auto* sampler = findProcessor<Sampler> (editor.getDevice()))
                sampler->stopAudition (playing);

        playing = -1;
    }
};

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

        // In its corner: the sound's name, which opens its menu; its root key, a note chip that plays it; Find Root Key.
        setButtonIntent (soundButton, ButtonIntent::open);
        soundButton.setTitle (words::samplerEditor::titles::soundChoice);
        soundButton.setTooltip (words::samplerEditor::tooltips::choosesTheSoundThe);
        soundButton.onClick = [this]
        { editor.getSoundMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&soundButton)); };
        setButtonIntent (findRootButton, ButtonIntent::act);
        findRootButton.setButtonText (words::samplerEditor::buttons::findRootKey);
        findRootButton.setTooltip (words::samplerEditor::tooltips::findsTheRootKey);
        findRootButton.onClick = [this] { editor.getDevice().findRootKey(); };
        addAndMakeVisible (soundButton);
        addAndMakeVisible (rootChip);
        addAndMakeVisible (findRootButton);
        editor.addControl (Sampler::root, rootChip);
        refresh();
    }

    juce::TextButton soundButton, findRootButton;

    RootChip& getRootChip() { return rootChip; }

    float value (int parameter) const { return values[(size_t) parameter]; }                     // as it plays, for the drawing
    float setByHand (int parameter) const { return handles[(size_t) parameter].getBaseValue(); } // for a drag's limits
    Sampler::Mode getMode() const { return devices::choice<Sampler::Mode> (value (Sampler::mode)); }

    // The drawing's area, and where a part of the sound is across it.
    juce::Rectangle<float> getWaveArea() const
    {
        auto area = getLocalBounds().toFloat().reduced ((float) waveInset);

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
        auto* sampler = findProcessor<Sampler> (editor.getDevice());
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
        rootChip.update();

        if (soundButton.getButtonText() != name)
        {
            soundButton.setButtonText (name);
            resized();
        }

        // The root key's chip and Find Root Key where the root is used: not in Slice mode, where each slice plays at its own pitch.
        if (cornerMode != getMode())
        {
            cornerMode = getMode();
            resized();
        }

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
        placeCorner();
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
        if (auto* sampler = findProcessor<Sampler> (editor.getDevice()))
        {
            g.setColour (p.text);

            for (const auto& position : sampler->getShown().positions)
                if (const auto at = position.get(); at >= 0.0f)
                    g.drawVerticalLine (juce::roundToInt (xFor (at)), area.getY(), area.getBottom());
        }

        // Its length, and whether it plays backward.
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

        // Right of the buttons in its corner, where it has room there.
        if (const auto room = corner.withLeft ((float) (cornerButtonsRight + Space::s));
            room.getWidth() >= juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), cornerText))
            g.drawText (cornerText, room, juce::Justification::bottomRight, false);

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
        // A right-click on a marker or the loop is the drag's (its parameter's menu); anywhere else on the drawing, the sound's
        // menu, as a right-click on any picture opens its menu. Neither moves nor plays anything.
        if (e.mods.isPopupMenu())
        {
            if (const auto* handle = drag.findAt (e.position); handle == nullptr || handle->parameters.empty())
                editor.getSoundMenu().showMenuAsync (getContextMenuOptions (*this, e));

            return;
        }

        if (sound == nullptr)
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
        if (auto* sampler = findProcessor<Sampler> (editor.getDevice()))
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
            if (auto* sampler = findProcessor<Sampler> (editor.getDevice()))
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
    RootChip rootChip { editor };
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
    int cornerButtonsRight = 0; // where the buttons in its corner end
    std::optional<Sampler::Mode> cornerMode;

    void tick() override { refresh(); }

    // Its corner's buttons along the bottom of the drawing, at its left: the sound's name, as wide as it needs between its least
    // and what leaves the others room, then the root's chip and Find Root Key (not in Slice mode). The name narrows first; where
    // the three still don't fit in one row (a third of the dock), the name goes in a row of its own over the other two, and
    // Find Root Key in one more where those two don't fit side by side. Where the drawing is too low for those rows in its
    // lower half (a narrow editor whose rows give the drawing their shortfall), the name goes (the drawing's right-click
    // opens its menu too) and the chip and Find Root Key keep their row, so that the corner never covers the drawing's top,
    // where its markers' flags and the loop's band are taken.
public:
    // The least height of the drawing at a width: enough for the corner's root row, or its two where the chip and Find Root
    // Key don't fit side by side, without the name (placeCorner()), with room over them for the markers' flags, so that the
    // rows' layout never presses it lower.
    int getLeastHeightAt (int width)
    {
        const auto slice = getMode() == Sampler::Mode::slice;
        const auto areaWidth = width - 2 * waveInset - 2 * Space::xs;
        const auto rows = slice || areaWidth >= getCornerChipWidth() + Space::xs + getCornerFindWidth() ? 1 : 2;
        return std::max (smallestWaveHeight,
                         2 * waveInset + 2 * Space::xs + Space::s + getCornerRowsHeight (rows) + (slice ? sliceStripHeight : 0));
    }

    static int getCornerRowsHeight (int rows) { return rows * (controlHeight - Space::xs) + (rows - 1) * Space::xs; }
    static int getCornerChipWidth() { return ParameterControls::getCellWidth (ParameterControls::Size::compact); }
    int getCornerFindWidth() { return findRootButton.getBestWidthForHeight (controlHeight - Space::xs); }

private:
    void placeCorner()
    {
        const auto area = getWaveArea().toNearestInt().reduced (Space::xs);
        const auto rowHeight = controlHeight - Space::xs;
        const auto heightOf = getCornerRowsHeight;
        const auto chipWidth = getCornerChipWidth();
        const auto findWidth = getCornerFindWidth();
        const auto nameWidth = soundButton.getBestWidthForHeight (rowHeight);
        const auto nameLeast = std::min (nameWidth, cornerNameLeastWidth);
        const auto rooted = getMode() != Sampler::Mode::slice;
        const auto rootWidth = rooted ? 2 * Space::xs + chipWidth + findWidth : 0;
        const auto oneRow = ! rooted || area.getWidth() >= nameLeast + rootWidth;
        const auto findBesideChip = oneRow || area.getWidth() >= chipWidth + Space::xs + findWidth;
        const auto rootRows = findBesideChip ? 1 : 2;
        const auto named = oneRow || 2 * heightOf (1 + rootRows) <= area.getHeight(); // in the drawing's lower half
        const auto numRows = oneRow ? 1 : rootRows + (named ? 1 : 0);
        auto rows = area.withTop (area.getBottom() - heightOf (numRows));
        const auto nextRow = [&rows, rowHeight]
        {
            auto row = rows.removeFromTop (rowHeight);
            rows.removeFromTop (Space::xs);
            return row;
        };

        auto row = nextRow();
        soundButton.setVisible (named);
        rootChip.setVisible (rooted);
        findRootButton.setVisible (rooted);

        if (named)
        {
            const auto nameRoom = oneRow ? row.getWidth() - rootWidth : row.getWidth();
            soundButton.setBounds (
                row.removeFromLeft (std::clamp (nameWidth, std::min (nameLeast, row.getWidth()), std::max (nameLeast, nameRoom))));

            if (rooted)
            {
                if (oneRow)
                    row.removeFromLeft (Space::xs);
                else
                    row = nextRow();
            }
        }

        if (rooted)
        {
            rootChip.setBounds (row.removeFromLeft (chipWidth));

            if (findBesideChip)
                row.removeFromLeft (Space::xs);
            else
                row = nextRow();

            findRootButton.setBounds (row.removeFromLeft (std::min (findWidth, row.getWidth())));
        }

        cornerButtonsRight = row.getX();
    }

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
        auto* sampler = findProcessor<Sampler> (editor.getDevice());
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
// Slice mode's way to slice, with the knob that way has (none by hand): a grid of controls for each way, the one of the way set
// showing, all as wide and as tall, so that nothing moves as the way changes.
class SamplerEditor::SliceWays : public juce::Component
{
public:
    explicit SliceWays (std::array<ParameterControls*, numSliceWays> g)
        : grids (g)
    {
        // Untitled: its part's name, the Slicing, names it to a screen reader, not the list in it (DeviceLayout).
        for (auto* grid : grids)
            addChildComponent (grid);

        grids[0]->setVisible (true);
    }

    void show (int way)
    {
        for (size_t i = 0; i < grids.size(); ++i)
            grids[i]->setVisible ((int) i == std::clamp (way, 0, numSliceWays - 1));
    }

    ParameterControls& getShown() const
    {
        for (auto* grid : grids)
            if (grid->isVisible())
                return *grid;

        return *grids[0];
    }

    int getPreferredWidth() const
    {
        auto widest = 0;

        for (auto* grid : grids)
            widest = std::max (widest, grid->getPreferredWidth());

        return widest;
    }

    DeviceLayout::Part::Heights getHeightsAt (int width) const
    {
        DeviceLayout::Part::Heights heights;

        for (auto* grid : grids)
        {
            heights.height = std::max (heights.height, grid->getPreferredHeightForWidth (width));
            heights.minimum = std::max (heights.minimum, grid->getHeightForWidth (width));
        }

        heights.whole = heights.height;
        return heights;
    }

    void resized() override
    {
        for (auto* grid : grids)
            grid->setBounds (getLocalBounds().withWidth (std::min (getWidth(), std::max (grid->getPreferredWidth(), getWidth() / 2))));
    }

private:
    std::array<ParameterControls*, numSliceWays> grids;
};

//==============================================================================
// Instrument mode's part, in the drawing's place: the button that names the instrument (or asks for one), which opens its menu,
// over the instrument (SamplerInstrumentView.h).
class SamplerEditor::InstrumentPart : public juce::Component
{
public:
    InstrumentPart (SamplerEditor& e, SamplerInstrumentView& v)
        : editor (e),
          view (v)
    {
        // Named by its part's name, the Sound, as the other modes' sound is (DeviceLayout): not as its button.
        setButtonIntent (button, ButtonIntent::open);
        button.setTitle (instrumentButtonTitle);
        button.setTooltip (instrumentButtonTip);
        button.onClick = [this] { editor.getInstrumentMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button)); };

        addChildComponent (button); // while it names an instrument
        addAndMakeVisible (view);
    }

    // The instrument's name on its button; with none, no button, as the instrument's part itself asks for one (its message
    // and Choose), so that it is said once.
    void showName (const juce::String& name)
    {
        if (button.getButtonText() == name && button.isVisible() == name.isNotEmpty())
            return;

        button.setButtonText (name);
        button.setVisible (name.isNotEmpty());
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds();

        if (button.isVisible())
        {
            auto top = area.removeFromTop (controlHeight);
            button.setBounds (top.removeFromLeft (
                std::min (top.getWidth(), std::max (soundNameLeastWidth, button.getBestWidthForHeight (controlHeight)))));
            area.removeFromTop (Space::xs);
        }

        view.setBounds (area);
    }

    juce::TextButton button;

private:
    SamplerEditor& editor;
    SamplerInstrumentView& view;
};

//==============================================================================
SamplerEditor::SamplerEditor (const DeviceHandle& handle)
    : SynthEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    handles = getAllParameters (device, Sampler::info);
    values = getDefaultValues (Sampler::info);

    const auto shown = [this]() -> const Sampler::Shown*
    {
        auto* sampler = findProcessor<Sampler> (device);
        return sampler != nullptr ? &sampler->getShown() : nullptr;
    };
    const auto isOnIn = [] (devices::DeviceParameter parameter) -> ParameterEntry::Test
    {
        return [index = (size_t) parameter.getIndex()] (const std::vector<float>& deviceValues)
        { return index < deviceValues.size() && devices::isOn (deviceValues[index]); };
    };

    // A group of controls in a row of Main: untitled, a column of its own, so that a narrower dock shows it on a page of its own,
    // which its name names.
    const auto group = [this] (const juce::String& shownAlone, const std::vector<ParameterEntry>& parameters)
    { return makeControlsPart ({}, parameters, 0).withName (shownAlone); };
    namespace parts = words::samplerEditor::parts;

    // The sound, drawn, taking the width, with its name, its root key and Find Root Key in its corner; and in Instrument mode the
    // instrument in its place.
    auto& view = keep (std::make_unique<SampleView> (*this));
    sampleView = &view;
    const DeviceLayout::Part sound { .title = {},
                                     .content = &view,
                                     .width = sampleWidth,
                                     .height = waveHeight,
                                     .minimumHeight = smallestWaveHeight,
                                     .grows = true,
                                     .minimumWidth = GraphTint::minimumWidth,
                                     .heightsAt = [&view] (int width) -> DeviceLayout::Part::Heights
                                     {
                                         const auto least = view.getLeastHeightAt (width);
                                         return { .height = std::max (waveHeight, least), .minimum = least, .whole = least };
                                     },
                                     .takesWidth = true };

    auto& instrument = keep (std::make_unique<SamplerInstrumentView> (
        device, [this] { chooseInstrument(); }, [this] (const juce::File& file) { return dropFile (file); }));
    instrumentView = &instrument;
    auto& instrumentHolder = keep (std::make_unique<InstrumentPart> (*this, instrument));
    instrumentPart = &instrumentHolder;
    const DeviceLayout::Part instrumentSound { .title = {},
                                               .name = words::samplerEditor::titles::sound, // as the other modes' sound's page
                                               .content = &instrumentHolder,
                                               .width = sampleWidth,
                                               .height = controlHeight + Space::xs + instrumentHeight,
                                               .minimumHeight = controlHeight + Space::xs + smallestInstrumentHeight,
                                               .grows = true,
                                               .minimumWidth = GraphTint::minimumWidth,
                                               .takesWidth = true };

    // Each mode's controls in a row under the drawing, in groups: Classic's markers (with how far a note's start is random,
    // beside its Start), then Loop, a button, with the loop's markers and crossfade, faint while it is off; One-Shot's
    // markers, then its playback and fades; Slice's way to slice with the knob that way has, its playback and fades, then its
    // choke and play-through. Each mode shows its own alone.
    const std::vector<ParameterEntry> markers { { Sampler::start, words::samplerEditor::texts::start },
                                                { Sampler::startRandom, words::samplerEditor::texts::random },
                                                { Sampler::end, words::samplerEditor::texts::end } };
    const std::vector<ParameterEntry> playback { { Sampler::playback, words::samplerEditor::texts::playback },
                                                 { Sampler::fadeIn, words::samplerEditor::texts::fadeIn },
                                                 { Sampler::fadeOut, words::samplerEditor::texts::fadeOut } };
    const auto looping = isOnIn (Sampler::loopOn);

    const auto classicMarkers = group (parts::markers, markers);
    const auto loop = group (
        parts::looping, { { Sampler::loopOn, words::samplerEditor::texts::loop },
                          ParameterEntry (Sampler::loopStart, words::samplerEditor::texts::loopStart).doingSomethingWhile (looping),
                          ParameterEntry (Sampler::loopEnd, words::samplerEditor::texts::loopEnd).doingSomethingWhile (looping),
                          ParameterEntry (Sampler::loopCrossfade, words::samplerEditor::texts::crossfade).doingSomethingWhile (looping) });
    const auto oneShotMarkers = group (parts::markers, markers);
    const auto oneShotPlayback = group (parts::envelope, playback);

    const auto sliceWay = [this] (std::optional<ParameterEntry> knob) -> ParameterControls&
    {
        std::vector<ParameterEntry> parameters { { Sampler::sliceBy, words::samplerEditor::texts::sliceBy } };

        if (knob.has_value())
            parameters.push_back (*knob);

        auto& made = makeControls (parameters, 0, ParameterControls::Size::compact);
        made.wrapWhereNarrow();
        return made;
    };
    auto& ways = keep (std::make_unique<SliceWays> (std::array<ParameterControls*, numSliceWays> {
        &sliceWay (ParameterEntry { Sampler::sensitivity, words::samplerEditor::texts::sensitivity }),
        &sliceWay (ParameterEntry { Sampler::sliceDivision, words::samplerEditor::texts::division }),
        &sliceWay (ParameterEntry { Sampler::sliceCount, words::samplerEditor::texts::slices }), &sliceWay (std::nullopt) }));
    sliceWays = &ways;
    const auto heightsOfWays = ways.getHeightsAt (ways.getPreferredWidth());
    const DeviceLayout::Part slicing { .title = {},
                                       .name = parts::slicing,
                                       .content = &ways,
                                       .width = ways.getPreferredWidth(),
                                       .height = heightsOfWays.height,
                                       .minimumHeight = heightsOfWays.height,
                                       .heightsAt = [&ways] (int width) { return ways.getHeightsAt (width); } };
    const auto slicePlayback = group (parts::envelope, playback);
    const auto sliceChoke = group (parts::overlap, { { Sampler::choke, words::samplerEditor::texts::choke },
                                                     { Sampler::playThrough, words::samplerEditor::texts::through } });

    modeRows = { dynamic_cast<ParameterControls*> (classicMarkers.content), dynamic_cast<ParameterControls*> (oneShotMarkers.content) };

    // Then the amp's envelope (Classic's: in the other modes the sound's own length and the fades shape a note) and the filter,
    // titled, its switch on its title, the part faint while it is off; and the level, last of the row above (setRows() levels
    // an untitled group in a row with a titled one).
    const auto amp = makeControlsPart (words::samplerEditor::texts::amp,
                                       { { Sampler::attack, words::synthParts::texts::attack },
                                         { Sampler::decay, words::synthParts::texts::decay },
                                         { Sampler::sustain, words::synthParts::texts::sustain },
                                         { Sampler::release, words::synthParts::texts::release } },
                                       0);
    const auto filtering = isOnIn (Sampler::filterOn);
    auto filter = makeControlsPart (
        words::synthParts::texts::filter,
        getFilterControls ({ .type = Sampler::filterType, .cutoff = Sampler::cutoff, .resonance = Sampler::resonance }), 0);
    filter.titleSwitch = &makePartSwitch (Sampler::filterOn, *filter.content);
    auto level = group (parts::output, { { Sampler::level, words::samplerEditor::texts::level } });
    level.takesWidth = true;
    level.standsAtEnd = true;
    level.isOutput = true;

    // More: its pitch, its voices, the amp's curves and Key Time (Classic's), the filter's slope and how far the keys and
    // velocity move it; the filter's envelope with its switch and how far it moves the cutoff, and the LFO.
    const auto pitch = makeControlsPart (words::samplerEditor::texts::pitch, { Sampler::transpose, Sampler::fine }, 2);
    const auto voice = makeVoicePart ({ .mode = Sampler::voiceMode,
                                        .glide = Sampler::glide,
                                        .bend = Sampler::bendRange,
                                        .more = { { Sampler::velocity, words::samplerEditor::texts::velocity } },
                                        .columns = 4 });
    // Slice's: a slice plays at its own pitch, as a voice of its own, so the voices' mode and Glide do nothing there.
    const auto sliceVoice = makeControlsPart (
        words::synthParts::texts::voice,
        { { Sampler::bendRange, words::synthParts::texts::bend }, { Sampler::velocity, words::samplerEditor::texts::velocity } }, 2);
    const auto ampMore = makeControlsPart (words::samplerEditor::texts::ampShape,
                                           { { Sampler::attackCurve, words::synthParts::texts::attackCurve },
                                             { Sampler::decayCurve, words::synthParts::texts::decayCurve },
                                             { Sampler::releaseCurve, words::synthParts::texts::releaseCurve },
                                             { Sampler::keyTime, words::samplerEditor::texts::keyTime } },
                                           4);
    const auto classicType = isClassicType (Sampler::filterType);
    const auto filterMore = makeControlsPart (
        words::samplerEditor::texts::filterShape,
        { ParameterEntry (Sampler::filterSlope, words::synthParts::texts::slope)
              .doingSomethingWhile ([classicType, filtering] (const std::vector<float>& deviceValues)
                                    { return classicType (deviceValues) && filtering (deviceValues); }),
          ParameterEntry (Sampler::keyTracking, words::synthParts::texts::key).doingSomethingWhile (filtering),
          ParameterEntry (Sampler::filterVelocity, words::samplerEditor::texts::velocity).doingSomethingWhile (filtering) },
        3);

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
                                                    .more = { { Sampler::filterEnvelope, words::samplerEditor::texts::amount } },
                                                    .partSwitch = Sampler::filterEnvelopeOn,
                                                    .pictureMinimumHeight = smallestFilterEnvelopeHeight })
                                    .part;

    const auto lfo = makeLfoPart ({ .title = words::samplerEditor::texts::lfo,
                                    .pictureTitle = words::samplerEditor::texts::lfoWave,
                                    .shape = Sampler::lfoShape,
                                    .rate = Sampler::lfoRate,
                                    .phase = [shown] { return shown() != nullptr ? shown()->lfoPhase.get() : -1.0f; },
                                    .depth = Sampler::lfoDepth,
                                    .more = { { Sampler::lfoTarget, words::samplerEditor::texts::target } },
                                    .columns = 4,
                                    .partSwitch = Sampler::lfoOn });

    // The header: the four modes, Reverse where the sound plays (not in Instrument mode, whose recordings play as they are),
    // and More.
    auto& reverse = keep (std::make_unique<ParameterSwitch> (device, Sampler::reverse, words::samplerEditor::texts::reverse,
                                                             words::samplerEditor::texts::playsTheSoundBackward));
    addControl (Sampler::reverse, reverse);

    for (const auto mode : { Sampler::Mode::classic, Sampler::Mode::oneShot, Sampler::Mode::slice })
        addToHeader (reverse, reverse.getPreferredWidth(), reverse.getPreferredWidth(), (int) mode);

    // Each mode's Main in rows: the sound; its controls with the level last; then the amp's (Classic's), Slice's choke and the
    // filter. And its More.
    setModes (Sampler::mode,
              { { .main = { { sound }, { classicMarkers }, { loop }, { level }, { amp }, { filter } },
                  .more = { { pitch, voice, ampMore, filterMore }, { filterEnvelope, lfo } },
                  .mainRows = { 1, 4 } },
                { .main = { { sound }, { oneShotMarkers }, { oneShotPlayback }, { level }, { filter } },
                  .more = { { pitch, voice, filterMore }, { filterEnvelope, lfo } },
                  .mainRows = { 1, 4 } },
                { .main = { { sound }, { slicing }, { slicePlayback }, { level }, { sliceChoke }, { filter } },
                  .more = { { pitch, sliceVoice, filterMore }, { filterEnvelope, lfo } },
                  .mainRows = { 1, 4 } },
                { .main = { { instrumentSound }, { filter }, { level } },
                  .more = { { pitch, voice, filterMore }, { filterEnvelope, lfo } },
                  .mainRows = { 1 } } },
              { words::samplerEditor::texts::playsTheSoundAcross, words::samplerEditor::texts::playsTheSoundTo,
                words::samplerEditor::texts::cutsTheSoundInto, words::samplerEditor::texts::playsAnInstrumentOf });
    // Where More's columns show their parts under tabs on pages (a third of the dock, the dock), the Global and the Modulation
    // name the pages, words none of their tabs says.
    nameColumnOf (*pitch.content, parts::global);
    nameColumnOf (*filterEnvelope.content, parts::modulation);
    refresh();
}

SamplerEditor::~SamplerEditor() = default;

juce::Component& SamplerEditor::getSampleView() const
{
    return *sampleView;
}

juce::Button& SamplerEditor::getSoundButton() const
{
    return sampleView->soundButton;
}

juce::Slider& SamplerEditor::getRootChip() const
{
    return sampleView->getRootChip();
}

juce::Button& SamplerEditor::getFindRootKeyButton() const
{
    return sampleView->findRootButton;
}

juce::Component& SamplerEditor::getModeControls (int mode) const
{
    switch (static_cast<Sampler::Mode> (mode))
    {
        case Sampler::Mode::classic:
            return *modeRows[0];
        case Sampler::Mode::oneShot:
            return *modeRows[1];
        case Sampler::Mode::slice:
            return sliceWays->getShown();
        case Sampler::Mode::instrument:
            break;
    }

    return *instrumentView;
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
    return menu;
}

juce::Button& SamplerEditor::getInstrumentButton() const
{
    return instrumentPart->button;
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
                          reloadInstrument (safe->device);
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

    // Beside the SFZ file it plays; one of Phazite's own is in the app's folder, where the user has none.
    const auto current = device.getInstrumentFile();
    chooser = std::make_unique<juce::FileChooser> (
        instrumentChooserTitle, current.hasFileExtension (".sfz") ? current.getParentDirectory() : juce::File(), "*.sfz");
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
    // The mode shown as it is set (an undo, automation), before the ticker's next refresh of its tabs; then the values once for
    // every grid that shows, and what the mode shows: the sound drawn, or the instrument (whose view asks the model only when
    // its load moved on, so that its name is read from what it shows); and Slice mode's knob for the way it slices.
    if (auto* tabs = getModeTabs())
        tabs->refresh();

    readValues (handles, values);
    refreshControls (values);

    const auto playMode = devices::choice<Sampler::Mode> (values[(size_t) Sampler::mode]);
    const auto instrumentMode = playMode == Sampler::Mode::instrument;

    if (! instrumentMode)
        modeBeforeInstrument = playMode;

    sliceWays->show (devices::choice<int> (values[(size_t) Sampler::sliceBy]));

    if (instrumentMode)
    {
        instrumentView->refresh();
        const auto& instrumentName = instrumentView->getShown().name;
        instrumentPart->showName (instrumentName);
    }
    else
    {
        sampleView->refresh();
    }
}
} // namespace phazite::ui
