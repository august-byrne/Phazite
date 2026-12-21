// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DynamicsCurve.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "ParameterControls.h"
#include "devices/core/Values.h"
#include "model/base/UnitText.h"
#include "model/base/Utf8.h"
#include "text/Text.h"
#include "ui/components/TypedField.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    namespace curves = devices::curves;

    // The display: the curve's own axes (devices::curves), in decibels, the same across and up, from -60 dB at the left and
    // the bottom to their top (+12 dB), a grid line every 6 dB, the 0 dB lines heavier, numbers every 12 dB; a place on them
    // is a share of its area.
    constexpr float gridStep = DynamicsCurve::gridDecibels, numberStep = DynamicsCurve::numberedDecibels;
    constexpr float snapDistance = 6.0f; // pixels from a grid line within which a dragged point snaps to it
    constexpr float tensionDrag = 2.0f;  // a drag the curve's height bends a line by this much of its range
    constexpr float fineTension = 0.2f;  // with Ctrl
    constexpr int deleteItem = 100;      // the point menu's Delete Point

    // Copy Curve's curve, for Paste Curve: any device's, for the session.
    std::optional<std::vector<curves::Point>>& getCopiedCurve()
    {
        static std::optional<std::vector<curves::Point>> copied;
        return copied;
    }

    // A place as a level to a tenth of a decibel always, as the corner reads it and Type Values... shows it: "-18.0", "+3.0".
    juce::String formatLevel (float place)
    {
        const auto tenths = std::round (curves::decibelsForAxis (place) * 10.0f); // 0 dB as "0.0", never "-0.0"
        return (tenths > 0.0f ? "+" : "") + juce::String (std::abs (tenths) < 0.5f ? 0.0f : tenths / 10.0f, 1);
    }

    // The grid's lines, as places: every 6 dB from the bottom up, and the top.
    std::vector<float> getGridPlaces()
    {
        std::vector<float> places;

        for (auto decibels = curves::bottomDecibels; decibels < curves::topDecibels; decibels += gridStep)
            places.push_back (curves::axisForDecibels (decibels));

        places.push_back (1.0f);
        return places;
    }

    // A level typed, in decibels ("-18", "-18 dB", "+3.5") or silence ("silence", "-inf"), as a place on the axis; none for
    // text that says neither. A level out typed as a number is a level, never silence: -60 dB and under are just over the
    // bottom, which the device plays as -60 dB (the bottom itself is silence there, unless a line rises from it at the left).
    std::optional<float> readLevel (juce::String text, curves::PointField field)
    {
        // A number alone, with its sign, a decimal point (a comma is one already: splitLevels()) and its unit, "dB"; or silence.
        // Anything else is no level: "1e3" isn't 13 dB, nor "abc5" 5.
        text = text.trim().toLowerCase();

        if (isTypedWord (text, words::dynamicsCurve::levels::silence, words::dynamicsCurve::levels::silenceTyped))
            return 0.0f;

        dropUnit (text, units::decibels_text); // its unit as the curve shows it, in any case: "-18 dB"

        const auto digits = text.trimCharactersAtStart ("+-");

        if (text.length() - digits.length() > 1 || ! digits.containsOnly ("0123456789.") || ! digits.containsAnyOf ("0123456789")
            || digits.indexOfChar ('.') != digits.lastIndexOfChar ('.'))
            return {};

        const auto place = juce::jlimit (0.0f, 1.0f, curves::axisForDecibels (text.getFloatValue()));
        return field == curves::pointY ? std::max (curves::justOverBottom, place) : place;
    }

    // The levels typed: separated by a semicolon, white space, or a comma followed by a space or a sign; a comma between digits
    // is a decimal comma ("-18,5"), so that "-3,5" is -3.5 dB; "dB" after a number is its unit.
    juce::StringArray splitLevels (const juce::String& text)
    {
        juce::String spaced;
        const auto typed = text.trim();

        for (int i = 0; i < typed.length(); ++i)
        {
            const auto c = typed[i];
            const auto next = i + 1 < typed.length() ? typed[i + 1] : (juce::juce_wchar) 0;

            if (c == ';' || (c == ',' && (next == 0 || juce::CharacterFunctions::isWhitespace (next) || next == '-' || next == '+')))
                spaced << ' ';
            else
                spaced << juce::String::charToString (c == ',' ? (juce::juce_wchar) '.' : c);
        }

        juce::StringArray parts;
        parts.addTokens (spaced, " \t", "");
        parts.removeEmptyStrings();

        for (int i = parts.size(); --i >= 0;)
            if (isTypedWord (parts[i].toLowerCase(), units::decibels_text))
                parts.remove (i);

        return parts;
    }

    constexpr int typeValuesItem = 101;     // the point menu's Type Values...
    constexpr int keyRunMilliseconds = 500; // a run of arrow presses ends after this long without one, as a turn of the wheel
    constexpr float limitRatio = 20.0f, gateRatio = 10.0f;

    // To the nearest of the grid's lines (the bottom one) and the top, within a few pixels of it, as a place.
    float snap (float place, float size)
    {
        auto best = place;
        auto bestDistance = snapDistance / std::max (1.0f, size);

        for (const auto line : getGridPlaces())
        {
            if (const auto distance = std::abs (line - place); distance <= bestDistance)
            {
                best = line;
                bestDistance = distance;
            }
        }

        return best;
    }
} // namespace

//==============================================================================
DynamicsCurve::DynamicsCurve (const DeviceHandle& handle, const std::vector<float>& editorValues)
    : device (handle),
      values (editorValues)
{
    setTitle (words::dynamicsCurve::titles::compressionCurve);
    setDescription (words::dynamicsCurve::descriptions::howLoudEachLevel);
    // A Tab stop, for its points by numbers; but a click on it leaves the keys where they were, as on every graph.
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (false);

    drag.onCancelled = [this] { edited(); };
    drag.makeHandles = [this] { return makeHandles(); };
}

void DynamicsCurve::valuesRead()
{
    const auto curve = std::span (values).subspan ((size_t) first, curves::parameterCount);

    if (! std::equal (curve.begin(), curve.end(), placed.begin(), placed.end()))
        drag.handlesChanged();
}

// Its points and the handles in the middle of its lines, each a thing it drags itself (no double-click or menu of the graph's
// grammar): the nearest within reach, of two as near the later (a line's handle over its point). None while frozen. The pointer
// shows which way each moves: a point both ways, but the ends of the curve only up and down, as a handle bends its line; and
// its tooltip, which the hint bar shows, says what it does.
std::vector<graph::Handle> DynamicsCurve::makeHandles()
{
    const auto curve = std::span (values).subspan ((size_t) first, curves::parameterCount);
    placed.assign (curve.begin(), curve.end());
    std::vector<graph::Handle> handles;
    handles.reserve ((size_t) (2 * getCount()));

    if (frozen)
        return handles;

    for (int i = 0; i < getCount(); ++i)
    {
        const auto isEnd = i == 0 || i == getCount() - 1;
        handles.push_back ({ .id = getID ({ true, i }),
                             .at = getPointPosition (i),
                             .reach = GraphTint::grabDistance,
                             .cursor = isEnd ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::DraggingHandCursor,
                             .tooltip = [this, i] { return describeGesture ({ true, i }); },
                             .revertsOnDoubleClick = false });

        if (const auto handle = getTensionPosition (i))
            handles.push_back ({ .id = getID ({ false, i }),
                                 .at = *handle,
                                 .reach = GraphTint::grabDistance,
                                 .cursor = juce::MouseCursor::UpDownResizeCursor,
                                 .tooltip = [this, i] { return describeGesture ({ false, i }); },
                                 .revertsOnDoubleClick = false });
    }

    return handles;
}

std::optional<DynamicsCurve::Target> DynamicsCurve::getHovered() const
{
    const auto id = drag.getHovered();
    return id.has_value() ? std::optional<Target> (getTarget (*id)) : std::nullopt;
}

std::optional<DynamicsCurve::Target> DynamicsCurve::getDragged() const
{
    const auto id = drag.getDragged();
    return id.has_value() ? std::optional<Target> (getTarget (*id)) : std::nullopt;
}

DynamicsCurve::~DynamicsCurve()
{
    endKeyRun();
}

//==============================================================================
juce::String DynamicsCurve::describePoint (int point) const
{
    if (! juce::isPositiveAndBelow (point, getCount()))
        return {};

    const juce::String in (units::decibels (formatLevel (getValue (point, curves::pointX))));
    const auto out = isOutSilent (point) ? juce::String (words::dynamicsCurve::levels::silence)
                                         : juce::String (units::decibels (formatLevel (getValue (point, curves::pointY))));
    return words::dynamicsCurve::levels::inAndOut (in, out);
}

juce::String DynamicsCurve::describeRatio (int point) const
{
    // The line that leaves the point, to the next, where it is a single curve: how many decibels in for one out, between its
    // ends, its slope on the axes, which are the same in decibels across and up.
    const auto next = point + 1;

    if (point < 0 || next >= getCount()
        || devices::choice<curves::PointType> (getValue (next, curves::pointType)) != curves::PointType::singleCurve)
        return {};

    const auto fromX = getValue (point, curves::pointX), toX = getValue (next, curves::pointX);
    const auto fromY = getValue (point, curves::pointY), toY = getValue (next, curves::pointY);

    if (toX <= fromX)
        return {};

    // Along the bottom, a gate's floor: silence, no ratio.
    if (fromY <= 0.0f && toY <= 0.0f)
        return {};

    const auto in = toX - fromX, out = toY - fromY;

    if (out <= 0.0f || in / out >= limitRatio)
        return words::dynamicsCurve::texts::limit;

    if (const auto ratio = in / out; ratio >= 1.0f)
        return units::ratio (juce::String (ratio, 1));

    if (const auto expansion = out / in; expansion <= gateRatio)
        return units::expansion (juce::String (expansion, 1));

    return words::dynamicsCurve::texts::gate;
}

std::optional<int> DynamicsCurve::getShownPoint() const
{
    if (const auto dragged = getDragged())
        return dragged->point ? std::optional<int> (dragged->index) : std::nullopt;

    if (const auto hovered = getHovered(); hovered.has_value() && hovered->point)
        return hovered->index;

    if (chosen >= 0 && chosen < getCount() && hasKeyboardFocus (true))
        return chosen;

    return {};
}

juce::String DynamicsCurve::getReadout() const
{
    if (refusal.isNotEmpty())
        return refusal;

    const auto point = getShownPoint();

    if (! point.has_value() || frozen)
        return {};

    const auto ratio = describeRatio (*point);
    return describePoint (*point) + (ratio.isNotEmpty() ? "\n" + ratio : juce::String());
}

bool DynamicsCurve::setPointLevels (int point, const juce::String& text)
{
    if (frozen || ! juce::isPositiveAndBelow (point, getCount()))
        return false;

    const auto parts = splitLevels (text);
    const auto isEnd = point == 0 || point == getCount() - 1;
    // Where a refusal breaks its line, in the bubble it shows in.
    constexpr std::string_view newLine { "\n" };
    const auto refuse = [this] (const juce::String& why)
    {
        refusal = why;
        repaint();
        announce();
        return false;
    };

    // The curve's ends stay at its ends: their level out alone. A point between: its level in and its level out.
    if (isEnd ? parts.size() != 1 : parts.size() != 2)
        return refuse (isEnd ? words::dynamicsCurve::refusals::levelOutAlone (newLine)
                             : words::dynamicsCurve::refusals::levelsInAndOut (newLine));

    for (const auto& part : parts)
        if (! readLevel (part, curves::pointX).has_value())
            return refuse (words::dynamicsCurve::refusals::notALevel (part, newLine, words::dynamicsCurve::levels::silence));

    auto out = readLevel (parts[parts.size() - 1], curves::pointY);

    // -60 dB or under, typed where the point at the bottom already plays as -60 dB (the curve's start, a line rising from it):
    // as it is, so that what nobody could hear makes no change.
    if (const auto now = getValue (point, curves::pointY);
        juce::exactlyEqual (*out, curves::justOverBottom) && now <= curves::justOverBottom && ! isOutSilent (point))
        out = now;
    const auto in = isEnd ? std::optional<float> (getValue (point, curves::pointX)) : readLevel (parts[0], curves::pointX);
    refusal = {};

    const auto earliest = point > 0 ? getValue (point - 1, curves::pointX) : 0.0f;
    const auto latest = point < getCount() - 1 ? getValue (point + 1, curves::pointX) : 1.0f;
    endKeyRun();

    // One step, named as a drag's: the place across holding it, the place up joining it.
    auto across = getParameterOf (device, getParameter (point, curves::pointX), words::dynamicsCurve::texts::movePoint);
    auto up = getParameterOf (device, getParameter (point, curves::pointY), words::dynamicsCurve::texts::movePoint);
    across.beginGesture();

    if (! isEnd)
        across.setValue (juce::jlimit (earliest, std::max (earliest, latest), *in));

    up.beginGesture();
    up.setValue (*out);
    up.endGesture();
    across.endGesture();
    edited();
    return true;
}

void DynamicsCurve::typeValues (int point)
{
    auto* parent = TypedField::findParent (*this);

    if (parent == nullptr || frozen || ! juce::isPositiveAndBelow (point, getCount()))
        return;

    // Over the point, as wide as the levels' texts, its levels in decibels: "in, out", or the curve's ends' level out.
    const auto isEnd = point == 0 || point == getCount() - 1;
    const auto centre = getPointPosition (point).roundToInt();
    valuesField = std::make_unique<TypedField> (*this);
    valuesField->setTitle (words::dynamicsCurve::points::levelsTitle (point + 1));
    valuesField->getTarget = [this, centre] (const juce::Component& in)
    { return in.getLocalArea (this, juce::Rectangle<int> (TypedField::getMinimumWidth(), controlHeight).withCentre (centre)); };
    valuesField->getTexts = []
    {
        // As wide as the widest levels it shows: two numbers, or silence twice.
        const juce::String silence (words::dynamicsCurve::levels::silence);
        return juce::StringArray { "-120.0, -120.0", silence + ", " + silence };
    };
    valuesField->onApply = [this, point] (const juce::String& text) { setPointLevels (point, text); };
    valuesField->onFinished = [safeThis = juce::Component::SafePointer<DynamicsCurve> (this)]
    {
        juce::MessageManager::callAsync (
            [safeThis]
            {
                if (safeThis != nullptr && safeThis->valuesField != nullptr && safeThis->valuesField->isFinished())
                    safeThis->valuesField = nullptr;
            });
    };

    parent->addAndMakeVisible (*valuesField);
    const auto outText =
        isOutSilent (point) ? juce::String (words::dynamicsCurve::levels::silence) : formatLevel (getValue (point, curves::pointY));
    valuesField->show (isEnd ? outText : formatLevel (getValue (point, curves::pointX)) + ", " + outText);
}

juce::TextEditor* DynamicsCurve::getValuesField() const
{
    return valuesField != nullptr && ! valuesField->isFinished() ? valuesField.get() : nullptr;
}

//==============================================================================
bool DynamicsCurve::keyPressed (const juce::KeyPress& key)
{
    // A refusal shows until the next edit or move of the pointer: a key is one.
    if (refusal.isNotEmpty())
    {
        refusal = {};
        repaint();
    }
    const auto code = key.getKeyCode();
    const auto across = code == juce::KeyPress::leftKey ? -1.0f : code == juce::KeyPress::rightKey ? 1.0f : 0.0f;
    const auto up = code == juce::KeyPress::downKey ? -1.0f : code == juce::KeyPress::upKey ? 1.0f : 0.0f;

    // Not the curve's: a run of arrow presses ends first, so that what the key does is a step of its own.
    if (frozen || (juce::exactlyEqual (across, 0.0f) && juce::exactlyEqual (up, 0.0f)))
    {
        endKeyRun();
        return false;
    }

    const auto mods = key.getModifiers();
    const auto step = mods.isShiftDown() ? 1.0f : mods.isCommandDown() ? 0.1f : 0.0f;

    // Left and Right alone choose a point; Up and Down alone do nothing here.
    if (juce::exactlyEqual (step, 0.0f))
    {
        endKeyRun();

        if (juce::exactlyEqual (across, 0.0f))
            return false;

        endKeyRun();
        chosen = juce::jlimit (0, getCount() - 1, chosen < 0 ? 0 : chosen + (int) across);
        repaint();
        announce();
        return true;
    }

    chosen = juce::jlimit (0, getCount() - 1, std::max (0, chosen));
    movePointBy (chosen, across * step, up * step);
    return true;
}

void DynamicsCurve::movePointBy (int point, float inDecibels, float outDecibels)
{
    if (! juce::isPositiveAndBelow (point, getCount()))
        return;

    // A run of presses on one point is one step, which the place across holds, as a turn of the wheel is (graph::WheelGesture).
    if (keyedPoint != point || ! keyedAcross.isInGesture())
    {
        endKeyRun();
        keyedAcross = getParameterOf (device, getParameter (point, curves::pointX), words::dynamicsCurve::texts::movePoint);
        keyedUp = getParameterOf (device, getParameter (point, curves::pointY));
        keyedAcross.beginGesture();
        keyedPoint = point;
    }

    const auto isEnd = point == 0 || point == getCount() - 1;

    if (! juce::exactlyEqual (inDecibels, 0.0f) && ! isEnd)
    {
        const auto earliest = getValue (point - 1, curves::pointX), latest = getValue (point + 1, curves::pointX);
        const auto moved = curves::axisForDecibels (curves::decibelsForAxis (getValue (point, curves::pointX)) + inDecibels);
        keyedAcross.setValue (juce::jlimit (earliest, std::max (earliest, latest), moved));
    }

    if (! juce::exactlyEqual (outDecibels, 0.0f))
    {
        keyedUp.beginGesture();
        keyedUp.setValue (
            juce::jlimit (0.0f, 1.0f, curves::axisForDecibels (curves::decibelsForAxis (getValue (point, curves::pointY)) + outDecibels)));
        keyedUp.endGesture();
    }

    startTimer (keyRunMilliseconds);
    edited();
    announce();
}

void DynamicsCurve::endKeyRun()
{
    stopTimer();

    if (keyedAcross.isInGesture())
        keyedAcross.endGesture();

    keyedPoint = -1;
}

void DynamicsCurve::focusGained (FocusChangeType)
{
    if (chosen < 0 || chosen >= getCount())
        chosen = 0;

    repaint();
    announce();
}

void DynamicsCurve::focusLost (FocusChangeType)
{
    endKeyRun();
    repaint();
}

void DynamicsCurve::announce()
{
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
}

std::unique_ptr<juce::AccessibilityHandler> DynamicsCurve::createAccessibilityHandler()
{
    // Screen readers read the chosen point's numbers as its value, which the arrow keys change.
    class Value final : public juce::AccessibilityTextValueInterface
    {
    public:
        explicit Value (const DynamicsCurve& c)
            : curve (c)
        {
        }

        bool isReadOnly() const override { return true; }

        juce::String getCurrentValueAsString() const override
        {
            if (curve.refusal.isNotEmpty())
                return curve.refusal.replace ("\n", " ");

            if (curve.chosen < 0)
                return {};

            const auto ratio = curve.describeRatio (curve.chosen);
            namespace points = words::dynamicsCurve::points;
            return ratio.isNotEmpty() ? juce::String (points::withRatio (curve.chosen + 1, curve.describePoint (curve.chosen), ratio))
                                      : juce::String (points::plain (curve.chosen + 1, curve.describePoint (curve.chosen)));
        }

        void setValueAsString (const juce::String&) override {}

    private:
        const DynamicsCurve& curve;
    };

    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::slider, juce::AccessibilityActions(),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}

void DynamicsCurve::setCurve (devices::DeviceParameter firstParameter, std::optional<juce::Colour> newColour)
{
    // A run of arrow presses on the curve shown before is a step of its own, ended before the curve's points are another's.
    endKeyRun();
    refusal = {};
    first = firstParameter;
    colour = newColour;
    drag.handlesChanged();
    repaint();
}

void DynamicsCurve::setHeardLevel (float decibels)
{
    heard = decibels;
}

float DynamicsCurve::getHeardX() const
{
    return heard <= -90.0f ? getArea().getX() : getPosition (std::min (1.0f, curves::axisForDecibels (heard)), 0.0f).x;
}

void DynamicsCurve::setFrozen (bool shouldBeFrozen)
{
    frozen = shouldBeFrozen;
    drag.handlesChanged();
    repaint();
}

juce::String DynamicsCurve::getTooltip()
{
    return drag.getTooltip();
}

juce::String DynamicsCurve::describeGesture (Target target) const
{
    const auto i = target.index;

    if (! target.point)
        return words::dynamicsCurve::gestures::line (i + 1);

    const auto level = [] (float place) { return graph::formatDecibels (curves::decibelsForAxis (place)); };
    const juce::String levels (words::dynamicsCurve::gestures::inOut (level (getValue (i, curves::pointX)),
                                                                      isOutSilent (i) ? juce::String (words::dynamicsCurve::levels::silence)
                                                                                      : level (getValue (i, curves::pointY))));

    if (i == 0)
        return words::dynamicsCurve::gestures::start (levels);

    if (i == getCount() - 1)
        return words::dynamicsCurve::gestures::end (levels);

    return words::dynamicsCurve::gestures::point (i + 1, levels);
}

juce::Rectangle<float> DynamicsCurve::getArea() const
{
    return getLocalBounds().toFloat().reduced (GraphTint::handleRadius * 1.5f + 1.0f);
}

float DynamicsCurve::getShareForDecibels (float decibels)
{
    return juce::jlimit (0.0f, 1.0f, curves::axisForDecibels (decibels));
}

juce::Point<float> DynamicsCurve::getPosition (float across, float up) const
{
    const auto area = getArea();
    return { area.getX() + juce::jlimit (0.0f, 1.0f, across) * area.getWidth(),
             area.getBottom() - juce::jlimit (0.0f, 1.0f, up) * area.getHeight() };
}

float DynamicsCurve::acrossAt (float x) const
{
    return juce::jlimit (0.0f, 1.0f, (x - getArea().getX()) / std::max (1.0f, getArea().getWidth()));
}

float DynamicsCurve::upAt (float y) const
{
    return juce::jlimit (0.0f, 1.0f, (getArea().getBottom() - y) / std::max (1.0f, getArea().getHeight()));
}

int DynamicsCurve::getCount() const
{
    return juce::jlimit (2, curves::maxPoints, juce::roundToInt (values[(size_t) first]));
}

float DynamicsCurve::getValue (int point, curves::PointField field) const
{
    return values[(size_t) (first + curves::getPointParameter (point, field))];
}

bool DynamicsCurve::isOutSilent (int point) const
{
    const auto curve = std::span (values).subspan ((size_t) first, curves::parameterCount);
    return getValue (point, curves::pointY) <= 0.0f && curves::getPlayedAt (curve, getValue (point, curves::pointX)) <= 0.0f;
}

devices::DeviceParameter DynamicsCurve::getParameter (int point, curves::PointField field) const
{
    return devices::DeviceParameter::atIndex (first + curves::getPointParameter (point, field));
}

std::vector<curves::Point> DynamicsCurve::getPoints() const
{
    std::vector<curves::Point> points;

    for (int i = 0; i < getCount(); ++i)
        points.push_back ({ getValue (i, curves::pointX), getValue (i, curves::pointY), getValue (i, curves::pointTension),
                            getValue (i, curves::pointType) });

    return points;
}

juce::Point<float> DynamicsCurve::getPointPosition (int point) const
{
    return getPosition (getValue (point, curves::pointX), getValue (point, curves::pointY));
}

std::optional<juce::Point<float>> DynamicsCurve::getTensionPosition (int point) const
{
    if (point <= 0 || point >= getCount())
        return {};

    // Half way across the line as it shows, on it.
    const auto middleX = 0.5f * (getPointPosition (point - 1).x + getPointPosition (point).x);
    const auto middle =
        juce::jlimit (getValue (point - 1, curves::pointX),
                      std::max (getValue (point - 1, curves::pointX), getValue (point, curves::pointX)), acrossAt (middleX));
    return juce::Point<float> (
        middleX, getPosition (0.0f, curves::getAt (std::span (values).subspan ((size_t) first, curves::parameterCount), middle)).y);
}

void DynamicsCurve::edited()
{
    if (onEdit != nullptr)
        onEdit();

    valuesRead();
    repaint();
}

// The points in order (the last one repeated in the places they leave), as one undo step, which the count's change holds.
void DynamicsCurve::setPoints (std::vector<curves::Point> points, const juce::String& undoName)
{
    if (points.size() < 2)
        return;

    points.resize (std::min (points.size(), (size_t) curves::maxPoints));
    auto holder = getParameterOf (device, first, undoName);
    holder.beginGesture();

    for (int i = 0; i < curves::maxPoints; ++i)
    {
        const auto& point = points[(size_t) std::min (i, (int) points.size() - 1)];

        for (int field = 0; field < curves::pointFields; ++field)
        {
            auto handle = getParameterOf (device, getParameter (i, (curves::PointField) field));

            if (! juce::approximatelyEqual (handle.getValue(), point[(size_t) field]))
            {
                handle.beginGesture();
                handle.setValue (point[(size_t) field]);
                handle.endGesture();
            }
        }
    }

    holder.setValue ((float) points.size());
    holder.endGesture();
    edited();
}

void DynamicsCurve::setValue (int point, curves::PointField field, float value, const juce::String& undoName)
{
    auto handle = getParameterOf (device, getParameter (point, field), undoName);
    handle.setValue (value);
    edited();
}

void DynamicsCurve::setPointType (int point, int type)
{
    if (point > 0 && point < getCount())
        setValue (point, curves::pointType, (float) type, words::dynamicsCurve::texts::changeLine);
}

void DynamicsCurve::deletePoint (int point)
{
    auto points = getPoints();

    if (point <= 0 || point >= (int) points.size() - 1)
        return;

    points.erase (points.begin() + point);
    setPoints (points, words::dynamicsCurve::texts::deletePoint);
}

bool DynamicsCurve::applyShape (std::string_view shapeID)
{
    if (const auto* shape = curves::findShape (shapeID))
    {
        setPoints (shape->points, words::dynamicsCurve::texts::changeCurve);
        return true;
    }

    return false;
}

void DynamicsCurve::addPoint (juce::Point<float> position)
{
    auto points = getPoints();

    if ((int) points.size() >= curves::maxPoints)
        return;

    const auto across = acrossAt (position.x);
    auto at = points.begin() + 1;

    while (at != points.end() - 1 && (*at)[curves::pointX] < across)
        ++at;

    points.insert (at, curves::makePoint (across, upAt (position.y)));
    setPoints (points, words::dynamicsCurve::texts::addPoint);
}

//==============================================================================
void DynamicsCurve::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto tint = frozen ? p.textMuted : colour.value_or (getDeviceTint (*this));
    const auto area = getArea();
    graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

    // The grid, the same across and up: a line every 6 dB, the 0 dB lines stronger, and level in equalling level out; its
    // labels (getLabels()).
    for (auto decibels = curves::bottomDecibels + gridStep; decibels < curves::topDecibels - 0.5f * gridStep; decibels += gridStep)
    {
        const auto place = curves::axisForDecibels (decibels);
        const auto at = getPosition (place, place);
        const auto isZero = std::abs (decibels) < 0.5f * gridStep;
        g.setColour (p.text.withAlpha (isZero ? GraphTint::zeroLine : GraphTint::grid));
        g.drawVerticalLine (juce::roundToInt (at.x), area.getY(), area.getBottom());
        g.drawHorizontalLine (juce::roundToInt (at.y), area.getX(), area.getRight());
    }

    g.setColour (p.text.withAlpha (GraphTint::zeroLine));
    g.drawLine ({ getPosition (0.0f, 0.0f), getPosition (1.0f, 1.0f) });
    g.setColour (p.textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    graph::paintLabels (g, getLabels());

    // The curve, over a wash of the area under it, lit up to the level its compressor hears now.
    const auto line = getLine();
    auto wash = line;
    wash.lineTo (area.getBottomRight());
    wash.lineTo (area.getBottomLeft());
    wash.closeSubPath();
    g.setColour (tint.withAlpha (GraphTint::curveWash));
    g.fillPath (wash);

    if (const auto heardX = getHeardX(); heardX > area.getX())
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (area.withRight (heardX).getSmallestIntegerContainer());
        g.setColour (tint.withAlpha (GraphTint::heardWash));
        g.fillPath (wash);
    }

    g.setColour (tint);
    g.strokePath (line, juce::PathStrokeType (GraphTint::curveWidth));

    // Its points filled, its tension handles hollow; lit under the pointer and while dragged. Frozen, none.
    if (frozen)
        return;

    for (int i = 0; i < getCount(); ++i)
    {
        if (const auto handle = getTensionPosition (i))
            paintHandle (g, p, tint, { false, i }, *handle);

        paintHandle (g, p, tint, { true, i }, getPointPosition (i));
    }

    // The point under the pointer, dragged or chosen, as numbers in its top right corner, the ratio of its line under them.
    const auto readout = juce::StringArray::fromLines (getReadout());
    auto corner = area.reduced ((float) Space::xs);

    for (const auto& row : readout)
        graph::paintReadout (g, p, corner.removeFromTop (TextSize::small + (float) Space::xs), row, juce::Justification::topRight);
}

void DynamicsCurve::resized()
{
    placeLabels();
}

void DynamicsCurve::lookAndFeelChanged()
{
    placeLabels();
}

void DynamicsCurve::placeLabels()
{
    const juce::Font font { juce::FontOptions (TextSize::small) };
    const auto area = getArea();
    const auto inset = (float) Space::xs;
    std::vector<graph::PlacedText> placedNow;

    // The axes' names first, in their corners, then the numbers where they are clear of them and of one another: up the left at
    // their lines, and along the bottom right of theirs.
    const juce::String out (words::dynamicsCurve::texts::out), in (words::dynamicsCurve::texts::in);
    graph::placeLabel (placedNow, font, out, area.reduced (inset).getTopLeft(), area);
    graph::placeLabel (placedNow, font, in,
                       area.reduced (inset).getBottomRight()
                           - juce::Point (juce::GlyphArrangement::getStringWidth (font, in) + 1.0f, font.getHeight()),
                       area);

    for (auto decibels = curves::bottomDecibels + gridStep; decibels < curves::topDecibels - 0.5f * gridStep; decibels += gridStep)
    {
        if (std::abs (std::remainder (decibels, numberStep)) >= 0.5f)
            continue;

        const auto place = curves::axisForDecibels (decibels);
        const auto at = getPosition (place, place);
        const auto text = juce::String (juce::roundToInt (decibels));
        graph::placeLabel (placedNow, font, text, { area.getX() + inset, at.y - font.getHeight() }, area);
        graph::placeLabel (placedNow, font, text, { at.x + inset, area.getBottom() - font.getHeight() - inset }, area);
    }

    labels = std::move (placedNow);
}

juce::Path DynamicsCurve::getLine() const
{
    // At each pixel across, the level out for the level in there, as the device plays it; and at each point, where the line
    // turns, so that a corner is sharp.
    const auto area = getArea();
    const auto curve = std::span (values).subspan ((size_t) first, curves::parameterCount);
    std::vector<float> places;

    for (auto x = area.getX(); x < area.getRight(); x += 1.0f)
        places.push_back (acrossAt (x));

    for (int i = 0; i < getCount(); ++i)
        places.push_back (juce::jlimit (0.0f, 1.0f, getValue (i, curves::pointX)));

    places.push_back (1.0f);
    std::sort (places.begin(), places.end());
    juce::Path line;
    line.startNewSubPath (getPosition (places.front(), curves::getAt (curve, places.front())));

    for (size_t i = 1; i < places.size(); ++i)
        line.lineTo (getPosition (places[i], curves::getAt (curve, places[i])));

    return line;
}

void DynamicsCurve::paintHandle (juce::Graphics& g, const Palette& p, juce::Colour tint, Target target, juce::Point<float> at) const
{
    const auto radius = GraphTint::handleRadius;
    const auto dot = juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (at);
    g.setColour (p.background);
    g.fillEllipse (dot.expanded (1.0f));
    g.setColour (tint);

    if (target.point)
        g.fillEllipse (dot);
    else
        g.drawEllipse (dot.reduced (GraphTint::handleOutline / 2.0f), GraphTint::handleOutline);

    // Under the pointer, dragged, or chosen from the keyboard, lit as the other graphs' handles are: ringed in the text colour
    // from its edge out.
    const auto isChosen = target.point && target.index == chosen && ! drag.getDragged().has_value() && hasKeyboardFocus (true);

    if (drag.isLit (getID (target)) || isChosen)
    {
        g.setColour (p.text);
        g.drawEllipse (dot.expanded (GraphTint::litGap), GraphTint::litWidth);
    }
}

//==============================================================================
std::optional<DynamicsCurve::Target> DynamicsCurve::findTarget (juce::Point<float> position) const
{
    const auto* handle = drag.findAt (position);
    return handle != nullptr ? std::optional<Target> (getTarget (handle->id)) : std::nullopt;
}

void DynamicsCurve::mouseMove (const juce::MouseEvent&)
{
    // A refusal shows until the next edit or move of the pointer.
    if (refusal.isNotEmpty())
    {
        refusal = {};
        repaint();
    }
}

void DynamicsCurve::mouseDown (const juce::MouseEvent& e)
{
    if (frozen)
        return;

    endKeyRun(); // a run of arrow presses is a step of its own, which a drag doesn't join
    refusal = {};
    const auto target = findTarget (e.position);

    if (target.has_value() && target->point)
        chosen = target->index;

    // The right button: a point's menu, a handle straightened, or a point added where it is.
    if (e.mods.isPopupMenu())
    {
        if (! target.has_value())
            addPoint (e.position);
        else if (target->point)
            showPointMenu (target->index, e.getScreenPosition());
        else
            setValue (target->index, curves::pointTension, 0.0f, words::dynamicsCurve::texts::straightenLine);

        return;
    }

    if (! target.has_value())
        return;

    if (target->point && e.mods.isAltDown())
    {
        deletePoint (target->index);
        return;
    }

    // Each from its value set by hand, the press changing nothing (graph::HandleDrag): a point's place across, whose gesture
    // holds the step, and up; or its line's tension.
    if (target->point)
    {
        firstDragged = getParameterOf (device, getParameter (target->index, curves::pointX), words::dynamicsCurve::texts::movePoint);
        secondDragged = getParameterOf (device, getParameter (target->index, curves::pointY));
        drag.take ({ &firstDragged, &secondDragged }, getID (*target));
    }
    else
    {
        firstDragged = getParameterOf (device, getParameter (target->index, curves::pointTension), words::dynamicsCurve::texts::bendLine);
        drag.take ({ &firstDragged }, getID (*target));
    }
}

void DynamicsCurve::mouseDrag (const juce::MouseEvent& e)
{
    const auto dragged = getDragged();

    if (! dragged.has_value() || ! drag.isTaken())
        return;

    const auto area = getArea();
    const auto i = dragged->index;

    if (! dragged->point)
    {
        // Up bends the line up; Ctrl in fine steps.
        const auto up = (float) -e.getDistanceFromDragStartY() / std::max (1.0f, area.getHeight());
        const auto fine = e.mods.isCtrlDown() ? fineTension : 1.0f;
        drag.set (0, juce::jlimit (-1.0f, 1.0f, drag.getStart (0) + tensionDrag * up * fine));
        edited();
        return;
    }

    const auto startAcross = drag.getStart (0), startUp = drag.getStart (1);

    // As far as the pointer has moved on the display, from where the point showed as it was taken: unmoved along an axis, its
    // place there exactly. Shift keeps it level, Ctrl keeps it where it is across; the first and last points stay at the
    // curve's ends.
    const auto started = getPosition (startAcross, startUp);
    const auto movedX = (float) e.getDistanceFromDragStartX(), movedY = (float) e.getDistanceFromDragStartY();
    const auto isEnd = i == 0 || i == getCount() - 1;
    const auto movesAcross = ! (isEnd || e.mods.isCtrlDown() || juce::exactlyEqual (movedX, 0.0f));
    const auto movesUp = ! (e.mods.isShiftDown() || juce::exactlyEqual (movedY, 0.0f));
    auto across = movesAcross ? acrossAt (started.x + movedX) : startAcross;
    auto height = movesUp ? upAt (started.y + movedY) : startUp;

    // Snap takes it onto a grid line along the way it moves only: left where it is along the other, it keeps its place there
    // exactly (a point under the display's lowest level, dragged straight up, keeps its level in).
    if (snaps)
    {
        if (movesAcross)
            across = snap (across, area.getWidth());

        if (movesUp)
            height = snap (height, area.getHeight());
    }

    const auto earliest = i > 0 ? getValue (i - 1, curves::pointX) : 0.0f;
    const auto latest = i < getCount() - 1 ? getValue (i + 1, curves::pointX) : 1.0f;
    drag.set (0, isEnd ? startAcross : juce::jlimit (earliest, std::max (earliest, latest), across));
    drag.set (1, juce::jlimit (0.0f, 1.0f, height));
    edited();
}

void DynamicsCurve::mouseUp (const juce::MouseEvent&)
{
    drag.end();
}

void DynamicsCurve::showPointMenu (int point, juce::Point<int> at)
{
    juce::PopupMenu menu;
    const auto current = devices::choice<int> (getValue (point, curves::pointType));

    // Its levels typed, first, as an automation point's value is.
    menu.addItem (juce::PopupMenu::Item (words::dynamicsCurve::texts::typeValues).setID (typeValuesItem));
    menu.addSeparator();

    for (int type = 0; type < (int) std::size (curves::pointTypeNames); ++type)
    {
        const auto name = curves::pointTypeNames[(size_t) type];
        menu.addItem (juce::PopupMenu::Item (phazite::toString (name))
                          .setID (type + 1)
                          .setEnabled (point > 0)
                          .setTicked (point > 0 && type == current));
    }

    menu.addSeparator();
    menu.addItem (juce::PopupMenu::Item (words::dynamicsCurve::texts::deletePoint)
                      .setID (deleteItem)
                      .setEnabled (point > 0 && point < getCount() - 1));

    // At the click, where the pointer is (as withMousePosition() puts a menu, but from the click itself, which a test's mouse
    // makes too: withMousePosition() reads the system's pointer); in the window the curve is in (ui::LookAndFeel finds it by
    // the target).
    const juce::Component::SafePointer<DynamicsCurve> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea ({ at.x, at.y, 1, 1 }),
                        [safeThis, point] (int result)
                        {
                            if (safeThis == nullptr || result <= 0)
                                return;

                            if (result == deleteItem)
                                safeThis->deletePoint (point);
                            else if (result == typeValuesItem)
                                safeThis->typeValues (point);
                            else
                                safeThis->setPointType (point, result - 1);
                        });
}

//==============================================================================
DynamicsCurveTools::DynamicsCurveTools (DynamicsCurve& c)
    : curve (c),
      menuButton (words::dynamicsCurve::tools::menu, Icon::menu),
      freezeButton (words::dynamicsCurve::tools::freeze, Icon::frozen),
      snapButton (words::dynamicsCurve::tools::snap, Icon::magnet)
{
    setButtonIntent (menuButton, ButtonIntent::open);
    menuButton.setTooltip (words::dynamicsCurve::tooltips::theCurvesMenuShapes);
    menuButton.onClick = [this] { showMenu(); };
    setButtonIntent (freezeButton, ButtonIntent::toggle);
    freezeButton.setClickingTogglesState (true);
    freezeButton.setTooltip (words::dynamicsCurve::tooltips::freezeTheCurveCant);
    freezeButton.onClick = [this] { curve.setFrozen (freezeButton.getToggleState()); };
    setButtonIntent (snapButton, ButtonIntent::toggle);
    snapButton.setClickingTogglesState (true);
    snapButton.setToggleState (curve.snaps, juce::dontSendNotification);
    snapButton.setTooltip (words::dynamicsCurve::tooltips::snapPointsDraggedNear);
    snapButton.onClick = [this] { curve.snaps = snapButton.getToggleState(); };

    for (auto* button : { &menuButton, &freezeButton, &snapButton })
        addAndMakeVisible (button);
}

int DynamicsCurveTools::getPreferredWidth() const
{
    return compact ? controlHeight + Space::s : getWholeWidth();
}

int DynamicsCurveTools::getWholeWidth()
{
    return 3 * (controlHeight + Space::s) + 2 * Space::xs;
}

void DynamicsCurveTools::setCompact (bool shouldBeCompact)
{
    if (compact == shouldBeCompact)
        return;

    compact = shouldBeCompact;
    menuButton.setTooltip (compact ? words::dynamicsCurve::tooltips::theCurvesMenuCompact
                                   : words::dynamicsCurve::tooltips::theCurvesMenuShapes);
    resized();
}

void DynamicsCurveTools::resized()
{
    auto area = getLocalBounds();
    const auto width = area.getHeight() + Space::s;

    for (auto* button : { &menuButton, &freezeButton, &snapButton })
    {
        button->setVisible (button == &menuButton || ! compact);
        button->setBounds (area.removeFromLeft (width));
        area.removeFromLeft (Space::xs);
    }
}

void DynamicsCurveTools::showMenu()
{
    getMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton));
}

juce::PopupMenu DynamicsCurveTools::getMenu()
{
    juce::PopupMenu shapes;
    const juce::Component::SafePointer<DynamicsCurveTools> safe (this);

    // The gates under a header that says how they work on this curve: they close as the gain goes down, at the Attack, and
    // open as it comes back, at the Release, the reverse of a gate's own words.
    auto inGates = false;

    for (const auto& shape : curves::getShapes())
    {
        if (shape.isGate != inGates)
        {
            inGates = ! inGates;

            shapes.addSeparator();

            if (inGates)
                shapes.addSectionHeader (words::dynamicsCurve::menu::gatesTheAttackCloses);
        }

        shapes.addItem (phazite::toString (shape.name),
                        [safe, id = shape.id]
                        {
                            if (safe != nullptr)
                                safe->curve.applyShape (id);
                        });
    }

    // Each a change of the points the curve has, in the menu's name.
    const auto change = [safe] (text::Text undoName, auto transform)
    {
        return [safe, undoName, transform]
        {
            if (safe == nullptr)
                return;

            auto points = safe->curve.getPoints();

            for (auto& point : points)
                transform (point);

            safe->curve.setPoints (points, undoName);
        };
    };

    juce::PopupMenu menu;
    menu.addSubMenu (words::dynamicsCurve::menu::shapes, shapes);
    menu.addSeparator();
    menu.addItem (words::dynamicsCurve::menu::copyCurve,
                  [safe]
                  {
                      if (safe != nullptr)
                          getCopiedCurve() = safe->curve.getPoints();
                  });
    menu.addItem (words::dynamicsCurve::menu::pasteCurve, getCopiedCurve().has_value(), false,
                  [safe]
                  {
                      if (safe != nullptr && getCopiedCurve().has_value())
                          safe->curve.setPoints (*getCopiedCurve(), words::dynamicsCurve::texts::pasteCurve);
                  });
    menu.addItem (words::dynamicsCurve::menu::flipVertically, change (words::dynamicsCurve::texts::flipCurve, [] (curves::Point& point)
                                                                      { point[curves::pointY] = 1.0f - point[curves::pointY]; }));
    menu.addItem (words::dynamicsCurve::menu::smoothAllPoints,
                  change (words::dynamicsCurve::texts::smoothCurve,
                          [] (curves::Point& point) { point[curves::pointType] = (float) curves::PointType::singleCurve; }));
    menu.addItem (words::dynamicsCurve::menu::resetCurve,
                  [safe]
                  {
                      if (safe != nullptr)
                          safe->curve.applyShape (curves::getShapes().front().id);
                  });

    // Compact, Freeze and Snap are here, as their buttons don't show.
    if (compact)
    {
        menu.addSeparator();

        for (auto* button : { &freezeButton, &snapButton })
            menu.addItem (button->getTitle(), true, button->getToggleState(),
                          [safe, which = button == &freezeButton]
                          {
                              if (safe != nullptr)
                              {
                                  auto& toggled = which ? safe->freezeButton : safe->snapButton;
                                  toggled.setToggleState (! toggled.getToggleState(), juce::sendNotificationSync);
                              }
                          });
    }

    return menu;
}
} // namespace phazite::ui
