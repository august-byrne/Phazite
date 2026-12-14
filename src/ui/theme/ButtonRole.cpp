// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ButtonRole.h"

#include <typeinfo>

#if defined(__GNUG__)
 #include <cstdlib>
 #include <cxxabi.h>
#endif

namespace phazite::ui
{
namespace
{
    // A component's class, as it is written: GCC and Clang give typeid's name mangled, MSVC as written.
    juce::String getClassName (const juce::Component& c)
    {
        const char* name = typeid (c).name();

#if defined(__GNUG__)
        int status = 0;

        if (char* written = abi::__cxa_demangle (name, nullptr, nullptr, &status); written != nullptr)
        {
            const juce::String result (written);
            std::free (written);
            return result;
        }
#endif

        return name;
    }

    bool holdsOnlyJuceButtons (const juce::Component& c)
    {
        return dynamic_cast<const juce::ScrollBar*> (&c) != nullptr || dynamic_cast<const juce::Slider*> (&c) != nullptr
               || dynamic_cast<const juce::ComboBox*> (&c) != nullptr || dynamic_cast<const juce::DocumentWindow*> (&c) != nullptr;
    }
} // namespace

void findButtonsWithoutIntent (juce::Component& c, const juce::String& path, juce::StringArray& found)
{
    const auto name = c.getTitle().isNotEmpty() ? c.getTitle() : c.getName().isNotEmpty() ? c.getName() : getClassName (c);
    const auto here = path.isEmpty() ? name : path + " > " + name;

    if (auto* button = dynamic_cast<juce::Button*> (&c))
    {
        const auto isTab = dynamic_cast<juce::TabBarButton*> (button) != nullptr || getButtonRole (*button) == ButtonRole::tab;
        const auto isTabBarsOwn = dynamic_cast<juce::TabbedButtonBar*> (c.getParentComponent()) != nullptr;

        if (! isTab && ! isTabBarsOwn && ! getButtonIntent (*button).has_value())
            found.addIfNotAlreadyThere (here + " (" + getClassName (c) + ")");
    }

    if (holdsOnlyJuceButtons (c))
        return;

    for (auto* child : c.getChildren())
        findButtonsWithoutIntent (*child, here, found);
}
} // namespace phazite::ui
