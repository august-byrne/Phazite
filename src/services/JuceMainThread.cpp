// SPDX-License-Identifier: AGPL-3.0-or-later
#include "JuceMainThread.h"

#include "model/base/MainThread.h"

#include <functional>
#include <juce_events/juce_events.h>
#include <utility>

namespace phazite
{
void useJuceMainThread() noexcept
{
    static constexpr MainThread messageThread {
        .isCurrent = &juce::MessageManager::existsAndIsCurrentThread,
        .run = [] (std::function<void()> job) { return juce::MessageManager::callAsync (std::move (job)); },
    };

    setMainThread (&messageThread);
}
} // namespace phazite
