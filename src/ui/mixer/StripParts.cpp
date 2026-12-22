// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StripParts.h"
#include "model/project/ProjectContext.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/units.h>

#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;
namespace units = ::phazite::text::units;

namespace strip
{
    StripLayout::StripLayout (juce::Rectangle<int> bounds, int faderWidth)
    {
        // Inside the plate, its foot on whole rows of pixels.
        constexpr int inset = 6, titleTop = 12, titleHeight = 22, inputHeight = 17, rowsTop = 54, markHeight = TrackStrip::width;
        constexpr int peakWidth = 27, volumeWidth = 36, gap = 4;
        const auto plate = bounds.reduced (plateInset, 0);
        const auto inside = plate.reduced (inset, 0);

        mark = plate.reduced (gap, 0).withY (gap).withHeight (markHeight);
        title = inside.withY (titleTop).withHeight (titleHeight).withTrimmedLeft (2);
        input = inside.withY (titleTop + titleHeight).withHeight (inputHeight);
        peak = input.removeFromRight (peakWidth);

        auto foot = inside.withTop (std::max (rowsTop, bounds.getHeight() - inset - rowHeight)).withHeight (rowHeight);
        volume = foot.removeFromRight (volumeWidth);
        pan = foot;

        // The fader's thumb's right edge under the title's right end; its column reaches as far past it as past its left.
        const auto thumbRoom = (MeterFaderTint::width - juce::roundToInt (MeterFaderTint::thumb)) / 2;
        const auto body = inside.withTop (rowsTop).withBottom (std::max (rowsTop, foot.getY() - gap));
        fader = body.withLeft (body.getRight() + thumbRoom - faderWidth).withRight (body.getRight() + thumbRoom);
        rows = body.withRight (fader.getX()).withBottom (std::max (rowsTop, foot.getY() - (rowPitch - rowHeight)));
    }

    void drawStripPlate (juce::Graphics& g, const juce::Component& strip, std::optional<Lift> lift)
    {
        // Its corners nested in the card's (getNestedCorner()). Rounded rectangles, which Direct2D draws as they are, with no path
        // made at a paint.
        const auto& p = getPalette (strip);
        const auto plate = strip.getLocalBounds().reduced (plateInset, 0).toFloat();
        const auto corner = getNestedCorner (getLook (strip), (float) plateInset);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (plate, corner);

        if (const auto edge = lift.has_value() ? getLiftEdge (strip, *lift) : std::nullopt)
        {
            g.setColour (*edge);
            g.drawRoundedRectangle (plate.reduced (0.5f), corner, 1.0f);
        }
    }

    void drawStripMark (juce::Graphics& g, const juce::Component& strip, juce::Colour colour, bool selected)
    {
        const auto& p = getPalette (strip);

        if (! selected)
        {
            const StripLayout layout (strip.getLocalBounds(), 0);
            drawTrackMark (g, getLook (strip), p, { .area = layout.mark.toFloat(), .colour = colour, .ground = p.surfaceRaised });
            return;
        }

        const juce::Graphics::ScopedSaveState state (g);
        const auto plate = strip.getLocalBounds().reduced (plateInset, 0);
        g.reduceClipRegion (plate.withHeight (selectedMarkHeight));
        g.setColour (colour);
        g.fillRoundedRectangle (plate.toFloat(), getNestedCorner (getLook (strip), (float) plateInset));
    }

    void drawStripOutline (juce::Graphics& g, const juce::Component& strip, bool dropping)
    {
        const auto plate = strip.getLocalBounds().reduced (plateInset, 0).toFloat();
        g.setColour (getPalette (strip).accent.withAlpha (dropping ? 1.0f : relatedOutlineAlpha));
        g.drawRoundedRectangle (plate.reduced (0.5f), getNestedCorner (getLook (strip), (float) plateInset), dropping ? 2.0f : 1.0f);
    }

    juce::LookAndFeel* findLiftedLook (const juce::Component& component, std::optional<Lift> lift)
    {
        const auto* parent = component.getParentComponent();
        auto* look =
            dynamic_cast<LookAndFeel*> (parent != nullptr ? &parent->getLookAndFeel() : &juce::LookAndFeel::getDefaultLookAndFeel());
        return look != nullptr && lift.has_value() ? &look->getLifted (*lift) : nullptr;
    }

    int getMinimumStripHeight()
    {
        // The rows' top, three of them (two devices and the output), and the foot.
        return 54 + 3 * rowPitch + rowHeight + 6;
    }

    bool isReachedByKeys (const juce::Component& strip, juce::Component::FocusChangeType cause, bool wasReached)
    {
        if (! strip.hasKeyboardFocus (true))
            return false;

        return cause == juce::Component::focusChangedDirectly ? wasReached : cause == juce::Component::focusChangedByTabKey;
    }

    void FlatName::paintButton (juce::Graphics& g, bool, bool)
    {
        const auto& p = getPalette (*this);

        if (hasKeyboardFocus (false))
        {
            g.setColour (p.focus);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), cornerRadius, 1.0f);
        }

        g.setColour ((getToggleState() ? p.textBright : p.text).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
        g.setFont (juce::FontOptions (TextSize::body));
        g.drawText (getButtonText(), getLocalBounds().withTrimmedLeft (Space::xs), juce::Justification::centredLeft, true);
    }

    juce::PopupMenu makeOutputMenu (ProjectContext& context, CommandBridge& commands, TrackID track)
    {
        juce::PopupMenu menu;
        auto& projectContext = context;
        menu.addSectionHeader (words::shared::whereTheSoundGoes);
        auto tracksShown = false;

        // The master, the buses, then under a line the tracks it can play through; one whose sound comes back to it greyed,
        // with why.
        for (const auto& choice : getOutputChoices (context, track))
        {
            if (choice.kind == OutputChoice::Kind::track && ! std::exchange (tracksShown, true))
            {
                menu.addSeparator();
                menu.addSectionHeader (words::stripParts::outputMenu::tracks);
            }

            namespace outputMenu = words::stripParts::outputMenu;
            const auto isBus = choice.kind == OutputChoice::Kind::bus;
            const auto text = choice.whyNot.isNotEmpty() ? juce::String (isBus ? outputMenu::busCant (choice.name, choice.whyNot)
                                                                               : outputMenu::cant (choice.name, choice.whyNot))
                                                         : (isBus ? juce::String (outputMenu::bus (choice.name)) : choice.name);

            menu.addItem (text, choice.whyNot.isEmpty(), choice.chosen,
                          [&projectContext, track, output = choice.channel] { setOutput (projectContext, track, output); });
        }

        // A folder that is a bus, made of the selected tracks: this one, unless it is one of several selected (not a return,
        // which goes in no folder).
        if (const auto channel = getChannel (context, track); channel.has_value() && channel->kind != ChannelKind::returnTrack)
        {
            menu.addSeparator();
            menu.addItem (words::stripParts::outputMenu::newBusFromSelected,
                          [&projectContext, &commands, track]
                          {
                              auto& selection = projectContext.getSongSelection();

                              if (! selection.isSelected (track))
                                  selection.selectOnly (track);

                              commands.invoke ("track.groupIntoFolder");
                          });
        }

        return menu;
    }

    void showOutputMenu (ProjectContext& context, CommandBridge& commands, TrackID track, juce::Component& target)
    {
        makeOutputMenu (context, commands, track).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
    }

    bool sendsFrom (const std::optional<Channel>& channel)
    {
        return channel.has_value() && channel->kind != ChannelKind::plainFolder;
    }

    juce::String describeNewSend()
    {
        return words::stripParts::newSend::tooltip;
    }

    juce::PopupMenu makeNewSendMenu (ProjectContext& context, TrackID from, juce::Component& button)
    {
        juce::PopupMenu menu;
        auto& projectContext = context;

        // The returns there are that it doesn't send to yet, each a send at a click.
        for (const auto& target : getSendTargets (context, from))
            if (! target.send.has_value())
                menu.addItem (target.name, [&projectContext, from, to = target.returnTrack] { addSendTo (projectContext, from, to); });

        menu.addSectionHeader (words::stripParts::newSend::newReturn);
        menu.addItem (words::stripParts::newSend::withAnEffect,
                      [&projectContext, from, safeButton = juce::Component::SafePointer<juce::Component> (&button)]
                      {
                          if (safeButton != nullptr)
                              showNewReturnMenu (projectContext, from, *safeButton);
                      });

        menu.addItem (words::stripParts::newSend::empty, [&projectContext, from] { addSendToNewReturn (projectContext, from); });
        return menu;
    }

    void showNewSendMenu (ProjectContext& context, TrackID from, juce::Component& button)
    {
        makeNewSendMenu (context, from, button).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button));
    }

    //==============================================================================
    Knob* addParameterKnob (juce::Component& parent, juce::OwnedArray<Knob>& knobs, juce::OwnedArray<ParameterAttachment>& attachments,
                            ParameterHandle parameter)
    {
        if (! parameter.isValid())
            return nullptr;

        const auto name = parameter.getName();
        auto* knob = knobs.add (new Knob (name, parameter.getDefaultValue().value_or (0.0f)));
        knob->setTooltip (name);
        auto* attachment = attachments.add (new ParameterAttachment (*knob));
        attachment->setParameter (std::move (parameter));
        attachment->showDeviceText();
        parent.addAndMakeVisible (knob);
        return knob;
    }

    //==============================================================================
    MixAttachment::MixAttachment (juce::Slider& s, MixHandle mix)
        : slider (s),
          handle (std::move (mix))
    {
        slider.setRange (0.0, 1.0);
        slider.setDoubleClickReturnValue (true, handle.getDefaultValue()); // as the device's own Mix knob sets it back
        slider.onDragStart = [this]
        {
            dragging = true;
            handle.beginGesture();
        };

        slider.onDragEnd = [this]
        {
            dragging = false;
            handle.endGesture();
        };

        slider.onValueChange = [this] { handle.setValue ((float) slider.getValue()); }; // a key press: a step of its own

        // Escape during the drag: the mix as it was, nothing to redo.
        if (auto* valueSlider = dynamic_cast<ValueSlider*> (&slider))
            valueSlider->onDragCancelled = [this]
            {
                handle.cancelGesture();
                dragging = false;
            };

        update();
    }

    void MixAttachment::update()
    {
        if (handle.isValid() && ! dragging)
            slider.setValue (handle.getValue(), juce::dontSendNotification);
    }

    Knob* addMixKnob (juce::Component& parent, juce::OwnedArray<Knob>& knobs, std::unique_ptr<MixAttachment>& attachment,
                      ProjectContext& context, const DeviceSlot& device)
    {
        auto mix = getMix (context, device.id);
        const auto defaultMix = mix.getDefaultValue();
        auto* knob = knobs.add (new Knob (words::stripParts::mix::title, defaultMix));
        knob->textFromValueFunction = [] (double value) -> juce::String { return units::wet (juce::roundToInt (value * 100.0)); };
        const auto starting = units::percent (juce::roundToInt (defaultMix * 100.0f));

        // An effect that delays its sound says by how much: the sound that comes in is delayed as much, so the two stay
        // together below 100% too.
        if (device.latencySeconds > 0.0)
            knob->setTooltip (words::stripParts::mix::tooltipDelayed (
                starting, units::milliseconds (juce::jmax (1, juce::roundToInt (device.latencySeconds * 1000.0)))));
        else
            knob->setTooltip (words::stripParts::mix::tooltip (starting));

        attachment = std::make_unique<MixAttachment> (*knob, std::move (mix));
        parent.addAndMakeVisible (knob);
        return knob;
    }

    //==============================================================================
    ModulatorGrip::ModulatorGrip (ModulatorID m, const juce::String& name, const juce::String& tooltip)
        : modulator (m),
          chipText (name)
    {
        setTitle (words::stripParts::dragToModulate);
        setTooltip (tooltip);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    void ModulatorGrip::paint (juce::Graphics& g)
    {
        const auto& p = getPalette (*this);
        const auto area = getLocalBounds().toFloat();

        // Lit under the pointer and while dragged: this is what drags.
        if (dragging || isMouseOver())
        {
            g.setColour (p.modulation.withAlpha (ModulatorDragTint::gripWash));
            g.fillRoundedRectangle (area, cornerRadius);
        }

        constexpr int dots = 3;
        constexpr float dotSize = 2.0f;
        g.setColour (p.modulation);

        for (int row = 0; row < dots; ++row)
            for (int column = 0; column < 2; ++column)
                g.fillEllipse (juce::Rectangle<float> (dotSize, dotSize)
                                   .withCentre ({ area.getCentreX() + ((float) column - 0.5f) * 2.0f * dotSize,
                                                  area.getCentreY() + (float) (row - 1) * 2.0f * dotSize }));
    }

    void ModulatorGrip::mouseDrag (const juce::MouseEvent& e)
    {
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);

        if (container != nullptr && e.getDistanceFromDragStart() > 4 && ! container->isDragAndDropActive())
        {
            // The image's top left at the pointer: the chip in it is a little right of and below it.
            setDragging (true);
            const juce::Point<int> chipAtPointer;
            container->startDragging (makeModulatorDrag (modulator), this, makeDragImage(), true, &chipAtPointer);
        }
    }

    void ModulatorGrip::mouseUp (const juce::MouseEvent&)
    {
        setDragging (false);
    }

    void ModulatorGrip::setDragging (bool isDragging)
    {
        if (dragging == isDragging)
            return;

        dragging = isDragging;
        repaint();

        if (auto* slot = getParentComponent())
            slot->repaint();
    }

    juce::ScaledImage ModulatorGrip::makeDragImage() const
    {
        // Drawn at twice the size, sharp on a screen scaled up, in an image in memory (not one the screen draws with, which
        // takes long to make).
        constexpr float scale = 2.0f;
        const auto& p = getPalette (*this);
        const juce::Font font (juce::FontOptions (TextSize::small, juce::Font::bold));
        const auto chipWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, chipText)) + 2 * Space::s;
        const juce::Rectangle<float> chip ((float) ModulatorDragTint::chipOffsetX, (float) ModulatorDragTint::chipOffsetY,
                                           (float) chipWidth, (float) ModulatorDragTint::chipHeight);

        juce::Image image (juce::Image::ARGB, juce::roundToInt (chip.getRight() * scale), juce::roundToInt (chip.getBottom() * scale), true,
                           juce::SoftwareImageType());
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (scale));
        g.setColour (p.modulation.withAlpha (ModulatorDragTint::chipAlpha));
        g.fillRoundedRectangle (chip, cornerRadius);
        g.setColour (getInkFor (p.modulation));
        g.setFont (font);
        g.drawText (chipText, chip, juce::Justification::centred, false);
        return { image, scale };
    }

    void outlineDragSource (juce::Graphics& g, const juce::Component& slot)
    {
        g.setColour (getPalette (slot).modulation);
        g.drawRoundedRectangle (slot.getLocalBounds().toFloat().reduced (ModulatorDragTint::sourceOutline / 2.0f), cornerRadius,
                                ModulatorDragTint::sourceOutline);
    }
} // namespace strip

StripHeading::StripHeading (const juce::String& headingText)
    : text (headingText)
{
    setAccessible (false);
    setInterceptsMouseClicks (false, false);
}

void StripHeading::paint (juce::Graphics& g)
{
    g.setColour (getPalette (*this).textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (text, getLocalBounds(), juce::Justification::centredLeft, true);
}
} // namespace phazite::ui
