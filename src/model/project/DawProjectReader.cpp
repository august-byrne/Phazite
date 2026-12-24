// SPDX-License-Identifier: AGPL-3.0-or-later
// A DAWproject read (internal/DawProject.h): its texts from its zip by Phazite's own reader of XML, its audio unpacked within
// what an archive of its size can hold, and what it holds taken into a song, compared with what the song is written as.
#include "internal/DawProject.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/base/RgbColour.h"
#include "model/base/TrackColours.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/engine/AppInfo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/Project.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-project.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::project;

//==============================================================================
juce::int64 getUnpackLimit (const juce::File& archive)
{
    return std::max ((juce::int64) 64 << 20, archive.getSize() * 1100);
}

//==============================================================================
namespace
{
    std::atomic<juce::int64> bytesUnpackedOnMessageThread { 0 };

    bool holdsTheSameAs (juce::ZipFile& zip, int index, const juce::File& file)
    {
        const std::unique_ptr<juce::InputStream> entry (zip.createStreamForEntry (index));
        juce::FileInputStream existing (file);

        if (entry == nullptr || ! existing.openedOk())
            return false;

        juce::HeapBlock<char> one (1 << 16), other (1 << 16);

        for (;;)
        {
            const auto read = existing.read (one, 1 << 16);

            if (read <= 0)
                return entry->read (other, 1) <= 0;

            if (entry->read (other, read) != read || std::memcmp (one, other, (size_t) read) != 0)
                return false;
        }
    }

    // A file of the zip copied into a folder: not at all where it has a file of its name that holds the same (a DAWproject
    // Phazite wrote, coming back); no more than the entry says it holds, nor, with what came out before it (unpacked), than
    // an archive of this size can hold (getUnpackLimit()): a hostile archive never fills the disk (entries can share their
    // compressed bytes), one that doesn't fit refused before anything of it is written. In blocks, asking between them
    // whether to stop (a cancelled import), which takes back what was begun. The file, none for what can't be unpacked; and
    // whether it was made here.
    std::pair<juce::File, bool> unpackEntry (juce::ZipFile& zip, const juce::String& path, const juce::File& folder, juce::int64 limit,
                                             juce::int64& unpacked, const std::function<bool()>& shouldStop)
    {
        const auto index = zip.getIndexOfFileName (path);

        if (index < 0 || folder == juce::File())
            return {};

        // The entry's name, from its path inside the archive: relative, which a juce::File made from it asserts against.
        const auto entry = juce::File::createFileWithoutCheckingPath (
            path.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false));
        const auto name = makeUsableFileName (entry.getFileNameWithoutExtension()); // never one Windows keeps for a device
        const auto declared = zip.getEntry (index)->uncompressedSize;

        if (const auto same = folder.getChildFile (name + entry.getFileExtension());
            same.existsAsFile() && same.getSize() == declared && holdsTheSameAs (zip, index, same))
            return { same, false };

        if (declared < 0 || declared > limit - unpacked)
            return {};

        const auto target = folder.getNonexistentChildFile (name, entry.getFileExtension(), false);
        const std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (index));
        folder.createDirectory();

        if (stream == nullptr)
            return {};

        auto whole = false;

        {
            juce::FileOutputStream out (target);

            if (! out.openedOk())
            {
                target.deleteFile();
                return {};
            }

            juce::HeapBlock<char> block (1 << 16);
            juce::int64 written = 0;

            while (written < declared && ! shouldStop())
            {
                const auto read = stream->read (block, (int) std::min ((juce::int64) (1 << 16), declared - written));

                if (read <= 0 || ! out.write (block, (size_t) read))
                    break;

                written += read;
            }

            unpacked += written;

            if (juce::MessageManager::existsAndIsCurrentThread())
                bytesUnpackedOnMessageThread += written;

            char beyond = 0;
            whole = written == declared && stream->read (&beyond, 1) <= 0;
        }

        if (! whole)
        {
            target.deleteFile();
            return {};
        }

        return { target, true };
    }

    // A DAWproject's element, read as its readers below read one: a child by its type (the first of it), its children of a
    // type, an attribute's text (another's where it hasn't it), and a number. A number is read as juce::String reads one, and
    // one whose exponent that reader would overflow (model/base/Json.h: hasExponentTooLongToRead()) as the same number made
    // one it reads, past every double's or 0: so each number is read so where it is read, and a name, a path or a device's ID
    // that looks like one is never read as one (known bug 170). The element a NodeView of what a file's text was read into,
    // or a WrittenView of what the song is written as (describeDawProject()), read by the same readers.
    template <typename View>
    View childOfType (const View& element, std::string_view type)
    {
        for (const auto child : element)
            if (child.getTypeName() == type)
                return child;

        return {};
    }

    template <typename View>
    std::vector<View> childrenOfType (const View& element, std::string_view type)
    {
        std::vector<View> children;

        for (const auto child : element)
            if (child.getTypeName() == type)
                children.push_back (child);

        return children;
    }

    template <typename View>
    juce::String attributeText (const View& element, std::string_view name, const juce::String& otherwise = {})
    {
        const auto value = element.find (name);
        return value.isNone() ? otherwise : value.text();
    }

    template <typename View>
    bool holdsAttribute (const View& element, std::string_view name)
    {
        return ! element.find (name).isNone();
    }

    template <typename View>
    double attributeNumber (const View& element, std::string_view name, double otherwise = 0.0)
    {
        const auto value = element.find (name);
        return value.isNone() ? otherwise : makeExponentReadable (value.text()).getDoubleValue();
    }

    template <typename View>
    int attributeWhole (const View& element, std::string_view name, int otherwise = 0)
    {
        const auto value = element.find (name);
        return value.isNone() ? otherwise : value.whole();
    }

    // The palette's colour nearest to an element's ("#rrggbb", DAWproject's), none where it has none or no colour (TrackColours.h:
    // getNearestTrackColour(): the song holds a palette's key, which each look draws in a hue of its own).
    template <typename View>
    std::optional<TrackColourKey> attributeColour (const View& element)
    {
        if (! holdsAttribute (element, "color"))
            return std::nullopt;

        const auto colour = readColourText (attributeText (element, "color"));
        return colour.has_value() ? std::optional (getNearestTrackColour (*colour)) : std::nullopt;
    }

    // An element of what the song is written as (describeDawProject()), viewed as a NodeView views one a file's text was read
    // into: the song's own side of an import, read by the readers of the file's side, its text never written nor read again.
    // A view of the element, which outlives it.
    class WrittenView
    {
    public:
        WrittenView() noexcept = default;
        explicit WrittenView (const juce::XmlElement* e) noexcept
            : element (e)
        {
        }

        bool isValid() const noexcept { return element != nullptr; }

        std::string_view getTypeName() const noexcept
        {
            if (element == nullptr)
                return {};

            const auto& tag = element->getTagName();
            return getBytes (tag);
        }

        // An attribute's value as the file's side gives one (Held.h): its text as it is, which the element keeps.
        Held find (std::string_view name) const noexcept
        {
            if (element != nullptr)
                for (const auto& attribute : element->getAttributeIterator())
                    if (std::string_view (attribute.name.getCharPointer().getAddress()) == name)
                        return Held::ofText (getBytes (attribute.value), false);

            return {};
        }

        bool hasChildren() const noexcept { return element != nullptr && element->getFirstChildElement() != nullptr; }

        int getNumChildren() const noexcept { return element != nullptr ? element->getNumChildElements() : 0; }

        class Iterator
        {
        public:
            explicit Iterator (const juce::XmlElement* e) noexcept
                : at (e)
            {
            }

            WrittenView operator*() const noexcept { return WrittenView (at); }
            Iterator& operator++() noexcept
            {
                at = at->getNextElement();
                return *this;
            }
            bool operator== (const Iterator& other) const noexcept { return at == other.at; }
            bool operator!= (const Iterator& other) const noexcept { return at != other.at; }

        private:
            const juce::XmlElement* at;
        };

        Iterator begin() const noexcept { return Iterator (element != nullptr ? element->getFirstChildElement() : nullptr); }
        Iterator end() const noexcept { return Iterator (nullptr); }

    private:
        const juce::XmlElement* element = nullptr;
    };

    // The paths inside the archive of the audio files its clips name (Audio elements' File), each once, in the order the
    // text has them: its elements one after another, a parent before its children (XmlReader.h), with no recursion.
    juce::StringArray findAudioPaths (const xml::Document& project)
    {
        juce::StringArray paths;

        for (std::uint32_t i = 0; i < project.getNumNodes(); ++i)
            if (const NodeView element (project, i); element.getTypeName() == "Audio")
                if (const auto file = childOfType (element, "File"); file.isValid()) // not user text: DAWproject's names
                    paths.addIfNotAlreadyThere (attributeText (file, "path"));

        paths.removeEmptyStrings();
        return paths;
    }

    // What a DAWproject's texts are read within: what such a text can be (maxDawProjectText: a project.xml holds a song's
    // notes and automation points, its plug-ins' states and its audio being files of their own, so megabytes for a large
    // song), and nested no more than 512 deep. A track in a folder is nested in the folder's Track, so a DAWproject is as
    // deep as its song's folders and a few levels more: Phazite's own export of a song as deep as its file can be (256,
    // XmlReader.h) is a few levels deeper than that. The readers below walk folders and lanes without calling themselves
    // (ReadTracks::collect(), hasAutomation()); the one that does, an audio clip's events (findAudio()), goes 4 deep at most.
    constexpr int mostDawProjectDepth = 512;

    std::unique_ptr<xml::Document> readDawProjectXml (juce::MemoryBlock text, xml::Text textBetweenTags)
    {
        // Larger than such a text can be, or not UTF-8, which is no XML a DAWproject holds: none.
        if (text.getSize() > (size_t) maxDawProjectText
            || ! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (text.getData()), (int) text.getSize()))
            return nullptr;

        auto read = xml::readOther (std::make_shared<const juce::MemoryBlock> (std::move (text)), schema::getNameTable(),
                                    { .mostBytes = (size_t) maxDawProjectText, .mostDepth = mostDawProjectDepth }, textBetweenTags);

        if (read.problem != xml::Problem::none)
            return nullptr;

        return std::make_unique<xml::Document> (std::move (read.document));
    }
} // namespace

std::unique_ptr<xml::Document> readDawProjectText (juce::MemoryBlock text)
{
    return readDawProjectXml (std::move (text), xml::Text::skipped);
}

DawProjectFile readDawProject (const juce::File& file)
{
    DawProjectFile read;
    read.file = file;
    juce::ZipFile zip (file);
    const auto limit = std::min (maxDawProjectText, getUnpackLimit (file));

    // Read whole, up to what such a text can be: one larger is no DAWproject Phazite reads.
    const auto readEntry = [&zip, limit] (const char* name, xml::Text textBetweenTags) -> std::unique_ptr<xml::Document>
    {
        const auto index = zip.getIndexOfFileName (name);
        const std::unique_ptr<juce::InputStream> stream (index >= 0 ? zip.createStreamForEntry (index) : nullptr);
        juce::MemoryBlock text;

        if (stream == nullptr || (juce::int64) stream->readIntoMemoryBlock (text, (std::ptrdiff_t) limit + 1) > limit)
            return nullptr;

        return readDawProjectXml (std::move (text), textBetweenTags);
    };

    read.project = readEntry ("project.xml", xml::Text::skipped);

    if (read.project == nullptr || NodeView::root (*read.project).getTypeName() != "Project")
    {
        read.error = words::dawProject::cantRead (file.getFileName());
        read.project = nullptr;
        return read;
    }

    // The version it came from, as Phazite's comment names it: the 64 hexadecimal digits of its id, in brackets. Its metadata
    // is text between tags, read where it can be, as it says nothing else Phazite takes.
    if (const auto metadata = readEntry ("metadata.xml", xml::Text::kept))
    {
        // not user text: DAWproject's names
        if (const auto comment = childOfType (NodeView::root (*metadata), "Comment"); comment.isValid())
        {
            const auto text = metadata->getText (comment.getIndex());

            for (auto open = text.indexOfChar ('('); open >= 0; open = text.indexOfChar (open + 1, '('))
                if (const auto id = text.substring (open + 1, open + 65);
                    id.length() == 64 && id.containsOnly ("0123456789abcdef") && text[open + 65] == ')')
                    read.fromVersion = id;
        }
    }

    return read;
}

namespace
{
    // How close two of a DAWproject's numbers must be to be the same: other DAWs write fewer decimals than Phazite does.
    bool isClose (double a, double b, double within = 1.0e-5)
    {
        return std::abs (a - b) <= within * std::max (1.0, std::abs (b));
    }

    // A number a file says, as Phazite takes it: within a range, and what it is otherwise for what is no finite number.
    template <typename View>
    double readNumber (const View& element, std::string_view name, double otherwise, double low, double high)
    {
        const auto value = attributeNumber (element, name, otherwise);
        return std::isfinite (value) ? juce::jlimit (low, high, value) : otherwise;
    }

    // A DAWproject's tracks, by their elements' ids and in order: those that are the song's (not the master, nor a bounce
    // Phazite added, nor a folder, whose tracks are among them, and which are its groups), and their lanes. Of a file read
    // (NodeView), or of the song as it is written into one (WrittenView).
    template <typename View>
    struct ReadTracks
    {
        std::vector<View> tracks, groups;
        std::map<juce::String, View> byID, lanes;
        std::set<juce::String> bounces; // the bounces' ids
        View master;
        bool fromExport = false; // whether Phazite's export wrote the file, whoever saved it last (isBounce())

        // Of a file whose comment names a version of Phazite's (DawProjectFile::fromVersion), or not.
        ReadTracks (const View& project, bool namesAVersion)
        {
            // not user text: DAWproject's names
            fromExport = namesAVersion || attributeText (childOfType (project, "Application"), "name") == appName;

            if (const auto structure = childOfType (project, "Structure"); structure.isValid()) // not user text: DAWproject's names
                collect (structure);

            if (const auto arrangement = childOfType (project, "Arrangement"); arrangement.isValid()) // not user text: DAWproject's names
                if (const auto all = childOfType (arrangement, "Lanes"); all.isValid())               // not user text: DAWproject's names
                    for (const auto& lane : childrenOfType (all, "Lanes"))                            // not user text: DAWproject's names
                        lanes[attributeText (lane, "track")] = lane;
        }

        // The tracks in their order, a folder's tracks after it and before the tracks after it, without calling itself: a
        // folder's tracks as deep as its file nests them (a list of the folders it is in, each with the place it is at).
        void collect (const View& parent)
        {
            struct Level
            {
                std::vector<View> tracks;
                size_t next = 0;
            };

            std::vector<Level> levels;
            levels.push_back ({ childrenOfType (parent, "Track"), 0 }); // not user text: DAWproject's names

            while (! levels.empty())
            {
                if (levels.back().next == levels.back().tracks.size())
                {
                    levels.pop_back();

                    // The folder whose tracks those were, named by its id once they are.
                    if (! levels.empty())
                    {
                        const auto folder = levels.back().tracks[levels.back().next++];
                        byID[attributeText (folder, "id")] = folder;
                    }

                    continue;
                }

                const auto track = levels.back().tracks[levels.back().next];
                const auto channel = childOfType (track, "Channel"); // not user text: DAWproject's names

                if (channel.isValid() && attributeText (channel, "role") == "master")
                {
                    master = track;
                }
                else if (attributeText (track, "contentType").contains ("tracks"))
                {
                    groups.push_back (track);
                    levels.push_back ({ childrenOfType (track, "Track"), 0 }); // not user text: DAWproject's names
                    continue;
                }
                else if (isBounce (track, levels.back().tracks))
                {
                    bounces.insert (attributeText (track, "id"));
                }
                else
                {
                    tracks.push_back (track);
                }

                byID[attributeText (track, "id")] = track;
                ++levels.back().next;
            }
        }

        // Whether a track is a bounce Phazite's export added beside a track another DAW can't play whole (writeTrack()). Only
        // in a file that export wrote, whoever saved it last: one that says Phazite wrote it, or whose comment names a version
        // of Phazite's, as one another DAW saved again keeps. Each track's own id decides where it is as the export gives
        // it, both ways (known bug 278), so that a track another DAW added with an id of its own changes nothing for the rest:
        // a bounce's ("t12b") beside its track's ("t12") is a bounce, renamed or not, and a track's ("t12") never is,
        // whatever its name ("Bass (bounce)", the user's own beside Bass). Any other id (another DAW's, or a bounce's without
        // its track) leaves it to the names, as nothing else can tell: the track's beside it with the bounce's mark after.
        // In any other file every track is the song's, whatever its name.
        bool isBounce (const View& track, const std::vector<View>& beside) const
        {
            if (! fromExport)
                return false;

            const auto id = attributeText (track, "id");
            const auto isBeside = [&beside, &id] (const std::function<bool (const View&)>& matches)
            {
                return std::any_of (beside.begin(), beside.end(),
                                    [&id, &matches] (const View& other) { return attributeText (other, "id") != id && matches (other); });
            };

            if (isBounceID (id))
            {
                const auto pairedID = id.dropLastCharacters (1);

                if (isBeside ([&pairedID] (const View& other) { return attributeText (other, "id") == pairedID; }))
                    return true;
            }
            else if (isTrackID (id))
            {
                return false;
            }

            const auto name = attributeText (track, "name");

            if (! name.endsWith (bounceSuffix))
                return false;

            const auto twin = name.dropLastCharacters ((int) std::string_view (bounceSuffix).size());
            return isBeside ([&twin] (const View& other) { return attributeText (other, "name") == twin; });
        }

        // Whether an id is as the export writes a track's or a folder's: "t" and its number (writeTrack()).
        static bool isTrackID (const juce::String& id)
        {
            return id.length() > 1 && id.startsWithChar ('t') && id.substring (1).containsOnly ("-0123456789");
        }

        // Whether an id is as the export writes a bounce's: "t", its track's number, "b" (writeTrack()).
        static bool isBounceID (const juce::String& id)
        {
            return id.length() > 2 && id.startsWithChar ('t') && id.endsWithChar ('b')
                   && id.substring (1, id.length() - 1).containsOnly ("-0123456789");
        }

        bool isBounce (const View& track) const { return bounces.count (attributeText (track, "id")) > 0; }

        // A lane's clips, in order: those with notes, or those that play audio (findAudio()).
        std::vector<View> getClips (const View& track, bool withNotes) const
        {
            std::vector<View> clips;

            if (const auto lane = findLane (track); lane.isValid())
                for (const auto& group : childrenOfType (lane, "Clips"))    // not user text: DAWproject's names
                    for (const auto& clip : childrenOfType (group, "Clip")) // not user text: DAWproject's names
                        // not user text: DAWproject's names
                        if (childOfType (clip, "Notes").isValid() == withNotes && (withNotes || findAudio (clip).audio.isValid()))
                            clips.push_back (clip);

            return clips;
        }

        View findLane (const View& track) const
        {
            const auto lane = lanes.find (attributeText (track, "id"));
            return lane != lanes.end() ? lane->second : View();
        }

        // What an audio clip plays: its Audio, in the clip itself, in its Warps, or in a clip of its own Clips (as Bitwig
        // Studio writes one, a timeline of audio events of its own), the first there; the clip that holds it (the event, whose
        // playStart, content's unit and fades apply), its Warps if any, and where the event starts in beats from the clip.
        struct AudioEvent
        {
            View audio {}, event {}, warps {};
            double offset = 0.0;
        };

        static AudioEvent findAudio (const View& clip, int depth = 0)
        {
            if (const auto audio = childOfType (clip, "Audio"); audio.isValid()) // not user text: DAWproject's names
                return { audio, clip, {}, 0.0 };

            // not user text: DAWproject's names
            if (const auto warps = childOfType (clip, "Warps");
                warps.isValid() && childOfType (warps, "Audio").isValid()) // not user text: DAWproject's names
                return { childOfType (warps, "Audio"), clip, warps, 0.0 }; // not user text: DAWproject's names

            if (const auto inner = childOfType (clip, "Clips"); inner.isValid() && depth < 4) // not user text: DAWproject's names
            {
                for (const auto& event : childrenOfType (inner, "Clip")) // not user text: DAWproject's names
                {
                    if (auto found = findAudio (event, depth + 1); found.audio.isValid())
                    {
                        found.offset += readNumber (event, "time", 0.0, -maxSongBeats, maxSongBeats)
                                        - readNumber (clip, "playStart", 0.0, -maxSongBeats, maxSongBeats);
                        return found;
                    }
                }
            }

            return {};
        }

        static int countAudioEvents (const View& clip)
        {
            const auto inner = childOfType (clip, "Clips"); // not user text: DAWproject's names
            return inner.isValid() ? inner.getNumChildren() : 1;
        }
    };

    using FileTracks = ReadTracks<NodeView>;

    template <typename View>
    double readValue (const View& channel, std::string_view parameter, double otherwise)
    {
        const auto element = childOfType (channel, parameter);
        return element.isValid() ? attributeNumber (element, "value", otherwise) : otherwise;
    }
    // Places and lengths in beats, and times in a file, in seconds.
    constexpr double maxSeconds = 1.0e7;

    template <typename View>
    bool readMute (const View& channel)
    {
        const auto element = childOfType (channel, "Mute"); // not user text: DAWproject's names
        return element.isValid() && attributeText (element, "value") == "true";
    }

    float toDecibels (double linear)
    {
        return linear <= 0.0 ? -100.0f : (float) (20.0 * std::log10 (linear));
    }

    struct Reader
    {
        Song& song;
        const DawProjectFile& in;
        juce::StringArray notTaken {};
        juce::int64 unpacked = 0;                // what copyOut() has written, against getUnpackLimit()
        const UnpackedAudio* prepared = nullptr; // what was unpacked already, off the message thread, if it was

        void take()
        {
            // The song as it is written into one (describeDawProject()), which what the file says is compared with, read by the
            // same readers as the file, from the elements as they are written.
            const auto written = describeDawProject (song, {}, {});
            // Their file's bounces by the rule of every file's (ReadTracks::isBounce()): from Phazite's export if it says Phazite
            // wrote it or its comment names a version, which is also the only way importing it as a branch knows its version.
            // Ours are the export's own.
            const FileTracks theirs (NodeView::root (*in.project), in.fromVersion.isNotEmpty());
            const ReadTracks<WrittenView> ours (WrittenView (written.project.get()), true);
            const auto isNew = getTrackIDs (song).size() <= 1 && getClipCount() == 0;
            std::set<std::uint32_t> matched; // their tracks', by their elements
            std::vector<TrackID> gone;

            // Into a new song, the tempo, the time signature and the markers first: what its clips are placed by.
            if (isNew)
                takeTransport();

            // Each of the song's tracks, matched by Phazite's id or by its name; a new song's own, none: its tracks are the file's.
            for (const auto& track : ours.tracks)
            {
                const auto id = TrackID::fromRaw ((std::uint64_t) attributeText (track, "id").substring (1).getLargeIntValue());
                NodeView found;

                if (isNew)
                {
                    gone.push_back (id);
                    continue;
                }

                if (const auto byID = theirs.byID.find (attributeText (track, "id"));
                    byID != theirs.byID.end() && ! theirs.isBounce (byID->second))
                    found = byID->second;

                for (const auto& other : theirs.tracks)
                    if (! found.isValid() && matched.count (other.getIndex()) == 0
                        && attributeText (other, "name") == attributeText (track, "name"))
                        found = other;

                if (! found.isValid() || matched.count (found.getIndex()) > 0)
                {
                    gone.push_back (id);
                    continue;
                }

                matched.insert (found.getIndex());
                takeChannel (id, found, track);
                takeNotes (id, theirs.getClips (found, true));
            }

            if (! gone.empty())
                deleteTracks (song, gone, nullptr);

            // The channels a track's sound can go into in the file, and whether it says where any goes (tellChannel()).
            for (const auto& track : theirs.tracks)
            {
                const auto channel = childOfType (track, "Channel"); // not user text: DAWproject's names
                trackChannels.insert (attributeText (channel, "id"));
                saysOutputs = saysOutputs || attributeText (channel, "destination").isNotEmpty();
            }

            // The tracks it adds.
            for (const auto& track : theirs.tracks)
                if (matched.count (track.getIndex()) == 0)
                    addTrack (track, theirs);

            // The master's fader.
            if (theirs.master.isValid() && ours.master.isValid())
                // not user text: DAWproject's names
                takeFader ({}, childOfType (theirs.master, "Channel"),
                           childOfType (ours.master, "Channel")); // not user text: DAWproject's names

            // What a new song has no place for: the groups (their tracks came in on their own), and the master's devices.
            if (isNew)
            {
                for (const auto& group : theirs.groups)
                    notTaken.add (words::dawProject::groupNotTaken (getName (group)));

                if (theirs.master.isValid())
                    tellChannel (theirs.master, theirs);
            }
        }

        static juce::String getName (const NodeView& track)
        {
            const auto name = attributeText (track, "name").trim();
            return name.isNotEmpty() ? name : juce::String (words::dawProject::aTrack);
        }

        // The file's tracks' channels by their ids, and whether any track says where its sound goes.
        std::set<juce::String> trackChannels {};
        bool saysOutputs = false;

        // What a track's channel holds that isn't taken: its devices, each by its name, its sends, where its sound goes,
        // and its automation.
        void tellChannel (const NodeView& track, const FileTracks& theirs)
        {
            const auto channel = childOfType (track, "Channel"); // not user text: DAWproject's names
            const auto name = getName (track);

            if (const auto devices = childOfType (channel, "Devices"); devices.hasChildren()) // not user text: DAWproject's names
            {
                juce::StringArray names;

                for (const auto device : devices)
                {
                    const auto type = device.getTypeName();
                    names.add (attributeText (device, "deviceName",
                                              attributeText (device, "name", juce::String::fromUTF8 (type.data(), (int) type.size()))));
                }

                notTaken.add (words::dawProject::devicesNotTaken (name, text::joinList (names)));
            }

            if (childOfType (channel, "Sends").hasChildren()) // not user text: DAWproject's names
                notTaken.add (words::dawProject::sendsNotTaken (name));

            // Into another track, or nowhere, which a file that says where the others' goes says by leaving it out: here it
            // plays into the master, as one in a group does, which is said of the group.
            if (const auto into = attributeText (channel, "destination"); channel.isValid() && attributeText (channel, "role") != "master"
                                                                          && (into.isEmpty() ? saysOutputs : trackChannels.contains (into)))
                notTaken.add (words::dawProject::outputNotTaken (name));

            if (const auto lane = theirs.findLane (track); lane.isValid() && hasAutomation (lane))
                notTaken.add (words::dawProject::automationNotTaken (name));
        }

        // Whether a lane, or a lane in it however deep, holds points: walked without calling itself.
        static bool hasAutomation (const NodeView& lane)
        {
            std::vector<NodeView> toVisit { lane };

            while (! toVisit.empty())
            {
                const auto visiting = toVisit.back();
                toVisit.pop_back();

                for (const auto child : visiting)
                {
                    if (child.getTypeName() == "Points")
                        return true;

                    if (child.getTypeName() == "Lanes")
                        toVisit.push_back (child);
                }
            }

            return false;
        }

        int getClipCount() const { return (int) getAllClips (song).size(); }

        void takeFader (TrackID id, const NodeView& theirs, const WrittenView& ours)
        {
            // not user text: DAWproject's names
            if (const auto volume = readValue (theirs, "Volume", 1.0);
                ! isClose (volume, readValue (ours, "Volume", 1.0))) // not user text: DAWproject's names
                setChannelVolume (song, id, toDecibels (volume));

            // not user text: DAWproject's names
            if (const auto pan = readValue (theirs, "Pan", 0.5);
                ! isClose (pan, readValue (ours, "Pan", 0.5))) // not user text: DAWproject's names
                setChannelPan (song, id, (float) juce::jlimit (-1.0, 1.0, pan * 2.0 - 1.0));
        }

        void takeChannel (TrackID id, const NodeView& theirs, const WrittenView& ours)
        {
            const auto theirChannel = childOfType (theirs, "Channel"); // not user text: DAWproject's names
            const auto ourChannel = childOfType (ours, "Channel");     // not user text: DAWproject's names
            takeFader (id, theirChannel, ourChannel);

            if (const auto mute = readMute (theirChannel); mute != readMute (ourChannel))
                setTrackMuted (song, id, mute);
        }

        // Its MIDI clips' notes, clip by clip in order: those that are a note the clip has (within what the numbers keep)
        // stay as they are; the others come, and the clip's notes it hasn't go (but those a DAWproject has no place for).
        void takeNotes (TrackID id, const std::vector<NodeView>& clips)
        {
            std::vector<ClipID> ourClips;

            for (const auto& clip : getClipValues (song, id))
                if (! clip.isAudio())
                    ourClips.push_back (clip.id);

            if (ourClips.size() != clips.size())
                notTaken.addIfNotAlreadyThere (words::dawProject::clipsAddedOrTaken (getTrackName (song, id)));

            for (size_t i = 0; i < std::min (ourClips.size(), clips.size()); ++i)
            {
                const auto clipID = ourClips[i];
                const auto contentStart = getContentStart (song, clipID);
                std::vector<NoteData> unused; // the song's notes (Notes.h), each where it is among the clip's notes

                for (const auto& note : getClipNotes (song, clipID))
                    if (! note.muted && ! note.slide)
                        unused.push_back (note);

                std::vector<NodeView> added;

                for (const auto& note : childrenOfType (childOfType (clips[i], "Notes"), "Note")) // not user text: DAWproject's names
                {
                    const auto same = std::find_if (
                        unused.begin(), unused.end(),
                        [&note, contentStart] (const NoteData& ours)
                        {
                            return ours.pitch == attributeWhole (note, "key") && ours.channel == readNoteChannel (note)
                                   && isClose ((ours.start - contentStart).inBeats(), attributeNumber (note, "time"))
                                   && isClose (ours.length.inBeats(), attributeNumber (note, "duration"))
                                   && std::abs (ours.velocity - roundToNearestInt (attributeNumber (note, "vel", 0.8) * 127.0)) <= 1;
                        });

                    if (same != unused.end())
                        unused.erase (same);
                    else
                        added.push_back (note);
                }

                // Those it has that the DAWproject hasn't go, from this clip alone, as each of its clips is taken in.
                std::vector<NoteID> gone;

                for (const auto& note : unused)
                    gone.push_back (note.id);

                removeClipNotesAlone (song, clipID, gone);
                std::vector<NoteData> notesAdded;

                for (const auto& note : added)
                    notesAdded.push_back (readNote (clipID, contentStart, note));

                addNotes (song, notesAdded);
                keepWithinSong (clipID);
            }
        }

        // A clip grows to hold a note put past its end: no longer than a song's clips can be, for a note a million beats
        // along.
        void keepWithinSong (ClipID id)
        {
            if (auto clip = getClipValue (song, id); clip.has_value() && clip->length.inBeats() > maxSongBeats)
            {
                clip->length = BeatDuration::fromBeats (maxSongBeats);
                setClip (song, *clip);
            }
        }

        // A note's MIDI channel, which DAWproject counts from 0: as the song counts them, from 1 to 16.
        static int readNoteChannel (const NodeView& note) { return juce::roundToInt (readNumber (note, "channel", 0.0, 0.0, 15.0)) + 1; }

        // A DAWproject's note as a note to add to a clip (Notes.h: addNotes()).
        static NoteData readNote (ClipID clip, BeatPosition contentStart, const NodeView& note)
        {
            NoteData data;
            data.clip = clip;
            data.pitch = juce::jlimit (0, 127, attributeWhole (note, "key"));
            data.start = contentStart + BeatDuration::fromBeats (readNumber (note, "time", 0.0, -maxSongBeats, maxSongBeats));
            data.length = BeatDuration::fromBeats (readNumber (note, "duration", 1.0, 1.0 / 64.0, maxSongBeats));
            data.velocity = juce::jlimit (1, 127, juce::roundToInt (readNumber (note, "vel", 0.8, 0.0, 1.0) * 127.0));
            data.channel = readNoteChannel (note);
            return data;
        }

        // A track of the file's, added after the song's last: named so, with its colour, its fader, its pan and its mute.
        TrackID addTrackLike (const NodeView& track, const juce::String& name)
        {
            const auto tracks = getTrackIDs (song);
            const auto id = insertTrack (song, tracks.empty() ? TrackID() : tracks.back(), nullptr);

            if (! id.isValid())
                return {};

            setTrackName (song, id, name);

            if (const auto colour = attributeColour (track))
                setTrackColour (song, id, *colour);

            const auto channel = childOfType (track, "Channel");                          // not user text: DAWproject's names
            setChannelVolume (song, id, toDecibels (readValue (channel, "Volume", 1.0))); // not user text: DAWproject's names
            setChannelPan (
                song, id,
                (float) juce::jlimit (-1.0, 1.0, readValue (channel, "Pan", 0.5) * 2.0 - 1.0)); // not user text: DAWproject's names
            setTrackMuted (song, id, readMute (channel));
            return id;
        }

        // A track of the file's, with its clips. Audio and notes don't share a track in Phazite (canTrackHold()): one that
        // holds both keeps its notes, and its audio goes on a track of its own beside it, named after it, with its colour,
        // fader, pan and mute, playing where it plays (known bug 235).
        void addTrack (const NodeView& track, const FileTracks& theirs)
        {
            const auto withNotes = theirs.getClips (track, true), withAudio = theirs.getClips (track, false);
            const auto id = addTrackLike (track, attributeText (track, "name"));

            if (! id.isValid())
                return;

            tellChannel (track, theirs);
            const auto audioTrack =
                withNotes.empty() || withAudio.empty() ? id : addTrackLike (track, words::dawProject::audioTrack (getName (track)));

            for (const auto& clip : withNotes)
            {
                // A clip with its track's name gets none of its own: it is called after its track, as Phazite's are
                // (getClipName()).
                const auto start = readNumber (clip, "time", 0.0, 0.0, maxSongBeats);
                const auto name = attributeText (clip, "name");
                auto made = makeMidiClip (song, name == getTrackName (song, id) ? juce::String() : name,
                                          { BeatPosition::fromBeats (start),
                                            BeatPosition::fromBeats (start + readNumber (clip, "duration", 4.0, 0.25, maxSongBeats)) });
                made.track = id;
                made.offset = BeatDuration::fromBeats (readNumber (clip, "playStart", 0.0, 0.0, maxSongBeats));
                const auto clipID = addClip (song, made);

                if (! clipID.isValid())
                    continue;

                const auto contentStart = getContentStart (song, clipID);
                std::vector<NoteData> notes;

                for (const auto& note : childrenOfType (childOfType (clip, "Notes"), "Note")) // not user text: DAWproject's names
                    notes.push_back (readNote (clipID, contentStart, note));

                addNotes (song, notes);
                keepWithinSong (clipID);
            }

            juce::StringArray audioNotTaken;

            if (audioTrack.isValid())
                for (const auto& clip : withAudio)
                    if (const auto why = addAudioClip (audioTrack, clip); why.isNotEmpty())
                        audioNotTaken.addIfNotAlreadyThere (why);

            for (const auto& why : audioNotTaken)
                notTaken.add (words::dawProject::trackNotTaken (getName (track), why));
        }

        // An audio clip: its file copied out of the zip into the song's Audio folder, once for all the clips that play it, the
        // part of it the clip plays, its fades; and, where its warps stretch it (as Bitwig Studio's do to fit a loop to the
        // tempo), following the tempo at the tempo the warps give it. What of it isn't taken, or nothing.
        juce::String addAudioClip (TrackID track, const NodeView& clip)
        {
            const auto found = FileTracks::findAudio (clip);
            const auto file = childOfType (found.audio, "File"); // not user text: DAWproject's names
            const auto& warps = found.warps;
            const auto& event = found.event;

            if (! file.isValid())
                return words::dawProject::audioWithoutFile;

            // Where it is in the file is in seconds: as the clip's content says, or as its warps map it.
            struct Warp
            {
                double time = 0.0, contentTime = 0.0;
            };

            std::vector<Warp> points;

            if (warps.isValid() && attributeText (warps, "contentTimeUnit") == "seconds"
                && attributeText (warps, "timeUnit", "beats") == "beats") // not user text: DAWproject's names
                for (const auto& warp : childrenOfType (warps, "Warp"))   // not user text: DAWproject's names
                    points.push_back ({ readNumber (warp, "time", 0.0, -maxSongBeats, maxSongBeats),
                                        readNumber (warp, "contentTime", 0.0, 0.0, maxSeconds) });

            std::stable_sort (points.begin(), points.end(), [] (const Warp& a, const Warp& b) { return a.time < b.time; });
            const auto warped =
                points.size() >= 2 && points.back().time > points.front().time && points.back().contentTime > points.front().contentTime;

            if (! warped && attributeText (event, "contentTimeUnit", "beats") != "seconds") // not user text: DAWproject's names
                return words::dawProject::audioTimedInBeats;

            const auto copied = copyOut (attributeText (file, "path"));

            if (copied == juce::File())
                return words::dawProject::audioFilesNotIn;

            const auto start = readNumber (clip, "time", 0.0, 0.0, maxSongBeats) + found.offset + (warped ? points.front().time : 0.0);
            const auto from =
                std::min (maxSeconds - 0.001, warped ? points.front().contentTime : readNumber (event, "playStart", 0.0, 0.0, maxSeconds));
            const auto to =
                warped ? points.back().contentTime
                       : readNumber (event, "playStop", readNumber (found.audio, "duration", from + 1.0, 0.0, maxSeconds), 0.0, maxSeconds);
            auto made = makeAudioClip (song, attributeText (clip, "name", copied.getFileNameWithoutExtension()), copied,
                                       BeatPosition::fromBeats (std::max (0.0, start)),
                                       { from, std::min (maxSeconds, std::max (from + 0.001, to)) });
            made.track = track;

            // Fades in seconds, or in beats at the song's tempo.
            if (const auto unit = attributeText (clip, "fadeTimeUnit", "seconds"); unit == "seconds" || unit == "beats")
            {
                const auto toSeconds = unit == "beats" ? 60.0 / getTempo (song) : 1.0;
                made.fadeIn.seconds = readNumber (clip, "fadeInTime", 0.0, 0.0, maxSeconds) * toSeconds;
                made.fadeOut.seconds = readNumber (clip, "fadeOutTime", 0.0, 0.0, maxSeconds) * toSeconds;
            }

            const auto id = addClip (song, made);

            if (id.isValid() && warped)
            {
                setClipFollowsTempo (song, id, true);
                setClipTempo (song, id,
                              (points.back().time - points.front().time) * 60.0 / (points.back().contentTime - points.front().contentTime));
            }

            if (points.size() > 2)
                return words::dawProject::warpsInside;

            if (FileTracks::countAudioEvents (clip) > 1)
                return words::dawProject::eventsAfterFirst;

            return {};
        }

        // A file of the zip copied into the song's Audio folder: once, however many clips play it; and not at all where the
        // Audio folder has a file of its name that holds the same (a DAWproject Phazite wrote, coming back).
        std::map<juce::String, juce::File> unpackedFiles {};

        juce::File copyOut (const juce::String& path)
        {
            // Unpacked already, off the message thread (unpackDawProjectAudio()): what it unpacked, and nothing more.
            if (prepared != nullptr)
            {
                const auto found = prepared->files.find (path);
                return found != prepared->files.end() ? found->second : juce::File();
            }

            if (const auto done = unpackedFiles.find (path); done != unpackedFiles.end())
                return done->second;

            auto& file = unpackedFiles[path];
            file = unpack (path);
            return file;
        }

        juce::File unpack (const juce::String& path)
        {
            juce::ZipFile zip (in.file);
            const auto folder = song.getFile() != juce::File() ? song.getFile().getSiblingFile ("Audio") : juce::File();
            return unpackEntry (zip, path, folder, getUnpackLimit (in.file), unpacked, [] { return false; }).first;
        }

        void takeTransport()
        {
            const auto project = NodeView::root (*in.project);
            const auto transport = childOfType (project, "Transport"); // not user text: DAWproject's names

            if (const auto tempo = childOfType (transport, "Tempo"); tempo.isValid()) // not user text: DAWproject's names
                setTempo (song, readNumber (tempo, "value", 120.0, minTempo, maxTempo));

            const auto arrangement = childOfType (project, "Arrangement"); // not user text: DAWproject's names
            const auto lanes = childOfType (arrangement, "Lanes");         // not user text: DAWproject's names

            // not user text: DAWproject's names
            if (const auto automation = childOfType (arrangement, "TempoAutomation"); automation.isValid())
                takeTempoAutomation (automation, attributeText (automation, "timeUnit", attributeText (lanes, "timeUnit")) == "seconds");

            // After the tempo's changes, which place a time signature given in seconds.
            const auto signatures = childOfType (arrangement, "TimeSignatureAutomation"); // not user text: DAWproject's names
            takeTimeSignatures (childOfType (transport, "TimeSignature"), signatures,     // not user text: DAWproject's names
                                attributeText (signatures, "timeUnit", attributeText (lanes, "timeUnit")) == "seconds");

            const auto all = childrenOfType (childOfType (arrangement, "Markers"), "Marker"); // not user text: DAWproject's names

            // Each a section, up to the next.
            for (size_t i = 0; i < all.size(); ++i)
            {
                const auto start = readNumber (all[i], "time", 0.0, 0.0, maxSongBeats);
                const auto end = i + 1 < all.size() ? readNumber (all[i + 1], "time", 0.0, 0.0, maxSongBeats) : start + 32.0;
                SectionInfo section;
                section.name = attributeText (all[i], "name");
                section.length = BeatDuration::fromBeats (std::max (1.0, end - start));
                section.colour = attributeColour (all[i]);
                insertSection (song, BeatPosition::fromBeats (start), section);
            }
        }

        // The tempo's changes: each point's tempo from its time, held until the next or ramping straight to it. Times in
        // seconds become beats along the tempos before them, a ramp's as straight in time, which its ends keep.
        void takeTempoAutomation (const NodeView& automation, bool inSeconds)
        {
            struct Point
            {
                double time = 0.0, bpm = 120.0;
                bool ramps = false;
            };

            std::vector<Point> points;

            for (const auto& point : childrenOfType (automation, "RealPoint")) // not user text: DAWproject's names
                points.push_back ({ readNumber (point, "time", 0.0, -maxSongBeats, maxSongBeats),
                                    readNumber (point, "value", 120.0, minTempo, maxTempo),
                                    attributeText (point, "interpolation") == "linear" });

            std::stable_sort (points.begin(), points.end(), [] (const Point& a, const Point& b) { return a.time < b.time; });

            if (points.empty())
                return;

            std::vector<TempoChange> changes;
            auto beat = 0.0;

            for (size_t i = 0; i < points.size(); ++i)
            {
                if (! inSeconds)
                    beat = points[i].time;
                else if (i == 0)
                    beat = points[0].time * getTempo (song) / 60.0; // before it, the transport's tempo
                else
                    beat += (points[i].time - points[i - 1].time)
                            * (points[i - 1].ramps ? (points[i - 1].bpm + points[i].bpm) / 2.0 : points[i - 1].bpm) / 60.0;

                changes.push_back (
                    { BeatPosition::fromBeats (std::max (0.0, beat)), points[i].bpm, points[i].ramps ? tempoRamp : tempoJump });
            }

            // Before the first, if it starts later, the transport's tempo holds.
            takeTempoChanges (song, changes, BeatPosition());
        }

        // At most so many of a file's time signature points read, in the file's order, a hundred for each change a song takes
        // (Tempo.h: maxTimeSignaturesTaken): another program writes a point for each change, and points beyond these could only
        // land where those before them are or past the cap; the rest are counted, not read, and said.
        static constexpr int maxTimeSignaturePointsRead = 100 * maxTimeSignaturesTaken;

        // A whole number as a file writes one ("7", "-3"), at most six digits; none for any other text ("3.5", "7 beats", "").
        static std::optional<int> readWholeNumber (const juce::String& text)
        {
            const auto trimmed = text.trim();
            const auto negative = trimmed.startsWithChar ('-');
            const auto digits = negative || trimmed.startsWithChar ('+') ? trimmed.substring (1) : trimmed;

            if (digits.isEmpty() || digits.length() > 6 || ! digits.containsOnly ("0123456789"))
                return std::nullopt;

            return negative ? -digits.getIntValue() : digits.getIntValue();
        }

        // The time signatures: the transport's from the song's start (the song's own where it has none the song can hold),
        // then each point's (a time in seconds placed along the tempos taken before), as the song takes a file's (Tempo.h:
        // takeTimeSignatureChanges()): each starts a bar where the file has it. Said, each in one line of the song's: the
        // signatures it can't hold (isValid(), or a number not written as a whole one, as the file writes it), the first few by
        // name; and how many were past the cap or not read.
        void takeTimeSignatures (const NodeView& transport, const NodeView& automation, bool inSeconds)
        {
            juce::StringArray cantHold;
            auto moreCantHold = false;

            // An element's signature, or none, said, for one the song can't hold.
            const auto readSignature = [&cantHold, &moreCantHold] (const NodeView& element) -> std::optional<TimeSignature>
            {
                const auto numeratorText = attributeText (element, "numerator", "4");
                const auto denominatorText = attributeText (element, "denominator", "4");
                const auto numerator = readWholeNumber (numeratorText), denominator = readWholeNumber (denominatorText);

                if (numerator.has_value() && denominator.has_value() && isValid ({ *numerator, *denominator }))
                    return TimeSignature { *numerator, *denominator };

                const auto bounded = [] (const juce::String& text) { return text.length() > 12 ? text.substring (0, 12) + "..." : text; };

                if (const auto name = bounded (numeratorText) + "/" + bounded (denominatorText); cantHold.contains (name))
                    return std::nullopt;
                else if (cantHold.size() < 4)
                    cantHold.add (name);
                else
                    moreCantHold = true;

                return std::nullopt;
            };

            // Those read, each at its beat, in the file's order; and those past what is read, counted.
            std::vector<TimeSignatureChange> taken;
            auto notRead = 0;

            if (transport.isValid())
                if (const auto first = readSignature (transport))
                    taken.push_back ({ BeatPosition(), *first });

            for (const auto element : automation)
            {
                if (element.getTypeName() != "TimeSignaturePoint")
                    continue;

                if ((int) taken.size() >= maxTimeSignaturePointsRead)
                {
                    ++notRead;
                    continue;
                }

                const auto time = readNumber (element, "time", 0.0, 0.0, inSeconds ? maxSeconds : maxSongBeats);

                if (const auto signature = readSignature (element))
                    taken.push_back ({ BeatPosition::fromBeats (std::min (maxSongBeats, inSeconds ? toBeats (song, time).inBeats() : time)),
                                       *signature });
            }

            const auto pastCap = takeTimeSignatureChanges (song, std::move (taken), BeatPosition()) + notRead;

            if (! cantHold.isEmpty())
            {
                if (moreCantHold)
                    cantHold.add (words::dawProject::others);

                notTaken.add (words::dawProject::signaturesCantHold (cantHold.size(), text::joinList (cantHold)));
            }

            static_assert (maxTimeSignaturesTaken == 1000, "the line below says the cap");

            if (pastCap > 0)
                notTaken.add (words::dawProject::signaturesPastCap (pastCap));
        }
    };
} // namespace

juce::StringArray takeDawProject (Song& song, const DawProjectFile& in)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (in.project == nullptr)
        return { in.error };

    Reader reader { song, in };
    reader.take();
    return reader.notTaken;
}

juce::StringArray takeDawProject (Song& song, const DawProjectFile& in, const UnpackedAudio& unpacked)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (in.project == nullptr)
        return { in.error };

    Reader reader { song, in };
    reader.prepared = &unpacked;
    reader.take();
    return reader.notTaken;
}

UnpackedAudio unpackDawProjectAudio (const DawProjectFile& in, const juce::File& audioFolder, const std::function<bool()>& shouldStop,
                                     const std::function<void (float)>& progress)
{
    UnpackedAudio unpacked;

    if (in.project == nullptr)
        return unpacked;

    // The archive opened once for all of them.
    juce::ZipFile zip (in.file);
    const auto paths = findAudioPaths (*in.project);
    const auto limit = getUnpackLimit (in.file);
    juce::int64 total = 0;

    for (int i = 0; i < paths.size(); ++i)
    {
        if (shouldStop != nullptr && shouldStop())
        {
            unpacked.stopped = true;
            break;
        }

        if (progress != nullptr)
            progress ((float) i / (float) paths.size());

        const auto [file, made] =
            unpackEntry (zip, paths[i], audioFolder, limit, total, shouldStop != nullptr ? shouldStop : [] { return false; });

        if (file != juce::File())
            unpacked.files.emplace (paths[i], file);

        if (made)
            unpacked.made.push_back (file);
    }

    // Each at a path that was free, which may be one the song played before its file went (deleted meanwhile): what plays
    // the song asks the disk about its files again at its next plan (model/engine/AudioFiles.h; known bug 198).
    if (! unpacked.made.empty())
        noteFilesWritten();

    unpacked.stopped = unpacked.stopped || (shouldStop != nullptr && shouldStop());
    return unpacked;
}

void forgetUnusedAudio (const UnpackedAudio& unpacked, const Song& song)
{
    // What the song plays, by its files (its clips read by their IDs: AudioClips.h): a path within the project's folder, or one
    // from the home folder or full (WholeFile.h: readSongPath()).
    const auto folder = song.getFile().getParentDirectory();
    std::set<juce::File> played;

    for (const auto& path : findAudioFilePaths (song))
        played.insert (readSongPath (path, folder));

    for (const auto& file : unpacked.made)
        if (played.count (file) == 0)
            file.deleteFile();
}

juce::int64 countBytesUnpackedOnMessageThread()
{
    return bytesUnpackedOnMessageThread.load();
}
} // namespace phazite
