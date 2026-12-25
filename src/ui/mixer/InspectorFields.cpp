// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InspectorFields.h"
#include "model/base/Json.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/units.h>

#include <juce_audio_basics/juce_audio_basics.h> // MidiMessage::getMidiNoteName()

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::ui
{
namespace units = ::phazite::text::units;

MultiField::MultiField (ProjectContext& c, const juce::String& title, double minimum, double maximum, double stepSize,
                        const juce::String& undoName)
    : NumberField (title, minimum, maximum, stepSize, minimum),
      format ([] (double value) { return juce::String (value); }),
      parse ([] (const juce::String& text) -> std::optional<double>
             { return text.containsAnyOf ("0123456789") ? readFiniteDouble (text) : std::nullopt; }),
      context (c),
      dragName (undoName)
{
    setValueAtLeft (*this);

    textFromValueFunction = [this] (double value)
    {
        if (beingRead.isNotEmpty())
            return beingRead;

        const auto text = format (value);
        return highest - lowest > getStep() / 1000.0 ? juce::String (units::range (text, format (value + highest - lowest))) : text;
    };

    valueFromTextFunction = [this] (const juce::String& text)
    {
        // Read later where it is (a plug-in's value, which its helper reads without the message thread waiting: known
        // bug 166), then set: the field shows what was typed meanwhile, then the value's text.
        if (parseLater != nullptr)
        {
            beingRead = text;
            parseLater (text,
                        [safeThis = juce::Component::SafePointer<MultiField> (this), text] (std::optional<double> value)
                        {
                            if (safeThis == nullptr || safeThis->beingRead != text)
                                return;

                            safeThis->beingRead = {};

                            if (value.has_value())
                                safeThis->set (*value);

                            safeThis->updateText();
                        });
            return getValue();
        }

        typed = parse (text);

        // A value typed that JUCE's slider takes for the field's (the lowest item's) changes no slider value, so the
        // slider tells no one: it compares them approximately, before and after keeping the value to its range
        // (Slider::Pimpl::textChanged() and setValue()). Set the items to it here; any other value the slider's
        // change sets (onValueChange), so that it is never left over for the next step or drag.
        if (typed.has_value()
            && (juce::approximatelyEqual (*typed, getValue())
                || juce::approximatelyEqual (getNormalisableRange().snapToLegalValue (*typed), getValue())))
            set (*std::exchange (typed, std::nullopt));

        return typed.value_or (getValue());
    };

    // A drag is one step; a value typed (which JUCE hands over as a drag's start and end) is the model's own step.
    onDragStart = [this]
    {
        dragFrom = getValue();

        if (! typed.has_value())
            gesture = std::make_unique<SongGesture> (context, dragName);
    };

    onDragEnd = [this]
    {
        gesture = nullptr;
        typed.reset(); // a value typed is set within its "drag", or not at all
    };

    // Escape during a drag: the items as they were, nothing to redo.
    onDragCancelled = [this]
    {
        if (gesture != nullptr)
            gesture->rollBack();

        gesture = nullptr;
        shown = dragFrom;
    };

    onValueChange = [this]
    {
        if (const auto value = std::exchange (typed, std::nullopt))
        {
            // The items' own values shown again, not the one typed: their page has read them anew, but points', which the
            // song tells it of. One typed past where they can go changes nothing.
            set (*value);
            show (lowest, highest);
            return;
        }

        // As far as the highest of them can go.
        if (const auto most = std::max (shown, getMaximum() - (highest - lowest)); getValue() > most)
            setValue (most, juce::dontSendNotification);

        if (turning)
            burst.turn ([this] { gesture = std::make_unique<SongGesture> (context, dragName); }, [this] { gesture = nullptr; });

        const auto now = getValue();
        change (now - shown);
        shown = now;
    };
}

MultiField::~MultiField()
{
    burst.end();
    gesture = nullptr;
}

void MultiField::show (double low, double high)
{
    lowest = low;
    highest = std::max (low, high);

    // A value being typed in its box, which another text put in it would end.
    if (const auto* focused = juce::Component::getCurrentlyFocusedComponent();
        dynamic_cast<const juce::TextEditor*> (focused) != nullptr && isParentOf (focused))
        return;

    if (! isMouseButtonDown (true))
    {
        shown = low;
        setValue (low, juce::dontSendNotification);
    }

    updateText();
}

double MultiField::snapValue (double attemptedValue, DragMode dragMode)
{
    if (dragMode == notDragging)
        return attemptedValue;

    const auto steps = std::round ((attemptedValue - dragFrom) / getStep());
    return juce::jlimit (getMinimum(), getMaximum(), dragFrom + steps * getStep());
}

// Only a value typed is one to set: a press, the wheel and the arrow keys change the items by as much as the field.
void MultiField::mouseDown (const juce::MouseEvent& e)
{
    typed.reset();
    NumberField::mouseDown (e);
}

void MultiField::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    typed.reset();
    const juce::ScopedValueSetter<bool> isTurning (turning, true);
    NumberField::mouseWheelMove (e, wheel);
}

bool MultiField::keyPressed (const juce::KeyPress& key)
{
    typed.reset();
    return NumberField::keyPressed (key);
}

juce::String getPitchName (int pitch)
{
    return juce::MidiMessage::getMidiNoteName (pitch, true, true, 4);
}

std::optional<double> parsePitch (const juce::String& text)
{
    const auto name = text.trim().toUpperCase();

    if (name.isEmpty())
        return {};

    if (name.containsOnly ("0123456789"))
        return (double) juce::jlimit (0, 127, name.getIntValue());

    constexpr int semitones[] = { 9, 11, 0, 2, 4, 5, 7 }; // A to G
    const auto letter = (int) name[0] - 'A';

    if (! juce::isPositiveAndBelow (letter, 7) || ! name.containsAnyOf ("0123456789"))
        return {};

    auto semitone = semitones[letter];
    auto rest = name.substring (1);

    if (rest.startsWithChar ('#'))
        ++semitone;
    else if (rest.startsWithChar ('B')) // a flat, as "Bb" reads in capitals
        --semitone;

    // An octave no note has ends at the first or the last note: its first digits tell, however many are typed.
    const auto octave = juce::jlimit (-2, 10, rest.trimCharactersAtStart ("#B").substring (0, 4).getIntValue());
    return (double) juce::jlimit (0, 127, (octave + 1) * 12 + semitone);
}
} // namespace phazite::ui
