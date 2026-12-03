// SPDX-License-Identifier: AGPL-3.0-or-later
// One of a device's parameters as its editor names it: its place among its description's parameters (DeviceInfo.h). It is made
// from a device's enum of its parameters, or by a device's own function that works one out from a part and a field (an EQ
// band's gain, an FM operator's ratio), or by name from a place (atIndex()) where code goes through all of a device's
// parameters; from nothing else, so that a field's enum, a band's number or a plain number passed where a parameter is wanted
// doesn't compile. It doesn't know its device: another device's enum of its parameters builds too (Synth::cutoff passed to
// the EQ's editor), and what takes one (ui::getParameterOf()) asserts only on a place beyond the device's count. It reads as
// its place wherever a place is taken (a block's values, a device's table), so that what plays a device, what saves it and
// what goes through all of its parameters take places as they are.
#pragma once

#include <type_traits>

namespace phazite::devices
{
// Whether an enum is a device's enum of its parameters: none but those the devices mark, each in its own header, after its
// class (template <> inline constexpr bool namesParameters<Stereo::Parameter> = true;).
template <typename Enum>
inline constexpr bool namesParameters = false;

template <typename Enum>
concept ParameterEnum = std::is_enum_v<Enum> && namesParameters<Enum>;

class DeviceParameter
{
public:
    // A parameter by its device's enum.
    template <ParameterEnum Enum>
    constexpr DeviceParameter (Enum parameter) noexcept
        : index ((int) parameter)
    {
    }

    // The parameter at a place among a device's parameters: for the device's own functions that work one out from a part and a
    // field, and for code that goes through all of them.
    static constexpr DeviceParameter atIndex (int place) noexcept { return DeviceParameter (place, AtIndex {}); }

    // Its place among the device's parameters, which it also reads as.
    constexpr int getIndex() const noexcept { return index; }
    constexpr operator int() const noexcept { return index; }

private:
    struct AtIndex
    {
    };

    int index;

    constexpr DeviceParameter (int place, AtIndex) noexcept
        : index (place)
    {
    }
};

static_assert (std::is_trivially_copyable_v<DeviceParameter>);
} // namespace phazite::devices
