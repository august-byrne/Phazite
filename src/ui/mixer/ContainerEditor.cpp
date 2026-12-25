// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ContainerEditor.h"
#include "DeviceLists.h"
#include "DeviceSlots.h"
#include "StripParts.h"
#include "model/arrangement/SongSelection.h"
#include "model/commands/SongGesture.h"
#include "model/project/ProjectContext.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/ValueText.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

namespace
{
    constexpr int cardWidth = 184, cardGap = Space::s, cardPadding = Space::s;                       // a chain's card
    constexpr int cardHeaderHeight = 24, switchSize = SwitchTint::trackHitSize, menuButtonSize = 20; // its name, menu's button and switch
    constexpr int partHeight = 16;                                                                   // what part of the sound it plays
    constexpr int titleHeight = 14, chainKnobSize = 32, knobRowHeight = 36;                          // its knobs, each under its title
    constexpr int rangeHeight = 22, rangeLabelWidth = 56;                // an instrument container's chain's keys and velocities
    constexpr int separatorHeight = Space::s + 1;                        // a line between its parts and its devices
    constexpr int lineHeight = 24, lineGap = 2;                          // a device's line
    constexpr int mixSize = 20;                                          // an effect's mix, a small knob at its line's end
    constexpr int splitLabelWidth = 40, splitWidth = 180, addWidth = 96; // the split's choice, and + Chain
    constexpr float silentAlpha = 0.55f;                                 // a chain that isn't heard, muted or soloed out

    constexpr devices::ParameterInfo keyInfo { .id = "key",
                                               .name = words::containerEditor::key,
                                               .minimum = 0.0f,
                                               .maximum = 127.0f,
                                               .defaultValue = 60.0f,
                                               .unit = devices::Unit::note };

    juce::String describeSwitch (const MuteSolo& state)
    {
        if (state.muted && state.soloed)
            return ::phazite::text::ui::components::trackSwitch::tooltips::mutedAndSoloed;

        if (state.muted)
            return ::phazite::text::ui::components::trackSwitch::tooltips::muted;

        if (state.soloed)
            return words::containerEditor::switchTooltips::soloed;

        if (state.silencedBySolo)
            return words::containerEditor::switchTooltips::silencedBySolo;

        return words::containerEditor::switchTooltips::playing;
    }
} // namespace

//==============================================================================
ChainSwitch::ChainSwitch (ProjectContext& projectContext)
    : MuteSoloSwitch (words::containerEditor::muteAndSolo),
      context (projectContext)
{
}

void ChainSwitch::setChain (DeviceID id)
{
    chain = id;
    update();
}

void ChainSwitch::update()
{
    const auto info = getChain (context, chain);

    if (! info.has_value())
    {
        show (std::nullopt, words::containerEditor::muteAndSolo, {});
        return;
    }

    const MuteSolo state { info->muted, info->soloed, ! info->heard && ! info->muted };
    namespace states = words::containerEditor::states;
    const auto stateText = state.muted            ? juce::String (state.soloed ? states::mutedAndSoloed : states::muted)
                           : state.soloed         ? juce::String (states::soloed)
                           : state.silencedBySolo ? juce::String (states::silencedBySolo)
                                                  : juce::String (states::playing);
    show (state, ::phazite::text::ui::components::trackSwitch::titled (stateText), describeSwitch (state));
}

void ChainSwitch::toggleMute()
{
    toggleChainMute (context, chain);
}

void ChainSwitch::toggleSolo (bool alone)
{
    if (alone)
        toggleChainSoloAlone (context, chain);
    else
        toggleChainSolo (context, chain);
}

//==============================================================================
void showChainMenu (ProjectContext& context, DeviceID chain, juce::Component& target, bool atPointer, std::function<void()> rename,
                    std::function<void()> changed)
{
    const auto info = getChain (context, chain);

    if (! info.has_value())
        return;

    // Each a model function that is an undo step of its own; what shows the chain shows what it did at once.
    const auto act = [changed] (std::function<void()> action)
    {
        return [changed, action]
        {
            action();

            if (changed != nullptr)
                changed();
        };
    };

    auto& projectContext = context;
    const auto container = getContainerOfChain (context, chain);
    const auto chains = getChains (context, container);
    const auto index =
        (int) (std::find_if (chains.begin(), chains.end(), [chain] (const ChainInfo& each) { return each.id == chain; }) - chains.begin());

    juce::PopupMenu menu;
    menu.addSectionHeader (info->name);
    menu.addItem (words::containerEditor::chainMenu::rename, rename != nullptr, false, rename != nullptr ? rename : [] {});
    menu.addItem (words::containerEditor::chainMenu::duplicate, canAddChain (context, container), false,
                  act ([&projectContext, chain] { duplicateChainWithPluginStates (projectContext, chain); }));

    // A container split into bands keeps its chains in their bands' order. Side by side, they move left and right.
    if (canMoveChains (context, container))
    {
        menu.addItem (words::containerEditor::chainMenu::moveLeft, index > 0, false,
                      act ([&projectContext, chain] { moveChain (projectContext, chain, -1); }));
        menu.addItem (words::containerEditor::chainMenu::moveRight, index < (int) chains.size() - 1, false,
                      act ([&projectContext, chain] { moveChain (projectContext, chain, 1); }));
    }

    menu.addSeparator();
    menu.addItem (words::containerEditor::chainMenu::remove, canRemoveChain (context, chain), false,
                  act ([&projectContext, chain] { removeChainWithPluginStates (projectContext, chain); }));
    menu.showMenuAsync (atPointer ? getContextMenuOptions (target) : juce::PopupMenu::Options().withTargetComponent (&target));
}

//==============================================================================
RangeBar::RangeBar (ProjectContext& projectContext, DeviceID id, Kind k)
    : ValueSlider (juce::Slider::TwoValueHorizontal,
                   k == Kind::keys ? words::containerEditor::range::keys : words::containerEditor::range::velocities, 0.0),
      context (projectContext),
      chain (id),
      kind (k)
{
    const auto range = kind == Kind::keys ? allKeys : allVelocities;
    setRange (range.low, range.high, 1.0);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setMinAndMaxValues (range.low, range.high, juce::dontSendNotification);
    textFromValueFunction = [k] (double value) { return describe (k, (int) std::lround (value)); };
    setTooltip (kind == Kind::keys ? words::containerEditor::range::keysTooltip : words::containerEditor::range::velocitiesTooltip);

    // A drag is one undo step; a key press, one of its own.
    onDragStart = [this]
    {
        gesture = std::make_unique<SongGesture> (context, kind == Kind::keys ? words::containerEditor::range::changeKeyRange
                                                                             : words::containerEditor::range::changeVelocityRange);
    };

    onDragEnd = [this]
    {
        if (gesture != nullptr)
            gesture->commit();

        gesture = nullptr;
    };

    // Escape during a drag: the range as it was, nothing to redo.
    onDragCancelled = [this]
    {
        if (gesture != nullptr)
            gesture->rollBack();

        gesture = nullptr;
    };

    onValueChange = [this]
    {
        const NoteRange chosen { (int) std::lround (getMinValue()), (int) std::lround (getMaxValue()) };

        if (kind == Kind::keys)
            setChainKeys (context, chain, chosen);
        else
            setChainVelocities (context, chain, chosen);
    };
}

RangeBar::~RangeBar() = default;

void RangeBar::show (NoteRange range)
{
    if (gesture == nullptr
        && (! juce::exactlyEqual (getMinValue(), (double) range.low) || ! juce::exactlyEqual (getMaxValue(), (double) range.high)))
    {
        setMinAndMaxValues (range.low, range.high, juce::dontSendNotification);
        repaint();
    }
}

juce::String RangeBar::describe (Kind kind, int value)
{
    return kind == Kind::keys ? formatParameterValue (keyInfo, (float) value) : juce::String (value);
}

void RangeBar::paint (juce::Graphics& g)
{
    // Its scale as a groove, and the range a bar along it, from half a step before its low end to half a step past its high
    // end, with its ends' grips and, where it fits, what it plays.
    const auto& p = getPalette (*this);
    const auto groove = getLocalBounds().toFloat().reduced (0.0f, 3.0f);
    g.setColour (p.surface);
    g.fillRoundedRectangle (groove, cornerRadius);

    const auto positionOf = [this, &groove] (double value)
    { return juce::jlimit (groove.getX(), groove.getRight(), (float) getPositionOfValue (value)); };
    const auto left = positionOf (getMinValue() - 0.5), right = positionOf (getMaxValue() + 0.5);
    const auto bar = juce::Rectangle<float>::leftTopRightBottom (left, groove.getY(), std::max (right, left + 2.0f), groove.getBottom());
    g.setColour (p.accent.withAlpha (isEnabled() ? 0.55f : 0.25f));
    g.fillRoundedRectangle (bar, cornerRadius);
    g.setColour (p.accent);
    g.drawRoundedRectangle (bar.reduced (0.5f), cornerRadius, 1.0f);

    for (const auto x : { bar.getX() + 2.0f, bar.getRight() - 2.0f })
    {
        g.setColour (p.textBright);
        g.fillRect (juce::Rectangle<float> (x - 1.0f, bar.getY() + 3.0f, 2.0f, bar.getHeight() - 6.0f));
    }

    // What it plays: in the bar where it fits, else beside it, where the groove has more room.
    const auto low = (int) std::lround (getMinValue()), high = (int) std::lround (getMaxValue());
    const auto text = low == high ? describe (kind, low)
                                  : juce::String (words::containerEditor::range::between (describe (kind, low), describe (kind, high)));
    const auto font = juce::FontOptions (TextSize::small);
    const auto textWidth = juce::GlyphArrangement::getStringWidth (font, text) + 2.0f * Space::xs;
    g.setFont (font);

    if (textWidth < bar.getWidth())
    {
        g.setColour (p.textBright);
        g.drawText (text, bar, juce::Justification::centred, false);
    }
    else
    {
        const auto before = bar.getX() - groove.getX(), after = groove.getRight() - bar.getRight();
        const auto room = before > after ? groove.withRight (bar.getX()) : groove.withLeft (bar.getRight());
        g.setColour (p.textMuted);
        g.drawText (text, room, juce::Justification::centred, true);
    }

    if (hasKeyboardFocus (false))
    {
        g.setColour (p.focus);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), cornerRadius, 1.0f);
    }
}

//==============================================================================
// A device's line in its chain's card: its name (click to show it in the chains' place and select it, right-click for its
// menu, drag to move an effect), its mix and, last, an effect's switch, at the line's right end as on every element; under the
// pointer a wash, and while selected the accent's, as the column's lines. An instrument container's chain's instrument has no
// switch (the chain's mutes it), its place kept empty so that the mixes stand in one column, and stays first.
struct ContainerEditor::DeviceLine : public juce::Component
{
    DeviceLine (ContainerEditor& e, const DeviceSlot& device, bool chainInstrument)
        : editor (e),
          isChainInstrument (chainInstrument),
          shown (device)
    {
        setRepaintsOnMouseActivity (true);
        power.setTooltip (words::shared::turnsTheDeviceOn);
        power.onClick = [this] { setDeviceOn (editor.context, shown.id, power.getToggleState()); };

        name.onClickedWith = [this] (const juce::ModifierKeys& mods)
        {
            if (nameDrag != nullptr && nameDrag->endsDrag()) // a drag that moved it, let go over its name
                return;

            // Shown, it takes the chains' place, and this line with them: what that needs is copied first.
            auto& owner = editor;
            const auto slot = shown;

            if (mods.isPopupMenu())
            {
                owner.showDeviceMenu (slot, name);
            }
            else if (owner.onDeviceClicked != nullptr)
            {
                const auto clicked = owner.onDeviceClicked;
                clicked (slot, mods);
            }
        };

        // An effect's switch, and a drag on its name moves it, in its chain or into another (ChainCard::itemDropped()); the
        // chain's instrument has neither.
        if (! isChainInstrument)
        {
            addAndMakeVisible (power);
            nameDrag = std::make_unique<EffectNameDrag> (name, [this] { return shown.frozen ? std::nullopt : std::optional (shown.id); });
        }

        if (device.hasMix)
            addMixKnob (*this, mixKnob, mixAttachment, editor.context, device);

        // The keyboard's focus and screen readers go through its line in the order it shows: the name, the mix, the switch.
        // (They go by the children's tops, then from the left, and the switch, as tall as the line to be as large to click, has
        // its top above the name's and the mix's, which stay inside the line's outline and keep their focus rings off it.)
        name.setExplicitFocusOrder (1);

        for (auto* knob : mixKnob)
            knob->setExplicitFocusOrder (2);

        power.setExplicitFocusOrder (3);

        addAndMakeVisible (name);
        show (device);
    }

    void show (const DeviceSlot& device)
    {
        shown = device;
        setTitle (device.name);
        name.setButtonText (device.name);
        name.setTitle (device.name);
        namespace tips = words::containerEditor::lineTooltips;
        name.setTooltip (device.frozen        ? words::shared::frozen
                         : device.opensWindow ? (isChainInstrument ? words::shared::window : tips::windowMoves)
                                              : (isChainInstrument ? words::shared::plain : tips::plainMoves));
        power.setToggleState (device.isOn, juce::dontSendNotification);
        power.setEnabled (! device.frozen);

        for (auto* knob : mixKnob)
            knob->setEnabled (! device.frozen);

        repaint();
    }

    void updateValues()
    {
        if (mixAttachment != nullptr)
            mixAttachment->update();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto line = getLocalBounds().toFloat();

        if (isMouseOver (true))
        {
            g.setColour (p.hover);
            g.fillRoundedRectangle (line, cornerRadius);
        }

        if (editor.context.getSongSelection().isSelected (shown.id))
        {
            g.setColour (p.accent.withAlpha (selectionWash));
            g.fillRoundedRectangle (line, cornerRadius);
            g.setColour (p.accent);
            g.drawRoundedRectangle (line.reduced (0.5f), cornerRadius, 1.0f);
        }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // A frozen device shows faint.
        if (shown.frozen)
            g.fillAll (getPalette (*this).surfaceRaised.withAlpha (1.0f - FrozenTint::frozenDevice));
    }

    void resized() override
    {
        auto line = getLocalBounds().reduced (Space::xs, 2);

        // The switch last, as large to click as the line is tall, its key in the middle (PowerSwitch.h: getSwitchKey()).
        const auto end = line.removeFromRight (getHeight());

        if (power.isVisible())
            power.setBounds (end.withSizeKeepingCentre (getHeight(), getHeight()));

        if (! mixKnob.isEmpty())
        {
            mixKnob.getFirst()->setBounds (line.removeFromRight (mixSize).withSizeKeepingCentre (mixSize, mixSize));
            line.removeFromRight (Space::xs);
        }

        name.setBounds (line);
    }

    ContainerEditor& editor;
    const bool isChainInstrument;
    DeviceSlot shown;
    PowerSwitch power;
    FlatName name;
    std::unique_ptr<EffectNameDrag> nameDrag; // an effect's, moved by its name
    juce::OwnedArray<Knob> mixKnob;
    std::unique_ptr<MixAttachment> mixAttachment;
};

//==============================================================================
// A chain's card: its name, its menu's button and its switch, last, as on a mixer strip; what part of the sound it plays; its
// knobs (a band's crossover, its volume and its pan), each under its title; an instrument container's chain's keys and
// velocities; then its devices (an instrument container's chain's instrument first, or a button that chooses one) and a
// button that adds an effect. An effect dragged onto it goes where the line shows meanwhile. Faint while it isn't heard.
struct ContainerEditor::ChainCard : public juce::Component,
                                    public juce::DragAndDropTarget
{
    ChainCard (ContainerEditor& e, const ChainInfo& info, bool showsParts, bool crossoverColumn)
        : editor (e),
          context (e.context),
          chain (info.id),
          power (e.context),
          showsPart (showsParts),
          showsCrossoverColumn (crossoverColumn)
    {
        power.setChain (chain);
        addAndMakeVisible (power);

        // Its name's and its part's words where its devices' names start (FlatName: Space::xs into a line Space::xs in).
        for (auto* label : { &name, &part })
            label->setBorderSize ({ 1, Space::xs, 1, Space::xs });

        // The keyboard's focus and screen readers go through its title row in the order it shows, before the rest of the
        // card: the name, the menu's button, the switch. (They go by the children's tops, then from the left, and the menu's
        // button, smaller than the row, is centred lower in it than the switch's top.)
        name.setExplicitFocusOrder (1);
        menuButton.setExplicitFocusOrder (2);
        power.setExplicitFocusOrder (3);

        name.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
        name.setMinimumHorizontalScale (1.0f);
        name.setEditable (false, true, false);
        name.setTitle (words::containerEditor::card::name);
        name.setTooltip (words::containerEditor::card::nameTooltip);
        name.onTextChange = [this] { renameChain (context, chain, name.getText()); };
        name.addMouseListener (this, false);
        addAndMakeVisible (name);

        setButtonIntent (menuButton, ButtonIntent::open);
        menuButton.setTooltip (words::containerEditor::card::menuTooltip);
        menuButton.onClick = [this] { showMenu (menuButton); };
        addAndMakeVisible (menuButton);

        part.setFont (juce::FontOptions (TextSize::small));
        part.setMinimumHorizontalScale (1.0f);
        part.setInterceptsMouseClicks (false, false);
        addChildComponent (part);

        // A band's crossover (but the first's), its volume and its pan, which macros and automation move as a device's knobs.
        crossover = addParameterKnob (*this, knobs, attachments, getChainCrossover (context, chain));
        volume = addParameterKnob (*this, knobs, attachments, getChainVolume (context, chain));
        pan = addParameterKnob (*this, knobs, attachments, getChainPan (context, chain));

        if (crossover != nullptr)
            crossover->setTooltip (words::containerEditor::card::crossoverTooltip);

        if (editor.instrument)
        {
            keys = std::make_unique<RangeBar> (context, chain, RangeBar::Kind::keys);
            velocities = std::make_unique<RangeBar> (context, chain, RangeBar::Kind::velocities);
            addAndMakeVisible (*keys);
            addAndMakeVisible (*velocities);

            for (auto* label : { &keysLabel, &velocitiesLabel })
            {
                label->setFont (juce::FontOptions (TextSize::small));
                label->setInterceptsMouseClicks (false, false);
                label->setAccessible (false); // the bars beside them have the names
                addAndMakeVisible (label);
            }

            chooseButton = std::make_unique<juce::TextButton> (words::containerEditor::card::addInstrumentButton);
            setButtonIntent (*chooseButton, ButtonIntent::add);
            chooseButton->setTitle (words::containerEditor::card::addInstrument);
            chooseButton->setTooltip (words::containerEditor::card::addInstrumentTooltip);
            chooseButton->onClick = [this] { showChainInstrumentMenu (context, chain, *chooseButton); };
            addChildComponent (*chooseButton);
        }

        setButtonIntent (addEffectButton, ButtonIntent::add);
        addEffectButton.setTitle (words::containerEditor::card::addEffect);
        addEffectButton.setTooltip (words::containerEditor::card::addEffectTooltip);
        addEffectButton.onClick = [this] { showChainEffectMenu (context, chain, addEffectButton); };
        addAndMakeVisible (addEffectButton);

        for (auto* label : { &part, &keysLabel, &velocitiesLabel })
            setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);

        show (info);
    }

    // Shows it as it is now: its devices' lines made again if they changed, else shown again.
    void show (const ChainInfo& info)
    {
        setTitle (info.name);

        if (! name.isBeingEdited())
            name.setText (info.name, juce::dontSendNotification);

        part.setText (info.part, juce::dontSendNotification);
        part.setVisible (showsPart);
        power.update();

        if (keys != nullptr)
            keys->show (info.keys);

        if (velocities != nullptr)
            velocities->show (info.velocities);

        hasInstrument = info.hasInstrument;

        if (chooseButton != nullptr)
            chooseButton->setVisible (! hasInstrument);

        // A line for each device, kept while it is in the chain; the chain's instrument first, where it has one.
        lines.show (
            info.devices,
            [this, &info] (const DeviceSlot& device)
            {
                auto line = std::make_unique<DeviceLine> (editor, device, hasInstrument && device.id == info.devices.front().id);
                addAndMakeVisible (*line);
                return line;
            },
            [] (DeviceLine& line, const DeviceSlot& device) { line.show (device); });

        if (heard != info.heard)
        {
            heard = info.heard;
            setAlpha (heard ? 1.0f : silentAlpha);
        }

        resized();
    }

    void updateValues()
    {
        for (auto* attachment : attachments)
            attachment->update();

        for (auto* line : lines)
            line->updateValues();

        power.update();
    }

    // As tall as its parts, its devices and its buttons.
    int getPartsHeight() const
    {
        return cardPadding + cardHeaderHeight + (showsPart ? partHeight : 0) + Space::xs + titleHeight + knobRowHeight
               + (keys != nullptr ? Space::xs + 2 * rangeHeight : 0) + separatorHeight;
    }

    int getPreferredHeight() const
    {
        return getPartsHeight() + (chooseButton != nullptr && ! hasInstrument ? controlHeight + lineGap : 0)
               + lines.size() * (lineHeight + lineGap) + controlHeight + cardPadding;
    }

    void showMenu (juce::Component& target)
    {
        const juce::Component::SafePointer<ChainCard> safeThis (this);
        const juce::Component::SafePointer<ContainerEditor> safeEditor (&editor);
        showChainMenu (
            context, chain, target, &target != &menuButton,
            [safeThis]
            {
                if (safeThis != nullptr)
                    safeThis->name.showEditor();
            },
            [safeEditor]
            {
                if (safeEditor != nullptr)
                    safeEditor->changed();
            });
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == &name && e.mods.isPopupMenu())
            showMenu (name);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (bounds, cardCornerRadius);
        g.setColour (p.border);
        g.drawRoundedRectangle (bounds.reduced (0.5f), cardCornerRadius, 1.0f);

        // Over each knob, its title.
        g.setFont (juce::FontOptions (TextSize::small));
        g.setColour (p.textMuted);

        for (const auto& [knob, text] :
             std::initializer_list<std::pair<Knob*, text::Text>> { { crossover, words::containerEditor::card::crossover },
                                                                   { volume, words::containerEditor::card::volume },
                                                                   { pan, words::containerEditor::card::pan } })
            if (knob != nullptr)
                g.drawText (juce::String (text), knob->getBounds().withSizeKeepingCentre (cellWidth, titleHeight).withY (titlesTop),
                            juce::Justification::centred, false);

        // The line between its parts and its devices.
        g.setColour (p.border);
        g.fillRect (cardPadding, devicesTop - separatorHeight / 2 - 1, getWidth() - 2 * cardPadding, 1);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Where a dragged effect would go: a line between the devices, or where they start in a chain of none.
        if (dropIndex >= 0)
            drawDropLine (g, *this, getDropLineY (getItemBounds (lines), dropIndex, lineGap).value_or (devicesTop), cardPadding);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (cardPadding);
        // Space::xs in from the card's padding, as its devices' lines are, so that its name starts where theirs do and its
        // switch stands over theirs.
        auto header = area.removeFromTop (cardHeaderHeight).reduced (Space::xs, 0);
        power.setBounds (header.removeFromRight (switchSize).withSizeKeepingCentre (switchSize, switchSize));
        header.removeFromRight (Space::xs);
        menuButton.setBounds (header.removeFromRight (menuButtonSize).withSizeKeepingCentre (menuButtonSize, menuButtonSize));
        header.removeFromRight (Space::xs);
        name.setBounds (header);

        if (showsPart)
            part.setBounds (area.removeFromTop (partHeight).reduced (Space::xs, 0));

        // The knobs in their cells, a crossover's left empty for the first band, so that the cards' knobs line up.
        area.removeFromTop (Space::xs);
        titlesTop = area.getY();
        area.removeFromTop (titleHeight);
        auto knobRow = area.removeFromTop (knobRowHeight);
        const auto cells = crossover != nullptr || showsCrossoverColumn ? 3 : 2;
        cellWidth = knobRow.getWidth() / cells;

        const auto placeKnob = [&knobRow, this] (Knob* knob)
        {
            const auto cell = knobRow.removeFromLeft (cellWidth);

            if (knob != nullptr)
                knob->setBounds (cell.withSizeKeepingCentre (chainKnobSize, chainKnobSize));
        };

        if (cells == 3)
            placeKnob (crossover);

        placeKnob (volume);
        placeKnob (pan);

        // An instrument container's chain's keys and velocities, each beside its name.
        if (keys != nullptr && velocities != nullptr)
        {
            area.removeFromTop (Space::xs);

            for (const auto& [label, bar] :
                 std::initializer_list<std::pair<juce::Label*, RangeBar*>> { { &keysLabel, keys.get() },
                                                                             { &velocitiesLabel, velocities.get() } })
            {
                auto row = area.removeFromTop (rangeHeight);
                label->setBounds (row.removeFromLeft (rangeLabelWidth));
                bar->setBounds (row);
            }
        }

        area.removeFromTop (separatorHeight);
        devicesTop = area.getY();

        if (chooseButton != nullptr && chooseButton->isVisible())
        {
            chooseButton->setBounds (area.removeFromTop (controlHeight).reduced (0, 2));
            area.removeFromTop (lineGap);
        }

        for (auto* line : lines)
        {
            line->setBounds (area.removeFromTop (lineHeight));
            area.removeFromTop (lineGap);
        }

        addEffectButton.setBounds (area.removeFromTop (controlHeight).reduced (0, 2));
    }

    // An effect of its container, dragged by its name, goes before the device at the line under the pointer (after its
    // instrument, in an instrument container's chain).
    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        const auto effect = getDraggedEffect (details.description);
        return effect.has_value() && getContainerOf (context, *effect) == editor.container;
    }

    int dropIndexAt (juce::Point<int> position) const
    {
        return getDropIndex (getItemBounds (lines), position.y, lineHeight, hasInstrument ? 1 : 0);
    }

    void itemDragMove (const SourceDetails& details) override
    {
        if (const auto index = dropIndexAt (details.localPosition); index != dropIndex)
        {
            dropIndex = index;
            repaint();
        }
    }

    void itemDragExit (const SourceDetails&) override
    {
        dropIndex = -1;
        repaint();
    }

    void itemDropped (const SourceDetails& details) override
    {
        const auto index = dropIndexAt (details.localPosition);
        dropIndex = -1;
        repaint();

        if (const auto effect = getDraggedEffect (details.description))
        {
            moveEffectToChainWithPluginStates (context, *effect, chain, index < lines.size() ? index : -1);
            editor.changed(); // at once, before the song's change comes
        }
    }

    ContainerEditor& editor;
    ProjectContext& context;
    const DeviceID chain;
    ChainSwitch power;
    juce::Label name, part;
    IconButton menuButton { words::containerEditor::card::menu, Icon::moreActions };
    juce::OwnedArray<Knob> knobs;
    juce::OwnedArray<ParameterAttachment> attachments;
    Knob* crossover = nullptr;
    Knob* volume = nullptr;
    Knob* pan = nullptr;
    std::unique_ptr<RangeBar> keys, velocities; // an instrument container's chain's
    juce::Label keysLabel { {}, words::containerEditor::card::keys }, velocitiesLabel { {}, words::containerEditor::card::velocity };
    std::unique_ptr<juce::TextButton> chooseButton; // an instrument container's chain's, while it has no instrument
    DeviceItems<DeviceLine> lines;
    juce::TextButton addEffectButton { words::containerEditor::card::addEffectButton };
    const bool showsPart;            // its container splits the sound into parts, which its chains play
    const bool showsCrossoverColumn; // the first band's, in a container split into bands
    bool hasInstrument = false;
    bool heard = true;
    int titlesTop = 0, cellWidth = 0, devicesTop = 0;
    int dropIndex = -1;
};

//==============================================================================
ContainerEditor::ContainerEditor (ProjectContext& projectContext, CommandBridge& bridge, DeviceID id)
    : context (projectContext),
      commands (bridge),
      container (id),
      instrument (isInstrumentContainer (projectContext, id)),
      splitLabel ({}, words::containerEditor::split),
      addButton (words::containerEditor::addChainButton)
{
    setTitle (words::containerEditor::chains);

    // How the chains share what comes in: a container of effects'; an instrument container's play notes.
    if (! instrument)
    {
        for (const auto split : { ContainerSplit::layers, ContainerSplit::bands, ContainerSplit::midSide, ContainerSplit::leftRight })
            splitChoice.addItem (getSplitName (split), (int) split + 1);

        splitChoice.setTitle (words::containerEditor::split);
        splitChoice.setTooltip (words::containerEditor::splitTooltip);
        splitChoice.onChange = [this]
        {
            if (const auto chosen = splitChoice.getSelectedId(); chosen > 0)
                setContainerSplit (context, container, (ContainerSplit) (chosen - 1));
        };
        splitLabel.setFont (juce::FontOptions (TextSize::small));
        splitLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (splitLabel);
        addAndMakeVisible (splitChoice);
    }

    hint.setFont (juce::FontOptions (TextSize::small));
    hint.setJustificationType (juce::Justification::centredLeft);
    hint.setMinimumHorizontalScale (1.0f);
    hint.setText (instrument ? words::containerEditor::instrumentHint : words::containerEditor::effectsHint, juce::dontSendNotification);
    addChildComponent (hint);

    setButtonIntent (addButton, ButtonIntent::add);
    addButton.setTitle (words::containerEditor::addChain);
    addButton.setTooltip (instrument ? words::containerEditor::addInstrumentChainTooltip : words::containerEditor::addChainTooltip);
    addButton.onClick = [this] { addChain (context, container); };
    addAndMakeVisible (addButton);

    chainsRow.setTitle (words::containerEditor::chainsSideBySide);
    chainsView.setTitle (words::containerEditor::chains); // what screen readers say as the keys go to them, to scroll them
    chainsView.setViewedComponent (&chainsRow, false);
    chainsView.setScrollBarsShown (true, true);
    addAndMakeVisible (chainsView);

    for (auto* label : { &splitLabel, &hint })
        setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);

    refresh();
}

ContainerEditor::~ContainerEditor()
{
    chainsView.setViewedComponent (nullptr, false);
}

void ContainerEditor::refresh()
{
    const auto chains = getChains (context, container);
    const auto split = getContainerSplit (context, container);

    if (getIDs (chains) != shownChains || split != shownSplit)
    {
        // Every card keeps a line for its part where the sound is split into parts, and a cell for the bands' crossovers.
        cards.clear();
        const auto showsParts = std::any_of (chains.begin(), chains.end(), [] (const ChainInfo& chain) { return chain.part.isNotEmpty(); });
        const auto bands = split == ContainerSplit::bands && chains.size() > 1;

        for (const auto& chain : chains)
            chainsRow.addAndMakeVisible (cards.add (new ChainCard (*this, chain, showsParts, bands)));

        shownChains = getIDs (chains);
        shownSplit = split;
    }
    else
    {
        for (size_t i = 0; i < chains.size(); ++i)
            cards[(int) i]->show (chains[i]);
    }

    showSplit();
    addButton.setEnabled (canAddChain (context, container));
    hint.setVisible (std::all_of (chains.begin(), chains.end(), [] (const ChainInfo& chain) { return chain.devices.empty(); }));
    resized();
    repaint();
}

void ContainerEditor::showSplit()
{
    if (instrument)
        return;

    for (const auto split : { ContainerSplit::layers, ContainerSplit::bands, ContainerSplit::midSide, ContainerSplit::leftRight })
        splitChoice.setItemEnabled ((int) split + 1, canSplit (context, container, split));

    splitChoice.setSelectedId ((int) getContainerSplit (context, container) + 1, juce::dontSendNotification);
}

void ContainerEditor::updateValues()
{
    for (auto* card : cards)
        card->updateValues();
}

void ContainerEditor::showChain (DeviceID chain)
{
    if (auto* card = dynamic_cast<ChainCard*> (findChain (chain)))
    {
        auto x = chainsView.getViewPositionX();

        if (card->getRight() > x + chainsView.getViewWidth())
            x = card->getRight() - chainsView.getViewWidth();

        if (card->getX() < x)
            x = card->getX();

        chainsView.setViewPosition (std::max (0, x), 0);
    }
}

juce::Component* ContainerEditor::findChain (DeviceID chain) const
{
    for (auto* card : cards)
        if (card->chain == chain)
            return card;

    return nullptr;
}

juce::Component* ContainerEditor::findDevice (DeviceID device) const
{
    for (auto* card : cards)
        for (auto* line : card->lines)
            if (line->shown.id == device)
                return line;

    return nullptr;
}

void ContainerEditor::showDeviceMenu (const DeviceSlot& device, juce::Component& target)
{
    // Its place among its chain's effects, which follow its instrument in an instrument container's, for the menu's moves.
    auto index = 0, count = 1;

    if (const auto chain = getChain (context, getChainOf (context, device.id)))
    {
        std::vector<DeviceID> effects;

        for (size_t i = chain->hasInstrument ? 1 : 0; i < chain->devices.size(); ++i)
            effects.push_back (chain->devices[i].id);

        index = (int) (std::find (effects.begin(), effects.end(), device.id) - effects.begin());
        count = (int) effects.size();
    }

    const juce::Component::SafePointer<ContainerEditor> safeThis (this);
    ui::showDeviceMenu (context, commands, device, DevicePlace::inContainer, getDeviceChannel (context, container).value_or (TrackID()),
                        index, count, false, target,
                        [safeThis]
                        {
                            if (safeThis != nullptr)
                                safeThis->changed();
                        });
}

void ContainerEditor::changed()
{
    if (onChanged != nullptr)
    {
        const auto callback = onChanged; // what it shows may take this editor away
        callback();
    }
}

int ContainerEditor::getTopHeight() const
{
    return controlHeight + Space::s;
}

int ContainerEditor::getCardsHeight() const
{
    auto height = controlHeight;

    for (auto* card : cards)
        height = std::max (height, card->getPreferredHeight());

    return height;
}

int ContainerEditor::getStripWidth() const
{
    return std::max (0, cards.size() * (cardWidth + cardGap) - cardGap);
}

int ContainerEditor::getMinimumHeight() const
{
    // Its top line, and room for its chains' cards to show their parts at least: their devices scroll up and down, within it,
    // where the dock is shorter than they are, as they scroll sideways where it is narrower.
    auto parts = controlHeight;

    for (auto* card : cards)
        parts = std::max (parts, card->getPartsHeight() + lineHeight + cardPadding);

    return getTopHeight() + std::min (parts, getCardsHeight());
}

int ContainerEditor::getWidthForHeight (int) const
{
    return getStripWidth();
}

int ContainerEditor::getMinimumHeightAtWidth (int width) const
{
    // Where the chains are wider than it, their scroll bar under them.
    return getMinimumHeight() + (getStripWidth() > width ? chainsView.getScrollBarThickness() : 0);
}

void ContainerEditor::resized()
{
    // Along its top, beside the container's name: a container of effects' split, + Chain, and while its chains are empty, what
    // to do with them.
    auto area = getLocalBounds();
    auto top = area.removeFromTop (controlHeight);
    area.removeFromTop (Space::s);

    if (! instrument)
    {
        splitLabel.setBounds (top.removeFromLeft (splitLabelWidth));
        top.removeFromLeft (Space::xs);
        splitChoice.setBounds (top.removeFromLeft (splitWidth).reduced (0, 2));
        top.removeFromLeft (Space::m);
    }

    addButton.setBounds (top.removeFromLeft (addWidth).reduced (0, 2));
    top.removeFromLeft (Space::m);
    hint.setBounds (top);

    chainsView.setBounds (area);
    layOutCards();
}

void ContainerEditor::layOutCards()
{
    // The cards side by side, each as tall as the tallest, or as the room there; each scroll bar takes room from the other way.
    const auto width = getStripWidth(), tallest = getCardsHeight();
    const auto thickness = chainsView.getScrollBarThickness();
    const auto roomWidth = chainsView.getWidth(), roomHeight = chainsView.getHeight();
    const auto scrollsDown = tallest > roomHeight || (width > roomWidth && tallest > roomHeight - thickness);
    const auto scrollsAcross = width > roomWidth - (scrollsDown ? thickness : 0);
    const auto height = std::max (tallest, roomHeight - (scrollsAcross ? thickness : 0));
    auto x = 0;

    for (auto* card : cards)
    {
        card->setBounds (x, 0, cardWidth, height);
        x += cardWidth + cardGap;
    }

    chainsRow.setSize (width, height);
}
} // namespace phazite::ui
