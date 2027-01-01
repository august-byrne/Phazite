// SPDX-License-Identifier: AGPL-3.0-or-later
// How loud what comes into a track is while it is armed, beside its input's name in its header, as it comes in, before the
// track's devices and fader: what a recording holds (player/transport/RecordingModel.h: getInputLevel()), so that it is turned
// up or down where it comes in, before Record. A level meter lying along it (Controls.h), and at its end a light in the danger
// colour, which comes on once the input reaches 0 dB, where a converter clips, and stays on, so that a take that clipped is seen
// after it: until a click on the meter, or the song starting to play, puts it out. Until it is on it takes no clicks: the
// header has them, and has the right button's while it is on too.
#pragma once

#include "Controls.h"
#include "DisplayTicker.h"
#include "player/mixer/LevelSource.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace phazite::ui
{
class InputMeter : public juce::Component,
                   private DisplayTicker::Display
{
public:
    InputMeter();
    ~InputMeter() override;

    void setSource (LevelSource); // as the player hands it out: getInputLevel()

    // Called once a click has put the light out: a second press at once, a double-click's, meets what the meter is on. And as
    // the light is clicked with the right button, for that one's menu.
    std::function<void()> onPutOut, onContextMenu;

    // The light, shown while it is on (for tests).
    juce::Button& getClipLight() noexcept;

    void resized() override;
    void visibilityChanged() override;

private:
    class ClipLight;

    LevelMeter meter;
    std::unique_ptr<ClipLight> light;

    void lightClicked (const juce::ModifierKeys&);
    void tick() override;
};
} // namespace phazite::ui
