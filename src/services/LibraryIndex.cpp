// SPDX-License-Identifier: AGPL-3.0-or-later
// The library's index as a value (LibraryIndex): what it holds of a folder, found without the disk, and the same index with a
// folder's listing or a file as it is now.
#include "Library.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
//==============================================================================
void LibraryIndex::countTags (const LibraryItem& item)
{
    if (item.kind == LibraryItem::Kind::sound || item.kind == LibraryItem::Kind::midi)
        for (const auto& tag : item.tags)
            ++soundTags[tag];
}

void LibraryIndex::uncountTags (const LibraryItem& item)
{
    if (item.kind == LibraryItem::Kind::sound || item.kind == LibraryItem::Kind::midi)
        for (const auto& tag : item.tags)
            if (const auto found = soundTags.find (tag); found != soundTags.end() && --found->second <= 0)
                soundTags.erase (found);
}

void LibraryIndex::addFile (LibraryItem item, const juce::File& root)
{
    countTags (item);
    fileKeys.push_back (makeSearchKey (item, root));
    files.push_back (std::move (item));
}

void LibraryIndex::addFileWithKey (LibraryItem item, SearchKey key)
{
    countTags (item);
    fileKeys.push_back (std::move (key));
    files.push_back (std::move (item));
}

void LibraryIndex::addFolderWithKey (LibraryItem item, SearchKey key)
{
    folderKeys.push_back (std::move (key));
    folders.push_back (std::move (item));
}

bool isListedBefore (const LibraryItem& a, const LibraryItem& b)
{
    if (const auto byName = a.name.compareNatural (b.name); byName != 0)
        return byName < 0;

    return a.file.getFullPathName() < b.file.getFullPathName();
}

void LibraryIndex::makeChildren()
{
    children.clear();
    byPath.clear();
    byPath.reserve (folders.size() + files.size());
    children.reserve (folders.size() + 1);

    for (size_t i = 0; i < folders.size(); ++i)
        if (byPath.emplace (folders[i].file.getFullPathName(), std::pair { true, i }).second)
            children[folders[i].file.getParentDirectory().getFullPathName()].folders.push_back (i);

    for (size_t i = 0; i < files.size(); ++i)
        if (byPath.emplace (files[i].file.getFullPathName(), std::pair { false, i }).second)
            children[files[i].file.getParentDirectory().getFullPathName()].files.push_back (i);

    const auto inOrder = [] (const std::vector<LibraryItem>& items)
    { return [&items] (size_t a, size_t b) { return isListedBefore (items[a], items[b]); }; };

    for (auto& [path, each] : children)
    {
        std::sort (each.folders.begin(), each.folders.end(), inOrder (folders));
        std::sort (each.files.begin(), each.files.end(), inOrder (files));
    }
}

bool LibraryIndex::holdsWhole (const juce::File& folder) const
{
    // Within a root walked whole, and not under a folder the walk met inside itself: elsewhere, what isn't in the index may
    // be on the disk.
    if (std::none_of (wholeRoots.begin(), wholeRoots.end(),
                      [&folder] (const juce::File& root) { return folder == root || folder.isAChildOf (root); }))
        return false;

    for (auto parent = folder; parent != juce::File(); parent = parent.getParentDirectory())
    {
        if (loops.count (parent.getFullPathName()))
            return false;

        if (parent.getParentDirectory() == parent)
            break;
    }

    return true;
}

std::int64_t LibraryIndex::getListedAt (const juce::File& folder) const
{
    for (auto at = folder;; at = at.getParentDirectory())
    {
        if (const auto found = listedAt.find (at.getFullPathName()); found != listedAt.end())
            return found->second;

        if (at.getParentDirectory() == at)
            return 0;
    }
}

std::optional<LibraryItem> LibraryIndex::find (const juce::String& path) const
{
    const auto found = byPath.find (path);

    if (found == byPath.end())
        return std::nullopt;

    return found->second.first ? folders[found->second.second] : files[found->second.second];
}

std::shared_ptr<const LibraryIndex> LibraryIndex::withListing (const juce::File& folder, const std::vector<LibraryItem>& listed,
                                                               const juce::File& root, bool& hasNewFolders) const
{
    // What the folder holds now, by path; and its folders that went, with all within them.
    std::set<juce::String> listedPaths;

    for (const auto& item : listed)
        listedPaths.insert (item.file.getFullPathName());

    const auto isReplaced = [&] (const juce::File& file)
    {
        if (file.getParentDirectory() == folder)
            return true; // the listing's

        for (auto parent = file.getParentDirectory(); parent.isAChildOf (folder); parent = parent.getParentDirectory())
            if (parent.getParentDirectory() == folder && ! listedPaths.count (parent.getFullPathName()))
                return true; // within a folder of it that went

        return false;
    };

    auto made = std::make_shared<LibraryIndex>();
    made->full = full;
    made->wholeRoots = wholeRoots;
    made->walkedRoots = walkedRoots;
    made->rootsGiven = rootsGiven;
    made->kept = kept;
    made->loops = loops;
    made->listedAt = listedAt;
    hasNewFolders = false;

    for (size_t i = 0; i < folders.size(); ++i)
        if (! isReplaced (folders[i].file))
            made->addFolderWithKey (folders[i], folderKeys[i]);

    for (size_t i = 0; i < files.size(); ++i)
        if (! isReplaced (files[i].file))
            made->addFileWithKey (files[i], fileKeys[i]);

    for (const auto& item : listed)
    {
        if (item.kind != LibraryItem::Kind::folder)
        {
            made->addFile (item, root);
            continue;
        }

        if (! byPath.count (item.file.getFullPathName()))
            hasNewFolders = true; // what it holds is unknown here: a walk finds it

        made->addFolder (item, root);
    }

    // Past what the index holds, no root is whole any more: what isn't in it may be on the disk.
    if ((int) made->files.size() > Library::maxIndexed)
    {
        made->full = true;
        made->wholeRoots.clear();
    }

    made->makeChildren();
    return made;
}

std::shared_ptr<const LibraryIndex> LibraryIndex::withFiles (const std::vector<FileChange>& changes) const
{
    // The changes the index hasn't yet, by path, the newest of each path's.
    std::map<juce::String, const FileChange*> needed;

    for (const auto& change : changes)
    {
        const auto path = change.file.getFullPathName();
        const auto held = byPath.find (path);
        const auto* heldFile = held != byPath.end() && ! held->second.first ? &files[held->second.second] : nullptr;

        if (change.item.has_value()
                ? heldFile == nullptr || heldFile->size != change.item->size || heldFile->modified != change.item->modified
                : heldFile != nullptr)
            needed[path] = &change;
        else
            needed.erase (path);
    }

    if (needed.empty())
        return nullptr;

    auto made = std::make_shared<LibraryIndex>();
    made->full = full;
    made->wholeRoots = wholeRoots;
    made->walkedRoots = walkedRoots;
    made->rootsGiven = rootsGiven;
    made->kept = kept;
    made->loops = loops;
    made->listedAt = listedAt;
    made->soundTags = soundTags;
    made->folders = folders;
    made->folderKeys = folderKeys;

    // The folders between the root and each file added that the index hasn't, from the root down; and its place among the
    // files: before the first of its folder's that comes after it, else after the last of them, else at the end.
    std::set<juce::String> foldersAdded;
    std::multimap<size_t, const FileChange*> addedAt;

    for (const auto& [path, change] : needed)
    {
        if (! change->item.has_value())
            continue;

        juce::Array<juce::File> missing;

        for (auto folder = change->file.getParentDirectory(); folder.isAChildOf (change->root); folder = folder.getParentDirectory())
            if (! byPath.count (folder.getFullPathName()) && ! foldersAdded.count (folder.getFullPathName()))
                missing.insert (0, folder);

        for (const auto& folder : missing)
        {
            LibraryItem item;
            item.kind = LibraryItem::Kind::folder;
            item.name = folder.getFileName();
            item.file = folder;
            made->addFolder (std::move (item), change->root);
            foldersAdded.insert (folder.getFullPathName());
        }

        if (const auto held = byPath.find (path); held != byPath.end() && ! held->second.first)
            continue; // replaced in its place

        auto place = files.size();

        if (const auto siblings = children.find (change->file.getParentDirectory().getFullPathName()); siblings != children.end())
        {
            const auto& inOrder = siblings->second.files;
            const auto after = std::find_if (inOrder.begin(), inOrder.end(),
                                             [this, &change] (size_t i) { return isListedBefore (*change->item, files[i]); });

            if (after != inOrder.end())
                place = *after;
            else if (! inOrder.empty())
                place = *std::max_element (inOrder.begin(), inOrder.end()) + 1;
        }

        addedAt.emplace (place, change);
    }

    const auto addNew = [&made] (const FileChange& change) { made->addFile (*change.item, change.root); };

    made->files.reserve (files.size() + addedAt.size());
    made->fileKeys.reserve (files.size() + addedAt.size());

    for (size_t i = 0; i <= files.size(); ++i)
    {
        for (auto [from, to] = addedAt.equal_range (i); from != to; ++from)
            addNew (*from->second);

        if (i == files.size())
            break;

        if (const auto change = needed.find (files[i].file.getFullPathName()); change != needed.end())
        {
            made->uncountTags (files[i]);

            if (change->second->item.has_value())
                addNew (*change->second);

            continue;
        }

        made->files.push_back (files[i]);
        made->fileKeys.push_back (fileKeys[i]);
    }

    if ((int) made->files.size() > Library::maxIndexed)
    {
        made->full = true;
        made->wholeRoots.clear();
    }

    made->makeChildren();
    return made;
}

std::optional<std::vector<LibraryItem>> LibraryIndex::listChildren (const juce::File& folder) const
{
    if (! holdsWhole (folder))
        return std::nullopt;

    std::vector<LibraryItem> listed;
    const auto found = children.find (folder.getFullPathName());

    if (found == children.end())
        return listed; // nothing in it

    listed.reserve (found->second.folders.size() + found->second.files.size());

    for (const auto i : found->second.folders)
        listed.push_back (folders[i]);

    for (const auto i : found->second.files)
        listed.push_back (files[i]);

    return listed;
}

void LibraryIndex::addFolder (LibraryItem item, const juce::File& root)
{
    folderKeys.push_back (makeSearchKey (item, root));
    folders.push_back (std::move (item));
}
} // namespace phazite
