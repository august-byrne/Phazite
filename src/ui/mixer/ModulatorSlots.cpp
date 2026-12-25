// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModulatorSlots.h"
#include "StripParts.h"
#include "model/automation/AutomationModel.h"
#include "player/modulation/PlayedModulators.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-mixer.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

namespace
{
    constexpr int outputMeterWidth = 28;
    constexpr int chipHeight = 24, chipGap = Space::xs;

    // A modulator's output now: a bar from the middle (bipolar) or from the left, faint while it is switched off.
    struct Meter : public juce::Component
    {
        Meter()
        {
            setTitle (words::modulatorSlots::output);
            setInterceptsMouseClicks (false, false);
        }

        void show (float newValue, bool isBipolar, bool isOn)
        {
            if (! juce::approximatelyEqual (value, newValue) || bipolar != isBipolar || on != isOn)
            {
                value = newValue;
                bipolar = isBipolar;
                on = isOn;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = getPalette (*this);
            const auto area = getLocalBounds().toFloat().reduced (1.0f, 6.0f);
            g.setColour (p.surfaceRaised);
            g.fillRoundedRectangle (area, cornerRadius);

            const auto origin = bipolar ? area.getCentreX() : area.getX();
            const auto end = bipolar ? area.getCentreX() + value * area.getWidth() / 2.0f : area.getX() + value * area.getWidth();
            g.setColour (p.modulation.withMultipliedAlpha (on ? 1.0f : ModulationRing::offAlpha));
            g.fillRect (
                juce::Rectangle<float>::leftTopRightBottom (std::min (origin, end), area.getY(), std::max (origin, end), area.getBottom()));
        }

        float value = 0.0f;
        bool bipolar = false, on = true;
    };
} // namespace

//==============================================================================
struct ModulatorSlots::Slot : public juce::Component
{
    Slot (ModulatorSlots& o, const ModulatorInfo& info)
        : owner (o),
          shown (info),
          grip (info.id, info.name, words::modulatorSlots::gripTooltip)
    {
        nameButton.onClicked = [this] (bool isMenuClick)
        {
            if (isMenuClick)
                owner.showSlotMenu (shown);
            else
                owner.openEditor (shown.id);
        };

        nameButton.setButtonText (info.name);
        nameButton.setTitle (info.name);
        nameButton.setTooltip (info.type == ModulatorType::macro ? words::modulatorSlots::opensMacro (info.name)
                                                                 : words::modulatorSlots::opensModulator (info.name));
        addAndMakeVisible (grip);
        addAndMakeVisible (nameButton);

        // A macro is a knob: what it modulates follows it.
        if (info.type == ModulatorType::macro)
        {
            const auto parameters = getModulatorParameters (owner.context, info.id);
            macroKnob = std::make_unique<Knob> (info.name, 0.0);
            macroAttachment = std::make_unique<ParameterAttachment> (*macroKnob);

            if (! parameters.empty())
                macroAttachment->setParameter (getModulatorParameter (owner.context, info.id, parameters.front().id));

            addAndMakeVisible (*macroKnob);
        }
        else
        {
            addAndMakeVisible (meter);
        }
    }

    void updateValues()
    {
        if (macroAttachment != nullptr)
        {
            macroAttachment->update();
            return;
        }

        // Off, it moves nothing: its meter and its name faint, to tell it from those that play.
        const auto on = isModulatorOn (owner.context, shown.id);
        meter.show (getModulatorValue (owner.context, shown.id), isBipolar (owner.context, shown.id), on);
        nameButton.setAlpha (on ? 1.0f : ModulationRing::offAlpha);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (grip.isDragging())
            outlineDragSource (g, *this);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        grip.setBounds (area.removeFromLeft (ModulatorGrip::width));
        auto right = area.removeFromRight (outputMeterWidth);

        if (macroKnob != nullptr)
            macroKnob->setBounds (right.reduced (2, 0));
        else
            meter.setBounds (right);

        nameButton.setBounds (area.withTrimmedRight (Space::xs));
    }

    ModulatorSlots& owner;
    ModulatorInfo shown;
    ModulatorGrip grip;
    MenuButton nameButton; // lit while its editor shows
    Meter meter;           // a modulator's, not a macro's
    std::unique_ptr<Knob> macroKnob;
    std::unique_ptr<ParameterAttachment> macroAttachment;
};

//==============================================================================
ModulatorSlots::ModulatorSlots (ProjectContext& projectContext)
    : context (projectContext),
      addButton (words::modulatorSlots::addModulator)
{
    setTitle (words::modulatorSlots::modulators);
    setButtonIntent (addButton, ButtonIntent::add);
    addButton.setTooltip (words::modulatorSlots::addTooltip);
    addButton.onClick = [this] { showAddMenu(); };
    addAndMakeVisible (addButton);
}

ModulatorSlots::~ModulatorSlots()
{
    closeEditor();
}

void ModulatorSlots::setTrack (TrackID newTrack)
{
    closeEditor(); // another channel's modulators, or another project's
    track = newTrack;
    addButton.setEnabled (track.isValid());
    rebuild (getModulators (context, track));
}

void ModulatorSlots::refresh()
{
    const auto modulators = getModulators (context, track);
    std::vector<ModulatorID> ids;

    for (const auto& modulator : modulators)
        ids.push_back (modulator.id);

    // The one whose editor shows is gone (removed, or its adding undone): its editor goes with its chip.
    if (openModulator.isValid() && std::find (ids.begin(), ids.end(), openModulator) == ids.end())
        closeEditor();

    // Added, removed or renamed (their places among their kind): new chips.
    const auto sameNames = std::equal (modulators.begin(), modulators.end(), slots.begin(), slots.end(),
                                       [] (const ModulatorInfo& m, const Slot* slot) { return m.name == slot->shown.name; });

    if (ids != shown || ! sameNames)
        rebuild (modulators);
}

void ModulatorSlots::updateValues()
{
    for (auto* slot : slots)
        slot->updateValues();

    // Its editor closed itself (a click elsewhere, Escape): its chip is lit no more.
    if (openModulator.isValid() && openBox == nullptr)
    {
        openModulator = {};
        showOpenEditor();
    }
}

void ModulatorSlots::rebuild (const std::vector<ModulatorInfo>& modulators)
{
    slots.clear();
    shown.clear();

    for (const auto& modulator : modulators)
    {
        addAndMakeVisible (slots.add (new Slot (*this, modulator)));
        shown.push_back (modulator.id);
    }

    showOpenEditor();
    resized();
}

int ModulatorSlots::getPreferredHeight() const
{
    return slots.size() * (chipHeight + chipGap) + buttonHeight;
}

void ModulatorSlots::resized()
{
    auto area = getLocalBounds();

    for (auto* slot : slots)
    {
        slot->setBounds (area.removeFromTop (chipHeight));
        area.removeFromTop (chipGap);
    }

    addButton.setBounds (area.removeFromTop (buttonHeight));
}

void ModulatorSlots::dragOperationStarted (const juce::DragAndDropTarget::SourceDetails& details)
{
    Knob::showModulatorTargets (readModulatorDrag (details.description));
}

void ModulatorSlots::dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&)
{
    Knob::showModulatorTargets ({});
}

juce::Component* ModulatorSlots::getOpenEditor() const
{
    return openBox != nullptr && openBox->isVisible() ? openBox->getChildComponent (0) : nullptr;
}

void ModulatorSlots::closeEditor()
{
    if (auto* box = openBox.getComponent())
        box->dismiss();

    openBox = nullptr;
    openModulator = {};
    showOpenEditor();
}

void ModulatorSlots::showOpenEditor()
{
    for (auto* slot : slots)
        slot->nameButton.setToggleState (openBox != nullptr && slot->shown.id == openModulator, juce::dontSendNotification);
}

void ModulatorSlots::openEditor (ModulatorID id)
{
    // Its own again: closed, as a click on its chip closes it (the call-out, which takes the click, closes itself then).
    if (openBox != nullptr && openModulator == id)
    {
        closeEditor();
        return;
    }

    closeEditor(); // one at a time
    auto* window = getTopLevelComponent();
    Slot* chip = nullptr;

    for (auto* slot : slots)
        if (slot->shown.id == id)
            chip = slot;

    if (chip == nullptr || window == nullptr || ! isShowing())
        return;

    // Over the window, as its other pop-ups are (Popups.h), beside its chip: above, away from the dock, where the knobs it
    // moves are, if there is room; else wherever there is.
    const auto anchor = window->getLocalArea (chip, chip->getLocalBounds());
    auto& box = juce::CallOutBox::launchAsynchronously (std::make_unique<ModulatorEditor> (context, id), anchor, window);
    const auto above = window->getLocalBounds().withBottom (anchor.getY());

    if (above.getHeight() >= box.getHeight())
        box.updatePosition (anchor, above);

    if (findWindowForPopups (*this) != nullptr)
        FrostedGlass::putBehind (box, FrostedGlass::Shape::outlined, false); // on frosted glass, as the window's other pop-ups

    openBox = &box;
    openModulator = id;
    showOpenEditor();
}

void ModulatorSlots::showAddMenu()
{
    if (! track.isValid())
        return;

    auto& projectContext = context;
    const auto id = track;
    const juce::Component::SafePointer<ModulatorSlots> safeThis (this);
    juce::PopupMenu menu;

    for (const auto type : allModulatorTypes)
    {
        if (type == ModulatorType::macro)
            menu.addSeparator();

        menu.addItem (getModulatorTypeName (type),
                      [&projectContext, id, type, safeThis]
                      {
                          const auto added = addModulator (projectContext, id, type);

                          // A new modulator's editor opens, to set it up; a macro shows its knob in its chip.
                          if (safeThis != nullptr && added.isValid())
                          {
                              safeThis->refresh();

                              if (type != ModulatorType::macro)
                                  safeThis->openEditor (added);
                          }
                      });
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addButton));
}

void ModulatorSlots::showSlotMenu (const ModulatorInfo& modulator)
{
    auto& projectContext = context;
    const auto id = modulator.id;
    juce::PopupMenu menu;
    menu.addItem (words::modulatorSlots::menu::openEditor, [this, id] { openEditor (id); });

    // What it modulates, each of which a click stops modulating.
    juce::PopupMenu modulates;

    for (const auto& modulation : getModulations (context, id))
    {
        const auto target = getAutomationTarget (context, modulation.parameter);
        const auto name =
            target.has_value()
                ? (target->mixerControl ? target->name
                                        : juce::String (words::modulatorSlots::menu::parameterOfDevice (target->deviceName, target->name)))
                : juce::String (words::modulatorSlots::menu::parameter);
        modulates.addItem (words::modulatorSlots::menu::stopModulating (name),
                           [&projectContext, id, parameter = modulation.parameter] { removeModulation (projectContext, id, parameter); });
    }

    menu.addSubMenu (words::modulatorSlots::menu::modulates, modulates, modulates.getNumItems() > 0);

    if (modulator.type != ModulatorType::macro)
    {
        const auto on = isModulatorOn (context, id);
        menu.addItem (words::modulatorSlots::menu::on, true, on, [&projectContext, id, on] { setModulatorOn (projectContext, id, ! on); });
    }

    menu.addSeparator();
    menu.addItem (words::modulatorSlots::menu::remove, [&projectContext, id] { removeModulator (projectContext, id); });
    menu.showMenuAsync (juce::PopupMenu::Options());
}
} // namespace phazite::ui
