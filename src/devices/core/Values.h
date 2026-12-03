// SPDX-License-Identifier: AGPL-3.0-or-later
// A parameter's value read as what its description says it is: a switch (Unit::toggle) as on or off, a choice (Unit::choice)
// as its enum. A device reads them from a block's values (ProcessContext::parameters, in the description's order), each at
// the place its enum names. What its runner hands it is already constrained (DeviceInfo.h, constrain()), along automation
// and modulation too: a switch's value is 0 or 1 and a choice's a whole number within its range. Editors, the engine and
// the model read a switch's or a choice's value the same, by its place among values they hold or as one value.
//
// A function that can be called with values other than a block's (a public static one an editor calls with the values it
// holds, or what the runner asks for before it prepares a device: getLatencySamplesFor(), takeValuesBeforePrepare()) reads a
// choice with its count, so that its answer is one of the choices for any float at all.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <span>

namespace phazite::devices
{
// Whether a switch is on: above a half, so that 0 is off and 1 on (a switch's value is never a half itself), and false for
// a value that is no number.
constexpr bool isOn (float value) noexcept
{
    return value > 0.5f;
}

template <typename Place>
constexpr bool isOn (std::span<const float> values, Place parameter) noexcept
{
    return isOn (values[(std::size_t) parameter]);
}

// A choice as Choice (its enum, or an int: its index from the first): its value's nearest whole number. For a block's values,
// which are whole and within the choices.
template <typename Choice>
Choice choice (float value) noexcept
{
    return static_cast<Choice> (std::lround (value));
}

template <typename Choice, typename Place>
Choice choice (std::span<const float> values, Place parameter) noexcept
{
    return choice<Choice> (values[(std::size_t) parameter]);
}

// The same, for values that may not have been constrained: one of the first count choices for any float, the nearest, the
// first or the last beyond them, and the first for a value that is no number. The count is an int and nothing that converts to
// one, so that a parameter's enumerator passed after a value (as after a block's values) doesn't compile as a count.
template <typename Choice, std::same_as<int> Count>
Choice choice (float value, Count count) noexcept
{
    if (std::isnan (value))
        return static_cast<Choice> (0);

    return static_cast<Choice> (std::lround (std::clamp (value, 0.0f, (float) (count - 1))));
}

template <typename Choice, typename Place>
Choice choice (std::span<const float> values, Place parameter, int count) noexcept
{
    return choice<Choice> (values[(std::size_t) parameter], count);
}
} // namespace phazite::devices
