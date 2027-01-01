// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Controls.h"
#include "ModulatorDrag.h"
#include "ParameterText.h"
#include "TypedField.h"
#include "ValueText.h"
#include "WheelLatch.h"
#include "devices/core/Clock.h"
#include "devices/core/Values.h"
#include "model/automation/AutomationModel.h"
#include "model/base/Utf8.h"
#include "model/midi/MidiLinkModel.h"
#include "model/mixer/MixerModel.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-components.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

namespace
{
    constexpr int knobDragDistance = 200; // pixels from one end of a knob's range to the other
    constexpr juce::uint32 peakHoldMs = 1000;
    constexpr float meterMoveDb = 0.1f; // the least change of a level that a meter shows

    // A meter falls 30 dB a second.
    constexpr float meterFallDbPerTick = 30.0f / DisplayTicker::ticksPerSecond;
} // namespace

//==============================================================================
juce::Point<float> FineDrag::follow (juce::Point<float> at, bool fine) noexcept
{
    way += (at - last) * (fine ? fineDragFactor : 1.0f);
    last = at;
    return way;
}

//==============================================================================
// A slider's readout's clicks: a click types a value over it, a right-click shows the slider's menu.
struct ValueSlider::ReadoutClicks final : public juce::MouseListener
{
    explicit ReadoutClicks (ValueSlider& s)
        : slider (s)
    {
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && slider.onContextMenu != nullptr && slider.isEnabled())
            slider.onContextMenu();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu() && ! e.mouseWasDraggedSinceMouseDown())
            slider.showValueField();
    }

    ValueSlider& slider;
};

//==============================================================================
ValueSlider::ValueSlider (SliderStyle style, const juce::String& title, double defaultValue)
    : juce::Slider (style, juce::Slider::NoTextBox)
{
    setTitle (title);
    setName (title);
    setWantsKeyboardFocus (true);

    setPopsUpUnderPointer (true);
    setDoubleClickReturnValue (true, defaultValue);
    setMouseDragSensitivity (knobDragDistance);

    // Ctrl, Alt and Cmd don't switch to JUCE's velocity-sensitive dragging, which surprises people.
    setVelocityModeParameters (1.0, 1, 0.0, false);
}

ValueSlider::~ValueSlider()
{
    // A burst of the wheel open ends without telling the owners, whose callbacks may use what has gone before it (a
    // subclass's members): what holds a gesture ends it as it goes, as a ParameterHandle does.
    onDragStart = nullptr;
    onDragEnd = nullptr;
    wheelBurst.end();
    setValueReadout (nullptr);
}

void ValueSlider::setPopsUpUnderPointer (bool underPointer)
{
    // The value pops up as the control is dragged, on the monitor it is on: JUCE has nowhere to put it on a computer without
    // one (a test machine's), so there it doesn't pop up. JUCE workaround W18 (docs/juce-workarounds.md).
    const auto hasMonitor = ! juce::Desktop::getInstance().getDisplays().displays.isEmpty();
    setPopupDisplayEnabled (hasMonitor, hasMonitor && underPointer, nullptr);
}

bool ValueSlider::canTypeValue() const
{
    return isEnabled() && isShowing() && ! isTwoValue() && ! isThreeValue();
}

void ValueSlider::showValueField (const juce::String& typed)
{
    if (! canTypeValue())
        return;

    if (getTextBoxPosition() != NoTextBox && isTextBoxEditable())
    {
        typeInTextBox (typed);
        return;
    }

    auto* parent = TypedField::findParent (*this);

    if (parent == nullptr)
        return;

    // Over the slider or its readout, following it as it moves (a scroll) and going, its text untaken, as it hides. One that
    // has finished, hidden, goes now.
    if (valueField == nullptr || valueField->isFinished())
    {
        valueField = std::make_unique<TypedField> (*this);
        valueField->getTarget = [this] (const juce::Component& in) { return getValueFieldTarget (in); };
        valueField->getTexts = [this]
        { return juce::StringArray { getTextFromValue (getMinimum()), getTextFromValue (getMaximum()), getTextFromValue (getValue()) }; };
        valueField->onApply = [this] (const juce::String& text) { applyTypedText (text); };
        valueField->onFinished = [safeThis = juce::Component::SafePointer<ValueSlider> (this)]
        {
            juce::MessageManager::callAsync (
                [safeThis]
                {
                    if (safeThis != nullptr && safeThis->valueField != nullptr && safeThis->valueField->isFinished())
                        safeThis->valueField = nullptr;
                });
        };
        parent->addAndMakeVisible (*valueField);
    }

    valueField->show (getTextFromValue (getValue()), typed);
}

juce::TextEditor* ValueSlider::getValueField() const noexcept
{
    return valueField != nullptr && ! valueField->isFinished() ? valueField.get() : nullptr;
}

void ValueSlider::typeInTextBox (const juce::String& typed)
{
    // JUCE's text box, a label, shows its editor with its text selected; a number typed replaces it.
    showTextBox();

    if (typed.isEmpty())
        return;

    for (auto* child : getChildren())
    {
        if (auto* label = dynamic_cast<juce::Label*> (child))
        {
            if (auto* editor = label->getCurrentTextEditor())
            {
                editor->setText (typed, false);
                editor->moveCaretToEnd();
            }
        }
    }
}

void ValueSlider::applyTypedText (const juce::String& text)
{
    // Read later, where it is (known bug 166): what was typed shows meanwhile, then the value's text.
    if (readTypedText != nullptr)
    {
        typedBeingRead = text;
        updateText();
        readTypedText (text,
                       [safeThis = juce::Component::SafePointer<ValueSlider> (this), text] (std::optional<double> read)
                       {
                           if (safeThis == nullptr || safeThis->typedBeingRead != text)
                               return; // gone, or typed again since

                           safeThis->typedBeingRead = {};

                           if (read.has_value())
                               safeThis->applyTypedValue (*read);

                           safeThis->updateText();
                       });
        return;
    }

    // A slider that reads no units reads numbers alone: JUCE would read text without one as 0.
    if (valueFromTextFunction == nullptr && ! text.containsAnyOf ("0123456789"))
        return;

    applyTypedValue (getValueFromText (text));
}

void ValueSlider::applyTypedValue (double typed)
{
    WheelBurst::endAll(); // a value typed is a step of its own, not part of a burst of the wheel still open

    // As JUCE's own text box sets what is typed in it (Slider::Pimpl::textChanged()): between a drag's start and end, which
    // an attachment makes one undo step.
    const auto value = snapValue (typed, notDragging);

    if (! juce::approximatelyEqual (value, getValue()))
    {
        const ScopedDragNotification drag (*this);
        setValue (value, juce::sendNotificationSync);
    }
}

juce::String ValueSlider::getTextFromValue (double value)
{
    return typedBeingRead.isNotEmpty() ? typedBeingRead : juce::Slider::getTextFromValue (value);
}

juce::Rectangle<int> ValueSlider::getValueFieldTarget (const juce::Component& parent) const
{
    if (readout != nullptr && readout->isShowing())
        return parent.getLocalArea (readout.getComponent(), readout->getLocalBounds());

    // A fader's: where its thumb is (JUCE has a thumb's place for a linear slider only); a knob's: the knob.
    auto area = getLocalBounds();
    const auto thumb = [this] { return juce::roundToInt (getPositionOfValue (getValue())); };

    if (getSliderStyle() == LinearVertical)
        area = juce::Rectangle<int> (getWidth(), controlHeight).withCentre ({ getWidth() / 2, thumb() });
    else if (getSliderStyle() == LinearHorizontal)
        area = juce::Rectangle<int> (TypedField::getMinimumWidth(), getHeight()).withCentre ({ thumb(), getHeight() / 2 });

    return parent.getLocalArea (this, area);
}

void ValueSlider::setValueReadout (juce::Component* newReadout)
{
    if (readout != nullptr && readoutClicks != nullptr)
        readout->removeMouseListener (readoutClicks.get());

    readout = newReadout;

    if (newReadout == nullptr)
        return;

    if (readoutClicks == nullptr)
        readoutClicks = std::make_unique<ReadoutClicks> (*this);

    newReadout->addMouseListener (readoutClicks.get(), false);
    newReadout->setInterceptsMouseClicks (true, false);
    newReadout->setMouseCursor (juce::MouseCursor::IBeamCursor);
}

void ValueSlider::setDragStep (double step)
{
    dragStep = juce::jmax (0.0, step);
}

double ValueSlider::snapValue (double attemptedValue, DragMode dragMode)
{
    if (dragMode == notDragging || dragStep <= 0.0 || fineNow)
        return attemptedValue;

    const auto steps = std::round ((attemptedValue - getMinimum()) / dragStep);
    return juce::jlimit (getMinimum(), getMaximum(), getMinimum() + steps * dragStep);
}

bool ValueSlider::keyPressed (const juce::KeyPress& key)
{
    // A number typed opens the field with it, as Ableton Live's controls take one; Shift may give the number or its sign on
    // some keyboards. With Ctrl, Alt or Cmd, a key is a shortcut's; Enter is left to what it does where the slider is (a
    // window's default button, the piano roll's Apply).
    const auto mods = key.getModifiers();
    const auto typed = key.getTextCharacter();

    // A key ends a burst of the wheel: what it does is a step of its own (an arrow key's, one for each press).
    WheelBurst::endAll();

    // Escape takes a drag back only where its owner can take back what the drag did (onDragCancelled): put back alone, the
    // slider showed the value from before while what it controls kept the dragged one.
    if (key == juce::KeyPress::escapeKey && pressed && ! cancelled && onDragCancelled != nullptr)
    {
        cancelled = true;
        giveBackPointer(); // where it was pressed, as the value goes back to where it was then

        if (isTwoValue() || isThreeValue())
            setMinAndMaxValues (rangeAtPress.getStart(), rangeAtPress.getEnd(), juce::dontSendNotification);
        else
            setValue (valueAtPress, juce::dontSendNotification);

        onDragCancelled(); // after the slider shows the value from before, which an owner may read
        return true;
    }

    if (canTypeValue() && ! mods.isCtrlDown() && ! mods.isAltDown() && ! mods.isCommandDown()
        && (juce::CharacterFunctions::isDigit (typed) || typed == '-' || typed == '+' || typed == '.'))
    {
        showValueField (juce::String::charToString (typed));
        return true;
    }

    return juce::Slider::keyPressed (key);
}

void ValueSlider::mouseDown (const juce::MouseEvent& e)
{
    // Before the drag begins: a burst of the wheel still open, on this or another control, is a step of its own.
    WheelBurst::endAll();

    showedMenu = e.mods.isPopupMenu() && onContextMenu != nullptr;
    pressed = cancelled = false;

    if (showedMenu)
    {
        onContextMenu();
        return;
    }

    fineDrag.start (e.position);
    dragFrom = e.position;
    fineNow = e.mods.isShiftDown();
    giveBackPointer(); // a press before one went up (a pen's, a finger's)
    pressed = isEnabled();
    cancelled = false;
    valueAtPress = isTwoValue() || isThreeValue() ? 0.0 : getValue();
    rangeAtPress = isTwoValue() || isThreeValue() ? juce::Range<double> (getMinValue(), getMaxValue()) : juce::Range<double>();
    juce::Slider::mouseDown (e);
}

void ValueSlider::mouseUp (const juce::MouseEvent& e)
{
    pressed = false;
    giveBackPointer();

    if (! showedMenu)
        juce::Slider::mouseUp (e); // after Escape, at the value it had as the mouse went down: no change, and the drag ends
}

void ValueSlider::mouseDrag (const juce::MouseEvent& e)
{
    if (showedMenu || cancelled)
        return;

    // By how far the drag goes, Shift as each step is made: JUCE's slider moves the value from the press by the way it is given.
    fineNow = e.mods.isShiftDown();
    const auto way = fineDrag.follow (e.position, fineNow);

    // Only a press of its own that drags (JUCE gives drags to a slider that is off too).
    if (pressed && turnsByDistance())
        dragPastEdges (e);

    juce::Slider::mouseDrag (e.withNewPosition (way));

    if (pressed && turnsByDistance())
        keepWayAtEnds (dragFrom, way);
}

bool ValueSlider::turnsByDistance() const
{
    const auto style = getSliderStyle();
    return style != Rotary && (isRotary() || isBar()) && ! isTwoValue() && ! isThreeValue();
}

void ValueSlider::keepWayAtEnds (juce::Point<float> pressedAt, juce::Point<float> way)
{
    // As JUCE's slider moves its value by a drag from the press (Slider::setMouseDragSensitivity(): so many pixels for the
    // whole range), where the way would put it past an end; a knob that turns round has none.
    if (isRotary() && ! getRotaryParameters().stopAtEnd)
        return;

    const auto style = getSliderStyle();
    const auto sideways = style == RotaryHorizontalDrag || style == LinearBar;
    const auto both = style == RotaryHorizontalVerticalDrag;
    const auto moved = way - pressedAt;
    const auto pixels = (double) (sideways ? moved.x : both ? moved.x - moved.y : -moved.y);
    const auto sensitivity = (double) juce::jmax (1, getMouseDragSensitivity());
    const auto proportion = valueToProportionOfLength (valueAtPress) + pixels / sensitivity;
    const auto past = (float) ((proportion - juce::jlimit (0.0, 1.0, proportion)) * sensitivity);

    if (juce::approximatelyEqual (past, 0.0f))
        return;

    // Brought back by as much, along the way the drag counts.
    fineDrag.setWay (sideways ? way - juce::Point<float> (past, 0.0f) : way + juce::Point<float> (0.0f, past));
}

void ValueSlider::dragPastEdges (const juce::MouseEvent& e)
{
    // With the mouse alone (a pen or a finger is where it touches), once the drag has moved, in a window the system shows: a
    // window without a native one (the tests') has no pointer of the system's to hide or put back.
    const auto* peer = getPeer();

    if (hiddenPointer.has_value() || ! e.source.isMouse() || ! e.mouseWasDraggedSinceMouseDown() || peer == nullptr
        || peer->getNativeHandle() == nullptr)
        return;

    // Hidden at once; JUCE moves it back from the screen's edges as it reaches them, adding what it went past to the drag's
    // positions, and shows it again as the button goes up (MouseInputSource::enableUnboundedMouseMovement()).
    e.source.enableUnboundedMouseMovement (true, false);

    if (e.source.isUnboundedMouseMovementEnabled())
        hiddenPointer = e.source;
}

void ValueSlider::giveBackPointer()
{
    if (! hiddenPointer.has_value())
        return;

    // Shown again, where the drag was pressed.
    if (hiddenPointer->isUnboundedMouseMovementEnabled())
    {
        hiddenPointer->enableUnboundedMouseMovement (false);
        hiddenPointer->setScreenPosition (hiddenPointer->getLastMouseDownPosition());
    }

    hiddenPointer.reset();
}

void ValueSlider::modifierKeysChanged (const juce::ModifierKeys& mods)
{
    // JUCE's slider shows a pointer that is hidden again as a modifier key goes down or up, puts it within the slider, and starts
    // a knob's drag again from there (Slider::Pimpl::restoreMouseIfHidden(), juce_gui_basics/widgets/juce_Slider.cpp), for its
    // own drags by speed, and does nothing else with the keys: while this drag hides it, Shift in the middle of the drag
    // changes its speed alone (FineDrag). JUCE workaround W64 (docs/juce-workarounds.md).
    if (! hiddenPointer.has_value())
        juce::Slider::modifierKeysChanged (mods);
}

void ValueSlider::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // JUCE's slider wraps each notch in a drag of its own, an undo step each (known bug 201 until 2026-11-18): this takes the wheel over, its
    // notches moving the value as JUCE's own do (Slider::Pimpl::mouseWheelMove(), juce_Slider.cpp), within one drag for the
    // burst. JUCE workaround W55 (docs/juce-workarounds.md).
    if (! isEnabled() || ! isScrollWheelEnabled() || isTwoValue() || isThreeValue())
    {
        // To what is around it, as JUCE passes it on: past the slider's own, which would turn it a notch at a time.
        juce::Component::mouseWheelMove (e, wheel); // NOLINT(bugprone-parent-virtual-call)
        return;
    }

    // JUCE sometimes sends one notch twice (the desktop counts each notch once, whatever its time, which on Windows several
    // share); and while it is dragged, the wheel turns nothing.
    const auto notch = juce::Desktop::getInstance().getMouseWheelMoveCounter();

    if (notch == lastWheelNotch)
        return;

    lastWheelNotch = notch;

    if (! (getMaximum() > getMinimum()) || e.mods.isAnyMouseButtonDown())
        return;

    // A turn of the wheel begun elsewhere, scrolling the view this slid under, goes on past it.
    if (! WheelLatch::mayTake (*this, e, wheel))
    {
        juce::Component::mouseWheelMove (e, wheel); // NOLINT(bugprone-parent-virtual-call)
        return;
    }

    // A notch is the same part of the travel on every platform: JUCE's on Windows (W22).
    const auto amount =
        (std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? -wheel.deltaX : wheel.deltaY) * (wheel.isReversed ? -1.0f : 1.0f);
    const auto notches = amount / wheelNotch;
    const auto value = getValue();
    double delta = 0.0;

    if (getSliderStyle() == IncDecButtons)
    {
        delta = getInterval() * notches;
    }
    else
    {
        constexpr double proportionPerNotch = 0.15 * 60.0 / 256.0; // JUCE's 0.15 of its movement, at a notch on Windows
        auto position = valueToProportionOfLength (value) + notches * proportionPerNotch;
        position = isRotary() && ! getRotaryParameters().stopAtEnd ? position - std::floor (position) : juce::jlimit (0.0, 1.0, position);
        delta = proportionOfLengthToValue (position) - value;
    }

    if (juce::approximatelyEqual (delta, 0.0))
        return;

    if (getTextBoxPosition() != NoTextBox)
        hideTextBox (false);

    const auto newValue = value + juce::jmax (getInterval(), std::abs (delta)) * (delta < 0.0 ? -1.0 : 1.0);
    wheelBurst.turn ([this] { wheelDrag = std::make_unique<ScopedDragNotification> (*this); }, [this] { wheelDrag = nullptr; });
    setValue (snapValue (newValue, notDragging), juce::sendNotificationSync);
}

void ValueSlider::focusLost (FocusChangeType)
{
    wheelBurst.end();
    repaint();
}

void ValueSlider::enablementChanged()
{
    juce::Slider::enablementChanged();

    if (! isEnabled())
        wheelBurst.end();
}

void ValueSlider::resized()
{
    juce::Slider::resized();

    // A fader's thumb follows the mouse: a drag over the fader's length covers its whole range.
    if (getSliderStyle() == LinearVertical || getSliderStyle() == LinearHorizontal)
    {
        const auto length = isVertical() ? getHeight() : getWidth();
        setMouseDragSensitivity (juce::jmax (1, length - 2 * getLookAndFeel().getSliderThumbRadius (*this)));
    }
}

//==============================================================================
Knob::Knob (const juce::String& title, double defaultValue)
    : ValueSlider (RotaryHorizontalVerticalDrag, title, defaultValue)
{
}

namespace
{
    bool isSameRing (const std::optional<ModulationRange>& a, const std::optional<ModulationRange>& b)
    {
        if (a.has_value() != b.has_value())
            return false;

        return ! a.has_value()
               || (juce::approximatelyEqual (a->low, b->low) && juce::approximatelyEqual (a->high, b->high)
                   && juce::approximatelyEqual (a->now, b->now) && a->isOn == b->isOn);
    }
} // namespace

void Knob::setModulation (std::optional<ModulationRange> newModulation)
{
    if (! isSameRing (modulation, newModulation))
    {
        modulation = newModulation;
        repaint();
    }
}

void Knob::setCanShowOwnModulation (bool canShow)
{
    setOwnModulationLane (*this, canShow);
}

bool Knob::canShowOwnModulation() const
{
    return hasOwnModulationLane (*this);
}

void Knob::setOwnModulation (std::optional<ModulationRange> newModulation)
{
    // Only on a knob its editor marked as able to show it, whose lanes keep a place for it.
    jassert (! newModulation.has_value() || canShowOwnModulation());

    if (! isSameRing (ownModulation, newModulation))
    {
        ownModulation = newModulation;
        repaint();
    }
}

bool Knob::isOnRing (juce::Point<float> position) const
{
    // The ring's lane, as the knob's lanes put it (getKnobLanes()): from the middle of the gap between it and the value's arc
    // outward, so that a press on the arc turns the knob and one on the ring drags the ring.
    const auto lanes = getKnobLanes (getLocalBounds().toFloat(), canShowOwnModulation());
    return position.getDistanceFrom (lanes.centre) >= lanes.ringFrom;
}

void Knob::paint (juce::Graphics& g)
{
    ValueSlider::paint (g);

    if (! modulation.has_value() && ! ownModulation.has_value() && ! dropping && ! target)
        return;

    const auto& p = getPalette (*this);
    const auto lanes = getKnobLanes (getLocalBounds().toFloat(), canShowOwnModulation());
    const auto radius = lanes.ring;
    const auto centre = lanes.centre;
    const auto rotary = getRotaryParameters();
    const auto angleOf = [&rotary] (float proportion)
    { return rotary.startAngleRadians + juce::jlimit (0.0f, 1.0f, proportion) * (rotary.endAngleRadians - rotary.startAngleRadians); };

    // While a modulator is dragged that could modulate it: a faint ring all the way round; under the pointer, a full one, and
    // a wash on the inner disc, which leaves the value's arc its own colour.
    if (dropping || target)
    {
        if (dropping)
        {
            g.setColour (p.modulation.withAlpha (ModulationRing::dropWash));
            g.fillEllipse (juce::Rectangle<float> (lanes.disc * 2.0f, lanes.disc * 2.0f).withCentre (centre));
        }

        g.setColour (p.modulation.withMultipliedAlpha (dropping ? 1.0f : ModulationRing::targetAlpha));
        g.drawEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre),
                       dropping ? ModulationRing::dropWidth : ModulationRing::width);
    }

    // An arc of the modulation colour over a range at a radius, and while on a dot where the value is now.
    const auto drawRange = [&] (const ModulationRange& range, float at)
    {
        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, at, at, 0.0f, angleOf (range.low), angleOf (range.high), true);
        g.strokePath (arc, juce::PathStrokeType (ModulationRing::width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (range.isOn)
        {
            const auto now = centre.getPointOnCircumference (at, angleOf (range.now));
            g.fillEllipse (juce::Rectangle<float> (ModulationRing::dotSize, ModulationRing::dotSize).withCentre (now));
        }
    };

    // The device's own modulation, on the inner disc's rim: the same arc, solid (where it is says whose it is; dashes are the
    // mark of an empty slot). A compact knob draws it in the ring's lane, first, under its modulators'.
    if (ownModulation.has_value())
    {
        g.setColour (p.modulation);
        drawRange (*ownModulation, lanes.own);
    }

    // Its modulators', outermost; switched off: faint, where they would move it, with no dot.
    if (modulation.has_value())
    {
        g.setColour (p.modulation.withMultipliedAlpha (modulation->isOn ? 1.0f : ModulationRing::offAlpha));
        drawRange (*modulation, radius);
    }
}

bool Knob::keyPressed (const juce::KeyPress& key)
{
    // Escape during the ring's drag: the modulation's amount as it was, nothing to redo, as for the knob's own value.
    if (key == juce::KeyPress::escapeKey && draggingRing && ! ringCancelled)
    {
        ringCancelled = true;
        giveBackPointer();

        if (onModulationDragCancelled != nullptr)
            onModulationDragCancelled();

        return true;
    }

    return ValueSlider::keyPressed (key);
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    WheelBurst::endAll(); // before the ring's drag begins too

    // On the ring, a drag changes the modulation's amount; anywhere else, the knob's value.
    ringCancelled = false;
    draggingRing = ! e.mods.isPopupMenu() && modulation.has_value() && isOnRing (e.position) && onModulationDragStart != nullptr
                   && onModulationDragStart();

    if (! draggingRing)
    {
        ValueSlider::mouseDown (e);
        return;
    }

    fineDrag.start (e.position);
    giveBackPointer();
}

void Knob::mouseDrag (const juce::MouseEvent& e)
{
    if (! draggingRing)
    {
        ValueSlider::mouseDrag (e);
        return;
    }

    if (ringCancelled)
        return;

    if (isEnabled())
        dragPastEdges (e);

    const auto way = fineDrag.follow (e.position, e.mods.isShiftDown());
    const auto change = (e.mouseDownPosition.y - way.y) / (float) knobDragDistance;

    // Past an end of the amount's range, the way is brought back to it, so that the drag turned back changes it at once.
    if (onModulationDrag != nullptr)
        if (const auto made = onModulationDrag (change); ! juce::approximatelyEqual (made, change))
            fineDrag.setWay ({ way.x, e.mouseDownPosition.y - made * (float) knobDragDistance });
}

void Knob::mouseUp (const juce::MouseEvent& e)
{
    if (! draggingRing)
    {
        ValueSlider::mouseUp (e);
        return;
    }

    draggingRing = false;
    giveBackPointer();

    if (! ringCancelled && onModulationDragEnd != nullptr)
        onModulationDragEnd();

    ringCancelled = false;
}

void Knob::showModulatorTargets (std::optional<ModulatorID> modulator)
{
    // Every knob in every window: a modulator dragged reaches them all, a device's own window too.
    const std::function<void (juce::Component&)> visit = [&modulator, &visit] (juce::Component& component)
    {
        if (auto* knob = dynamic_cast<Knob*> (&component))
        {
            const auto isTarget = modulator.has_value() && knob->canAcceptModulator != nullptr && knob->canAcceptModulator (*modulator);

            if (isTarget != knob->target)
            {
                knob->target = isTarget;
                knob->repaint();
            }
        }

        for (auto* child : component.getChildren())
            visit (*child);
    };

    auto& desktop = juce::Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* window = desktop.getComponent (i))
            visit (*window);
}

bool Knob::isInterestedInDragSource (const SourceDetails& details)
{
    const auto modulator = readModulatorDrag (details.description);
    return modulator.has_value() && canAcceptModulator != nullptr && canAcceptModulator (*modulator);
}

void Knob::itemDragEnter (const SourceDetails&)
{
    dropping = true;
    repaint();
}

void Knob::itemDragExit (const SourceDetails&)
{
    dropping = false;
    repaint();
}

void Knob::itemDropped (const SourceDetails& details)
{
    dropping = false;
    repaint();

    if (const auto modulator = readModulatorDrag (details.description); modulator.has_value() && onModulatorDropped != nullptr)
        onModulatorDropped (*modulator);
}

//==============================================================================
namespace
{
    // What a slider writes of a value in a font, each digit as wide as the widest.
    int getValueWidth (juce::Slider& slider, double value, const juce::Font& font)
    {
        auto text = slider.getTextFromValue (value);

        for (const auto digit : juce::String ("123456789")) // not user text: digits, each written as the widest
            text = text.replaceCharacter (digit, '0');

        return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (font, text)));
    }
} // namespace

int getWidestValueWidth (juce::Slider& slider, const juce::Font& font)
{
    auto widest = 0;
    constexpr int steps = 16;

    for (int i = 0; i <= steps; ++i)
        widest = std::max (widest, getValueWidth (slider, slider.proportionOfLengthToValue ((double) i / steps), font));

    return widest;
}

ValueStrip::ValueStrip (const juce::String& title, double defaultValue)
    : Knob (title, defaultValue)
{
    // Its value is on it: nothing pops up as it is dragged or hovered.
    setPopupDisplayEnabled (false, false, nullptr);
    getValueObject().addListener (this);
    refreshValue();
}

ValueStrip::~ValueStrip()
{
    getValueObject().removeListener (this);
}

void ValueStrip::setCaption (const juce::String& newCaption)
{
    if (std::exchange (caption, newCaption) != newCaption)
        refreshValue();
}

juce::Font ValueStrip::getTextFont() const
{
    return juce::Font (juce::FontOptions (textSize));
}

int ValueStrip::getIconRoom() const
{
    return icon != nullptr ? juce::roundToInt (textSize) + Space::xs : 0;
}

void ValueStrip::setCaptionIcon (Icon newIcon, juce::Colour colour)
{
    icon = std::make_unique<TintedIcon> (newIcon);
    iconColour = colour;
    refreshValue();
}

void ValueStrip::setTextSize (float size)
{
    textSize = size;
    refreshValue();
}

void ValueStrip::setShownTextFrom (std::function<juce::String (double)> textFrom)
{
    shownTextFrom = std::move (textFrom);
    refreshValue();
}

int ValueStrip::getWidthFor (float captionScale, int valueWidth) const
{
    const auto captionWidth = juce::GlyphArrangement::getStringWidth (getTextFont(), caption) * captionScale;
    const auto named = caption.isNotEmpty() ? getIconRoom() + juce::roundToInt (std::ceil (captionWidth)) + Space::xs : 0;
    return named + valueWidth + 2 * (Space::xs + edge);
}

int ValueStrip::getLeastWidth()
{
    return getWidthFor (leastTextScale, getWidestValueWidth (*this, getTextFont()));
}

int ValueStrip::getLeastWidthAtDefault()
{
    return getWidthFor (leastTextScale, getValueWidth (*this, getDoubleClickReturnValue(), getTextFont()));
}

int ValueStrip::getPreferredWidth()
{
    return getWidthFor (1.0f, getWidestValueWidth (*this, getTextFont()));
}

void ValueStrip::refreshValue()
{
    const auto font = getTextFont();
    shownText = shownTextFrom != nullptr ? shownTextFrom (getValue()) : getTextFromValue (getValue());
    captionRoom = caption.isEmpty() ? 0.0f
                                    : std::max (0.0f, (float) (getWidth() - 2 * (Space::xs + edge) - Space::xs - getIconRoom())
                                                          - juce::GlyphArrangement::getStringWidth (font, shownText));
    captionShown =
        caption.isNotEmpty()
        && (icon != nullptr
            || juce::GlyphArrangement::getStringWidth (font, caption) * leastTextScale <= (float) juce::roundToInt (captionRoom));

    // Filled from its start, or from its middle where it goes both ways, to its value; its ends rounded where they are the
    // strip's. Nothing where the value is at its origin (0 dB in a range across it), whose line would strike its text.
    fill.clear();
    const auto box = getLocalBounds().toFloat().reduced (0.5f);
    const auto span = getRange();
    const auto bipolar = span.getStart() < 0.0 && span.getEnd() > 0.0;
    const auto at = (float) valueToProportionOfLength (getValue());
    const auto from = bipolar ? (float) valueToProportionOfLength (0.0) : 0.0f;
    const auto left = std::min (at, from), right = std::max (at, from);

    if (right - left > 0.0f && ! box.isEmpty())
    {
        const auto corner = getShapeCorner (*this, cornerRadius);
        const auto x = box.getX() + left * box.getWidth(), width = (right - left) * box.getWidth();
        const auto roundsLeft = left <= 0.0f, roundsRight = right >= 1.0f;
        fill.addRoundedRectangle (x, box.getY(), width, box.getHeight(), corner, corner, roundsLeft, roundsRight, roundsLeft, roundsRight);
    }

    repaint();
}

bool ValueStrip::isOnRing (juce::Point<float> position) const
{
    return position.y >= (float) getHeight() - ValueStripTint::lane;
}

void ValueStrip::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto box = getLocalBounds().toFloat().reduced (0.5f);
    const auto corner = getShapeCorner (*this, cornerRadius);
    const auto shown = isEnabled() ? 1.0f : SwitchTint::partOff;

    g.setColour (p.surface);
    g.fillRoundedRectangle (box, corner);
    g.setColour (findColour (juce::Slider::rotarySliderFillColourId, true).withMultipliedAlpha (ValueStripTint::fill * shown));
    g.fillPath (fill);

    // A modulation's range as a line across it at a height, and while on a dot where the value is now.
    const auto line = box.reduced (ValueStripTint::lineInset, 0.0f);
    const auto xOf = [&line] (float proportion) { return line.getX() + juce::jlimit (0.0f, 1.0f, proportion) * line.getWidth(); };
    const auto drawRange = [&g, &xOf] (const ModulationRange& range, float y)
    {
        g.drawLine (xOf (range.low), y, xOf (range.high), y, ModulationRing::width);

        if (range.isOn)
            g.fillEllipse (juce::Rectangle<float> (ModulationRing::dotSize, ModulationRing::dotSize).withCentre ({ xOf (range.now), y }));
    };

    // The device's own modulation (the Synth's matrix) along its top, solid: where it is says whose it is, as on a knob,
    // whose inner rim holds it.
    if (const auto& own = getOwnModulation(); own.has_value())
    {
        g.setColour (p.modulation);
        drawRange (*own, box.getY() + ValueStripTint::lineInset);
    }

    // Its modulators' range along its foot, where a press drags it; switched off, faint.
    if (const auto& range = getModulation(); range.has_value())
    {
        g.setColour (p.modulation.withMultipliedAlpha (range->isOn ? 1.0f : ModulationRing::offAlpha));
        drawRange (*range, box.getBottom() - ValueStripTint::lineInset);
    }

    // Its border: lit while it has the keyboard's focus or a modulator it could take is held over it, a modulator dragged
    // anywhere it could take showing faint, brighter under the pointer.
    const auto held = isDropTarget();
    const auto border = held                     ? p.modulation
                        : isModulatorTarget()    ? p.modulation.withMultipliedAlpha (ModulationRing::targetAlpha)
                        : isDrawnFocused (*this) ? p.focus
                                                 : (isMouseOverOrDragging() && isEnabled() ? p.textMuted : p.controlBorder);
    g.setColour (border);
    g.drawRoundedRectangle (box, corner, held ? ModulationRing::dropWidth : (float) edge);

    // Its value in the middle, or its name at its left and its value at its right, the name squeezed a little where the two
    // are long, and left out where it would be squeezed further.
    const auto text = getLocalBounds().reduced (Space::xs + edge, 0);
    g.setFont (getTextFont());

    if (captionShown && icon != nullptr)
    {
        icon->draw (g, text.toFloat().withWidth (textSize).withSizeKeepingCentre (textSize, textSize),
                    iconColour.withMultipliedAlpha (shown));
        g.setColour (p.text.withMultipliedAlpha (shown));
        g.drawText (caption, text.withTrimmedLeft (getIconRoom()).withWidth (juce::roundToInt (captionRoom)),
                    juce::Justification::centredLeft, true);
    }
    else if (captionShown)
    {
        g.setColour (p.textMuted.withMultipliedAlpha (shown));
        g.drawFittedText (caption, text.withWidth (juce::roundToInt (captionRoom)), juce::Justification::centredLeft, 1, leastTextScale);
    }

    g.setColour (p.text.withMultipliedAlpha (shown));
    g.drawFittedText (shownText, text, captionShown ? juce::Justification::centredRight : juce::Justification::centred, 1, leastTextScale);
}

void ValueStrip::resized()
{
    Knob::resized();
    refreshValue();
}

void ValueStrip::lookAndFeelChanged()
{
    Knob::lookAndFeelChanged();
    refreshValue();
}

void ValueStrip::valueChanged()
{
    Knob::valueChanged();
    refreshValue();
}

void ValueStrip::valueChanged (juce::Value&)
{
    refreshValue();
}

void ValueStrip::mouseEnter (const juce::MouseEvent& e)
{
    Knob::mouseEnter (e);
    repaint();
}

void ValueStrip::mouseExit (const juce::MouseEvent& e)
{
    Knob::mouseExit (e);
    repaint();
}

Fader::Fader (Direction direction, const juce::String& title, double defaultValue)
    : ValueSlider (direction == Direction::vertical ? LinearVertical : LinearHorizontal, title, defaultValue)
{
    setSliderSnapsToMousePosition (false);
}

//==============================================================================
FaderScale::FaderScale (const Fader& f, Marks whichMarks)
    : fader (f),
      marks (whichMarks)
{
    setInterceptsMouseClicks (false, false);
    setAccessible (false); // screen readers read the fader's value
}

void FaderScale::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto right = (float) getWidth();
    const auto unityTick = isOverMeter (fader) ? MeterFaderTint::unityMark : FaderScaleTint::unityTick;
    const auto textRight = right - (float) unityTick - (isOverMeter (fader) ? 1.0f : (float) FaderScaleTint::gap);
    g.setFont (juce::FontOptions (FaderScaleTint::textSize));

    // Each level where the fader's thumb is at it: a tick towards the fader, on the pixel row there so that it is sharp, and
    // its number.
    const auto mark = [&] (double position, const juce::String& text, bool unity)
    {
        const auto y = std::floor (getLocalPoint (&fader, juce::Point<float> (0.0f, fader.getPositionOfValue (position))).y);
        const auto tick = (float) (unity ? unityTick : FaderScaleTint::tick);
        g.setColour (unity ? p.text : p.textMuted);
        g.fillRect (juce::Rectangle<float> (right - tick, y, tick, 1.0f));

        if (marks == Marks::alone)
            return;

        g.drawText (text, juce::Rectangle<float> (0.0f, y - FaderScaleTint::textSize, textRight, 2.0f * FaderScaleTint::textSize),
                    juce::Justification::centredRight, false);
    };

    for (const auto decibels : FaderScaleTint::marks)
        mark (decibelsToFaderPosition (decibels), (decibels > 0.0f ? "+" : "") + juce::String (juce::roundToInt (decibels)),
              juce::exactlyEqual (decibels, 0.0f));

    if (marks == Marks::numbered)
        mark (0.0, words::controls::faderScale::silence, false); // silence, at the bottom
}

//==============================================================================
MeterFader::MeterFader (const juce::String& volumeTitle, const juce::String& levelTitle, double defaultValue, FaderScale::Marks marks)
    : fader (Fader::Direction::vertical, volumeTitle, defaultValue),
      meter (levelTitle, fader),
      scale (fader, marks)
{
    setOverMeter (fader);

    // The fader over the rest, which it takes the mouse for.
    for (auto* c : std::initializer_list<juce::Component*> { &scale, &meter, &fader })
        addAndMakeVisible (c);

    fader.addListener (this);
}

void MeterFader::tellHeld (std::optional<float> thumbY)
{
    heldAt = thumbY;

    if (onHeld != nullptr)
        onHeld (heldAt);
}

void MeterFader::update()
{
    if (heldAt.has_value() && ! juce::approximatelyEqual (*heldAt, getThumbY()))
        tellHeld (getThumbY());
}

void MeterFader::sliderValueChanged (juce::Slider*)
{
    if (onMoved != nullptr)
        onMoved();

    if (heldAt.has_value())
        tellHeld (getThumbY());
}

void MeterFader::sliderDragStarted (juce::Slider*)
{
    tellHeld (getThumbY());
}

void MeterFader::sliderDragEnded (juce::Slider*)
{
    tellHeld (std::nullopt);
}

void MeterFader::resized()
{
    // The bar in the middle of the fader's column, at the right, the marks beside it, under the thumb's width.
    const auto column = getLocalBounds().removeFromRight (MeterFaderTint::width);
    fader.setBounds (column);
    meter.setBounds (column.withSizeKeepingCentre (MeterFaderTint::bar, column.getHeight()));
    scale.setBounds (getLocalBounds().withRight (meter.getX() - 1));
}

//==============================================================================
namespace
{
    // What screen readers read and set for a number field: its value with its units, stepped as the arrow keys step it
    // (JUCE's keys take the step from here).
    class NumberFieldAccessibility : public juce::AccessibilityHandler
    {
    public:
        explicit NumberFieldAccessibility (NumberField& field)
            : juce::AccessibilityHandler (field, juce::AccessibilityRole::slider, juce::AccessibilityActions {},
                                          juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (field) })
        {
        }

    private:
        struct Value : public juce::AccessibilityValueInterface
        {
            explicit Value (NumberField& f)
                : field (f)
            {
            }

            bool isReadOnly() const override { return ! field.isEnabled(); }
            double getCurrentValue() const override { return field.getValue(); }
            juce::String getCurrentValueAsString() const override { return field.getTextFromValue (field.getValue()); }
            void setValue (double newValue) override { field.setValue (newValue, juce::sendNotificationSync); }
            void setValueAsString (const juce::String& text) override { setValue (field.getValueFromText (text)); }
            AccessibleValueRange getRange() const override { return { { field.getMinimum(), field.getMaximum() }, field.getStep() }; }

            NumberField& field;
        };
    };
} // namespace

NumberField::NumberField (const juce::String& title, double minimum, double maximum, double stepToUse, double defaultValue)
    : ValueSlider (LinearBarVertical, title, defaultValue),
      step (stepToUse)
{
    // The text box covers a bar slider, and a click on it without a drag types in it.
    setTextBoxStyle (TextBoxLeft, false, 0, 0);
    setRange (minimum, maximum, step / 100.0);
    setValue (defaultValue, juce::dontSendNotification);
    setSliderSnapsToMousePosition (false);
    setMouseDragSensitivity (juce::roundToInt ((maximum - minimum) / step) * pixelsPerStep);
    setDoubleClickReturnValue (false, defaultValue); // a click types instead
    setPopupDisplayEnabled (false, false, nullptr);  // the field shows its value itself
}

void NumberField::setStep (double newStep)
{
    if (newStep <= 0.0 || juce::exactlyEqual (newStep, step))
        return;

    step = newStep;
    setRange (getMinimum(), getMaximum(), step / 100.0);
    setMouseDragSensitivity (juce::roundToInt ((getMaximum() - getMinimum()) / step) * pixelsPerStep);
}

double NumberField::snapValue (double attemptedValue, DragMode dragMode)
{
    if (dragMode == notDragging)
        return attemptedValue; // typed, or stepped by a key or the wheel

    const auto steps = std::round ((attemptedValue - getMinimum()) / step);
    return juce::jlimit (getMinimum(), getMaximum(), getMinimum() + steps * step);
}

void NumberField::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (wheelNeedsFocus && ! hasKeyboardFocus (true))
    {
        juce::Component::mouseWheelMove (e, wheel); // to the list around it. NOLINT(bugprone-parent-virtual-call)
        return;
    }

    if (! isEnabled() || e.mods.isAnyMouseButtonDown())
        return;

    if (! WheelLatch::mayTake (*this, e, wheel))
    {
        juce::Component::mouseWheelMove (e, wheel); // a turn begun elsewhere. NOLINT(bugprone-parent-virtual-call)
        return;
    }

    // A step a notch, from a mouse wheel's notches or a trackpad's smaller movements added up.
    const auto amount = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? -wheel.deltaX : wheel.deltaY;
    wheelNotches += (wheel.isReversed ? -amount : amount) / wheelNotch;
    const auto steps = (int) wheelNotches;
    wheelNotches -= steps;

    if (steps != 0)
        setValue (juce::jlimit (getMinimum(), getMaximum(), getValue() + steps * step), juce::sendNotificationSync);
}

bool NumberField::keyPressed (const juce::KeyPress& key)
{
    const auto steps = (key == juce::KeyPress::upKey || key == juce::KeyPress::rightKey)    ? 1
                       : (key == juce::KeyPress::downKey || key == juce::KeyPress::leftKey) ? -1
                                                                                            : 0;

    if (steps == 0 || key.getModifiers().isAnyModifierKeyDown())
        return ValueSlider::keyPressed (key); // a number typed opens its text box with it

    setValue (juce::jlimit (getMinimum(), getMaximum(), getValue() + steps * step), juce::sendNotificationSync);
    return true;
}

std::unique_ptr<juce::AccessibilityHandler> NumberField::createAccessibilityHandler()
{
    return std::make_unique<NumberFieldAccessibility> (*this);
}

void showAsDecibels (juce::Slider& slider)
{
    // A fader's position, whatever it controls: a slider left with JUCE's range (0 to 10) put 0 dB a tenth of the way along
    // (the browser's preview volume's did, until 2026-11-07).
    slider.setRange (0.0, 1.0);
    slider.textFromValueFunction = [] (double position) { return formatDecibels (faderPositionToDecibels ((float) position)); };
    slider.valueFromTextFunction = [&slider] (const juce::String& text)
    {
        if (const auto dB = parseDecibels (text))
            return (double) decibelsToFaderPosition ((float) *dB);

        return slider.getValue();
    };
}

void showAsPan (juce::Slider& slider)
{
    slider.textFromValueFunction = [] (double pan) { return formatPan (pan); };
    slider.valueFromTextFunction = [&slider] (const juce::String& text) { return parsePan (text).value_or (slider.getValue()); };
}

void showAsParameter (juce::Slider& slider, const devices::ParameterInfo& parameter)
{
    slider.textFromValueFunction = [parameter] (double value) { return formatParameterValue (parameter, (float) value); };
    slider.valueFromTextFunction = [parameter, &slider] (const juce::String& text)
    { return (double) parseParameterValue (parameter, text).value_or ((float) slider.getValue()); };

    // A pitch a little off is wrong: dragged, it moves in whole semitones (as Live's Transpose and Serum's Semi do), and in
    // fine steps between them with Shift.
    if (auto* valueSlider = dynamic_cast<ValueSlider*> (&slider))
        valueSlider->setDragStep (parameter.unit == devices::Unit::semitones && ! parameter.step.has_value() ? 1.0 : 0.0);
}

void showAsLoudness (juce::Slider& slider)
{
    slider.textFromValueFunction = [] (double lufs) { return formatLoudness (lufs); };
    slider.valueFromTextFunction = [&slider] (const juce::String& text) { return parseLoudness (text).value_or (slider.getValue()); };
    slider.updateText();
}

void showAsTruePeak (juce::Slider& slider)
{
    slider.textFromValueFunction = [] (double dBTP) { return formatTruePeak (dBTP); };
    slider.valueFromTextFunction = [&slider] (const juce::String& text) { return parseTruePeak (text).value_or (slider.getValue()); };
    slider.updateText();
}

void setPrimary (juce::TextButton& button, bool primary)
{
    setThemeColour (button, juce::TextButton::buttonColourId, primary ? &Palette::accent : &Palette::surfaceRaised);
    setThemeColour (button, juce::TextButton::textColourOffId, primary ? &Palette::textOnAccent : &Palette::text);
}

//==============================================================================
ParameterAttachment::ParameterAttachment (juce::Slider& s)
    : slider (s)
{
    slider.setEnabled (false);
    slider.onDragStart = [this] { handle.beginGesture(); };
    slider.onDragEnd = [this] { handle.endGesture(); };

    // During a drag it moves the gesture's value; a key press or a double-click is a step of its own.
    slider.onValueChange = [this] { handle.setValue ((float) slider.getValue()); };

    // A right-click offers to automate the parameter, or modulate it (docs/design.md, section 10); Escape during a drag
    // takes back its undo step, leaving nothing to redo.
    if (auto* valueSlider = dynamic_cast<ValueSlider*> (&slider))
    {
        valueSlider->onContextMenu = [this] { showMenu(); };
        valueSlider->onDragCancelled = [this] { handle.cancelGesture(); };
    }

    // A knob's ring changes the amount of its first modulation, and a modulator dropped on it modulates it.
    if (auto* knob = dynamic_cast<Knob*> (&slider))
    {
        knob->onModulationDragStart = [this]
        {
            const auto modulations = getModulations (handle);
            modulationDrag = modulations.empty() ? nullptr : beginModulationDrag (handle, modulations.front().modulator);
            return modulationDrag != nullptr;
        };

        knob->onModulationDrag = [this] (float change)
        {
            if (modulationDrag == nullptr)
                return 0.0f;

            // An amount is kept from -1 to 1 (ModulationDrag::setAmount()).
            const auto start = modulationDrag->getStartAmount();
            const auto amount = juce::jlimit (-1.0f, 1.0f, start + change);
            modulationDrag->setAmount (amount);
            return amount - start;
        };

        knob->onModulationDragEnd = [this] { modulationDrag = nullptr; };

        // Escape: the amount as it was, leaving nothing to redo.
        knob->onModulationDragCancelled = [this]
        {
            if (modulationDrag != nullptr)
                modulationDrag->cancel();

            modulationDrag = nullptr;
            update();
        };

        knob->canAcceptModulator = [this] (ModulatorID id)
        {
            const auto modulators = getModulatorsFor (handle);
            return std::any_of (modulators.begin(), modulators.end(), [id] (const ModulatorInfo& m) { return m.id == id; });
        };

        // One that modulates it already keeps its amount.
        knob->onModulatorDropped = [this] (ModulatorID id)
        {
            const auto modulations = getModulations (handle);

            if (std::none_of (modulations.begin(), modulations.end(), [id] (const Modulation& m) { return m.modulator == id; }))
                modulate (handle, id, defaultModulationAmount);
        };
    }
}

void ParameterAttachment::showMenu()
{
    if (auto menu = getMenu(); menu.getNumItems() > 0)
        menu.showMenuAsync (getContextMenuOptions (slider));
}

juce::PopupMenu ParameterAttachment::getMenu()
{
    // A value typed, as FL Studio's Type in value: the slider's field, over it.
    return makeParameterMenu (handle, slider,
                              [safeSlider = juce::Component::SafePointer<juce::Slider> (&slider)]
                              {
                                  if (auto* valueSlider = dynamic_cast<ValueSlider*> (safeSlider.getComponent()))
                                      valueSlider->showValueField();
                              });
}

juce::PopupMenu makeParameterMenu (ParameterHandle& handle, juce::Component& control, std::function<void()> typeValue)
{
    juce::PopupMenu menu;

    if (! handle.isValid())
        return menu;

    // The control and the handle go together; the menu's choices come later, when either may be gone.
    const juce::Component::SafePointer<juce::Component> safeControl (&control);
    auto* const target = &handle;
    const auto act = [safeControl, target] (std::function<void (ParameterHandle&)> action)
    {
        return [safeControl, target, chosen = std::move (action)]
        {
            if (safeControl != nullptr)
                chosen (*target);
        };
    };

    if (const auto name = handle.getName(); name.isNotEmpty())
        menu.addSectionHeader (name);

    const auto canType = typeValue != nullptr;

    if (canType)
        menu.addItem (words::controls::menu::typeAValue,
                      [safeControl, typed = std::move (typeValue)]
                      {
                          if (safeControl != nullptr)
                              typed();
                      });

    // Nothing to automate or modulate of a parameter that isn't there.
    if (! handle.exists())
        return menu;

    // A device's parameter and a macro's value can be automated; a modulator's parameter, in its editor, can't yet.
    const auto canAutomate = handle.getRef().isValid();

    if (canType)
        menu.addSeparator();

    menu.addItem (words::controls::menu::automate, canAutomate, false, act ([] (ParameterHandle& h) { showAutomationLane (h); }));
    menu.addItem (words::controls::menu::deleteAutomation, isAutomated (handle), false,
                  act ([] (ParameterHandle& h) { deleteAutomation (h); }));

    // MIDI learn (model/midi/MidiLinkModel.h): the next knob or fader moved on a MIDI controller turns it; and its link removed.
    if (canLearnMidi (handle))
    {
        if (isLearningMidi (handle))
            menu.addItem (words::controls::menu::cancelMidiLearn, act ([] (ParameterHandle& h) { cancelMidiLearn (h); }));
        else
            menu.addItem (words::controls::menu::midiLearn, act ([] (ParameterHandle& h) { startMidiLearn (h); }));

        if (const auto link = getMidiLink (handle))
            menu.addItem (words::controls::menu::removeMidiLink (describeMidiController (*link)),
                          act ([] (ParameterHandle& h) { removeMidiLink (h); }));
    }

    // Modulation (docs/design.md, section 10): the modulators of its track, ticked while they modulate it (choosing one
    // adds or takes away its modulation), and a new one of each kind; greyed for a macro or a modulator, which nothing
    // modulates.
    juce::PopupMenu modulateMenu;
    const auto modulations = getModulations (handle);

    for (const auto& modulator : getModulatorsFor (handle))
    {
        const auto id = modulator.id;
        const auto on = std::any_of (modulations.begin(), modulations.end(), [id] (const Modulation& m) { return m.modulator == id; });
        modulateMenu.addItem (juce::PopupMenu::Item (modulator.name)
                                  .setTicked (on)
                                  .setAction (act (
                                      [id, on] (ParameterHandle& h)
                                      {
                                          if (on)
                                              removeModulation (h, id);
                                          else
                                              modulate (h, id, defaultModulationAmount);
                                      })));
    }

    if (modulateMenu.getNumItems() > 0)
        modulateMenu.addSeparator();

    for (const auto type : allModulatorTypes)
        modulateMenu.addItem (words::controls::menu::newModulator (getModulatorTypeName (type)),
                              act ([type] (ParameterHandle& h) { modulateWithNew (h, type, defaultModulationAmount); }));

    menu.addSubMenu (words::controls::menu::modulate, modulateMenu, canBeModulated (handle));
    return menu;
}

juce::PopupMenu makeParametersMenu (const std::vector<std::pair<juce::String, ParameterHandle*>>& parameters, juce::Component& control)
{
    juce::PopupMenu menu;

    for (const auto& [name, handle] : parameters)
        if (handle != nullptr)
            if (auto submenu = makeParameterMenu (*handle, control); submenu.getNumItems() > 0)
                menu.addSubMenu (name, submenu);

    return menu;
}

void ParameterAttachment::setParameter (ParameterHandle newHandle)
{
    if (handle.refersToSameParameter (newHandle))
    {
        update();
        return;
    }

    // A burst of the wheel on the old one ends with it.
    if (auto* valueSlider = dynamic_cast<ValueSlider*> (&slider))
        valueSlider->endWheelBurst();

    // Without a parameter while the range changes, so that a value the slider clamps reaches none.
    handle = ParameterHandle();
    showRange (newHandle);
    handle = std::move (newHandle);
    update();
}

void ParameterAttachment::showDeviceText()
{
    if (const auto info = getInfoForText (handle))
    {
        showAsParameter (slider, *info);

        if (auto* valueSlider = dynamic_cast<ValueSlider*> (&slider))
            valueSlider->readTypedText = nullptr;
    }
    else
    {
        // A plug-in's as it writes and reads them, asked of its helper without waiting (known bug 166): its text shown again
        // once it has come, and a value typed set once the plug-in has read it.
        slider.textFromValueFunction = [this] (double value)
        {
            return handle.getText ((float) value,
                                   [safeSlider = juce::Component::SafePointer<juce::Slider> (&slider)]
                                   {
                                       if (safeSlider != nullptr)
                                           safeSlider->updateText();
                                   });
        };
        slider.valueFromTextFunction = [this] (const juce::String& text)
        { return (double) handle.readText (text).value_or ((float) slider.getValue()); };

        if (auto* valueSlider = dynamic_cast<ValueSlider*> (&slider))
            valueSlider->readTypedText = [this] (const juce::String& text, std::function<void (std::optional<double>)> set)
            {
                readTypedValue (slider, handle, text, [set = std::move (set)] (std::optional<float> value)
                                { set (value.has_value() ? std::optional ((double) *value) : std::nullopt); });
            };
    }

    slider.updateText();
}

void ParameterAttachment::showRange (const ParameterHandle& shown)
{
    if (! shown.isValid())
        return;

    const auto range = shown.getRange();
    const auto info = shown.getInfo();

    // A frequency's knob is logarithmic, as many octaves in each part of its travel: its range's own mapping, which JUCE's
    // slider takes as functions (devices::getRange()).
    if (info.has_value() && info->scale == devices::Scale::logarithmic)
        slider.setNormalisableRange ({ range.start, range.end, [range] (double, double, double position)
                                       { return (double) range.convertFrom0to1 ((float) position); },
                                       [range] (double, double, double value) { return (double) range.convertTo0to1 ((float) value); } });
    else
        slider.setNormalisableRange ({ range.start, range.end, range.interval, range.skew });

    if (const auto defaultValue = shown.getDefaultValue())
        slider.setDoubleClickReturnValue (true, *defaultValue);
}

void ParameterAttachment::update()
{
    slider.setEnabled (handle.isValid());

    // A knob shows its value without modulation, and its ring the modulation; a fader shows where the sound is.
    auto* knob = dynamic_cast<Knob*> (&slider);
    const auto modulation = knob != nullptr ? getModulationRange (handle) : std::nullopt;

    if (handle.isValid() && ! handle.isInGesture())
        slider.setValue (modulation.has_value() ? handle.getBaseValue() : handle.getValue(), juce::dontSendNotification);

    if (knob != nullptr)
        knob->setModulation (modulation);
}

//==============================================================================
namespace
{
    // Every control that shows a parameter's menu at a right-click, for ParameterMenuClicks::getMenuOf(). Message thread.
    std::vector<ParameterMenuClicks*>& getMenuClicks()
    {
        static std::vector<ParameterMenuClicks*> all;
        return all;
    }
} // namespace

ParameterMenuClicks::ParameterMenuClicks (juce::Component& c, ParameterHandle& h)
    : ParameterMenuClicks (c, [&c, &h] { return makeParameterMenu (h, c); })
{
}

ParameterMenuClicks::ParameterMenuClicks (juce::Component& c, std::function<juce::PopupMenu()> menu)
    : control (c),
      listenedTo (&c),
      makeMenu (std::move (menu))
{
    control.addMouseListener (this, true);
    getMenuClicks().push_back (this);
}

ParameterMenuClicks::~ParameterMenuClicks()
{
    std::erase (getMenuClicks(), this);

    if (listenedTo != nullptr)
        listenedTo->removeMouseListener (this);
}

juce::PopupMenu ParameterMenuClicks::getMenuOf (const juce::Component& component)
{
    for (const auto* at = &component; at != nullptr; at = at->getParentComponent())
        for (auto* clicks : getMenuClicks())
            if (&clicks->control == at)
                return clicks->getMenu();

    return {};
}

void ParameterMenuClicks::mouseDown (const juce::MouseEvent& e)
{
    // Heard after the control's own press (JUCE's listeners hear it after the component), and before the click its release
    // makes, which isMenuClick() then tells its owner to leave alone.
    menuPress = e.mods.isPopupMenu();

    if (! menuPress || ! control.isEnabled())
        return;

    if (auto menu = getMenu(); menu.getNumItems() > 0)
        menu.showMenuAsync (getContextMenuOptions (*e.eventComponent, e));
}

void ParameterMenuClicks::mouseUp (const juce::MouseEvent&)
{
    menuPress = false; // after the control's own release, and the click it made
}

//==============================================================================
ChoiceAttachment::ChoiceAttachment (juce::ComboBox& b)
    : box (b)
{
    box.setEnabled (false);
    box.onChange = [this]
    {
        WheelBurst::endAll(); // a choice made is a step of its own

        if (handle.isValid() && box.getSelectedItemIndex() >= 0)
            handle.setValue (minimum + (float) box.getSelectedItemIndex());
    };
}

void ChoiceAttachment::setParameter (ParameterHandle newHandle)
{
    handle = ParameterHandle(); // without a parameter while the items change
    box.clear (juce::dontSendNotification);
    minimum = 0.0f;

    if (const auto info = newHandle.getInfo())
    {
        minimum = info->minimum;

        for (size_t i = 0; i < info->choices.size(); ++i)
            box.addItem (phazite::toString (info->choices[i]), (int) i + 1);
    }

    handle = std::move (newHandle);
    update();
}

void ChoiceAttachment::update()
{
    box.setEnabled (handle.isValid());

    if (handle.isValid())
        box.setSelectedItemIndex (devices::choice<int> (handle.getValue() - minimum), juce::dontSendNotification);
}

//==============================================================================
ToggleAttachment::ToggleAttachment (juce::Button& b)
    : button (b)
{
    button.setEnabled (false);
    button.setClickingTogglesState (true);
    button.onClick = [this]
    {
        // A right-click's, which showed the menu: the switch as it was.
        if (menuClicks.isMenuClick())
        {
            update();
            return;
        }

        WheelBurst::endAll(); // a switch flipped is a step of its own

        // Switched from what it was without its modulation (a lane's value included), as a modulated knob moves that.
        if (handle.isValid())
            handle.setValue (devices::isOn (handle.getBaseValue()) ? 0.0f : 1.0f);

        update();

        if (onSwitched != nullptr)
            onSwitched();
    };
}

void ToggleAttachment::setParameter (ParameterHandle newHandle)
{
    handle = std::move (newHandle);
    update();
}

void ToggleAttachment::update()
{
    button.setEnabled (handle.isValid());

    if (handle.isValid())
        button.setToggleState (devices::isOn (handle.getValue()), juce::dontSendNotification);
}

//==============================================================================
LevelMeter::LevelMeter (const juce::String& title)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)) // the component, not a Display to copy
{
    setTitle (title);
    setDescription (words::controls::levelMeter::description);
    levels.fill ((float) silenceDb);
    peaks.fill ((float) silenceDb);
    shownLevels = levels;
    shownPeaks = peaks;
}

LevelMeter::LevelMeter (const juce::String& title, const Fader& besideFader)
    : LevelMeter (title)
{
    fader = &besideFader;
}

LevelMeter::~LevelMeter() = default;

void LevelMeter::setSource (LevelSource newSource)
{
    source = std::move (newSource);
}

void LevelMeter::shownAgain()
{
    // Neither the loudest that came while nobody looked, nor falling from where the bars were as they went.
    for (int ch = 0; ch < numChannels; ++ch)
        juce::ignoreUnused (source.getAndClearLevel (ch));

    levels.fill ((float) silenceDb);
    peaks.fill ((float) silenceDb);
}

void LevelMeter::tick()
{
    source.refresh();
    const bool hasSource = source.isMeasuring();
    const bool mono = hasSource && source.getNumChannels() == 1;
    const auto now = devices::Clock::getMillisecondCounter();

    for (size_t ch = 0; ch < (size_t) numChannels; ++ch)
    {
        // Rises at once, falls steadily; a mono source shows on both bars. The peak holds for a second, unless a higher
        // one comes.
        const auto measured = hasSource ? source.getAndClearLevel (mono ? 0 : (int) ch) : (float) silenceDb;
        levels[ch] = juce::jmax (measured, levels[ch] - meterFallDbPerTick, (float) silenceDb);

        if (levels[ch] > peaks[ch] || now - peakTimes[ch] > peakHoldMs)
        {
            peaks[ch] = levels[ch];
            peakTimes[ch] = now;
        }
    }

    // Only what moves what is drawn repaints: levels below the meter's range all look the same, so a silent meter, or
    // one that holds still, repaints nothing (docs/archive/performance-audit.md, section 8).
    const auto moves = [] (float value, float drawn)
    {
        return std::abs (juce::jmax (value, minDb) - juce::jmax (drawn, minDb)) > meterMoveDb || (value > minDb) != (drawn > minDb)
               || (value > 0.0f) != (drawn > 0.0f);
    };

    for (size_t ch = 0; ch < (size_t) numChannels; ++ch)
    {
        if (moves (levels[ch], shownLevels[ch]) || moves (peaks[ch], shownPeaks[ch]))
        {
            shownLevels = levels;
            shownPeaks = peaks;
            repaint();
            return;
        }
    }
}

void LevelMeter::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    auto area = getLocalBounds().toFloat();

    // A field's well (ui/theme/Materials.h), in the control border, as a field is: in the light theme its trough is all but
    // the surface's white, and a silent meter showed nothing (the top bar's master meter).
    drawField (g, getLook (*this), p,
               { .kind = FieldKind::meter,
                 .shape = MaterialShape::rounded (area, cornerRadius),
                 .bounds = area,
                 .fill = p.background,
                 .edge = p.controlBorder });

    const bool vertical = getHeight() > getWidth();
    area.reduce (1.0f, 1.0f);
    const auto gap = 1.0f;
    const auto barThickness = ((vertical ? area.getWidth() : area.getHeight()) - gap) / numChannels;

    // How far up a bar a level reaches, from 0 to 1. Beside a fader, the bars run along its travel, from where its thumb is
    // at silence to where it is at its top, and a level reaches its position there; else -60 to +6 dB spread evenly.
    const auto* besideFader = vertical ? fader : nullptr;

    if (besideFader != nullptr)
    {
        const auto thumbY = [this, besideFader] (double position)
        { return getLocalPoint (besideFader, juce::Point<float> (0.0f, (float) besideFader->getPositionOfValue (position))).y; };

        area = area.withTop (std::max (area.getY(), thumbY (1.0))).withBottom (std::min (area.getBottom(), thumbY (0.0)));
    }

    const auto toProportion = [besideFader] (float dB)
    {
        if (besideFader != nullptr)
            return dB > minDb ? juce::jlimit (0.0f, 1.0f, decibelsToFaderPosition (dB)) : 0.0f;

        return juce::jlimit (0.0f, 1.0f, (dB - minDb) / (maxDb - minDb));
    };

    const auto zeroDb = toProportion (0.0f);

    for (size_t ch = 0; ch < (size_t) numChannels; ++ch)
    {
        auto bar = vertical ? area.withWidth (barThickness).withX (area.getX() + (float) ch * (barThickness + gap))
                            : area.withHeight (barThickness).withY (area.getY() + (float) ch * (barThickness + gap));

        const auto length = vertical ? bar.getHeight() : bar.getWidth();
        const auto level = toProportion (shownLevels[ch]);

        // The bar up to the level: the accent, then the danger color above 0 dB.
        const auto drawSegment = [&] (float from, float to, juce::Colour colour)
        {
            if (to <= from)
                return;

            g.setColour (colour);
            g.fillRect (vertical ? juce::Rectangle<float> (bar.getX(), bar.getBottom() - to * length, bar.getWidth(), (to - from) * length)
                                 : juce::Rectangle<float> (bar.getX() + from * length, bar.getY(), (to - from) * length, bar.getHeight()));
        };

        drawSegment (0.0f, juce::jmin (level, zeroDb), p.accent);
        drawSegment (zeroDb, level, p.danger);

        // The recent peak, as a line.
        if (shownPeaks[ch] > minDb)
        {
            const auto peak = toProportion (shownPeaks[ch]);
            g.setColour (shownPeaks[ch] > 0.0f ? p.danger : p.text);

            if (vertical)
                g.fillRect (bar.getX(), bar.getBottom() - peak * length - 1.0f, bar.getWidth(), 2.0f);
            else
                g.fillRect (bar.getX() + peak * length - 1.0f, bar.getY(), 2.0f, bar.getHeight());
        }
    }
}

std::optional<float> LevelMeter::getHighest() const
{
    const auto level = source.getHighestLevel();
    return level > minDb ? std::optional (level) : std::nullopt;
}

juce::String LevelMeter::getLevelText() const
{
    return formatDecibels (juce::jmax (shownPeaks[0], shownPeaks[1]));
}

std::unique_ptr<juce::AccessibilityHandler> LevelMeter::createAccessibilityHandler()
{
    // Screen readers read the meter as a value that can't be changed: its recent peak.
    class Value final : public juce::AccessibilityTextValueInterface
    {
    public:
        explicit Value (const LevelMeter& m)
            : meter (m)
        {
        }

        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return meter.getLevelText(); }
        void setValueAsString (const juce::String&) override {}

    private:
        const LevelMeter& meter;
    };

    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::progressBar, juce::AccessibilityActions(),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}

//==============================================================================
ValueMeter::ValueMeter (const juce::String& title, float lowestValue, float highestValue, Fill direction)
    : lowest (lowestValue),
      highest (highestValue),
      fill (direction),
      value (lowestValue)
{
    setTitle (title);
}

void ValueMeter::update (float reached)
{
    const auto shown = juce::jlimit (lowest, highest, std::max (reached, value - fallPerUpdate));

    if (! juce::exactlyEqual (shown, value))
    {
        value = shown;
        repaint();
    }
}

void ValueMeter::reset()
{
    if (! juce::exactlyEqual (value, lowest))
    {
        value = lowest;
        repaint();
    }
}

void ValueMeter::setMark (std::optional<float> newMark)
{
    const auto same = newMark.has_value() == mark.has_value() && (! mark.has_value() || juce::exactlyEqual (*newMark, *mark));

    if (! same)
    {
        mark = newMark;
        repaint();
    }
}

void ValueMeter::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto area = getLocalBounds().toFloat();
    // A field's well (ui/theme/Materials.h), without an edge.
    drawFieldBody (
        g, getLook (*this), p,
        { .kind = FieldKind::meter, .shape = MaterialShape::rounded (area, cornerRadius), .bounds = area, .fill = p.background });

    const auto proportion = (value - lowest) / (highest - lowest);
    const auto length = area.getHeight() * proportion;

    if (fill == Fill::fromBottom)
    {
        g.setColour (p.accent);
        g.fillRect (area.withTop (area.getBottom() - length));
    }
    else
    {
        g.setColour (p.warning);
        g.fillRect (area.withHeight (length));
    }

    if (mark.has_value())
    {
        const auto markProportion = juce::jlimit (0.0f, 1.0f, (*mark - lowest) / (highest - lowest));
        const auto y = fill == Fill::fromBottom ? area.getBottom() - area.getHeight() * markProportion
                                                : area.getY() + area.getHeight() * markProportion;
        g.setColour (p.text.withAlpha (GraphTint::marker));
        g.fillRect (area.withY (y - GraphTint::curveWidth / 2.0f).withHeight (GraphTint::curveWidth));
    }
}

juce::String ValueMeter::getValueText() const
{
    return formatDecibels (fill == Fill::fromTop ? -value : value);
}

std::unique_ptr<juce::AccessibilityHandler> ValueMeter::createAccessibilityHandler()
{
    // Screen readers read the meter as a value that can't be changed.
    class Value final : public juce::AccessibilityTextValueInterface
    {
    public:
        explicit Value (const ValueMeter& m)
            : meter (m)
        {
        }

        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return meter.getValueText(); }
        void setValueAsString (const juce::String&) override {}

    private:
        const ValueMeter& meter;
    };

    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::progressBar, juce::AccessibilityActions(),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}

//==============================================================================
void SearchField::paintOverChildren (juce::Graphics& g)
{
    // JUCE's field hides the text it shows while empty as soon as it has the keys (TextEditor::paintOverChildren(),
    // juce_gui_basics/widgets/juce_TextEditor.cpp), and has no option to keep it: drawn here meanwhile, where JUCE draws it,
    // in the colour every search field gives it. JUCE workaround W57 (docs/juce-workarounds.md)
    if (hasKeyboardFocus (false) && getTotalNumChars() == 0 && getTextToShowWhenEmpty().isNotEmpty())
    {
        const auto bounds = getBorder().subtractedFrom (getLocalBounds()).withTrimmedLeft (getLeftIndent()).withTrimmedTop (getTopIndent());
        g.setColour (getPalette (*this).textMuted);
        g.setFont (getFont());
        g.drawText (getTextToShowWhenEmpty(), bounds, getJustificationType(), true);
    }

    juce::TextEditor::paintOverChildren (g);
}
} // namespace phazite::ui
