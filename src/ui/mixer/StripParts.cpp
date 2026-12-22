// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StripParts.h"
#include "model/project/ProjectContext.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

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

    juce::String describeOutput (const std::optional<Channel>& channel)
    {
        if (! channel.has_value())
            return {};

        if (channel->kind == ChannelKind::plainFolder)
            return ::phazite::text::ui::components::peakBar::readout::noSoundOfItsOwn;

        return channel->output.isNotEmpty() ? juce::String (words::stripParts::output::out (channel->output))
                                            : juce::String (words::stripParts::output::master);
    }

    juce::String describeComingIn (const std::optional<Channel>& channel)
    {
        if (! channel.has_value() || channel->kind != ChannelKind::track || channel->playingIn.isEmpty())
            return {};

        return words::stripParts::comingIn (text::joinList (channel->playingIn));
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
                return words::stripParts::kinds::bus;
            case ChannelKind::plainFolder:
                return words::stripParts::kinds::folder;
            case ChannelKind::returnTrack:
                return words::stripParts::kinds::returnTrack;
            case ChannelKind::track:
                break;
        }

        return words::stripParts::kinds::track;
    }

    //==============================================================================
    SendControl::SendControl (ProjectContext& projectContext, TrackID from, const SendTarget& target, Style style)
        : context (projectContext),
          level (
              style == Style::slot
                  ? std::unique_ptr<ValueSlider> (std::make_unique<Knob> (words::stripParts::send::level, decibelsToFaderPosition (0.0f)))
                  : std::make_unique<Fader> (Fader::Direction::horizontal, words::stripParts::send::level, decibelsToFaderPosition (0.0f))),
          attachment (*level)
    {
        level->setTooltip (words::stripParts::send::levelTooltip);
        showAsDecibels (*level);
        attachment.setParameter (getSendLevelTo (context, from, target.returnTrack));

        setButtonIntent (prePost, ButtonIntent::toggle);
        prePost.setTooltip (words::stripParts::send::prePostTooltip);
        prePost.onClick = [this]
        {
            if (shown.send.has_value())
                setPreFader (context, shown.send->id, ! shown.send->preFader);
        };

        if (style == Style::slot)
        {
            nameButton = std::make_unique<MenuButton>();
            nameButton->setTooltip (words::stripParts::send::nameTooltip);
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
            remove = std::make_unique<juce::TextButton> (words::stripParts::send::remove);
            setButtonIntent (*remove, ButtonIntent::act);
            remove->setTooltip (words::stripParts::send::removeTooltip);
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
        level->setTitle (words::stripParts::send::sendTo (target.name));
        prePost.setButtonText (target.send.has_value() && target.send->preFader ? words::stripParts::send::pre
                                                                                : words::stripParts::send::post);

        // A send that isn't there has nothing to switch or remove.
        prePost.setVisible (target.send.has_value());

        if (remove != nullptr)
            remove->setVisible (target.send.has_value());

        if (nameButton != nullptr)
        {
            nameButton->setButtonText (target.name); // the sends' own row says they are sends: the name alone fits
            nameButton->setTitle (words::stripParts::send::returnTitle (target.name));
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
        menu.addItem (words::stripParts::send::removeSend,
                      [&projectContext = context, id = shown.send->id] { removeSend (projectContext, id); });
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

    SendControl* SendControls::find (TrackID returnTrack) const noexcept
    {
        for (size_t i = 0; i < controls.size() && i < returns.size(); ++i)
            if (returns[i] == returnTrack)
                return controls[i];

        return nullptr;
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
        return words::stripParts::newSend::tooltip;
    }

    void showNewSendMenu (ProjectContext& context, TrackID from, juce::Component& button)
    {
        juce::PopupMenu menu;
        auto& projectContext = context;
        menu.addSectionHeader (words::stripParts::newSend::newReturn);
        menu.addItem (words::stripParts::newSend::withAnEffect,
                      [&projectContext, from, safeButton = juce::Component::SafePointer<juce::Component> (&button)]
                      {
                          if (safeButton != nullptr)
                              showNewReturnMenu (projectContext, from, *safeButton);
                      });

        menu.addItem (words::stripParts::newSend::empty, [&projectContext, from] { addSendToNewReturn (projectContext, from); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button));
    }

    //==============================================================================
    CpuBar::CpuBar()
    {
        setTitle (words::stripParts::cpu::title);
        setTooltip (words::stripParts::cpu::tooltip);
    }

    void CpuBar::setLoad (float newLoad)
    {
        newLoad = juce::jlimit (0.0f, 1.0f, newLoad);

        if (juce::approximatelyEqual (newLoad, load))
            return;

        load = newLoad;
        const auto percent = juce::roundToInt (load * 100.0f);
        setTooltip (words::stripParts::cpu::loadTooltip (units::percent (percent)));
        setDescription (units::percent (percent));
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
