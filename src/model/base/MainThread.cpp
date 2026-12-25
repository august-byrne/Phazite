// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainThread.h"

#include <atomic>
#include <utility>

namespace phazite
{
namespace
{
    constinit std::atomic<const MainThread*> mainThread { nullptr };
    static_assert (std::atomic<const MainThread*>::is_always_lock_free);
} // namespace

const MainThread* setMainThread (const MainThread* thread) noexcept
{
    return mainThread.exchange (thread, std::memory_order_acq_rel);
}

bool runOnMainThread (std::function<void()> job)
{
    const auto* thread = mainThread.load (std::memory_order_acquire);
    return thread != nullptr && thread->run (std::move (job));
}

bool isMainThread() noexcept
{
    const auto* thread = mainThread.load (std::memory_order_acquire);
    return thread != nullptr && thread->isCurrent();
}
} // namespace phazite
