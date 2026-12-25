// SPDX-License-Identifier: AGPL-3.0-or-later
// The library's sets, which the settings keep by file: favorites, collections and recent items; and the item that a key of
// theirs names.
#include "Library.h"
#include "LibraryParts.h"
#include "Settings.h"
#include "model/base/Json.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
using namespace libraryInternal;

namespace
{
    constexpr const char* devicePrefix = "device:"; // not user text: the start of a device's key in favorites and collections

    constexpr int startBytes = 64 * 1024; // what a set knows a file by, besides its size
} // namespace

namespace libraryInternal
{
    //==============================================================================
    // The SHA-256 of a file's first 64 KiB: with its size, what a set knows it by.
    juce::String readStart (const juce::File& file)
    {
        juce::FileInputStream stream (file);

        if (! stream.openedOk())
            return {};

        juce::MemoryBlock block;
        stream.readIntoMemoryBlock (block, startBytes);
        return juce::SHA256 (block).toHexString();
    }
} // namespace libraryInternal

juce::String LibraryItem::getKey() const
{
    // A device's: its format and its name, then its identifier and its format's number for it, short.
    if (device.has_value())
    {
        const auto& identity = device->identity;
        return devicePrefix + identity.format + "-" + identity.name + "-" + juce::String::toHexString (identity.identifier.hashCode()) + "-"
               + juce::String::toHexString (identity.uid);
    }

    return file.getFullPathName();
}

//==============================================================================
void Library::readSets()
{
    // A member's line: its size, its start and its path, for a file known by them; else its key alone.
    const auto read = [] (const juce::String& line)
    {
        const auto fields = juce::StringArray::fromTokens (line, "\t", "");
        return fields.size() == 3 ? Member { fields[2], fields[0].getLargeIntValue(), fields[1] } : Member { line };
    };

    favorites.clear();

    for (const auto& line : settings.get (Settings::browserFavorites))
        favorites.push_back (read (line));

    collections.clear();

    const auto parsed = parseJson (settings.get (Settings::browserCollections)); // which the list points into

    if (const auto* list = parsed.getArray())
    {
        for (const auto& saved : *list)
        {
            Collection collection { saved["name"].toString().trim() };

            if (collection.name.isEmpty() || findCollection (collection.name) != nullptr)
                continue;

            if (const auto* members = saved["items"].getArray())
                for (const auto& line : *members)
                    collection.members.push_back (read (line.toString()));

            collections.push_back (std::move (collection));
        }
    }

    favoriteKeys.clear();

    for (const auto& member : favorites)
        favoriteKeys.insert (member.key);
}

namespace
{
    template <typename MemberType>
    juce::String toSavedLine (const MemberType& member)
    {
        return member.size >= 0 && member.start.isNotEmpty() ? juce::String (member.size) + "\t" + member.start + "\t" + member.key
                                                             : member.key;
    }
} // namespace

void Library::writeFavorites() const
{
    juce::StringArray lines;
    favoriteKeys.clear();

    for (const auto& member : favorites)
    {
        lines.add (toSavedLine (member));
        favoriteKeys.insert (member.key);
    }

    settings.set (Settings::browserFavorites, lines);
}

void Library::writeCollections() const
{
    juce::Array<juce::var> list;

    for (const auto& collection : collections)
    {
        juce::Array<juce::var> lines;

        for (const auto& member : collection.members)
            lines.add (toSavedLine (member));

        auto saved = juce::DynamicObject::Ptr (new juce::DynamicObject());
        saved->setProperty ("name", collection.name);
        saved->setProperty ("items", lines);
        list.add (juce::var (saved.get()));
    }

    settings.set (Settings::browserCollections, juce::JSON::toString (list, true));
}

Library::Member Library::makeMember (const LibraryItem& item) const
{
    Member member { item.getKey() };

    // A sound, MIDI file or preset is known by its size and its start too.
    if (item.isFile() && item.kind != LibraryItem::Kind::folder && item.file.existsAsFile())
    {
        member.size = item.file.getSize();
        member.start = readStart (item.file);
    }

    return member;
}

bool Library::isStillThere (const Member& member)
{
    if (member.key.startsWith (devicePrefix) || ! juce::File::isAbsolutePath (member.key))
        return true; // a device, found by findItem()

    noteFileQuery();
    const juce::File file (member.key);
    return member.size < 0 ? file.exists() : file.existsAsFile() && file.getSize() == member.size;
}

std::vector<Library::Member> Library::getAllMembers() const
{
    auto all = favorites;

    for (const auto& collection : collections)
        all.insert (all.end(), collection.members.begin(), collection.members.end());

    return all;
}

std::vector<LibraryItem> Library::getItems (const std::vector<Member>& members) const
{
    std::vector<LibraryItem> items;
    auto lookAgain = false;

    for (const auto& member : members)
    {
        if (auto item = findItem (member.key))
            items.push_back (std::move (*item));
        else if (member.size >= 0 && member.start.isNotEmpty() && searchedFor.insert (member.key).second)
            lookAgain = true; // gone since the index looked: looked for by the next
    }

    // A Library is never made const: what lists it is const, and asks for the index again. Not while one is built, which
    // looks for the members gone by then.
    if (lookAgain && ! isIndexing())
        const_cast<Library*> (this)->reindex();

    return items;
}

bool Library::isFavorite (const LibraryItem& item) const
{
    return favoriteKeys.count (item.getKey()) > 0;
}

void Library::setFavorite (const LibraryItem& item, bool favorite)
{
    const auto member = makeMember (item);

    // Once in favorites, under its key now or as it was before it moved.
    favorites.erase (
        std::remove_if (favorites.begin(), favorites.end(), [&] (const Member& m)
                        { return m.key == member.key || (member.size >= 0 && m.size == member.size && m.start == member.start); }),
        favorites.end());

    if (favorite)
        favorites.push_back (member);

    writeFavorites();
}

std::vector<LibraryItem> Library::getFavorites() const
{
    return getItems (favorites);
}

Library::Collection* Library::findCollection (const juce::String& name) const
{
    for (auto& collection : collections)
        if (collection.name == name)
            return &collection;

    return nullptr;
}

juce::StringArray Library::getCollections() const
{
    juce::StringArray names;

    for (const auto& collection : collections)
        names.add (collection.name);

    return names;
}

juce::String Library::addCollection (const juce::String& name)
{
    const auto wanted = name.trim();

    if (wanted.isEmpty())
        return {};

    // "Kicks", then "Kicks 2", "Kicks 3"...
    auto unique = wanted;

    for (int number = 2; findCollection (unique) != nullptr; ++number)
        unique = wanted + " " + juce::String (number);

    collections.push_back ({ unique });
    writeCollections();
    return unique;
}

bool Library::renameCollection (const juce::String& name, const juce::String& newName)
{
    const auto wanted = newName.trim();
    auto* collection = findCollection (name);

    if (collection == nullptr || wanted.isEmpty() || (wanted != name && findCollection (wanted) != nullptr))
        return false;

    collection->name = wanted;
    writeCollections();
    return true;
}

void Library::removeCollection (const juce::String& name)
{
    collections.erase (std::remove_if (collections.begin(), collections.end(), [&name] (const Collection& c) { return c.name == name; }),
                       collections.end());
    writeCollections();
}

bool Library::isInCollection (const LibraryItem& item, const juce::String& name) const
{
    const auto* collection = findCollection (name);
    const auto key = item.getKey();
    return collection != nullptr
           && std::any_of (collection->members.begin(), collection->members.end(), [&key] (const Member& m) { return m.key == key; });
}

void Library::setInCollection (const LibraryItem& item, const juce::String& name, bool in)
{
    auto* collection = findCollection (name);

    if (collection == nullptr)
        return;

    const auto member = makeMember (item);
    auto& members = collection->members;
    members.erase (
        std::remove_if (members.begin(), members.end(), [&] (const Member& m)
                        { return m.key == member.key || (member.size >= 0 && m.size == member.size && m.start == member.start); }),
        members.end());

    if (in)
        members.push_back (member);

    writeCollections();
}

std::vector<LibraryItem> Library::getCollection (const juce::String& name) const
{
    auto* collection = findCollection (name);

    if (collection == nullptr)
        return {};

    return getItems (collection->members);
}

void Library::noteFileMoved (const juce::File& from, const juce::File& to)
{
    JUCE_ASSERT_MESSAGE_THREAD

    const auto key = from.getFullPathName();
    const Member moved { to.getFullPathName(), to.existsAsFile() ? to.getSize() : -1, to.existsAsFile() ? readStart (to) : juce::String() };

    const auto follow = [&key, &moved] (std::vector<Member>& members)
    {
        auto any = false;

        for (auto& member : members)
        {
            if (member.key == key)
            {
                member = moved;
                any = true;
            }
        }

        return any;
    };

    if (follow (favorites))
        writeFavorites();

    auto collectionsMoved = false;

    for (auto& collection : collections)
        collectionsMoved = follow (collection.members) || collectionsMoved;

    if (collectionsMoved)
        writeCollections();
}

//==============================================================================
void Library::noteUsed (const LibraryItem& item)
{
    auto list = settings.get (Settings::browserRecent);
    list.removeString (item.getKey());
    list.insert (0, item.getKey());

    while (list.size() > maxRecent)
        list.remove (list.size() - 1);

    settings.set (Settings::browserRecent, list);
}

std::vector<LibraryItem> Library::getRecent() const
{
    return getItems (settings.get (Settings::browserRecent));
}

std::vector<LibraryItem> Library::getItems (const juce::StringArray& keys) const
{
    std::vector<LibraryItem> items;

    for (const auto& key : keys)
        if (auto item = findItem (key))
            items.push_back (std::move (*item));

    return items;
}

std::optional<LibraryItem> Library::findItem (const juce::String& key) const
{
    if (key.startsWith (devicePrefix))
    {
        for (const auto kind : { LibraryItem::Kind::instrument, LibraryItem::Kind::effect })
            for (auto& item : listDevices (kind))
                if (item.getKey() == key)
                    return item;

        return std::nullopt;
    }

    if (! juce::File::isAbsolutePath (key))
        return std::nullopt;

    const juce::File file (key);

    // Whether it is there, asked of the disk (a member of the user's own list: one check each, bounded by the list, which
    // sees a file moved or deleted outside at once); what it is, from the index where it holds it (no folder asked, no
    // preset's header read), else from the file.
    noteFileQuery();

    if (! file.exists())
        return std::nullopt;

    if (auto indexed = getWholeIndex()->find (key))
        return indexed;

    return makeFileItem (file, findRoot (file));
}
} // namespace phazite
