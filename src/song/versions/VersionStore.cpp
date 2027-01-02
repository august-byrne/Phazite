// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/VersionStore.h"
#include "internal/StoreSweep.h"
#include "song/base/KeptByAge.h"
#include "song/base/MainThread.h"
#include "song/base/WholeFile.h"
#include "song/base/internal/ClipsValue.h"
#include "song/base/internal/DevicesValue.h"
#include "song/base/internal/ElementView.h"
#include "song/base/internal/Schema.h"
#include "song/base/internal/SongState.h"
#include "song/base/internal/SongText.h"
#include "song/base/internal/XmlReader.h"
#include "song/versions/VersionsModel.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    namespace versions = schema::versions;

    // A property a branch's file holds that BranchRecord has a field for.
    bool isBranchProperty (const juce::Identifier& name)
    {
        for (const auto* known : { &versions::branchID, &versions::branchName, &versions::branchColour, &versions::branchHead,
                                   &versions::branchChanged, &versions::branchDeleted })
            if (name == *known)
                return true;

        return false;
    }

    // A small file replaced whole: written beside it first and flushed to the disk, then put in its place
    // (song/base/WholeFile.h).
    bool replaceFile (const juce::File& file, const juce::String& text)
    {
        return file.getParentDirectory().createDirectory().wasOk()
               && writeWholeFile (file, [&text] (juce::OutputStream& out) { return out.writeText (text, false, false, "\n"); }).wasOk();
    }

    // An element of one of the store's small records (a branch's, working.xml, this computer's messages, files.xml): its
    // type, its values' texts in the order they were first set, and the elements in it, in their order.
    struct Record
    {
        juce::Identifier type;
        std::vector<std::pair<juce::Identifier, juce::String>> values;
        std::vector<Record> children;

        // A value as the record holds it: its text (juce::var::toString()), where it was set first if it was set before.
        void set (const juce::Identifier& name, const juce::var& value)
        {
            const auto found = std::find_if (values.begin(), values.end(), [&name] (const auto& held) { return held.first == name; });

            if (found != values.end())
                found->second = value.toString();
            else
                values.emplace_back (name, value.toString());
        }
    };

    // An element of a record with these values, in their order.
    Record makeRecord (const juce::Identifier& type, std::initializer_list<std::pair<juce::Identifier, juce::var>> values)
    {
        Record record { type, {}, {} };

        for (const auto& [name, value] : values)
            record.set (name, value);

        return record;
    }

    // The characters a record's text holds as they are; the store writes every other one by its number (&#N;) or its name
    // (&amp; &quot; &lt; &gt;), so that its files are ASCII whatever they hold, as juce::XmlElement wrote them before.
    bool isWrittenAsItIs (juce::uint32 c)
    {
        constexpr std::string_view marks (" .,;:-()_+=?!$#@[]/|*%~{}'\\");
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
               || (c > 0 && c < 128 && marks.find ((char) c) != std::string_view::npos);
    }

    void writeEscaped (juce::OutputStream& out, const juce::String& text)
    {
        for (auto t = text.getCharPointer();;)
        {
            const auto c = (juce::uint32) t.getAndAdvance();

            if (c == 0)
                return;

            if (isWrittenAsItIs (c))
                out.writeByte ((char) c);
            else if (c == '&')
                out << "&amp;";
            else if (c == '"')
                out << "&quot;";
            else if (c == '>')
                out << "&gt;";
            else if (c == '<')
                out << "&lt;";
            else
                out << "&#" << juce::String ((int) c) << ";";
        }
    }

    // An element as XML, in juce::XmlElement's default form, which the store's files have always had: its values after its
    // type, a line begun again (indented past its type) before a value once the values on the line take more than 60
    // characters; each element in it on a line of its own, indented two spaces further; "\n" at each line's end.
    void writeRecord (juce::OutputStream& out, const Record& record, int indentation)
    {
        constexpr juce::int64 mostOnALine = 60;
        const auto type = record.type.toString();
        juce::int64 onTheLine = 0;
        out << "<" << type;

        for (const auto& [name, value] : record.values)
        {
            if (onTheLine > mostOnALine)
            {
                out << "\n";
                out.writeRepeatedByte (' ', (size_t) (indentation + type.length() + 1));
                onTheLine = 0;
            }

            const auto start = out.getPosition();
            out << " " << name.toString() << "=\"";
            writeEscaped (out, value);
            out << "\"";
            onTheLine += out.getPosition() - start;
        }

        if (record.children.empty())
        {
            out << "/>";
            return;
        }

        out << ">";

        for (const auto& child : record.children)
        {
            out << "\n";
            out.writeRepeatedByte (' ', (size_t) indentation + 2);
            writeRecord (out, child, indentation + 2);
        }

        out << "\n";
        out.writeRepeatedByte (' ', (size_t) indentation);
        out << "</" << type << ">";
    }

    // A record's file whole: the declaration, a line left empty, the record, and the last line's end.
    juce::String toText (const Record& record)
    {
        juce::MemoryOutputStream out;
        out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n";
        writeRecord (out, record, 0);
        out << "\n";
        return out.toUTF8();
    }

    // What each record of the store holds at most, nested as Phazite writes it: a branch's record is one element of a few
    // short values (1 MB); working.xml (16 MB) a LEFT of two ids for each branch left with a song; this computer's messages
    // (64 MB) a MESSAGE for each version whose name or note was edited; files.xml (64 MB) a FILE of a path and a hash for each
    // audio file ever read here.
    constexpr xml::Limits branchRecord { .mostBytes = (std::size_t) 1 << 20, .mostDepth = 1 };
    constexpr xml::Limits workingRecord { .mostBytes = (std::size_t) 16 << 20, .mostDepth = 2 };
    constexpr xml::Limits messagesRecord { .mostBytes = (std::size_t) 64 << 20, .mostDepth = 2 };
    constexpr xml::Limits filesRecord { .mostBytes = (std::size_t) 64 << 20, .mostDepth = 2 };

    // A record of the store read as a project file is (XmlReader.h: Phazite's own reader of XML, which refuses a text cut
    // short or otherwise not XML, each with its reason), within what it holds: none where it isn't there or can't be read.
    std::optional<xml::Document> readRecord (const juce::File& file, const xml::Limits& limits)
    {
        auto bytes = std::make_shared<juce::MemoryBlock>();

        if (! file.existsAsFile() || (juce::int64) limits.mostBytes < file.getSize() || ! file.loadFileAsData (*bytes))
            return std::nullopt;

        auto read = xml::readOther (std::move (bytes), schema::getNameTable(), limits);

        if (read.problem != xml::Problem::none)
            return std::nullopt;

        return std::move (read.document);
    }

    // A record read and written whole again (working.xml, this computer's messages) that is there but can't be read is never
    // written over: it is moved aside first, beside it as "<its name>.unread" (or the next such name that is free), which
    // nothing reads, so that what it said stays, to be found by hand. working.unread, as a file no writer gives in this
    // computer's folder, leaves a sweep unsure (VersionStore::areRecordsWhole()), as the songs left on branches it named are
    // pieces; the messages name no piece, and their folder is no sweep's concern. One that holds nothing (white space and
    // zero bytes alone: a power loss's) is written over. False where it couldn't be moved: then it isn't written over either.
    bool keepUnreadAside (const juce::File& file)
    {
        juce::MemoryBlock bytes;

        if (! file.existsAsFile())
            return true;

        if (! file.loadFileAsData (bytes))
            return false;

        const auto* data = static_cast<const char*> (bytes.getData());

        if (std::all_of (data, data + bytes.getSize(), [] (char c) { return c == 0 || juce::CharacterFunctions::isWhitespace (c); }))
            return true;

        return file.moveFileTo (file.getSiblingFile (file.getFileNameWithoutExtension() + ".unread").getNonexistentSibling (false));
    }

    // working.xml: the songs left on branches, by branch (none for a file that isn't there); none where it can't be read, or
    // isn't a WORKING.
    std::optional<std::map<juce::String, juce::String>> readWorkingFile (const juce::File& file)
    {
        std::map<juce::String, juce::String> working;

        if (! file.exists())
            return working;

        const auto read = readRecord (file, workingRecord);
        const auto root = read.has_value() ? NodeView::root (*read) : NodeView();

        if (! root.hasType (versions::WORKING))
            return std::nullopt;

        for (const auto left : root)
            if (const auto branch = left[versions::leftBranch].text(); left.hasType (versions::LEFT) && branch.isNotEmpty())
                working[branch] = left[versions::leftSong].text();

        return working;
    }

    // A switch as juce::XmlElement::getBoolAttribute() reads one: its first character past white space "1", "t" or "y" in
    // either case.
    bool readSwitch (const Held& value)
    {
        const auto text = value.text().trimStart();
        return text.startsWithChar ('1') || text.startsWithIgnoreCase ("t") || text.startsWithIgnoreCase ("y");
    }

    template <ElementView View>
    void findAudioFilePaths (const View& element, juce::StringArray& paths)
    {
        if (element.hasType (schema::CLIP))
            if (const auto path = element[schema::clipFile].text(); path.isNotEmpty())
                paths.addIfNotAlreadyThere (path);

        if (element.hasType (schema::SOUNDS))
            for (int i = 0; i < element.getNumProperties(); ++i)
                if (element.getPropertyNameID (i) != xml::unknownName && schema::isSoundFileProperty (element.getPropertyName (i)))
                    if (const auto path = element.getProperty (i).text(); path.isNotEmpty())
                        paths.addIfNotAlreadyThere (path);

        for (const auto child : element)
            findAudioFilePaths (child, paths);
    }
} // namespace

juce::MemoryBlock writeVersionRecord (const VersionRecord& record)
{
    // As a piece writes a plain record: each element's properties in the order of their
    // names, its children in their order; its files by their paths, the IDs it gave anew by their clips and the IDs they had.
    PropertyTexts properties { { versions::versionSong.toString(), record.song },
                               { versions::versionSaved.toString(), juce::String (record.saved) } };

    const std::pair<const juce::Identifier*, juce::String> texts[] { { &versions::versionParents, record.parents.joinIntoString (" ") },
                                                                     { &versions::versionName, record.name },
                                                                     { &versions::versionNote, record.note },
                                                                     { &versions::versionSummary, record.summary },
                                                                     { &versions::versionBranch, record.branch },
                                                                     { &versions::versionPhazite, record.phazite },
                                                                     { &versions::versionMadeBy, record.madeBy } };

    for (const auto& [name, value] : texts)
        if (value.isNotEmpty())
            properties.emplace_back (name->toString(), value);

    auto files = record.files;
    std::sort (files.begin(), files.end(), [] (const auto& a, const auto& b) { return a.path.compare (b.path) < 0; });
    auto renumbered = record.renumbered;
    std::sort (renumbered.begin(), renumbered.end(),
               [] (const auto& a, const auto& b) { return a.clip != b.clip ? a.clip.compare (b.clip) < 0 : a.from < b.from; });

    juce::MemoryOutputStream out;
    sortByName (properties);
    writeStartTag (out, versions::VERSION.toString(), properties);

    if (files.empty() && renumbered.empty())
    {
        out << "/>";
        return { out.getData(), out.getDataSize() };
    }

    out << '>';

    const auto writeChild = [&out] (const juce::Identifier& type, PropertyTexts childProperties)
    {
        sortByName (childProperties);
        writeStartTag (out, type.toString(), childProperties);
        out << "/>";
    };

    for (const auto& file : files)
        writeChild (versions::FILE, { { versions::filePath.toString(), file.path },
                                      { versions::fileSize.toString(), juce::String (file.size) },
                                      { versions::fileHash.toString(), file.sha256 } });

    for (const auto& id : renumbered)
    {
        PropertyTexts entry { { versions::renumberedFrom.toString(), juce::String ((juce::int64) id.from) },
                              { versions::renumberedTo.toString(), juce::String ((juce::int64) id.to) } };

        if (id.clip.isNotEmpty())
            entry.emplace_back (versions::renumberedClip.toString(), id.clip);

        writeChild (versions::RENUMBERED, std::move (entry));
    }

    out << "</" << versions::VERSION.toString() << '>';
    return { out.getData(), out.getDataSize() };
}

std::optional<VersionRecord> readVersionRecord (const juce::MemoryBlock& block, const juce::String& id)
{
    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (block.getData()), (int) block.getSize()))
        return std::nullopt;

    // Read by Phazite's reader of XML (XmlReader.h), as a piece is.
    const auto read = xml::read (std::make_shared<const juce::MemoryBlock> (block), schema::getNameTable());
    const auto element = read.problem == xml::Problem::none ? NodeView::root (read.document) : NodeView();

    if (! element.hasType (versions::VERSION))
        return std::nullopt;

    VersionRecord record;
    record.id = id;
    record.song = element[versions::versionSong].text();
    record.parents = juce::StringArray::fromTokens (element[versions::versionParents].text(), " ", {});
    record.parents.removeEmptyStrings();
    record.name = element[versions::versionName].text();
    record.note = element[versions::versionNote].text();
    record.summary = element[versions::versionSummary].text();
    record.branch = element[versions::versionBranch].text();
    record.phazite = element[versions::versionPhazite].text();
    record.madeBy = toOneLineName (element[versions::versionMadeBy].text(), maxMadeBy); // anyone may have written it
    record.saved = element[versions::versionSaved].text().getLargeIntValue();

    for (const auto child : element)
    {
        if (child.hasType (versions::FILE))
            record.files.push_back ({ child[versions::filePath].text(), child[versions::fileSize].text().getLargeIntValue(),
                                      child[versions::fileHash].text() });
        else if (child.hasType (versions::RENUMBERED))
            record.renumbered.push_back ({ child[versions::renumberedClip].text(),
                                           (std::uint64_t) child[versions::renumberedFrom].text().getLargeIntValue(),
                                           (std::uint64_t) child[versions::renumberedTo].text().getLargeIntValue() });
    }

    return record;
}

//==============================================================================
VersionStore::VersionStore (juce::File versionsFolder, juce::String computerID)
    : folder (std::move (versionsFolder)),
      computer (std::move (computerID)),
      pieces (folder.getChildFile ("pieces"), computer)
{
}

juce::File VersionStore::getLocalFolder() const
{
    return folder.getChildFile ("local").getChildFile (makeUsableFileName (computer));
}

juce::String VersionStore::writeVersion (VersionRecord record, const SongPieces& song, juce::String* problem)
{
    record.song = song.song;
    auto block = writeVersionRecord (record);
    auto id = getPieceName (block);

    auto all = song.pieces;
    all.emplace (id, std::move (block));
    return pieces.write (all, problem) ? id : juce::String();
}

std::optional<VersionRecord> VersionStore::readVersion (const juce::String& id) const
{
    if (const auto block = pieces.read (id))
        return readVersionRecord (*block, id);

    return std::nullopt;
}

namespace
{
    std::atomic<int> songsRead { 0 }, songsReadOnMessageThread { 0 }, songsWritten { 0 }, songsWrittenOnMessageThread { 0 };
}

bool VersionStore::writeSong (const SongPieces& song)
{
    ++songsWritten;

    if (isMainThread())
        ++songsWrittenOnMessageThread;

    return pieces.write (song.pieces);
}

VersionStore::SongsRead VersionStore::countSongsWritten()
{
    return { songsWritten.load(), songsWrittenOnMessageThread.load() };
}

VersionStore::SongsRead VersionStore::countSongsRead()
{
    return { songsRead.load(), songsReadOnMessageThread.load() };
}

JoinedSong VersionStore::readSong (const juce::String& songPiece, PluginParameterValues* parameters, std::vector<MissingPiece>* missing,
                                   bool* idsGivenAnew, JoinedAs as) const
{
    ++songsRead;

    if (isMainThread())
        ++songsReadOnMessageThread;

    return joinSong (
        songPiece, [this] (const juce::String& name) { return pieces.read (name); }, parameters, missing, folder.getParentDirectory(),
        idsGivenAnew, as);
}

std::optional<SongInPart> VersionStore::readSongInPart (const juce::String& songPiece, PluginParameterValues* parameters,
                                                        std::vector<MissingPiece>* missing, bool* idsGivenAnew, JoinedAs as) const
{
    ++songsRead;

    if (isMainThread())
        ++songsReadOnMessageThread;

    return joinSongInPart (
        songPiece, [this] (const juce::String& name) { return pieces.read (name); }, parameters, missing, folder.getParentDirectory(),
        idsGivenAnew, as);
}

std::optional<xml::Document> VersionStore::readSongDocument (const juce::String& songPiece, PluginParameterValues* parameters,
                                                             std::vector<MissingPiece>* missing) const
{
    ++songsRead;

    if (isMainThread())
        ++songsReadOnMessageThread;

    return joinSongDocument (songPiece, [this] (const juce::String& name) { return pieces.read (name); }, parameters, missing);
}

//==============================================================================
juce::File VersionStore::getBranchFile (const juce::String& id, const juce::String& computerID) const
{
    return folder.getChildFile ("branches").getChildFile (makeUsableFileName (id)).getChildFile (makeUsableFileName (computerID) + ".xml");
}

std::vector<BranchRecord> VersionStore::readBranches() const
{
    std::vector<BranchRecord> branches;
    const auto working = readWorking();

    for (const auto& branchFolder : folder.getChildFile ("branches").findChildFiles (juce::File::findDirectories, false))
    {
        for (const auto& file : branchFolder.findChildFiles (juce::File::findFiles, false, "*.xml"))
        {
            const auto read = readRecord (file, branchRecord);
            const auto record = read.has_value() ? NodeView::root (*read) : NodeView();

            if (! record.hasType (versions::BRANCH))
                continue;

            BranchRecord branch;
            branch.id = record[versions::branchID].text();
            branch.name = record[versions::branchName].text();
            branch.colour = findTrackColourKey (record[versions::branchColour].text()).value_or (TrackColourKey::gray);
            branch.head = record[versions::branchHead].text();
            branch.changed = record[versions::branchChanged].text().getLargeIntValue();
            branch.deleted = readSwitch (record[versions::branchDeleted]);

            branch.computer = file.getFileNameWithoutExtension();

            for (int i = 0; i < record.getNumProperties(); ++i)
                if (const auto name = record.getPropertyName (i); ! isBranchProperty (name))
                    branch.others.set (name, record.getProperty (i).text());

            if (branch.id.isEmpty() || branch.id != branchFolder.getFileName())
                continue;

            if (branch.computer == makeUsableFileName (computer))
                if (const auto found = working.find (branch.id); found != working.end())
                    branch.working = found->second;

            branches.push_back (std::move (branch));
        }
    }

    return branches;
}

bool VersionStore::writeBranch (const BranchRecord& branch)
{
    Record element { versions::BRANCH, {}, {} };
    element.set (versions::branchID, branch.id);
    element.set (versions::branchName, branch.name);
    element.set (versions::branchColour, juce::String (getTrackColourWord (branch.colour)));
    element.set (versions::branchChanged, branch.changed);

    if (branch.head.isNotEmpty())
        element.set (versions::branchHead, branch.head);

    if (branch.deleted)
        element.set (versions::branchDeleted, true);

    for (const auto& [name, value] : branch.others)
        if (! isBranchProperty (name))
            element.set (name, value);

    if (! replaceFile (getBranchFile (branch.id, computer), toText (element)))
        return false;

    // The song left on it, on this computer alone; a working.xml that can't be read moved aside first, never written over.
    const auto file = getLocalFolder().getChildFile ("working.xml");
    const auto read = readWorkingFile (file);
    auto working = read.value_or (std::map<juce::String, juce::String>());

    if (const auto found = working.find (branch.id); (found != working.end() ? found->second : juce::String()) == branch.working)
        return true;

    if (branch.working.isNotEmpty())
        working[branch.id] = branch.working;
    else
        working.erase (branch.id);

    if (! read.has_value() && ! keepUnreadAside (file))
        return false;

    return writeWorking (working);
}

std::map<juce::String, juce::String> VersionStore::readWorking() const
{
    return readWorkingIn (getLocalFolder());
}

std::map<juce::String, juce::String> VersionStore::readWorkingIn (const juce::File& localFolder)
{
    return readWorkingFile (localFolder.getChildFile ("working.xml")).value_or (std::map<juce::String, juce::String>());
}

bool VersionStore::writeWorking (const std::map<juce::String, juce::String>& working)
{
    Record element { versions::WORKING, {}, {} };

    for (const auto& [branch, song] : working)
        element.children.push_back (makeRecord (versions::LEFT, { { versions::leftBranch, branch }, { versions::leftSong, song } }));

    return replaceFile (getLocalFolder().getChildFile ("working.xml"), toText (element));
}

juce::String VersionStore::readCurrentBranch() const
{
    return folder.getChildFile ("current").loadFileAsString().trim();
}

bool VersionStore::writeCurrentBranch (const juce::String& id)
{
    return replaceFile (folder.getChildFile ("current"), id);
}

//==============================================================================
namespace
{
    // A file of lines (a log, a history), read as bytes: its whole lines, and whether it was damaged. A last line without
    // its end was cut off by a crash; zero bytes are what a power loss leaves where the end of a file was never written
    // (a line holding one is left out: reading as text would stop at the first, and leave every line after it unseen).
    struct LogText
    {
        juce::StringArray lines;
        bool zeroBytes = false, damaged = false;
    };

    LogText readLogText (const juce::File& file)
    {
        LogText text;
        juce::MemoryBlock bytes;

        if (! file.existsAsFile() || ! file.loadFileAsData (bytes) || bytes.isEmpty())
            return text;

        const auto* data = static_cast<const char*> (bytes.getData());
        const auto size = bytes.getSize();
        size_t start = 0;

        for (size_t i = 0; i <= size; ++i)
        {
            if (i < size && data[i] != '\n')
                continue;

            if (i == size && start == size)
                break; // the file ended with its last line's end

            const auto length = i - start;

            if (std::memchr (data + start, 0, length) != nullptr)
                text.zeroBytes = text.damaged = true;
            else if (i == size)
                text.damaged = true; // cut off before its end
            else
                text.lines.add (juce::String::fromUTF8 (data + start, (int) length).trimCharactersAtEnd ("\r"));

            start = i + 1;
        }

        return text;
    }

    // Whether a line reads as a log's: a time, two versions or "-", a reason, a song or "-", and the name after them.
    bool isLogLine (const juce::String& line)
    {
        const auto parts = juce::StringArray::fromTokens (line, " ", {});
        return parts.size() >= 5 && parts[0].containsOnly ("0123456789") && parts[0].isNotEmpty() && parts[3].isNotEmpty();
    }
} // namespace

bool VersionStore::logBranchMove (const juce::String& branchID, const juce::String& from, const juce::String& to, const juce::String& why,
                                  const juce::String& name, const juce::String& song)
{
    const auto file = getLocalFolder().getChildFile ("logs").getChildFile (makeUsableFileName (branchID));
    jassert (! isInHeldFolder (file)); // a first save copies the folder (WholeFile.h: holdFolder())

    if (! file.getParentDirectory().createDirectory())
        return false;

    // A line a move: when, from, to, why, the song left on it, and the branch's name, which may hold spaces and comes last;
    // "-" for no version and no song. A name holds no control character (VersionsModel.h: toBranchName()), so no line end.
    // Appended and flushed to the disk as the stream closes; after damage (a line a crash cut off, zero bytes a power loss
    // left, a line of another shape), the log is written again whole, of its whole lines and this one, so that no fragment
    // stays in its middle.
    const auto orNone = [] (const juce::String& id) { return id.isNotEmpty() ? id : juce::String ("-"); };
    const auto line =
        juce::String (stamp()) + " " + orNone (from) + " " + orNone (to) + " " + why + " " + orNone (song) + " " + toBranchName (name);

    if (const auto text = readLogText (file); text.damaged)
    {
        juce::String whole;

        for (const auto& kept : text.lines)
            if (isLogLine (kept))
                whole << kept << '\n';

        return replaceFile (file, whole + line + "\n");
    }

    juce::FileOutputStream out (file);

    if (! out.openedOk())
        return false;

    out << line << '\n';
    out.flush();
    return out.getStatus().wasOk();
}
std::vector<BranchMove> VersionStore::readBranchLog (const juce::String& branchID) const
{
    return readLogFile (getLocalFolder().getChildFile ("logs").getChildFile (makeUsableFileName (branchID)));
}

std::vector<BranchMove> VersionStore::readEveryBranchLog (const juce::String& branchID) const
{
    std::vector<BranchMove> moves;

    for (const auto& local : folder.getChildFile ("local").findChildFiles (juce::File::findDirectories, false))
    {
        auto theirs = readLogFile (local.getChildFile ("logs").getChildFile (makeUsableFileName (branchID)));

        for (auto& move : theirs)
        {
            move.branch = makeUsableFileName (branchID);
            move.computer = local.getFileName();
        }

        moves.insert (moves.end(), theirs.begin(), theirs.end());
    }

    std::stable_sort (moves.begin(), moves.end(), [] (const auto& a, const auto& b) { return a.time < b.time; });
    return moves;
}

std::vector<BranchMove> VersionStore::readEveryLog (bool oldestFirst) const
{
    std::vector<BranchMove> moves;

    for (const auto& local : folder.getChildFile ("local").findChildFiles (juce::File::findDirectories, false))
    {
        for (const auto& log : local.getChildFile ("logs").findChildFiles (juce::File::findFiles, false))
        {
            auto theirs = readLogFile (log);

            for (auto& move : theirs)
            {
                move.branch = log.getFileName();
                move.computer = local.getFileName();
            }

            moves.insert (moves.end(), theirs.begin(), theirs.end());
        }
    }

    if (oldestFirst)
        std::stable_sort (moves.begin(), moves.end(), [] (const auto& a, const auto& b) { return a.time < b.time; });

    return moves;
}

std::vector<BranchMove> VersionStore::readLogFile (const juce::File& file)
{
    std::vector<BranchMove> moves;

    for (const auto& line : readLogText (file).lines)
    {
        if (! isLogLine (line))
            continue;

        // The name is the rest of the line, its spaces as they were, made as a typed one is.
        const auto parts = juce::StringArray::fromTokens (line, " ", {});
        const auto none = [] (const juce::String& part) { return part == "-" ? juce::String() : part; };
        auto name = line;

        for (int i = 0; i < 5; ++i)
            name = name.fromFirstOccurrenceOf (" ", false, false);

        moves.push_back ({ parts[0].getLargeIntValue(),
                           none (parts[1]),
                           none (parts[2]),
                           parts[3],
                           parts.size() > 5 ? toBranchName (name) : juce::String(),
                           none (parts[4]),
                           {},
                           {} });
    }

    return moves;
}

//==============================================================================
namespace
{
    // A name Phazite gives a file or a folder of the store: what makeUsableFileName() leaves of an id. A sync program's copy
    // of a file two computers wrote ("working (conflicted copy).xml", "history.sync-conflict-...") has another.
    bool isPlainName (const juce::String& name)
    {
        // not user text: the characters of a name Phazite gives
        return name.isNotEmpty() && name.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")
               && ! name.containsIgnoreCase ("conflict");
    }

    // A temporary file a write of a whole file leaves beside it as it goes (WholeFile.h, juce::TemporaryFile): none of a
    // record's. And a file the system or a file browser puts in any folder (desktop.ini, Thumbs.db, .DS_Store, .directory
    // and other dot files): no record either.
    bool isTemporary (const juce::File& file)
    {
        const auto name = file.getFileName();
        return name.contains ("_temp") || name.startsWithChar ('.') || name.equalsIgnoreCase ("desktop.ini")
               || name.equalsIgnoreCase ("Thumbs.db");
    }

    // Whether lines that don't read as they should (a log's or a history's) leave what the file names unknown: a line's
    // damage counts only where its time reads and is within the 30 days before asOf (or after it); an older line, or one
    // without a time, names nothing a sweep may now let go of, and is passed over. Zero bytes a power loss left count
    // while the newest whole line is that recent.
    bool isRecentDamage (const LogText& text, bool (*isWhole) (const juce::String&), juce::int64 asOf)
    {
        const auto isRecent = [asOf] (const juce::String& line)
        {
            const auto time = line.upToFirstOccurrenceOf (" ", false, false);
            return time.isNotEmpty() && time.containsOnly ("0123456789") && asOf - time.getLargeIntValue() <= keptByAge::dailyFor;
        };

        for (const auto& line : text.lines)
            if (! isWhole (line) && isRecent (line))
                return true;

        return text.zeroBytes && std::any_of (text.lines.begin(), text.lines.end(), isRecent);
    }

    bool isHistoryLine (const juce::String& line)
    {
        const auto parts = juce::StringArray::fromTokens (line, " ", {});
        return parts.size() >= 4 && parts[0].containsOnly ("0123456789") && parts[0].isNotEmpty();
    }
} // namespace

bool VersionStore::areRecordsWhole() const
{
    const auto now = getVersionsTime();

    // Every computer's record of every branch: a BRANCH of its folder's id.
    for (const auto& branchFolder : folder.getChildFile ("branches").findChildFiles (juce::File::findDirectories, false))
    {
        if (! isPlainName (branchFolder.getFileName()))
            return false;

        for (const auto& file : branchFolder.findChildFiles (juce::File::findFiles, false))
        {
            if (isTemporary (file))
                continue;

            // Read as a whole record, or not at all (readRecord(): a text cut short is refused).
            const auto read = readRecord (file, branchRecord);
            const auto record = read.has_value() ? NodeView::root (*read) : NodeView();

            if (! isPlainName (file.getFileName()) || ! file.hasFileExtension ("xml") || ! record.hasType (versions::BRANCH)
                || record[versions::branchID].text() != branchFolder.getFileName())
                return false;
        }
    }

    // Each computer's own folder: its songs left on branches, its Local History and its logs, and nothing else.
    for (const auto& local : folder.getChildFile ("local").findChildFiles (juce::File::findDirectories, false))
    {
        if (! isPlainName (local.getFileName()))
            return false;

        for (const auto& file : local.findChildFiles (juce::File::findFiles | juce::File::findDirectories, false))
        {
            const auto name = file.getFileName();

            if (isTemporary (file) || name == "files.xml" || name == "swept" || name == "stamped" || (name == "logs" && file.isDirectory()))
                continue;

            if (name == "working.xml")
            {
                const auto read = readRecord (file, workingRecord);

                if (! read.has_value() || ! NodeView::root (*read).hasType (versions::WORKING))
                    return false;

                continue;
            }

            if (name == "history")
            {
                if (isRecentDamage (readLogText (file), isHistoryLine, now))
                    return false;

                continue;
            }

            return false; // a file no Phazite writes there: a sync program's copy of one
        }

        for (const auto& log : local.getChildFile ("logs").findChildFiles (juce::File::findFiles, false))
        {
            if (isTemporary (log))
                continue;

            if (! isPlainName (log.getFileName()))
                return false;

            if (isRecentDamage (readLogText (log), isLogLine, now))
                return false;
        }
    }

    return true;
}

void VersionStore::settleStampFloor()
{
    // The newest time this computer ever stamped: the floor it kept (local/<computer>/stamped), its logs' and its Local
    // History's lines, and its own packs' pieces. Never lowered, and apart from the sweep's time: so a clock set back, at
    // every start (a dead battery), stamps from where the records were; one that was ahead keeps what it stamped longer.
    // A time later than ten years past the clock is no stamp of a computer's but a damaged file's, and is passed over, so
    // that the floor stays a time (and adding to it can't overflow).
    const auto local = getLocalFolder();
    const auto kept = local.getChildFile ("stamped");
    const auto stored = kept.loadFileAsString().trim();
    const auto latest = getVersionsTime() + latestStampAhead;
    juce::int64 newest = 0;

    const auto consider = [&newest, latest] (juce::int64 time)
    {
        if (time <= latest)
            newest = std::max (newest, time);
    };

    const auto readTime = [] (const juce::String& text)
    {
        // Digits alone, and few enough that they can't overflow.
        return text.isNotEmpty() && text.length() <= 15 && text.containsOnly ("0123456789") ? text.getLargeIntValue() : (juce::int64) 0;
    };

    consider (pieces.getNewestStamp());
    consider (pieces.findNewestOwnWrite());
    consider (readTime (stored));
    juce::Array<juce::File> files { local.getChildFile ("history") };
    files.addArray (local.getChildFile ("logs").findChildFiles (juce::File::findFiles, false));

    for (const auto& file : files)
        for (const auto& line : readLogText (file).lines)
            consider (readTime (line.upToFirstOccurrenceOf (" ", false, false)));

    pieces.raiseStampFloor (newest + 1); // after it: no two stamps the same

    if (newest > 0 && juce::String (newest) != stored && ! isInHeldFolder (folder))
        replaceFile (kept, juce::String (newest) + "\n");
}

juce::int64 VersionStore::getKeepingTime() const
{
    const auto now = getVersionsTime();
    const auto last = readSwept().time;
    return last <= 0 ? now : std::min (now, std::min (last, now) + sweepEvery);
}
VersionStore::Swept VersionStore::readSwept() const
{
    // Its first line when, then the versions swept whose bounces and edited messages are still to delete, a line each.
    auto lines = juce::StringArray::fromLines (getLocalFolder().getChildFile ("swept").loadFileAsString());
    lines.removeEmptyStrings();
    Swept swept;

    if (! lines.isEmpty())
    {
        swept.time = lines[0].getLargeIntValue();
        lines.remove (0);
        swept.bounces = lines;
    }

    return swept;
}
bool VersionStore::writeSwept (const Swept& swept)
{
    return replaceFile (getLocalFolder().getChildFile ("swept"),
                        juce::String (swept.time) + "\n" + swept.bounces.joinIntoString ("\n") + (swept.bounces.isEmpty() ? "" : "\n"));
}

//==============================================================================
namespace
{
    // One computer's edited messages, by commit (none for a file that isn't there); none where it can't be read, or isn't
    // one of messages.
    std::optional<std::map<juce::String, MessageEdit>> readMessagesFile (const juce::File& file)
    {
        std::map<juce::String, MessageEdit> edits;

        if (! file.exists())
            return edits;

        const auto read = readRecord (file, messagesRecord);
        const auto root = read.has_value() ? NodeView::root (*read) : NodeView();

        if (! root.hasType (versions::MESSAGES))
            return std::nullopt;

        for (const auto message : root)
        {
            if (const auto commit = message[versions::messageCommit].text(); message.hasType (versions::MESSAGE) && commit.isNotEmpty())
                edits[commit] = { message[versions::messageName].text(), message[versions::messageNote].text(),
                                  message[versions::messageChanged].text().getLargeIntValue() };
        }

        return edits;
    }
} // namespace

std::map<juce::String, MessageEdit> VersionStore::readMessages() const
{
    // Every computer's, the newest for each commit (this computer's, of two set at once).
    std::map<juce::String, MessageEdit> edits;
    const auto mine = makeUsableFileName (computer) + ".xml";
    auto files = folder.getChildFile ("messages").findChildFiles (juce::File::findFiles, false, "*.xml");
    std::stable_partition (files.begin(), files.end(), [&mine] (const juce::File& file) { return file.getFileName() == mine; });

    for (const auto& file : files)
        for (const auto& [commit, edit] : readMessagesFile (file).value_or (std::map<juce::String, MessageEdit>()))
            if (const auto found = edits.find (commit); found == edits.end() || edit.changed > found->second.changed)
                edits[commit] = edit;

    return edits;
}

bool VersionStore::writeMessage (const juce::String& versionID, const MessageEdit& edit)
{
    // This computer's file, read and written whole with the commit's message as it is now; one that can't be read moved
    // aside first, never written over.
    const auto file = folder.getChildFile ("messages").getChildFile (makeUsableFileName (computer) + ".xml");
    const auto read = readMessagesFile (file);

    if (! read.has_value() && ! keepUnreadAside (file))
        return false;

    auto edits = read.value_or (std::map<juce::String, MessageEdit>());
    edits[versionID] = edit;
    Record element { versions::MESSAGES, {}, {} };

    for (const auto& [commit, message] : edits)
        element.children.push_back (makeRecord (versions::MESSAGE, { { versions::messageCommit, commit },
                                                                     { versions::messageName, message.name },
                                                                     { versions::messageNote, message.note },
                                                                     { versions::messageChanged, message.changed } }));

    return replaceFile (file, toText (element));
}

bool VersionStore::forgetMessages (const juce::StringArray& versionIDs)
{
    // One that can't be read holds none it can tell, and is left as it is.
    const auto file = folder.getChildFile ("messages").getChildFile (makeUsableFileName (computer) + ".xml");
    const auto edits = readMessagesFile (file).value_or (std::map<juce::String, MessageEdit>());

    if (std::none_of (versionIDs.begin(), versionIDs.end(), [&edits] (const juce::String& id) { return edits.count (id) > 0; }))
        return true;

    Record element { versions::MESSAGES, {}, {} };

    for (const auto& [commit, message] : edits)
        if (! versionIDs.contains (commit))
            element.children.push_back (makeRecord (versions::MESSAGE, { { versions::messageCommit, commit },
                                                                         { versions::messageName, message.name },
                                                                         { versions::messageNote, message.note },
                                                                         { versions::messageChanged, message.changed } }));

    return replaceFile (file, toText (element));
}

std::vector<Snapshot> VersionStore::readSnapshots (juce::int64 thinAt) const
{
    return readSnapshotsIn (getLocalFolder(), thinAt != 0 ? thinAt : getVersionsTime());
}

std::vector<KeptSong> VersionStore::findKeptSongs (juce::int64 asOf) const
{
    std::vector<KeptSong> songs;
    std::set<juce::String> seen; // each once, however long another computer's history is

    // As of no time: what the files list. Only while the sweep lets go (StoreSweep.h: doesSweepLetGo()), those whose pieces
    // the store still holds, so that a song the sweep let go doesn't leave Clean Up unsure for ever; with nothing let go, a
    // song whose piece isn't here (not arrived, or in a pack that can't be read) is listed, and reading it fails, unsure.
    const auto held = [this, asOf] (const juce::String& piece) { return asOf != 0 || ! doesSweepLetGo() || pieces.has (piece); };

    for (const auto& local : folder.getChildFile ("local").findChildFiles (juce::File::findDirectories, false))
    {
        const auto computerName = local.getFileName();

        for (const auto& [branch, song] : readWorkingIn (local))
            if (song.isNotEmpty() && seen.insert (song).second)
                songs.push_back ({ song, computerName, branch, KeptSong::Kind::left, 0 });

        for (const auto& snapshot : readSnapshotsIn (local, asOf))
            if (snapshot.song.isNotEmpty() && held (snapshot.song) && seen.insert (snapshot.song).second)
                songs.push_back ({ snapshot.song, computerName, snapshot.branch, KeptSong::Kind::snapshot, snapshot.time });
    }

    // The songs left on branches deleted within 30 days, which come back with them (Recover Lost Versions).
    for (const auto& move : readEveryLog())
        if (move.why == "delete" && move.song.isNotEmpty() && (asOf == 0 || asOf - move.time <= keptByAge::dailyFor) && held (move.song)
            && seen.insert (move.song).second)
            songs.push_back ({ move.song, move.computer, move.branch, KeptSong::Kind::deleted, move.time });

    return songs;
}

std::vector<Snapshot> VersionStore::readSnapshotsIn (const juce::File& localFolder, juce::int64 thinAt)
{
    std::vector<Snapshot> snapshots;

    // A time that no clock gave (a damaged line, another program's) is passed over: one before 1970, or past the end of 2999,
    // for whose day Windows' calendar may have no answer, and writing it would end Phazite. By no clock of this computer's: one
    // set years back would pass over every snapshot, and the next one taken writes the list as it was read. Not where every
    // line counts, whatever its time (Clean Up Unused Audio's look at what anything could bring back). JUCE workaround W103
    // (docs/juce-workarounds.md).
    constexpr juce::int64 latest = 32'503'679'999'000;

    for (const auto& line : readLogText (localFolder.getChildFile ("history")).lines)
        if (const auto parts = juce::StringArray::fromTokens (line, " ", {}); parts.size() >= 4)
            if (const auto time = parts[0].getLargeIntValue(); thinAt == 0 || (time >= 0 && time <= latest))
                snapshots.push_back ({ time, parts[1], parts[2], parts.joinIntoString (" ", 3) });

    std::stable_sort (snapshots.begin(), snapshots.end(), [] (const auto& a, const auto& b) { return a.time < b.time; });

    if (thinAt == 0)
        return snapshots;

    // Thinned as of the time given, as the file is when a snapshot is written: one older than 30 days, or one an hour's or
    // a day's newer one stands for, is what the sweep lets go, so it is never offered meanwhile.
    std::vector<juce::int64> times;

    for (const auto& snapshot : snapshots)
        times.push_back (snapshot.time);

    const auto kept = keepByAge (times, thinAt);
    std::vector<Snapshot> thinned;

    for (size_t i = 0; i < snapshots.size(); ++i)
        if (kept[i])
            thinned.push_back (snapshots[i]);

    return thinned;
}
bool VersionStore::writeSnapshots (const std::vector<Snapshot>& snapshots)
{
    juce::String text;

    for (const auto& snapshot : snapshots)
        text << juce::String (snapshot.time) << ' ' << snapshot.branch << ' ' << snapshot.song << ' ' << snapshot.reason << '\n';

    return replaceFile (getLocalFolder().getChildFile ("history"), text);
}

//==============================================================================
juce::File VersionStore::getBounceFile (const juce::String& versionID) const
{
    return getBouncesFolder().getChildFile (makeUsableFileName (versionID) + ".flac");
}

std::vector<VersionRecord::File> VersionStore::hashFiles (const juce::StringArray& paths, const juce::File& projectFolder)
{
    const juce::ScopedLock sl (filesLock);
    const auto cacheFile = getLocalFolder().getChildFile ("files.xml");

    // What was read before, by path: its size, its time and its hash.
    struct Known
    {
        juce::int64 size = 0, modified = 0;
        juce::String sha256;
    };

    std::map<juce::String, Known> known;

    // A cache that can't be read is as none: what it held is read again from the files, and written over.
    if (const auto read = readRecord (cacheFile, filesRecord))
        for (const auto file : NodeView::root (*read))
            if (file.hasType (versions::FILE))
                known[file[versions::filePath].text()] = { file[versions::fileSize].text().getLargeIntValue(),
                                                           file[versions::fileModified].text().getLargeIntValue(),
                                                           file[versions::fileHash].text() };

    std::vector<VersionRecord::File> hashed;
    bool readAny = false;

    for (const auto& path : paths)
    {
        const auto file = readSongPath (path, projectFolder);

        if (! file.existsAsFile())
            continue;

        const auto size = file.getSize();
        const auto modified = file.getLastModificationTime().toMilliseconds();
        auto& entry = known[path];

        if (entry.sha256.isEmpty() || entry.size != size || entry.modified != modified)
        {
            juce::FileInputStream in (file);

            if (! in.openedOk())
                continue;

            entry = { size, modified, juce::SHA256 (in).toHexString() };
            readAny = true;
        }

        hashed.push_back ({ path, size, entry.sha256 });
    }

    if (readAny)
    {
        Record files { versions::FILES, {}, {} };

        for (const auto& [path, entry] : known)
            if (entry.sha256.isNotEmpty())
                files.children.push_back (makeRecord (versions::FILE, { { versions::filePath, path },
                                                                        { versions::fileSize, entry.size },
                                                                        { versions::fileModified, entry.modified },
                                                                        { versions::fileHash, entry.sha256 } }));

        replaceFile (cacheFile, toText (files));
    }

    return hashed;
}

template <ElementView View>
juce::StringArray findAudioFilePaths (const View& song)
{
    juce::StringArray paths;
    findAudioFilePaths (song, paths);
    return paths;
}

template juce::StringArray findAudioFilePaths (const NodeView&);
template juce::StringArray findAudioFilePaths (const ElementTree&);

juce::StringArray findAudioFilePaths (const SongState& state)
{
    // What the song's tree holds of them (findAudioFilePaths() of a view), read from the areas' values: each clip's file (a MIDI
    // clip's is none) and each device's sound files, each once, in no order the callers read (a version's files are written by
    // their paths: writeVersionRecord(); the unused audio's look gathers them in a set).
    juce::StringArray paths;
    std::set<juce::String> found;
    const auto add = [&paths, &found] (const juce::String& path)
    {
        if (path.isNotEmpty() && found.insert (path).second)
            paths.add (path);
    };

    for (const auto& [id, clip] : state.clips.clips)
        add (clip.sound.file);

    for (const auto& [id, device] : state.devices.devices)
    {
        if (device.form != DeviceValue::Form::own)
            continue;

        const auto& properties = getSoundPropertiesOf (std::string_view (device.type.toRawUTF8()));

        for (const auto& [index, path] : device.sounds)
            if (index < properties.size() && schema::isSoundFileProperty (properties[index]))
                add (path);
    }

    return paths;
}
} // namespace phazite
