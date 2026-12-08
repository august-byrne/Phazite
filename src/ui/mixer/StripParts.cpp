// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StripParts.h"
#include "model/project/ProjectContext.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/LookAndFeel.h"

#include <utility>

namespace phazite::ui
{
namespace strip
{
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
        menu.addSectionHeader ("Where the sound goes");
        auto tracksShown = false;

        // The master, the buses, then under a line the tracks it can play through; one whose sound comes back to it greyed,
        // with why.
        for (const auto& choice : getOutputChoices (context, track))
        {
            if (choice.kind == OutputChoice::Kind::track && ! std::exchange (tracksShown, true))
            {
                menu.addSeparator();
                menu.addSectionHeader ("Tracks");
            }

            auto text = choice.kind == OutputChoice::Kind::bus ? choice.name + " (bus)" : choice.name;

            if (choice.whyNot.isNotEmpty())
                text << " (" << choice.whyNot << ")";

            menu.addItem (text, choice.whyNot.isEmpty(), choice.chosen,
                          [&projectContext, track, output = choice.channel] { setOutput (projectContext, track, output); });
        }

        // A folder that is a bus, made of the selected tracks: this one, unless it is one of several selected (not a return,
        // which goes in no folder).
        if (const auto channel = getChannel (context, track); channel.has_value() && channel->kind != ChannelKind::returnTrack)
        {
            menu.addSeparator();
            menu.addItem ("New Bus from the Selected Tracks",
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

    juce::String describeOutput (const std::optional<Channel>& channel)
    {
        if (! channel.has_value())
            return {};

        if (channel->kind == ChannelKind::plainFolder)
            return "No sound of its own";

        return "Out: " + (channel->output.isNotEmpty() ? channel->output : juce::String ("Master"));
    }

    juce::String describeComingIn (const std::optional<Channel>& channel)
    {
        if (! channel.has_value() || channel->kind != ChannelKind::track || channel->playingIn.isEmpty())
            return {};

        return "Track, from " + channel->playingIn.joinIntoString (", ");
    }

    bool sendsFrom (const std::optional<Channel>& channel)
    {
        return channel.has_value() && channel->kind != ChannelKind::plainFolder;
    }

    juce::String describeKind (ChannelKind kind)
    {
        switch (kind)
        {
            case ChannelKind::bus:
                return "Bus: mixes its tracks";
            case ChannelKind::plainFolder:
                return "Folder: scales its tracks";
            case ChannelKind::returnTrack:
                return "Return: shares its effects";
            case ChannelKind::track:
                break;
        }

        return "Track";
    }

    //==============================================================================
    SendControl::SendControl (ProjectContext& projectContext, TrackID from, const SendTarget& target, Style style)
        : context (projectContext),
          level (style == Style::slot
                     ? std::unique_ptr<ValueSlider> (std::make_unique<Knob> ("Send level", decibelsToFaderPosition (0.0f)))
                     : std::make_unique<Fader> (Fader::Direction::horizontal, "Send level", decibelsToFaderPosition (0.0f))),
          attachment (*level)
    {
        level->setTooltip ("How much of a copy of this track goes to the return: off until you turn it. The track itself still plays "
                           "through its Out. Click it and type a level, or double-click for 0 dB");
        showAsDecibels (*level);
        attachment.setParameter (getSendLevelTo (context, from, target.returnTrack));

        prePost.setTooltip ("Pre: the send takes the sound before the fader, so the fader doesn't change it. Post: after the fader");
        prePost.onClick = [this]
        {
            if (shown.send.has_value())
                setPreFader (context, shown.send->id, ! shown.send->preFader);
        };

        if (style == Style::slot)
        {
            nameButton = std::make_unique<MenuButton>();
            nameButton->setTooltip ("Turn the knob to send a copy of this track to this return, whose effect then plays alongside it: "
                                    "the track itself still goes to its Out. Right-click to remove the send");
            nameButton->onClicked = [this] (bool isMenuClick)
            {
                if (isMenuClick)
                    showMenu();
            };

            addAndMakeVisible (*nameButton);
        }

        addAndMakeVisible (*level);
        addAndMakeVisible (prePost);

        if (style == Style::row)
        {
            remove = std::make_unique<juce::TextButton> (juce::String (juce::CharPointer_UTF8 ("\xc3\x97")));
            remove->setTooltip ("Removes the send");
            remove->onClick = [this]
            {
                if (shown.send.has_value())
                    removeSend (context, shown.send->id);
            };

            addAndMakeVisible (*remove);
        }

        show (target);
    }

    void SendControl::show (const SendTarget& target)
    {
        shown = target;
        level->setTitle ("Send to " + target.name);
        prePost.setButtonText (target.send.has_value() && target.send->preFader ? "Pre" : "Post");

        // A send that isn't there has nothing to switch or remove.
        prePost.setVisible (target.send.has_value());

        if (remove != nullptr)
            remove->setVisible (target.send.has_value());

        if (nameButton != nullptr)
        {
            nameButton->setButtonText (juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92 ")) + target.name);
            nameButton->setTitle (target.name + " return");
        }
    }

    void SendControl::update()
    {
        attachment.update();
    }

    void SendControl::showMenu()
    {
        if (! shown.send.has_value())
            return;

        juce::PopupMenu menu;
        menu.addItem ("Remove Send", [&projectContext = context, id = shown.send->id] { removeSend (projectContext, id); });
        menu.showMenuAsync (juce::PopupMenu::Options());
    }

    void SendControl::resized()
    {
        auto area = getLocalBounds();

        // A slot: the name, then a knob as tall as the slot, then Pre or Post at its right end.
        if (nameButton != nullptr)
        {
            prePost.setBounds (area.removeFromRight (36));
            level->setBounds (area.removeFromRight (sendHeight));
            nameButton->setBounds (area.withTrimmedRight (2));
            return;
        }

        // A row: the fader, Pre or Post, then the button that removes it.
        remove->setBounds (area.removeFromRight (controlHeight));
        area.removeFromRight (Space::xs);
        prePost.setBounds (area.removeFromRight (44));
        area.removeFromRight (Space::xs);
        level->setBounds (area);
    }

    //==============================================================================
    SendControls::SendControls (SendControl::Style styleToUse)
        : style (styleToUse)
    {
    }

    bool SendControls::show (ProjectContext& context, TrackID from, const std::vector<SendTarget>& targets, juce::Component& parent)
    {
        // Each control works its channel's send: another channel's are made anew. Those gone are a change even where the new
        // channel has none, as their owner may still hold them.
        const auto gone = from != channel && ! controls.empty();

        if (from != channel)
            clear();

        channel = from;
        MakingBudget all; // a channel's sends are few: each made at once
        std::vector<SendControl*> now;
        std::vector<TrackID> ids;

        for (const auto& target : targets)
        {
            auto made = false;
            auto* control = kept.keepOrMake (target.returnTrack, all,
                                             [&]
                                             {
                                                 made = true;
                                                 auto fresh = std::make_unique<SendControl> (context, from, target, style);
                                                 parent.addAndMakeVisible (*fresh);
                                                 return fresh;
                                             });

            if (! made)
                control->show (target);

            now.push_back (control);
            ids.push_back (target.returnTrack);
        }

        kept.dropUnasked ([] (const TrackID&, const SendControl&) { return false; });
        controls = std::move (now);
        const auto changed = gone || ids != returns;
        returns = std::move (ids);
        return changed;
    }

    void SendControls::update()
    {
        for (auto* control : controls)
            control->update();
    }

    void SendControls::clear()
    {
        controls.clear();
        returns.clear();
        kept.clear();
    }

    juce::String describeNewSend()
    {
        return "Makes a return and sends it a copy of this track: the return's effect, such as a reverb, plays alongside the track, "
               "which still goes to its Out. To run several tracks' whole sound through one effect, put them in a bus instead (Out)";
    }

    void showNewSendMenu (ProjectContext& context, TrackID from, juce::Component& button)
    {
        juce::PopupMenu menu;
        auto& projectContext = context;
        menu.addSectionHeader ("A new return track, for an effect that tracks share");
        menu.addItem ("With an Effect...",
                      [&projectContext, from, safeButton = juce::Component::SafePointer<juce::Component> (&button)]
                      {
                          if (safeButton != nullptr)
                              showNewReturnMenu (projectContext, from, *safeButton);
                      });

        menu.addItem ("Empty", [&projectContext, from] { addSendToNewReturn (projectContext, from); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button));
    }

    //==============================================================================
    CpuBar::CpuBar()
    {
        setTitle ("CPU");
        setTooltip ("How much of the processor's time the track's devices take");
    }

    void CpuBar::setLoad (float newLoad)
    {
        newLoad = juce::jlimit (0.0f, 1.0f, newLoad);

        if (juce::approximatelyEqual (newLoad, load))
            return;

        load = newLoad;
        const auto percent = juce::roundToInt (load * 100.0f);
        setTooltip ("CPU: the track's devices take " + juce::String (percent) + "% of each block's time");
        setDescription (juce::String (percent) + "%");
        repaint();
    }

    void CpuBar::paint (juce::Graphics& g)
    {
        const auto& p = getPalette (*this);
        auto area = getLocalBounds().toFloat();
        g.setColour (p.border);
        g.fillRoundedRectangle (area, area.getHeight() / 2.0f);

        if (load > 0.0f)
        {
            g.setColour (load > 0.5f ? p.warning : p.textMuted);
            g.fillRoundedRectangle (area.withWidth (std::max (area.getHeight(), area.getWidth() * load)), area.getHeight() / 2.0f);
        }
    }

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
        auto* knob = knobs.add (new Knob ("Mix", defaultMix));
        knob->textFromValueFunction = [] (double value) { return juce::String (juce::roundToInt (value * 100.0)) + "% wet"; };
        juce::String tooltip ("Mix: how much of the sound is the effect. At 100% it is the effect alone; lower lets the sound "
                              "that comes in through as well. Double-click for ");
        tooltip << juce::roundToInt (defaultMix * 100.0f) << "%";

        // An effect that delays its sound says by how much: the sound that comes in is delayed as much, so the two stay
        // together below 100% too.
        if (device.latencySeconds > 0.0)
            tooltip << ". This effect delays its sound by " << juce::jmax (1, juce::roundToInt (device.latencySeconds * 1000.0))
                    << " ms, and what comes in with it";

        knob->setTooltip (tooltip);
        attachment = std::make_unique<MixAttachment> (*knob, std::move (mix));
        parent.addAndMakeVisible (knob);
        return knob;
    }

    //==============================================================================
    ModulatorGrip::ModulatorGrip (ModulatorID m, const juce::String& name, const juce::String& tooltip)
        : modulator (m),
          chipText (name)
    {
        setTitle ("Drag to modulate");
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
