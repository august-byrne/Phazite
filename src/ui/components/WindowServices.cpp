// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WindowServices.h"

namespace phazite::ui
{
const WindowServices& findWindowServices (const juce::Component& component)
{
    for (auto* each = &component; each != nullptr; each = each->getParentComponent())
        if (const auto* owner = dynamic_cast<const WindowServicesOwner*> (each))
            return owner->getWindowServices();

    static const WindowServices none;
    return none;
}
} // namespace phazite::ui
