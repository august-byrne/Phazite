// SPDX-License-Identifier: AGPL-3.0-or-later
// A device's parameters as a table made as the program compiles, each written at its place, which the device's enum names,
// so that the compiler checks the table: a place set twice, a place left out, a place outside the table or a parameter
// without an ID doesn't compile. A device reads each value at its place, and the IDs are saved in projects, so a table whose
// order slipped from its enum's would play one parameter's value as another's, silently.
#pragma once

#include "DeviceInfo.h"

#include <array>
#include <cstddef>

namespace phazite::devices
{
// Called only where a table is wrong: not constexpr, so that the program that makes such a table doesn't compile, with a
// message that names what is wrong.
inline void parameterPlaceSetTwice()
{
}

inline void parameterPlaceOutsideTheTable()
{
}

inline void parameterWithoutID()
{
}

inline void parameterPlaceLeftOut()
{
}

// A parameter at its place, which an enum names: the device's, or a part's own (a band's fields) where the part is set whole.
template <typename Place>
struct ParameterEntry
{
    Place place;
    ParameterInfo parameter;
};

// The table of a device's parameters, as many as its count says: the enumerator after its last parameter (numParameters), or
// a constant worked out from its parts. Filled place by place, then made, which only a complete table may be.
template <auto count>
class ParameterTable
{
public:
    using Place = decltype (count);
    static constexpr std::size_t size = (std::size_t) count;

    // Sets the parameter at a place: one of the enum's, or one worked out from it (a part's field: where the part starts and the
    // field's place in it).
    constexpr void set (int place, const ParameterInfo& parameter) noexcept
    {
        if (place < 0 || (std::size_t) place >= size)
        {
            placeOutside = true;
            return;
        }

        const auto index = (std::size_t) place;
        setTwice = setTwice || isSet[index];
        withoutID = withoutID || parameter.id.empty();
        isSet[index] = true;
        parameters[index] = parameter;
    }

    // Sets each entry's parameter at its place: the device's, or a part's (by the part's own enum, given) from where the part
    // starts.
    template <typename EntryPlace = Place, std::size_t numEntries>
    constexpr void set (const ParameterEntry<EntryPlace> (&entries)[numEntries], int start = 0) noexcept
    {
        for (const auto& entry : entries)
            set (start + (int) entry.place, entry.parameter);
    }

    // Whether no place was set twice or outside the table, and every parameter set has an ID.
    constexpr bool isValid() const noexcept { return ! (setTwice || placeOutside || withoutID); }

    // Whether it is valid and every place is set.
    constexpr bool isComplete() const noexcept
    {
        for (const auto placeIsSet : isSet)
            if (! placeIsSet)
                return false;

        return isValid();
    }

    // The parameters in their places' order. A table that isn't complete doesn't compile.
    consteval std::array<ParameterInfo, size> make() const
    {
        if (setTwice)
            parameterPlaceSetTwice();

        if (placeOutside)
            parameterPlaceOutsideTheTable();

        if (withoutID)
            parameterWithoutID();

        if (! isComplete())
            parameterPlaceLeftOut();

        return parameters;
    }

private:
    std::array<ParameterInfo, size> parameters {};
    std::array<bool, size> isSet {};
    bool setTwice = false, placeOutside = false, withoutID = false;
};

// A device's table from its entries, each at the place its enum names; count is the enum's numParameters.
template <auto count, std::size_t numEntries>
consteval std::array<ParameterInfo, (std::size_t) count> makeParameterTable (const ParameterEntry<decltype (count)> (&entries)[numEntries])
{
    ParameterTable<count> table;
    table.set (entries);
    return table.make();
}
} // namespace phazite::devices
