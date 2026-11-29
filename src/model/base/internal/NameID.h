// SPDX-License-Identifier: AGPL-3.0-or-later
// A name of the song's (Schema.h: an element's type, a property's name) by its number, which every described name gets as it
// is made (SchemaDescription.h), so that what reads a song's text compares numbers, never texts (XmlReader.h: the Document's
// elements and attributes). A name Phazite doesn't describe (a device's parameter in VALUES, another tool's) has none. Any
// thread.
#pragma once

#include <cstdint>
#include <string_view>

namespace phazite::xml
{
using NameID = std::uint16_t;
inline constexpr NameID unknownName = 0xffff;

// The names a reader numbers as it reads (the song's: schema::getNameTable()).
class NameTable
{
public:
    virtual ~NameTable() = default;
    virtual NameID find (std::string_view name) const noexcept = 0;
};
} // namespace phazite::xml
