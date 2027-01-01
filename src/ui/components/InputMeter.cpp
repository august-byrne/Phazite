// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InputMeter.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>

#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components::inputMeter;

namespace
{
    // The highest level an input can bring, less than a step of a 16-bit converter: its loudest sample is 0.0003 dB under full
    // scale.
    constexpr float clipDb = -0.001f;
} // namespace

// Over the whole meter, so that it is easy to hit, and drawn at its end.
class InputMeter::ClipLight final : public juce::Button
{
public:
    explicit ClipLight (InputMeter& shownBy)
        : juce::Button (words::clip::title),
          owner (shownBy)
    {
        setTitle (words::clip::title);
        setTooltip (words::clip::tooltip);
        setButtonIntent (*this, ButtonIntent::act);
        setWantsKeyboardFocus (false); // no stop for the Tab key: the song starting puts it out too
        setMouseClickGrabsKeyboardFocus (false);
    }

    void clicked (const juce::ModifierKeys& mods) override { owner.lightClicked (mods); }

    void paintButton (juce::Graphics& g, bool, bool) override
    {
        g.setColour (getPalette (*this).danger);
        g.fillEllipse (getLocalBounds()
                           .removeFromRight (InputMeterTint::height)
                           .withSizeKeepingCentre (InputMeterTint::height, InputMeterTint::height)
                           .toFloat());
    }

private:
    using juce::Button::clicked;

    InputMeter& owner;
};

InputMeter::InputMeter()
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      meter (words::title),
      light (std::make_unique<ClipLight> (*this))
{
    setInterceptsMouseClicks (false, true); // the light alone
    meter.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (meter);
    addChildComponent (*light);
}

InputMeter::~InputMeter() = default;

void InputMeter::setSource (LevelSource source)
{
    meter.setSource (std::move (source));
    tick();
}

juce::Button& InputMeter::getClipLight() noexcept
{
    return *light;
}

void InputMeter::lightClicked (const juce::ModifierKeys& mods)
{
    // The right button's is for what the meter is on, as while the light is out.
    if (mods.isPopupMenu())
    {
        if (onContextMenu != nullptr)
            onContextMenu();

        return;
    }

    meter.resetHighest();
    tick();

    if (onPutOut != nullptr)
        onPutOut();
}

void InputMeter::resized()
{
    // The light has its place while it is out too, so that the meter stays as it is.
    light->setBounds (getLocalBounds());
    const auto area = getLocalBounds().withTrimmedRight (InputMeterTint::height + InputMeterTint::gap);
    meter.setBounds (area.withSizeKeepingCentre (area.getWidth(), juce::jmin (InputMeterTint::height, area.getHeight())));
}

void InputMeter::visibilityChanged()
{
    // As it is now from the first, not as it was when it went.
    if (isVisible())
        tick();
}

void InputMeter::tick()
{
    const auto highest = meter.getHighest();
    light->setVisible (highest.has_value() && *highest >= clipDb);
}
} // namespace phazite::ui
