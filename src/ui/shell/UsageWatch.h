// SPDX-License-Identifier: AGPL-3.0-or-later
// What the usage numbers count (services/UsageNumbers.h), once the user agreed to send them: each command that runs, whichever
// way, and how long each part of Phazite's windows is used. It looks once a second: a part is used while the pointer moves or
// presses over it, or commands run, with no longer a pause than a minute between, and only while Phazite is in front. A song
// that plays while no one touches Phazite is no use of a part.
#pragma once

#include "model/commands/CommandRegistry.h"
#include "services/UsageNumbers.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

namespace phazite::ui
{
class UsageWatch final : private juce::Timer,
                         private juce::ChangeListener,
                         private CommandRegistry::Listener
{
public:
    // Which part of Phazite's windows a component is in, or none where it is in none of its own, as a menu.
    using FindPart = std::function<std::optional<UsageNumbers::Part> (const juce::Component&)>;

    UsageWatch (UsageNumbers&, CommandRegistry&, FindPart); // all outlive this
    ~UsageWatch() override;

    static constexpr double longestPause = 60.0; // between two signs of use, in seconds
    static constexpr double heldAgain = 0.1;     // a command run again within so many: its key is held down

    // What a look sees: the pointer, on the screens, and what of Phazite's is under it.
    struct Sight
    {
        bool isInFront = false;
        juce::Point<int> pointer {};
        bool isPressed = false;
        const juce::Component* under = nullptr;
    };

    // For tests, which see and tell the time in the system's place, in seconds, and look when they want.
    std::function<Sight()> see;
    std::function<double()> getTime;
    void lookNow() { timerCallback(); }
    bool isWatching() const noexcept { return isTimerRunning(); }

private:
    using Part = UsageNumbers::Part;

    UsageNumbers& numbers;
    CommandRegistry& registry;
    const FindPart findPart;

    std::optional<juce::Point<int>> pointer; // where it was at the last look
    bool hasRun = false;                     // a command, since then
    std::optional<Part> part;                // the one used last
    std::optional<double> usedAt;            // the last sign of use, unless Phazite wasn't in front since
    juce::String lastCommand;
    double lastCommandAt = 0.0;

    void follow(); // whether the numbers are on
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { follow(); }
    void commandAdded (const Command&) override {}
    void commandInvoked (const Command&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UsageWatch)
};
} // namespace phazite::ui
