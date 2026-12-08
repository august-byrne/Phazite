// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Text.h"

#include <PhaziteText/lists.h>

#include <charconv>
#include <string>
#include <system_error>

namespace phazite::text
{
Part::Part (Count count) noexcept
{
    const auto [end, error] = std::to_chars (digits, digits + sizeof (digits), count.value);
    digitCount = error == std::errc() ? static_cast<std::size_t> (end - digits) : 0;
}

Built fill (Text pattern, std::initializer_list<Named> parts)
{
    const auto from = pattern.view();

    if (from.find ("{{") == std::string_view::npos)
        return Built (pattern); // nothing to put in: the table's text itself

    std::string made;
    made.reserve (from.size());
    std::size_t at = 0;

    while (at < from.size())
    {
        const auto open = from.find ("{{", at);
        const auto close = open == std::string_view::npos ? std::string_view::npos : from.find ("}}", open + 2);

        if (close == std::string_view::npos)
        {
            made.append (from.substr (at));
            break;
        }

        made.append (from.substr (at, open - at));
        const auto name = from.substr (open + 2, close - open - 2);
        const Named* found = nullptr;

        for (const auto& part : parts)
            if (part.name == name)
                found = &part;

        if (found != nullptr)
            made.append (found->part.view());
        else
            made.append (from.substr (open, close + 2 - open));

        at = close + 2;
    }

    return Built (std::move (made));
}

PluralForm getPluralForm (Count count) noexcept
{
    return count.value == 1 ? PluralForm::one : PluralForm::other;
}

// As the Unicode CLDR joins a list: its last two items by the words for two, or for the end of a longer list, and the
// items before them one at a time, by the words for the middle and, before the first, for the start.
Built joinList (std::span<const Part> items)
{
    if (items.empty())
        return Built (Text {});

    if (items.size() == 1)
        return Built (std::string (items.front().view()));

    if (items.size() == 2)
        return lists::two (items[0], items[1]);

    auto joined = lists::end (items[items.size() - 2], items.back());

    for (auto i = items.size() - 2; i-- > 1;)
        joined = lists::middle (items[i], joined);

    return lists::start (items[0], joined);
}

Built joinParagraphs (std::span<const Part> paragraphs)
{
    std::string joined;

    for (const auto& paragraph : paragraphs)
    {
        if (paragraph.view().empty())
            continue;

        if (! joined.empty())
            joined += "\n\n"; // not user text: the blank line between two paragraphs

        joined += paragraph.view();
    }

    return Built (std::move (joined));
}
} // namespace phazite::text
