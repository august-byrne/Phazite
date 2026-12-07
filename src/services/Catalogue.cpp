// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Catalogue.h"
#include "model/base/Json.h"
#include "model/base/WholeFile.h"

#include <set>

namespace phazite
{
namespace
{
    // The hosts an archive may come from: GitHub's releases alone for now. Another is added here, with what its addresses
    // look like in isArchiveAddress().
    constexpr const char* archiveHosts[] = { "github.com" };

    constexpr int maxIdLength = 64;
    constexpr const char* tooLargeProblem = "The catalogue is larger than 1 MiB, so Phazite read none of it.";

    bool isControl (juce::juce_wchar c)
    {
        return c < 0x20 || c == 0x7f;
    }

    bool hasControl (const juce::String& text)
    {
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
            if (isControl (p.getAndAdvance()))
                return true;

        return false;
    }

    // A whole number in the JSON (never a fraction or a text); none for anything else.
    std::optional<juce::int64> readWhole (const juce::var& value)
    {
        if (value.isInt() || value.isInt64())
            return (juce::int64) value;

        return std::nullopt;
    }

    // What one entry is read into, or why it is left out.
    struct Reading
    {
        CatalogueEntry entry;
        juce::String problem;

        bool fail (const juce::String& why)
        {
            if (problem.isEmpty())
                problem = why;

            return false;
        }
    };

    bool hasOnly (const juce::DynamicObject& object, std::initializer_list<const char*> names, Reading& reading, const juce::String& where)
    {
        for (const auto& property : object.getProperties())
        {
            auto known = false;

            for (const auto* name : names)
                known = known || property.name.toString() == name;

            if (! known)
                return reading.fail (where + " has a field Phazite doesn't know, " + property.name.toString().substring (0, 40));
        }

        return true;
    }

    bool readText (const juce::DynamicObject& object, const char* name, bool required, juce::String& into, Reading& reading)
    {
        const auto& value = object.getProperty (name);

        if (value.isVoid() && ! required)
            return true;

        if (! value.isString() || ! isCatalogueText (value.toString(), required))
            return reading.fail (juce::String ("its ") + name + " isn't a text of 1 to " + juce::String (maxCatalogueText) + " bytes");

        into = value.toString();
        return true;
    }

    bool readPage (const juce::DynamicObject& object, const char* name, juce::URL& into, Reading& reading)
    {
        const auto& value = object.getProperty (name);

        if (! value.isString() || ! isPageAddress (value.toString()))
            return reading.fail (juce::String ("its ") + name + " isn't an HTTPS address");

        into = juce::URL (value.toString());
        return true;
    }

    template <typename Enum, size_t size>
    bool readWord (const juce::DynamicObject& object, const char* name, const std::pair<const char*, Enum> (&words)[size], Enum& into,
                   Reading& reading)
    {
        const auto& value = object.getProperty (name);

        for (const auto& [word, meaning] : words)
        {
            if (value.isString() && value.toString() == word)
            {
                into = meaning;
                return true;
            }
        }

        return reading.fail (juce::String ("its ") + name + " isn't one of the words Phazite knows");
    }

    // The last part of a path inside an archive: what it is called once installed.
    juce::String lastPart (const juce::String& path)
    {
        return path.fromLastOccurrenceOf ("/", false, false);
    }

    bool readArchive (const juce::String& platform, const juce::var& value, CatalogueEntry::Kind kind, Reading& reading)
    {
        const auto where = "its archive for " + platform;
        const auto* object = value.getDynamicObject();

        if (object == nullptr)
            return reading.fail (where + " isn't an object");

        if (! hasOnly (*object, { "url", "size", "sha256", "plugins", "licenceFile" }, reading, where))
            return false;

        CatalogueArchive archive;
        archive.platform = platform;

        if (const auto& url = object->getProperty ("url"); url.isString() && isArchiveAddress (url.toString()))
            archive.url = juce::URL (url.toString());
        else
            return reading.fail (where + ": its url isn't the address of a release's file on GitHub");

        if (const auto size = readWhole (object->getProperty ("size")); size.has_value() && *size >= 1 && *size <= maxCatalogueArchive)
            archive.size = *size;
        else
            return reading.fail (where + ": its size isn't a whole number of bytes from 1 to 256 MiB");

        if (const auto& sha = object->getProperty ("sha256"); sha.isString() && isSha256 (sha.toString()))
            archive.sha256 = sha.toString();
        else
            return reading.fail (where + ": its sha256 isn't 64 lowercase hexadecimal digits");

        juce::StringArray names; // what each path is called once installed, which no two may share (any case)

        if (const auto& plugins = object->getProperty ("plugins"); ! plugins.isVoid())
        {
            const auto* list = plugins.getArray();

            if (list == nullptr || list->isEmpty() || list->size() > maxCatalogueArchivePlugins)
                return reading.fail (where + ": its plugins aren't a list of 1 to " + juce::String (maxCatalogueArchivePlugins) + " paths");

            for (const auto& each : *list)
            {
                const auto path = each.isString() ? readArchivePath (each.toString()) : std::nullopt;

                if (! path.has_value() || ! path->endsWithIgnoreCase (".vst3") || names.contains (lastPart (*path), true))
                    return reading.fail (where + ": a plug-in's path isn't a path inside it to a .vst3 of a name of its own");

                archive.plugins.add (*path);
                names.add (lastPart (*path));
            }
        }

        if (const auto& licence = object->getProperty ("licenceFile"); ! licence.isVoid())
        {
            const auto path = licence.isString() ? readArchivePath (licence.toString()) : std::nullopt;
            auto withinPlugin = false;

            for (const auto& plugin : archive.plugins)
                withinPlugin = withinPlugin || (path.has_value() && (*path == plugin || path->startsWith (plugin + "/")));

            if (! path.has_value() || withinPlugin || names.contains (lastPart (*path), true))
                return reading.fail (where + ": its licenceFile isn't a path inside it of a name of its own");

            archive.licenceFile = *path;
        }

        // A plug-in's archive names what to take; a sound pack's takes the pack (a later step), never plug-ins.
        if ((kind == CatalogueEntry::Kind::plugin) != ! archive.plugins.isEmpty())
            return reading.fail (where + (kind == CatalogueEntry::Kind::plugin ? ": it names no plug-in" : ": it names plug-ins"));

        reading.entry.archives.push_back (std::move (archive));
        return true;
    }

    bool readEntry (const juce::var& value, Reading& reading)
    {
        const auto* object = value.getDynamicObject();

        if (object == nullptr)
            return reading.fail ("it isn't an object");

        auto& entry = reading.entry;

        if (const auto& id = object->getProperty ("id"); id.isString() && isCatalogueId (id.toString()))
            entry.id = id.toString();
        else
            return reading.fail ("its id isn't 1 to 64 of lower case letters, digits and '-'");

        if (! hasOnly (
                *object,
                { "id", "name", "maker", "kind", "category", "what", "licence", "licenceUrl", "homepage", "version", "note", "archives" },
                reading, "it"))
            return false;

        static constexpr std::pair<const char*, CatalogueEntry::Kind> kinds[] { { "plugin", CatalogueEntry::Kind::plugin },
                                                                                { "sounds", CatalogueEntry::Kind::sounds },
                                                                                { "link", CatalogueEntry::Kind::link } };
        static constexpr std::pair<const char*, CatalogueEntry::Category> categories[] { { "instrument",
                                                                                           CatalogueEntry::Category::instrument },
                                                                                         { "effect", CatalogueEntry::Category::effect },
                                                                                         { "tool", CatalogueEntry::Category::tool } };

        if (! readText (*object, "name", true, entry.name, reading) || ! readText (*object, "maker", true, entry.maker, reading)
            || ! readWord (*object, "kind", kinds, entry.kind, reading)
            || ! readWord (*object, "category", categories, entry.category, reading)
            || ! readText (*object, "what", true, entry.what, reading) || ! readText (*object, "licence", true, entry.licence, reading)
            || ! readPage (*object, "licenceUrl", entry.licenceUrl, reading) || ! readPage (*object, "homepage", entry.homepage, reading)
            || ! readText (*object, "version", entry.kind != CatalogueEntry::Kind::link, entry.version, reading)
            || ! readText (*object, "note", false, entry.note, reading))
            return false;

        // An SPDX identifier: letters, digits, '.', '-' and '+'.
        if (! entry.licence.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-+"))
            return reading.fail ("its licence isn't an SPDX identifier");

        const auto& archives = object->getProperty ("archives");

        if (entry.kind == CatalogueEntry::Kind::link)
            return archives.isVoid() || reading.fail ("it is a link, which has no archive");

        const auto* platforms = archives.getDynamicObject();

        if (platforms == nullptr || platforms->getProperties().isEmpty())
            return reading.fail ("it has no archive");

        for (const auto& platform : platforms->getProperties())
        {
            const auto name = platform.name.toString();

            if (name != windowsPlatform && name != linuxPlatform)
                return reading.fail ("it has an archive for a platform Phazite doesn't know, " + name.substring (0, 40));

            if (! readArchive (name, platform.value, entry.kind, reading))
                return false;
        }

        return true;
    }
} // namespace

juce::String getThisPlatform()
{
#if JUCE_WINDOWS && JUCE_64BIT
    return windowsPlatform;
#elif JUCE_LINUX && JUCE_64BIT && (JUCE_INTEL || defined(__x86_64__))
    return linuxPlatform;
#else
    return {};
#endif
}

const CatalogueArchive* CatalogueEntry::findArchive (const juce::String& platform) const
{
    for (const auto& archive : archives)
        if (archive.platform == platform)
            return &archive;

    return nullptr;
}

const CatalogueEntry* Catalogue::find (const juce::String& id) const
{
    for (const auto& entry : entries)
        if (entry.id == id)
            return &entry;

    return nullptr;
}

bool isCatalogueId (const juce::String& id)
{
    return id.isNotEmpty() && id.length() <= maxIdLength && id.containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789-") && id[0] != '-';
}

bool isSha256 (const juce::String& text)
{
    return text.length() == 64 && text.containsOnly ("0123456789abcdef");
}

bool isCatalogueText (const juce::String& text, bool required)
{
    return (! required || text.isNotEmpty()) && text.getNumBytesAsUTF8() <= (size_t) maxCatalogueText && ! hasControl (text);
}

std::optional<juce::String> readArchivePath (const juce::String& path)
{
    if (! isCatalogueText (path, true) || path.containsAnyOf ("\\:") || path.startsWithChar ('/'))
        return std::nullopt;

    // Walked, it must be the path as written: no "." or "..", no empty part, no '/' at its end.
    const auto walked = walkPathWithin (path);

    if (! walked.has_value() || *walked != path)
        return std::nullopt;

    for (const auto& part : juce::StringArray::fromTokens (path, "/", {}))
        if (isReservedFileName (part) || part.endsWithChar ('.') || part.endsWithChar (' '))
            return std::nullopt;

    return path;
}

bool isArchiveHost (const juce::String& host)
{
    for (const auto* each : archiveHosts)
        if (host == each)
            return true;

    return false;
}

bool isArchiveAddress (const juce::String& address)
{
    // https://github.com/<owner>/<repo>/releases/download/<tag>/<file>, nothing more: no query, no fragment, no step.
    constexpr const char* scheme = "https://";

    if (! isPageAddress (address) || ! address.startsWith (scheme) || address.containsAnyOf ("?#\\"))
        return false;

    const auto rest = address.substring (juce::String (scheme).length());
    const auto parts = juce::StringArray::fromTokens (rest, "/", {});

    if (parts.size() != 7 || ! isArchiveHost (parts[0]) || parts[3] != "releases" || parts[4] != "download")
        return false;

    for (const auto& part : parts)
        if (part.isEmpty() || part == "." || part == "..")
            return false;

    return true;
}

bool isPageAddress (const juce::String& address)
{
    constexpr const char* scheme = "https://";

    if (! address.startsWith (scheme) || address.length() > maxCatalogueText)
        return false;

    // Printable ASCII alone, other characters percent-encoded; a host before any path, and no user name in it.
    for (auto p = address.getCharPointer(); ! p.isEmpty();)
        if (const auto c = p.getAndAdvance(); c <= 0x20 || c >= 0x7f)
            return false;

    const auto host = address.substring (juce::String (scheme).length()).upToFirstOccurrenceOf ("/", false, false);
    return host.isNotEmpty() && ! host.containsAnyOf ("@\\?#");
}

Catalogue readCatalogue (const juce::String& text)
{
    Catalogue catalogue;

    if (text.getNumBytesAsUTF8() > (size_t) maxCatalogueBytes)
    {
        catalogue.problems.add (tooLargeProblem);
        return catalogue;
    }

    const auto json = parseJson (text);
    const auto* root = json.getDynamicObject();
    const auto* list = root != nullptr ? root->getProperty ("entries").getArray() : nullptr;

    if (list == nullptr)
    {
        catalogue.problems.add ("The catalogue isn't JSON with a list of entries.");
        return catalogue;
    }

    std::set<juce::String> ids;
    int place = 0;

    for (const auto& value : *list)
    {
        ++place;

        if (place > maxCatalogueEntries)
        {
            ++catalogue.leftOut;
            continue;
        }

        Reading reading;

        if (readEntry (value, reading) && ! ids.insert (reading.entry.id).second)
            reading.fail ("an entry before it has its id");

        if (reading.problem.isNotEmpty())
        {
            ++catalogue.leftOut;
            catalogue.problems.add ("Entry " + juce::String (place)
                                    + (reading.entry.id.isNotEmpty() ? " (" + reading.entry.id + ")" : juce::String()) + ": "
                                    + reading.problem + ".");
            continue;
        }

        catalogue.entries.push_back (std::move (reading.entry));
    }

    if (place > maxCatalogueEntries)
        catalogue.problems.add ("The catalogue has more than " + juce::String (maxCatalogueEntries)
                                + " entries: Phazite read the first of them.");

    return catalogue;
}

Catalogue readCatalogueFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return { .entries = {}, .leftOut = 0, .problems = { "There is no " + file.getFullPathName() + "." } };

    if (file.getSize() > maxCatalogueBytes)
        return { .entries = {}, .leftOut = 0, .problems = { juce::String (tooLargeProblem) } };

    juce::MemoryBlock bytes;

    if (! file.loadFileAsData (bytes))
        return { .entries = {}, .leftOut = 0, .problems = { "Phazite couldn't read " + file.getFullPathName() + "." } };

    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (bytes.getData()), (int) bytes.getSize()))
        return { .entries = {}, .leftOut = 0, .problems = { "The catalogue isn't text." } };

    return readCatalogue (bytes.toString());
}

juce::File getShippedCatalogueFile()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("catalogue").getChildFile ("catalogue.json");
}
} // namespace phazite
