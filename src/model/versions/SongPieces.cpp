// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongPieces.h"
#include "model/base/Json.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/WholeState.h"
#include "model/base/internal/XmlReader.h"
#include "model/project/internal/Project.h"

#include <juce_cryptography/juce_cryptography.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    namespace versions = schema::versions;

    // A list of an element's notes or points this long or longer is in runs, each ending after about one in averageRun of
    // them: after one whose text's FNV-1a hash is a multiple of averageRun. Where a run ends depends on what it holds alone,
    // so that a note added, changed or taken away changes its own run, and the runs after it stay. How the writer chooses,
    // which a reader needn't know.
    constexpr int fewestInRuns = 128;
    constexpr std::uint64_t averageRun = 64;

    std::uint64_t hashForRuns (const char* data, size_t size) noexcept
    {
        std::uint64_t hash = 14695981039346656037ull; // FNV-1a, 64 bits: the same on every computer

        for (size_t i = 0; i < size; ++i)
        {
            hash ^= (std::uint8_t) data[i];
            hash *= 1099511628211ull;
        }

        return hash;
    }

    juce::MemoryBlock toBlock (juce::MemoryOutputStream& out)
    {
        return { out.getData(), out.getDataSize() };
    }

    void writePlainElement (juce::OutputStream& out, const juce::ValueTree& element)
    {
        auto properties = getPropertyTexts (element);
        sortByName (properties);
        writeStartTag (out, element.getType().toString(), properties);

        if (element.getNumChildren() == 0)
        {
            out << "/>";
            return;
        }

        out << '>';

        for (const auto& child : element)
            writePlainElement (out, child);

        out << "</" << element.getType().toString() << '>';
    }

    // What tells an element from others of its type in its parent ("TRACK:12"), as a merge's clash names it.
    juce::String describe (const juce::ValueTree& element)
    {
        return element.getType().toString() + ":" + schema::getElementKey (element);
    }

    // A text's bytes, as a juce::String holds them (UTF-8), for as long as it lives.
    std::string_view viewOf (const juce::String& text) noexcept
    {
        return { text.toRawUTF8(), text.getNumBytesAsUTF8() };
    }

    // A name's text, as an Identifier holds it (pooled: for as long as the program runs).
    std::string_view viewOf (const juce::Identifier& name) noexcept
    {
        const auto* text = name.getCharPointer().getAddress();
        return { text, std::strlen (text) };
    }

    //==============================================================================
    // What the cutter knows of an element's type from the description (Schema.h): whether it is a piece of its own, whether it
    // goes in runs, and the properties whose values are bytes and those its key is made of. Made once, by the type's number.
    struct TypeRules
    {
        bool isPiece = false, inRuns = false;
        std::vector<juce::String> bytes, keys;
    };

    const TypeRules& findRules (std::string_view type)
    {
        static const TypeRules none;
        static const std::vector<TypeRules> rules = []
        {
            std::vector<TypeRules> made;

            for (const auto* element : schema::getElements())
            {
                const auto id = element->getNameID();

                if (id == xml::unknownName)
                    continue;

                if (made.size() <= id)
                    made.resize ((size_t) id + 1);

                auto& each = made[id];
                each.isPiece = schema::isPieceOfItsOwn (element->getName());
                each.inRuns = schema::goesInRuns (element->getName());

                for (const auto& name : schema::getBytesProperties (element->getName()))
                    each.bytes.push_back (name);

                for (const auto& name : schema::getKeyProperties (element->getName()))
                    each.keys.push_back (name);
            }

            return made;
        }();

        const auto id = schema::getNameTable().find (type);
        return id < rules.size() ? rules[id] : none;
    }

    // An element with no children of a piece's own making (a reference, a _bytes, a _parameter): its properties, each name with
    // its text escaped already, in the order of their names (their bytes', as SongText.h: sortByName()), appended.
    void appendEmptyElement (std::string& into, std::string_view type,
                             std::vector<std::pair<std::string_view, std::string_view>> properties)
    {
        std::sort (properties.begin(), properties.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        into += '<';
        into += type;

        for (const auto& [name, value] : properties)
        {
            into += ' ';
            into += name;
            into += "=\"";
            into += value;
            into += '"';
        }

        into += "/>";
    }

    // A piece's reference in its place: its name, the type of what it holds, and its key as the element has it, escaped.
    void appendReference (std::string& into, const juce::String& name, std::string_view type,
                          const std::vector<std::pair<std::string_view, std::string>>& keys = {})
    {
        std::vector<std::pair<std::string_view, std::string_view>> properties { { viewOf (versions::pieceHash), viewOf (name) },
                                                                                { viewOf (versions::pieceType), type } };

        for (const auto& [key, value] : keys)
            properties.emplace_back (key, value);

        appendEmptyElement (into, viewOf (versions::PIECE), std::move (properties));
    }

    // A clip as the song's values held it as a split cut it: its value and its notes (none for a clip without), as its areas
    // hold them (ClipsValue.h, ClipNotesValue.h), each a copy that shares what it holds.
    struct ClipHeld
    {
        ClipValue value;
        std::optional<ClipNotes> notes;

        // Whether a clip of a song holds what this held: its value equal, field for field, each number exactly (ClipsValue.h:
        // ClipValue::operator==, which leaves out only what the writer leaves out, an audio clip's length), and its notes the
        // same without a look inside (ClipNotes::isSameAs(): the notes a later edit left as they were). What it writes is then
        // what this wrote (ClipsValue.h: writeClip()). Notes made again equal to these are cut again.
        bool holds (const ClipValue& other, const ClipNotes* otherNotes) const
        {
            // Its beats each exactly too: == compares them as BeatPosition does, for which a NaN is equal to any number. (An
            // audio clip's length is written by none.)
            const auto sameBeats = juce::exactlyEqual (value.start.inBeats(), other.start.inBeats())
                                   && (value.isAudio() || juce::exactlyEqual (value.length.inBeats(), other.length.inBeats()))
                                   && juce::exactlyEqual (value.offset.inBeats(), other.offset.inBeats());

            return value == other && sameBeats
                   && (notes.has_value() ? otherNotes != nullptr && notes->isSameAs (*otherNotes) : otherNotes == nullptr);
        }
    };

    // What a split keeps of a clip: what it was cut from, its reference as its track's piece holds it, and the names of its
    // pieces (its runs, its own last).
    struct KeptClip
    {
        ClipHeld held;
        std::string reference;
        std::vector<juce::String> pieces;
    };
} // namespace

// What a split kept of the clips it cut (SplitMemory, SongPieces.h): each clip by its ID, with what it was cut from, and their
// pieces' bytes.
struct SplitMemory::Kept
{
    std::map<std::uint64_t, KeptClip> clips;
    std::map<juce::String, std::shared_ptr<const juce::MemoryBlock>> pieces;
};

SplitMemory::SplitMemory() = default;
SplitMemory::~SplitMemory() = default;

namespace
{
    //==============================================================================
    // A song, or any element of one, cut into its pieces as its elements are written into it (ElementSink.h: VirtualSink),
    // with no tree and no text of the whole between: each element's text written into the piece it goes in as it comes (a
    // piece of its own begins a text of its own, which becomes a piece as it ends, its reference written in its place), its
    // properties in the order of their names as its first child begins or it ends; and once an element with as many notes or
    // points as fewestInRuns ends, they are cut into runs. A clip whose value and notes are the values a split kept (SplitMemory)
    // is given whole from what it kept, unwritten.
    class Cutter final : public VirtualSink
    {
    public:
        // kept: what the split before kept, if any; remembering: whether this one keeps what it cuts of clips, for the next.
        Cutter (SongPieces& into, const PluginParameterValues& parameterValues, const SplitMemory::Kept* kept, bool remembering)
            : result (into),
              parameters (parameterValues),
              memory (kept),
              remember (remembering)
        {
        }

        int countGiven() const noexcept { return given; }

        // What a split keeps of the clips it cut and gave.
        std::unique_ptr<SplitMemory::Kept> takeMemory()
        {
            auto made = std::make_unique<SplitMemory::Kept>();

            for (const auto& entry : clipsNow)
            {
                for (const auto& name : entry.second.pieces)
                {
                    if (made->pieces.count (name) > 0)
                        continue;

                    if (memory != nullptr)
                    {
                        if (const auto found = memory->pieces.find (name); found != memory->pieces.end())
                        {
                            made->pieces.emplace (name, found->second);
                            continue;
                        }
                    }

                    made->pieces.emplace (name, std::make_shared<const juce::MemoryBlock> (result.pieces.at (name)));
                }
            }

            made->clips = std::move (clipsNow);
            return made;
        }

    private:
        SongPieces& result;
        const PluginParameterValues& parameters;
        const SplitMemory::Kept* memory;
        bool remember = false;

        struct Pending
        {
            std::string name;             // its own copy: a writer may name a property by a text it lets go of
            size_t start = 0, length = 0; // in values
        };

        struct Open
        {
            std::string type; // its own copy, as a property's name
            const TypeRules* rules = nullptr;
            bool isPiece = false, inRuns = false, plain = false, tagWritten = false, closed = false;
            size_t text = 0;          // the text it is written into: its own if it is a piece, else its piece's
            size_t start = 0;         // where it starts in it
            size_t childrenStart = 0; // where its children start, past its start tag, its _bytes and its _parameters
            size_t runsFrom = 0;      // its children that go in runs: runChildren's from here
            int numInRuns = 0;
            bool isDevice = false;
            std::uint64_t deviceID = 0;                                 // a DEVICE's, as its ID reads (none: 0)
            std::vector<std::pair<std::string_view, std::string>> keys; // a piece's key, each text escaped
            std::vector<std::pair<std::string, juce::String>> bytes;    // its properties out of line, each with its piece
            std::optional<ClipHeld> clip; // a clip the memory hadn't: what it is cut from, and the pieces kept since it began
            size_t keptFrom = 0;
        };

        // A child that goes in runs, where its text is in its parent's.
        struct RunChild
        {
            size_t start = 0, end = 0;
        };

        std::vector<Open> open;
        size_t depth = 0;
        std::vector<std::string> texts; // a text for each piece open, the outermost first, kept for the next piece as deep
        size_t numTexts = 0;
        std::vector<Pending> pending;
        std::string values, run;
        std::vector<RunChild> runChildren;
        std::vector<juce::String> keptNames; // the pieces kept while a clip the memory hadn't is open
        std::optional<ClipHeld> clipComing;
        std::map<std::uint64_t, KeptClip> clipsNow;
        int given = 0; // clips given from what the split before kept

        Open& current() noexcept { return open[depth - 1]; }
        std::string& textFor (const Open& element) noexcept { return texts[element.text]; }

        bool isClipOpen() const
        {
            return std::any_of (open.begin(), open.begin() + (std::ptrdiff_t) depth,
                                [] (const Open& each) { return each.clip.has_value(); });
        }

        // A piece kept: its name, the SHA-256 of its bytes.
        juce::String keep (std::string_view bytes)
        {
            auto name = juce::SHA256 (bytes.data(), bytes.size()).toHexString();

            if (result.pieces.find (name) == result.pieces.end())
                result.pieces.emplace (name, juce::MemoryBlock (bytes.data(), bytes.size()));

            if (isClipOpen())
                keptNames.push_back (name);

            return name;
        }

        //==============================================================================
        void beginElement (std::string_view type) override
        {
            if (depth > 0)
                openChildren (current());

            if (depth == open.size())
                open.emplace_back();

            // Inside a note or a point, which go in runs (none in a song Phazite wrote or opened: they hold no elements), an element
            // is written in its place as it is, as a run holds it: no piece of its own, its bytes in line.
            static const TypeRules plainRules;
            const auto plain = depth > 0 && (current().inRuns || current().plain);
            auto& element = open[depth++];
            const auto& rules = plain ? plainRules : findRules (type);
            element.type.assign (type.data(), type.size());
            element.rules = &rules;
            element.plain = plain;
            element.isPiece = depth == 1 || rules.isPiece;
            element.inRuns = depth > 1 && rules.inRuns;
            element.tagWritten = element.closed = false;
            element.numInRuns = 0;
            element.isDevice = ! plain && type == viewOf (schema::DEVICE.getName());
            element.deviceID = 0;
            element.keys.clear();
            element.bytes.clear();
            element.clip = std::exchange (clipComing, std::nullopt);
            element.keptFrom = keptNames.size();
            element.runsFrom = runChildren.size();

            if (element.isPiece)
            {
                if (numTexts == texts.size())
                    texts.emplace_back();

                element.text = numTexts++;
                texts[element.text].clear();
            }
            else
            {
                element.text = open[depth - 2].text;
            }

            element.start = texts[element.text].size();
        }

        // A value, as a tree's var holds it (ElementSink.h: TreeSink) and a piece writes it (SongText.h: writeValue(), escaped):
        // into values for the start tag; a property whose value is bytes out of line, as a piece of its own.
        void setValue (std::string_view name, const juce::var& value)
        {
            // A property of the element begun last, before a child of it began, once (ElementSink.h).
            jassert (depth > 0 && ! current().tagWritten);
            jassert (std::none_of (pending.begin(), pending.end(), [name] (const Pending& each) { return each.name == name; }));
            auto& element = current();

            if (element.isDevice && name == viewOf (schema::deviceID.getName()))
            {
                element.deviceID = (std::uint64_t) value.toString().getLargeIntValue();
            }

            const auto& bytes = element.rules->bytes;
            const auto start = values.size();

            if (std::any_of (bytes.begin(), bytes.end(), [name] (const juce::String& each) { return viewOf (each) == name; }))
            {
                // Bytes that come back as the same text, out of line; others (none, or not base 64) as they are.
                const auto text = writeValue (value);

                if (const auto decoded = readBytes (text); decoded.has_value() && decoded->getSize() > 0 && writeBytes (*decoded) == text)
                {
                    element.bytes.emplace_back (std::string (name),
                                                keep ({ static_cast<const char*> (decoded->getData()), decoded->getSize() }));
                    return;
                }

                appendEscaped (values, text);
            }
            else if (value.isBool())
            {
                values += (bool) value ? '1' : '0';
            }
            else if (value.isInt() || value.isInt64())
            {
                NumberText number;
                values.append (
                    number.data(),
                    (size_t) (std::to_chars (number.data(), number.data() + number.size(), (juce::int64) value).ptr - number.data()));
            }
            else if (value.isDouble())
            {
                NumberText number;
                values += writeNumber ((double) value, number);
            }
            else
            {
                appendEscaped (values, value.toString());
            }

            pending.push_back ({ std::string (name), start, values.size() - start });
        }

        void setSwitch (std::string_view name, bool value) override { setValue (name, value); }
        void setWhole (std::string_view name, std::int64_t value) override { setValue (name, (juce::int64) value); }
        void setNumber (std::string_view name, double value) override { setValue (name, value); }
        void setText (std::string_view name, const juce::String& value) override { setValue (name, value); }
        void setVar (std::string_view name, const juce::var& value) override { setValue (name, value); }
        void setHeld (std::string_view name, const Held& value) override { setValue (name, value.toVar()); }

        //==============================================================================
        // An element's start tag, its properties in the order of their names (a piece's key kept for its reference); and where
        // it has children, or bytes or its plug-in's parameters out of line, its _bytes and its _parameters first among them.
        // Else it is closed already.
        void writeStartTag (Open& element, bool withChildren)
        {
            element.tagWritten = true;
            auto& text = textFor (element);
            std::sort (pending.begin(), pending.end(), [] (const Pending& a, const Pending& b) { return a.name < b.name; });
            text += '<';
            text += element.type;

            for (const auto& property : pending)
            {
                const std::string_view value (values.data() + property.start, property.length);
                text += ' ';
                text += property.name;
                text += "=\"";
                text += value;
                text += '"';

                if (element.isPiece && depth > 1)
                    for (const auto& key : element.rules->keys)
                        if (viewOf (key) == property.name)
                            element.keys.emplace_back (viewOf (key), std::string (value));
            }

            pending.clear();
            values.clear();

            // Its plug-in's parameters' values, if given, as a piece of their own.
            juce::String parametersPiece;

            if (element.isDevice && ! parameters.empty())
                if (const auto found = parameters.find (element.deviceID); found != parameters.end() && ! found->second.empty())
                    parametersPiece = keepParameters (found->second);

            std::sort (element.bytes.begin(), element.bytes.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });

            if (! withChildren && element.bytes.empty() && parametersPiece.isEmpty())
            {
                text += "/>";
                element.closed = true;
                return;
            }

            text += '>';

            for (const auto& [name, piece] : element.bytes)
                appendEmptyElement (text, viewOf (versions::BYTES),
                                    { { viewOf (versions::bytesHash), viewOf (piece) }, { viewOf (versions::bytesName), name } });

            if (parametersPiece.isNotEmpty())
                appendEmptyElement (text, viewOf (versions::PARAMETERS),
                                    { { viewOf (versions::parametersHash), viewOf (parametersPiece) } });

            element.childrenStart = text.size();
        }

        // A plug-in's parameters' values as a piece of their own (_parameters, a _parameter for each): its name.
        juce::String keepParameters (const std::vector<PluginParameterValue>& told)
        {
            std::string text ("<");
            text += viewOf (versions::PARAMETERS);
            text += '>';

            for (const auto& parameter : told)
            {
                std::string id, name;
                appendEscaped (id, parameter.id);
                appendEscaped (name, parameter.name);
                NumberText number;
                appendEmptyElement (text, viewOf (versions::PARAMETER),
                                    { { viewOf (versions::parameterID), id },
                                      { viewOf (versions::parameterName), name },
                                      { viewOf (versions::parameterValue), writeNumber ((double) parameter.value, number) } });
            }

            text += "</";
            text += viewOf (versions::PARAMETERS);
            text += '>';
            return keep (text);
        }

        void openChildren (Open& element)
        {
            if (! element.tagWritten)
                writeStartTag (element, true);
        }

        //==============================================================================
        // An element's notes or points in runs, once it has as many as fewestInRuns: each run a piece, ended after one whose
        // text's hash is a multiple of averageRun, and before any other child.
        void cutRuns (Open& element)
        {
            auto& text = textFor (element);
            const auto children = text.substr (element.childrenStart);
            text.resize (element.childrenStart);
            auto runOpen = false;

            const auto endRun = [&]
            {
                if (! runOpen)
                    return;

                run += "</";
                run += viewOf (versions::RUN);
                run += '>';
                appendReference (text, keep (run), viewOf (versions::RUN));
                run.clear();
                runOpen = false;
            };

            size_t from = 0;

            for (auto i = element.runsFrom; i < runChildren.size(); ++i)
            {
                const auto start = runChildren[i].start - element.childrenStart, end = runChildren[i].end - element.childrenStart;

                if (start > from)
                {
                    endRun();
                    text.append (children, from, start - from);
                }

                if (! runOpen)
                {
                    run += '<';
                    run += viewOf (versions::RUN);
                    run += '>';
                    runOpen = true;
                }

                run.append (children, start, end - start);

                if (hashForRuns (children.data() + start, end - start) % averageRun == 0)
                    endRun();

                from = end;
            }

            if (children.size() > from)
            {
                endRun();
                text.append (children, from, children.size() - from);
            }

            endRun();
        }

        void endElement() override
        {
            auto& element = current();

            if (! element.tagWritten)
                writeStartTag (element, false);

            if (! element.closed)
            {
                if (element.numInRuns >= fewestInRuns)
                    cutRuns (element);

                auto& text = textFor (element);
                text += "</";
                text += element.type;
                text += '>';
            }

            runChildren.resize (element.runsFrom);
            --depth;

            if (element.inRuns)
            {
                runChildren.push_back ({ element.start, textFor (element).size() });
                ++current().numInRuns;
                return;
            }

            if (! element.isPiece)
                return;

            --numTexts;
            const auto name = keep (texts[element.text]);

            if (depth == 0)
            {
                result.song = name;
                return;
            }

            auto& into = textFor (current());
            const auto referenceStart = into.size();
            appendReference (into, name, element.type, element.keys);

            // A clip the memory hadn't, kept for the next split: its reference and its pieces, its own last.
            if (element.clip.has_value())
            {
                const auto id = element.clip->value.id.getRaw();
                KeptClip kept { std::move (*element.clip),
                                into.substr (referenceStart),
                                { keptNames.begin() + (std::ptrdiff_t) element.keptFrom, keptNames.end() } };
                kept.pieces.push_back (name);
                clipsNow[id] = std::move (kept);
                keptNames.resize (element.keptFrom);
            }
        }

        //==============================================================================
        bool writeKeptClip (const ClipValue& value, const ClipNotes* notes) override
        {
            if (! remember)
                return false;

            const auto id = value.id.getRaw();

            if (memory != nullptr)
            {
                if (const auto found = memory->clips.find (id); found != memory->clips.end() && found->second.held.holds (value, notes))
                {
                    openChildren (current());
                    textFor (current()) += found->second.reference;

                    for (const auto& name : found->second.pieces)
                        if (result.pieces.find (name) == result.pieces.end())
                            result.pieces.emplace (name, *memory->pieces.at (name));

                    clipsNow[id] = found->second;
                    ++given;
                    return true;
                }
            }

            clipComing = ClipHeld { value, notes != nullptr ? std::optional<ClipNotes> (*notes) : std::nullopt };
            return false;
        }
    };

    //==============================================================================
    // Whether a text is a name XML takes, as juce::XmlElement::isValidXmlName() tells it: a letter, "_" or ":" first, then those,
    // digits, "-", "." and the characters past ASCII XML 1.0 allows in names.
    bool isNameStart (juce::juce_wchar c) noexcept
    {
        return c == ':' || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0xc0 && c <= 0xd6)
               || (c >= 0xd8 && c <= 0xf6) || (c >= 0xf8 && c <= 0x2ff) || (c >= 0x370 && c <= 0x37d) || (c >= 0x37f && c <= 0x1fff)
               || (c >= 0x200c && c <= 0x200d) || (c >= 0x2070 && c <= 0x218f) || (c >= 0x2c00 && c <= 0x2fef)
               || (c >= 0x3001 && c <= 0xd7ff) || (c >= 0xf900 && c <= 0xfdcf) || (c >= 0xfdf0 && c <= 0xfffd)
               || (c >= 0x10000 && c <= 0xeffff);
    }
    bool isNameBody (juce::juce_wchar c) noexcept
    {
        return isNameStart (c) || c == '-' || c == '.' || (c >= '0' && c <= '9') || c == 0xb7 || (c >= 0x300 && c <= 0x36f)
               || (c >= 0x203f && c <= 0x2040);
    }

    bool isValidXmlName (const juce::String& text)
    {
        auto p = text.getCharPointer();

        if (p.isEmpty() || ! isNameStart (p.getAndAdvance()))
            return false;

        while (! p.isEmpty())
            if (! isNameBody (p.getAndAdvance()))
                return false;

        return true;
    }

    // What a reference names, made of what the reference says of it: a stand-in, its type and key alone (for the pieces a piece
    // names: findReferences()).
    juce::ValueTree makeStandIn (const NodeView& reference)
    {
        const auto type = reference[versions::pieceType].text();

        if (! isValidXmlName (type))
            return {}; // a damaged reference names no type an element can have

        juce::ValueTree standIn (type);

        for (int i = 0; i < reference.getNumProperties(); ++i)
            if (! reference.getPropertyNameText (i).starts_with ('_'))
                standIn.setProperty (reference.getPropertyName (i), reference.getProperty (i).text(), nullptr);

        standIn.setProperty (versions::missing, true, nullptr);
        return standIn;
    }

    // A piece's elements joined into one Document, each piece read by Phazite's reader of XML (XmlReader.h), its bytes kept by
    // the Document; a piece's reference in its place made the piece's element (or a run's elements), a _bytes' piece the
    // property it names, in base 64 (SongText.h: writeBytes()); what can't be read a stand-in (xml::Node::keptOut), listed, or
    // the whole join fails.
    struct Joiner
    {
        const ReadPiece& read;
        PluginParameterValues* parameters;
        std::vector<MissingPiece>* missing; // given: as much as can be read, with stand-ins for the rest
        bool failed = false;
        xml::Document joined {};

        std::optional<xml::Read> parse (const juce::String& name) const
        {
            auto bytes = read (name);

            // A piece whose bytes are no UTF-8 text is damaged, as one whose text is no XML.
            if (! bytes.has_value()
                || ! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (bytes->getData()), (int) bytes->getSize()))
                return std::nullopt;

            auto piece = xml::read (std::make_shared<const juce::MemoryBlock> (std::move (*bytes)), schema::getNameTable());

            if (piece.problem != xml::Problem::none)
                return std::nullopt;

            return piece;
        }

        // A piece that couldn't be read: listed, or the whole join fails.
        void lose (juce::StringArray path, const juce::String& what, const juce::String& piece)
        {
            if (missing == nullptr)
            {
                failed = true;
                return;
            }

            path.add (what);
            missing->push_back ({ path, piece });
        }

        // An element joined so far, as a merge's clash names it ("TRACK:12").
        juce::String describe (std::uint32_t element) const
        {
            const NodeView view (joined, element);
            return juce::String::fromUTF8 (view.getTypeName().data(), (int) view.getTypeName().size()) + ":" + schema::getElementKey (view);
        }

        void markMissing (std::uint32_t element)
        {
            joined.setAttribute (element, xml::unknownName, viewOf (versions::missing), Held (true));
            joined.setFlags (element, xml::Node::keptOut);
        }

        // What a reference names, made of what the reference says of it: a stand-in in its place, its type and key alone; its
        // description (describe()), or that of no element where the reference names no type an element can have.
        juce::String addStandIn (const NodeView& reference, std::uint32_t parent)
        {
            const auto type = reference.find (viewOf (versions::pieceType)).text();

            if (! isValidXmlName (type))
                return ":"; // a damaged reference names no type an element can have

            if (missing == nullptr)
                return {};

            const auto typeText = joined.keep (type.toStdString());
            const auto standIn = joined.addElement (parent, schema::getNameTable().find (typeText), typeText);

            for (int i = 0; i < reference.getNumProperties(); ++i)
                if (const auto name = reference.getPropertyNameText (i); ! name.starts_with ('_'))
                    joined.addAttribute (standIn, reference.getPropertyNameID (i), name, reference.getProperty (i));

            markMissing (standIn);
            return describe (standIn);
        }

        void readParameters (std::uint32_t device, const juce::String& name)
        {
            const auto piece = parse (name);

            if (! piece.has_value() || parameters == nullptr)
                return;

            auto& values = (*parameters)[(std::uint64_t) NodeView (joined, device)[schema::deviceID].text().getLargeIntValue()];

            for (const auto parameter : NodeView::root (piece->document))
                if (parameter.getTypeName() == viewOf (versions::PARAMETER))
                    values.push_back ({ parameter.find (viewOf (versions::parameterID)).text(),
                                        parameter.find (viewOf (versions::parameterName)).text(),
                                        readFloat (parameter.find (viewOf (versions::parameterValue)).text()) });
        }

        // A piece's elements from one of them (a run's each), added under an element of the joined one (none: the root): its
        // bytes kept by the joined Document once, what its reader noted noted there.
        void convert (const xml::Document& piece, std::uint32_t index, std::uint32_t parent, const juce::StringArray& path)
        {
            takeIn (piece);
            convertElement (piece, index, parent, path);
        }

        void takeIn (const xml::Document& piece)
        {
            joined.keepBytesOf (piece);
            joined.notes.replacedBytes = joined.notes.replacedBytes || piece.notes.replacedBytes;
            joined.notes.attributeTwice = joined.notes.attributeTwice || piece.notes.attributeTwice;
            joined.notes.documentType = joined.notes.documentType || piece.notes.documentType;
        }

        // An element of a piece's Document, and everything in it, added under an element of the joined one.
        void convertElement (const xml::Document& piece, std::uint32_t index, std::uint32_t parent, juce::StringArray path)
        {
            const NodeView element (piece, index);
            const auto made = joined.addElement (parent, element.getTypeID(), element.getTypeName());

            for (int i = 0; i < element.getNumProperties(); ++i)
                joined.addAttribute (made, element.getPropertyNameID (i), element.getPropertyNameText (i), element.getProperty (i));

            path.add (describe (made));

            for (const auto child : element)
            {
                const auto type = child.getTypeName();

                if (type == viewOf (versions::BYTES))
                {
                    const auto hash = child.find (viewOf (versions::bytesHash)).text();
                    const auto name = child.find (viewOf (versions::bytesName)).text();

                    // A damaged piece may name no property an element can have (none, or no name XML can write): left out.
                    if (! isValidXmlName (name))
                        continue;

                    if (const auto bytes = read (hash))
                    {
                        const auto nameText = joined.keep (name.toStdString());
                        joined.setAttribute (made, schema::getNameTable().find (nameText), nameText,
                                             Held::ofText (joined.keep (writeBytes (*bytes).toStdString()), false));
                    }
                    else
                    {
                        lose (path, versions::BYTES.toString() + ":" + name, hash);
                        markMissing (made);
                    }
                }
                else if (type == viewOf (versions::PARAMETERS))
                {
                    readParameters (made, child.find (viewOf (versions::parametersHash)).text());
                }
                else if (type == viewOf (versions::PIECE))
                {
                    const auto hash = child.find (viewOf (versions::pieceHash)).text();
                    const auto pieceType = child.find (viewOf (versions::pieceType)).text();
                    const auto held = parse (hash);
                    const auto heldType = held.has_value() ? NodeView::root (held->document).getTypeName() : std::string_view();

                    if (! held.has_value() || heldType != std::string_view (pieceType.toRawUTF8()))
                    {
                        // A run lost: the element it is in stands in for itself. Another piece: a stand-in in its place.
                        if (pieceType == versions::RUN.toString())
                        {
                            lose (path, pieceType, hash);
                            markMissing (made);
                        }
                        else
                        {
                            lose (path, addStandIn (child, made), hash);
                        }

                        continue;
                    }

                    if (pieceType == versions::RUN.toString())
                    {
                        takeIn (held->document);

                        for (const auto inRun : NodeView::root (held->document))
                            convertElement (held->document, inRun.getIndex(), made, path);
                    }
                    else
                    {
                        convert (held->document, held->document.getRoot(), made, path);
                    }
                }
                else if (! type.starts_with ('_')) // the store's own, which this build doesn't know: left out
                {
                    convertElement (piece, child.getIndex(), made, path);
                }
            }
        }
    };

    //==============================================================================
    // Whether a song holds each item's ID once, and each clip each note's, every one of them one the checks keep (above 0,
    // below 2^62), where the checks look (elements of the types Phazite knows: Schema.h, isKnownType(); a stand-in left out),
    // and isn't one the checks give its IDs anew (Schema.h: mustGiveIDsAnew(), the loader's one rule): else they give some
    // anew (SongLoader.cpp: keepIDs()).
    bool holdsEachIDOnce (const NodeView& song)
    {
        std::set<std::uint64_t> items;
        auto once = true;
        const auto take = [&once] (std::set<std::uint64_t>& seen, const Held& value)
        {
            const auto id = value.id();
            once = once && id > 0 && id < schema::maxID && seen.insert (id).second;
        };

        // A lambda handed itself, not a std::function that holds it, which would allocate on libstdc++ for its three
        // references.
        const auto visit = [&items, &take] (const auto& self, const NodeView& element) -> void
        {
            for (const auto child : element)
            {
                // As the loader walks a song: a stand-in, and an element of a type Phazite doesn't know, which it keeps as it
                // is, with everything in it.
                if (! child.isKnown())
                    continue;

                if (child.hasType (schema::CLIP))
                {
                    std::set<std::uint64_t> notes;

                    for (const auto note : child)
                        if (note.hasType (schema::NOTE))
                            take (notes, note[schema::noteID]);
                }

                const auto type = child.getType();

                if (! child.hasType (schema::NOTE))
                    for (const auto* property : { &schema::trackID, &schema::channelFader, &schema::channelVCA })
                        if (schema::holdsID (type, *property) && (property == &schema::trackID || child.hasProperty (*property)))
                            take (items, child[*property]);

                self (self, child);
            }
        };

        visit (visit, song);
        return once && ! mustGiveIDsAnew (findLargestID (song), song[schema::nextID].id());
    }

    // Whether a joined song holds a stand-in for what couldn't be read: then it is read in part.
    bool holdsStandIn (const NodeView& element)
    {
        if (element.isKeptOut())
            return true;

        for (const auto child : element)
            if (holdsStandIn (child))
                return true;

        return false;
    }
} // namespace

juce::String getPieceName (const juce::MemoryBlock& block)
{
    return juce::SHA256 (block).toHexString();
}

namespace
{
    std::atomic<int> songsSplit { 0 }, songsSplitOnMessageThread { 0 };
    std::atomic<SplitReference> splitReference { nullptr };

    void countSplit()
    {
        ++songsSplit;

        if (juce::MessageManager::existsAndIsCurrentThread())
            ++songsSplitOnMessageThread;
    }

    // A tree's element cut as the song's state is: walked into the same cutter.
    SongPieces cutTree (const juce::ValueTree& element, const PluginParameterValues& parameters)
    {
        SongPieces result;

        // No element at all: a piece of no type, as a tree's text writes it.
        if (! element.isValid())
        {
            const juce::MemoryBlock nothing ("</>", 3);
            result.song = getPieceName (nothing);
            result.pieces.emplace (result.song, nothing);
            return result;
        }

        Cutter cutter (result, parameters, nullptr, false);
        copyElement (TreeView (element), static_cast<VirtualSink&> (cutter));
        return result;
    }

    // The first piece in which two splits of a song differ, said (none where they are the same), for the check.
    juce::String findDifference (const SongPieces& cut, const SongPieces& reference)
    {
        if (cut.song != reference.song)
            return "the song's piece";

        if (cut.pieces.size() != reference.pieces.size())
            return "the number of pieces";

        for (const auto& [name, bytes] : cut.pieces)
            if (const auto found = reference.pieces.find (name); found == reference.pieces.end() || found->second != bytes)
                return name;

        return {};
    }
} // namespace

SongsSplit countSongsSplit()
{
    return { songsSplit.load(), songsSplitOnMessageThread.load() };
}

void setSplitReference (SplitReference reference)
{
    splitReference = reference;
}

SplitReference getSplitReference()
{
    return splitReference.load();
}

SongPieces splitSong (const SongState& state, const PluginParameterValues& parameters, SplitMemory* memory)
{
    countSplit();
    SongPieces result;
    const auto* kept = memory != nullptr ? memory->kept.get() : nullptr;
    Cutter cutter (result, parameters, kept, memory != nullptr);
    writeSongInto (cutter, state);

    if (memory != nullptr)
    {
        memory->kept = cutter.takeMemory();
        memory->clipsGiven = cutter.countGiven();
    }

    // In the tests, the same as a second writer's pieces of the song written as a tree (setSplitReference()).
    if (const auto reference = splitReference.load(); reference != nullptr)
    {
        [[maybe_unused]] const auto difference = findDifference (result, reference (writeSongTree (state), parameters));
        jassert (difference.isEmpty());
    }

    return result;
}

SongPieces splitSong (const juce::ValueTree& song, const PluginParameterValues& parameters)
{
    if (song.hasType (schema::PHAZITE))
        countSplit();

    return cutTree (song, parameters);
}

std::optional<xml::Document> joinSongDocument (const juce::String& name, const ReadPiece& read, PluginParameterValues* parameters,
                                               std::vector<MissingPiece>* missing)
{
    Joiner joiner { read, parameters, missing };
    const auto piece = joiner.parse (name);

    if (! piece.has_value())
    {
        if (missing != nullptr)
            missing->push_back ({ {}, name });

        return std::nullopt;
    }

    joiner.convert (piece->document, piece->document.getRoot(), xml::Node::none, {});

    if (joiner.failed)
        return std::nullopt;

    return std::move (joiner.joined);
}

namespace
{
    // What no version holds, taken out of a commit's song once the passes made it consistent (loadCommitDocument()).
    void takeOutWhatIsNoVersions (xml::Document& joined)
    {
        auto song = NodeRef::root (joined);

        for (auto child : song)
            if (child.hasType (schema::MERGING))
                child.remove();

        song.removeProperty (schema::versionsBranch);
        song.removeProperty (schema::versionsBase);
    }
} // namespace

std::optional<SongState> loadCommitDocument (xml::Document& joined, const juce::File& projectFolder)
{
    if (! NodeView::root (joined).hasType (schema::PHAZITE))
        return std::nullopt;

    makeDocumentConsistent (joined, projectFolder, ReadAs::whole);
    takeOutWhatIsNoVersions (joined);
    return readConsistentSong (joined);
}

juce::ValueTree joinSong (const juce::String& name, const ReadPiece& read, PluginParameterValues* parameters,
                          std::vector<MissingPiece>* missing, const juce::File& projectFolder, bool* idsGivenAnew, JoinedAs as)
{
    if (idsGivenAnew != nullptr)
        *idsGivenAnew = false;

    auto joined = joinSongDocument (name, read, parameters, missing);

    if (! joined.has_value())
        return {};

    const auto root = NodeView::root (*joined);

    // A piece that is no song (a track's, joined alone): its numbers made readable alone, as it is.
    if (! root.hasType (schema::PHAZITE))
    {
        makeExponentsReadable (*joined);
        TreeSink sink;
        copyElement (root, sink);
        return sink.take();
    }

    if (idsGivenAnew != nullptr)
        *idsGivenAnew = ! holdsEachIDOnce (root);

    // Read whole, the song as it opens, as the song holds it (SongState.h: writeSongTree()). Read in part, what names an ID it
    // hasn't may name what wasn't read: kept, for the song it is taken into to judge, its stand-ins in their places, each
    // element as the passes left it. The project's file isn't read: the checks take the folder it is in.
    if (! holdsStandIn (root))
    {
        const auto state = as == JoinedAs::commit ? loadCommitDocument (*joined, projectFolder) : loadSong (*joined, projectFolder);
        return state.has_value() ? writeSongTree (*state) : juce::ValueTree();
    }

    makeDocumentConsistent (*joined, projectFolder, ReadAs::inPart);

    if (as == JoinedAs::commit)
        takeOutWhatIsNoVersions (*joined);
    TreeSink sink;
    copyElement (NodeView::root (*joined), sink);
    return sink.take();
}

std::optional<SongInPart> joinSongInPart (const juce::String& name, const ReadPiece& read, PluginParameterValues* parameters,
                                          std::vector<MissingPiece>* missing, const juce::File& projectFolder, bool* idsGivenAnew,
                                          JoinedAs as)
{
    if (idsGivenAnew != nullptr)
        *idsGivenAnew = false;

    auto joined = joinSongDocument (name, read, parameters, missing);

    if (! joined.has_value())
        return std::nullopt;

    const auto root = NodeView::root (*joined);

    if (! root.hasType (schema::PHAZITE))
        return std::nullopt;

    if (idsGivenAnew != nullptr)
        *idsGivenAnew = ! holdsEachIDOnce (root);

    // Read whole, as joinSong() reads it.
    if (! holdsStandIn (root))
    {
        auto state = as == JoinedAs::commit ? loadCommitDocument (*joined, projectFolder) : loadSong (*joined, projectFolder);

        if (! state.has_value())
            return std::nullopt;

        return SongInPart { std::move (*state), {} };
    }

    // Read in part: made consistent as joinSong() makes it, then its stand-ins kept beside it and taken out, so that the
    // song's readers read the rest.
    makeDocumentConsistent (*joined, projectFolder, ReadAs::inPart);

    if (as == JoinedAs::commit)
        takeOutWhatIsNoVersions (*joined);

    std::vector<NodeView> standIns;
    SongInPart song;
    song.standIns = findStandIns (NodeView::root (*joined), &standIns);

    for (const auto& standIn : standIns)
        joined->takeOut (standIn.getIndex());

    song.state = readSongElements (NodeView::root (*joined));
    return song;
}

SongInPart readSongTreeInPart (const juce::ValueTree& consistent)
{
    if (! consistent.hasType (schema::PHAZITE))
        return {};

    if (! holdsStandIn (consistent))
        return SongInPart { readSongTree (consistent), {} };

    // A copy, the stand-ins taken out of it once they are kept, each from its own parent.
    const auto copy = consistent.createCopy();
    std::vector<TreeView> standIns;
    SongInPart song;
    song.standIns = findStandIns (TreeView (copy), &standIns);

    for (const auto& standIn : standIns)
    {
        auto element = standIn.getTree();
        element.getParent().removeChild (element, nullptr);
    }

    song.state = readSongTree (copy);
    return song;
}

bool holdsStandIn (const juce::ValueTree& element)
{
    if (element.hasProperty (schema::versions::missing))
        return true;

    for (const auto& child : element)
        if (holdsStandIn (child))
            return true;

    return false;
}

std::vector<PieceReference> findReferences (const juce::MemoryBlock& piece, bool* unknown)
{
    // A piece whose bytes are no UTF-8 text (a plug-in's state) names nothing, as one whose text is no XML.
    std::vector<PieceReference> found;

    if (unknown != nullptr)
        *unknown = false;

    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (piece.getData()), (int) piece.getSize()))
        return found;

    // Read by Phazite's reader of XML (XmlReader.h), as a piece is joined, within a song's limits. One it refuses names none
    // it can tell, though it may name some (another writer's text, as a piece's bytes are checked against its name).
    const auto read = xml::readOther (std::make_shared<const juce::MemoryBlock> (piece), schema::getNameTable());

    if (read.problem != xml::Problem::none)
    {
        if (unknown != nullptr)
        {
            const std::string_view text (static_cast<const char*> (piece.getData()), piece.getSize());

            for (const auto* type : { &versions::PIECE, &versions::BYTES, &versions::PARAMETERS })
                *unknown = *unknown || text.find ("<" + type->toString().toStdString()) != std::string_view::npos;
        }

        return found;
    }

    // The elements in the text's order, a parent before its children (XmlReader.h), without recursion: a reference, and
    // nothing inside it, under the piece's element.
    const auto& document = read.document;
    std::vector<bool> inReference (document.getNumNodes(), false);

    for (std::uint32_t i = 1; i < document.getNumNodes(); ++i)
    {
        const NodeView child (document, i);
        const auto parent = document.node (i).parent;

        if (inReference[parent])
        {
            inReference[i] = true;
            continue;
        }

        inReference[i] = true;

        if (child.hasType (versions::PIECE))
        {
            const auto type = child[versions::pieceType].text();
            found.push_back (
                { child[versions::pieceHash].text(), type == versions::RUN.toString() ? type : describe (makeStandIn (child)) });
        }
        else if (child.hasType (versions::BYTES))
        {
            found.push_back ({ child[versions::bytesHash].text(), versions::BYTES.toString() + ":" + child[versions::bytesName].text() });
        }
        else if (child.hasType (versions::PARAMETERS))
        {
            found.push_back ({ child[versions::parametersHash].text(), versions::PARAMETERS.toString() });
        }
        else
        {
            inReference[i] = false;
        }
    }

    return found;
}

juce::MemoryBlock writeElement (const juce::ValueTree& element)
{
    juce::MemoryOutputStream out;
    writePlainElement (out, element);
    return toBlock (out);
}

juce::ValueTree readElement (const juce::MemoryBlock& block)
{
    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (block.getData()), (int) block.getSize()))
        return {};

    // Read by Phazite's reader of XML (XmlReader.h), which leaves out the text between tags.
    const auto read = xml::read (std::make_shared<const juce::MemoryBlock> (block), schema::getNameTable());

    if (read.problem != xml::Problem::none)
        return {};

    TreeSink sink;
    copyElement (NodeView::root (read.document), sink);
    return sink.take();
}
} // namespace phazite
