// SPDX-License-Identifier: AGPL-3.0-or-later
// The tests' trees given to the model's functions that take its own (TreeForm.h).
#include "TreeForm.h"

#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/WholeState.h"
#include "model/base/internal/XmlReader.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/StandIns.h"
#include "model/versions/internal/VersionHistory.h"
#include "model/versions/internal/VersionStore.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::test
{
ElementTree toElementTree (const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return {};

    ElementTree element (tree.getType());

    for (int i = 0; i < tree.getNumProperties(); ++i)
        element.setProperty (tree.getPropertyName (i), tree.getProperty (tree.getPropertyName (i)));

    for (const auto& child : tree)
        element.appendChild (toElementTree (child));

    return element;
}

juce::ValueTree toValueTree (const ElementTree& element)
{
    if (! element.isValid())
        return {};

    juce::ValueTree tree (element.getType());

    for (int i = 0; i < element.getNumProperties(); ++i)
        tree.setProperty (element.getPropertyName (i), element.getValue (element.getPropertyName (i)), nullptr);

    for (const auto child : element)
        tree.appendChild (toValueTree (child), nullptr);

    return tree;
}

InPlace inPlace (const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return {};

    // The root the tree is in, and the indices from it down to the tree.
    std::vector<int> indices;
    auto root = tree;

    for (auto parent = root.getParent(); parent.isValid(); parent = root.getParent())
    {
        indices.push_back (parent.indexOf (root));
        root = parent;
    }

    InPlace found { toElementTree (root), {} };
    found.element = found.root;

    for (auto index = indices.rbegin(); index != indices.rend(); ++index)
        found.element = found.element.getChild (*index);

    return found;
}

namespace
{
    // The model's copies of the trees the wrappers that only read (below) were given lately, each kept until anything in its
    // tree changes, which a listener of its root hears: a copy of the whole tree made for each element read made a walk that
    // reads every element (the song check's devices, the references' rules) grow as the square of the song. What a wrapper
    // that changes an element is given is a copy of its own (inPlace()), never one of these.
    class ReadCopies
    {
    public:
        InPlace find (const juce::ValueTree& tree)
        {
            if (! tree.isValid())
                return {};

            std::vector<int> indices;
            auto root = tree;

            for (auto parent = root.getParent(); parent.isValid(); parent = root.getParent())
            {
                indices.push_back (parent.indexOf (root));
                root = parent;
            }

            auto* copy = findCopy (root);

            if (copy == nullptr)
                copy = &keepCopy (root);

            InPlace found { copy->copy, copy->copy };

            for (auto index = indices.rbegin(); index != indices.rend(); ++index)
                found.element = found.element.getChild (*index);

            return found;
        }

    private:
        struct Copy final : private juce::ValueTree::Listener
        {
            explicit Copy (const juce::ValueTree& tree)
                : root (tree),
                  copy (toElementTree (tree))
            {
                root.addListener (this);
            }

            ~Copy() override { root.removeListener (this); }

            juce::ValueTree root;
            ElementTree copy;
            std::atomic<bool> changed { false };

        private:
            void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { changed = true; }
            void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { changed = true; }
            void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { changed = true; }
            void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override { changed = true; }
            void valueTreeParentChanged (juce::ValueTree&) override { changed = true; }
            void valueTreeRedirected (juce::ValueTree&) override { changed = true; }
        };

        static constexpr size_t mostKept = 4;
        std::vector<std::unique_ptr<Copy>> copies; // the latest last

        Copy* findCopy (const juce::ValueTree& root)
        {
            for (auto each = copies.begin(); each != copies.end(); ++each)
            {
                if ((*each)->root != root)
                    continue;

                if (! (*each)->changed.load())
                    return each->get();

                copies.erase (each);
                return nullptr;
            }

            return nullptr;
        }

        Copy& keepCopy (const juce::ValueTree& root)
        {
            if (copies.size() == mostKept)
                copies.erase (copies.begin());

            copies.push_back (std::make_unique<Copy> (root));
            return *copies.back();
        }
    };

    // inPlace() for a wrapper that only reads: the model's copy of the tree kept while the tree doesn't change.
    InPlace readInPlace (const juce::ValueTree& tree)
    {
        thread_local ReadCopies copies;
        return copies.find (tree);
    }
} // namespace

void syncInto (juce::ValueTree tree, const ElementTree& copy)
{
    // Its properties: as they are where each name and value is the same, with its type, in the same order.
    auto same = tree.getNumProperties() == copy.getNumProperties();

    for (int i = 0; same && i < copy.getNumProperties(); ++i)
        same = tree.getPropertyName (i) == copy.getPropertyName (i)
               && tree[copy.getPropertyName (i)].equalsWithSameType (copy.getValue (copy.getPropertyName (i)));

    if (! same)
    {
        tree.removeAllProperties (nullptr);

        for (int i = 0; i < copy.getNumProperties(); ++i)
            tree.setProperty (copy.getPropertyName (i), copy.getValue (copy.getPropertyName (i)), nullptr);
    }

    // Its children: each made so where they are the same types in the same order, else made again.
    auto alike = tree.getNumChildren() == copy.getNumChildren();

    for (int i = 0; alike && i < copy.getNumChildren(); ++i)
        alike = tree.getChild (i).getType() == copy.getChild (i).getType();

    if (alike)
    {
        for (int i = 0; i < copy.getNumChildren(); ++i)
            syncInto (tree.getChild (i), copy.getChild (i));

        return;
    }

    tree.removeAllChildren (nullptr);

    for (const auto child : copy)
        tree.appendChild (toValueTree (child), nullptr);
}

juce::ValueTree findInTree (const juce::ValueTree& anyOfTheTree, const InPlace& copy, const ElementTree& inCopy)
{
    if (! inCopy.isValid())
        return {};

    std::vector<int> indices;

    for (auto at = inCopy; at != copy.root; at = at.getParent())
    {
        if (! at.getParent().isValid())
            return {}; // not of the copy
        indices.push_back (at.getParent().indexOf (at));
    }

    auto tree = anyOfTheTree;

    while (tree.getParent().isValid())
        tree = tree.getParent();

    for (auto index = indices.rbegin(); index != indices.rend(); ++index)
        tree = tree.getChild (*index);

    return tree;
}

//==============================================================================
TreeSink::TreeSink (juce::ValueTree into)
    : root (into),
      open { into }
{
}

void TreeSink::beginElement (std::string_view type)
{
    juce::ValueTree element (juce::Identifier (juce::String::fromUTF8 (type.data(), (int) type.size())));

    if (open.empty())
        root = element;
    else
        open.back().appendChild (element, nullptr);

    open.push_back (element);
}

void TreeSink::put (std::string_view name, const juce::var& value)
{
    open.back().setProperty (juce::Identifier (juce::String::fromUTF8 (name.data(), (int) name.size())), value, nullptr);
}

MergeSides sidesOf (const juce::ValueTree& base, const juce::ValueTree& before, const juce::ValueTree& theirs)
{
    return { toElementTree (base), toElementTree (before), toElementTree (theirs) };
}
} // namespace phazite::test

namespace phazite
{
void setWaitingMerge (Song& song, const juce::ValueTree& merging)
{
    setWaitingMerge (song, merging.isValid() ? std::optional (readMergingRecord (merging)) : std::nullopt);
}

void translateIDs (const juce::ValueTree& song, const std::vector<RenumberedID>& renumbered)
{
    const auto element = test::toElementTree (song);
    translateIDs (element, renumbered);
    juce::ValueTree (song).copyPropertiesAndChildrenFrom (test::toValueTree (element), nullptr);
}

Translation findTranslation (const juce::ValueTree& base, const juce::ValueTree& theirs, const std::vector<RenumberedID>& recorded,
                             const std::function<std::uint64_t()>& makeID, const std::vector<RenumberedID>& crossed)
{
    return findTranslation (test::toElementTree (base), test::toElementTree (theirs), recorded, makeID, crossed);
}

juce::ValueTree findByPath (const juce::ValueTree& song, const juce::StringArray& path)
{
    // Found in the model's copy, then the same element of the tree given, by its indices from the song down.
    const auto element = test::toElementTree (song);
    auto found = findByPath (element, path);

    if (! found.isValid())
        return {};

    juce::Array<int> indices;

    for (auto at = found; at != element; at = at.getParent())
        indices.insert (0, at.getParent().indexOf (at));

    auto tree = song;

    for (const auto index : indices)
        tree = tree.getChild (index);

    return tree;
}

bool holdsEachIDOnce (const juce::ValueTree& song)
{
    return holdsEachIDOnce (test::toElementTree (song));
}

std::vector<RenumberedID> crossRenumbering (const std::vector<RenumberedID>& theirMerges, const std::vector<RenumberedID>& ourMerges,
                                            const std::vector<RenumberedID>& theirMergesAtParting,
                                            const std::vector<RenumberedID>& ourMergesAtParting, const juce::ValueTree& base,
                                            const juce::ValueTree& theirSong, const std::function<std::uint64_t()>& makeID)
{
    return crossRenumbering (theirMerges, ourMerges, theirMergesAtParting, ourMergesAtParting, test::toElementTree (base),
                             test::toElementTree (theirSong), makeID);
}

bool holdsStandIn (const juce::ValueTree& element)
{
    return holdsStandIn (test::toElementTree (element));
}
} // namespace phazite

namespace phazite::test
{
juce::ValueTree toTree (const JoinedSong& joined)
{
    if (joined.whole.has_value())
        return writeSongTree (*joined.whole);

    if (! joined.joined.has_value())
        return {};

    TreeSink sink;
    copyElement (NodeView::root (*joined.joined), static_cast<VirtualSink&> (sink));
    return sink.take();
}
} // namespace phazite::test

namespace phazite
{
SongPieces splitSong (const juce::ValueTree& song, const PluginParameterValues& parameters)
{
    return splitSong (test::toElementTree (song), parameters);
}

SongInPart readSongTreeInPart (const juce::ValueTree& consistent)
{
    if (! consistent.hasType (schema::PHAZITE))
        return {};

    if (! holdsStandIn (consistent))
        return SongInPart { readSongTree (consistent), {} };

    // The model's copy, the stand-ins taken out of it once they are kept, each from its own parent.
    auto copy = test::toElementTree (consistent);
    std::vector<ElementTree> standIns;
    SongInPart song;
    song.standIns = findStandIns (copy, &standIns);

    for (const auto& standIn : standIns)
        standIn.getParent().removeChild (standIn);

    song.state = readElementTree (copy);
    return song;
}

namespace
{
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
} // namespace

juce::MemoryBlock writeElement (const juce::ValueTree& element)
{
    juce::MemoryOutputStream out;
    writePlainElement (out, element);
    return { out.getData(), out.getDataSize() };
}

juce::ValueTree readElement (const juce::MemoryBlock& block)
{
    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (block.getData()), (int) block.getSize()))
        return {};

    const auto read = xml::read (std::make_shared<const juce::MemoryBlock> (block), schema::getNameTable());

    if (read.problem != xml::Problem::none)
        return {};

    test::TreeSink sink;
    copyElement (NodeView::root (read.document), static_cast<VirtualSink&> (sink));
    return sink.take();
}

juce::StringArray findAudioFilePaths (const juce::ValueTree& song)
{
    return findAudioFilePaths (test::toElementTree (song));
}
} // namespace phazite

namespace phazite
{
//==============================================================================
juce::ValueTree writeSongTree (const SongState& state)
{
    test::TreeSink tree;
    writeSongInto (tree, state);
    return tree.take();
}

juce::ValueTree copyWholeSong (const Song& song)
{
    JUCE_ASSERT_MESSAGE_THREAD
    return writeSongTree (getSongState (song));
}

juce::ValueTree copyWholeClip (const Song& song, ClipID clip)
{
    const auto* values = song.getValues();

    if (const auto* value = values->findClip (clip))
        return writeClipElement (*value, values->findClipNotes (clip));

    return {};
}

SongState readSongTree (const juce::ValueTree& consistent)
{
    return readSongElements (test::toElementTree (consistent));
}

void writeProjectText (juce::OutputStream& out, const juce::ValueTree& element)
{
    writeProjectText (out, test::toElementTree (element));
}

PropertyTexts getPropertyTexts (const juce::ValueTree& element)
{
    PropertyTexts properties;
    properties.reserve ((size_t) element.getNumProperties());

    for (int i = 0; i < element.getNumProperties(); ++i)
    {
        const auto name = element.getPropertyName (i);
        properties.emplace_back (name.toString(), writeValue (element[name]));
    }

    return properties;
}

//==============================================================================
ChordLaneValue readHeldChordLane (const juce::ValueTree& chordLaneElement)
{
    return readHeldChordLane (test::readInPlace (chordLaneElement).element);
}

ClipNotes readClipNotes (const juce::ValueTree& clipState)
{
    return readClipNotes (test::readInPlace (clipState).element);
}

NoteValues readNoteValues (const juce::ValueTree& noteState)
{
    return readNoteValues (test::readInPlace (noteState).element);
}

ClipValue readClipValue (const juce::ValueTree& clip)
{
    return readClipValue (test::readInPlace (clip).element);
}

ParameterRef readCurveParameter (const juce::ValueTree& curve)
{
    return readCurveParameter (test::readInPlace (curve).element);
}

CurveValue readHeldCurve (const juce::ValueTree& curve, std::uint64_t* nextKey)
{
    return readHeldCurve (test::readInPlace (curve).element, nextKey);
}

SongCurves readHeldCurves (const juce::ValueTree& automation, std::uint64_t& nextKey)
{
    return readHeldCurves (test::readInPlace (automation).element, nextKey);
}

void readHeldStoreOf (const juce::ValueTree& element, DeviceStore& store)
{
    readHeldStoreOf (test::readInPlace (element).element, store);
}

std::optional<WindowPlace> readWindowPlaceOf (const juce::ValueTree& device)
{
    return readWindowPlaceOf (test::readInPlace (device).element);
}

DevicePlace readDevicePlace (const juce::ValueTree& element)
{
    return readDevicePlace (test::readInPlace (element).element);
}

std::optional<DeviceValue::Form> readDeviceForm (const juce::ValueTree& element)
{
    return readDeviceForm (test::readInPlace (element).element);
}

std::optional<DeviceValue> readHeldDevice (const juce::ValueTree& element, const DevicePlace& place)
{
    return readHeldDevice (test::readInPlace (element).element, place);
}

std::optional<DeviceValue> readHeldDeviceFields (const juce::ValueTree& element, const DevicePlace& place)
{
    return readHeldDeviceFields (test::readInPlace (element).element, place);
}

DeviceID readDeviceElementID (const juce::ValueTree& element)
{
    return readDeviceElementID (test::readInPlace (element).element);
}

MidiLinksValue readMidiLinksValue (const juce::ValueTree& midiLinksElement)
{
    return readMidiLinksValue (test::readInPlace (midiLinksElement).element);
}

MidiLinkEntry readMidiLinkEntry (const juce::ValueTree& midiLinkElement)
{
    return readMidiLinkEntry (test::readInPlace (midiLinkElement).element);
}

MidiLinksValue readHeldMidiLinks (const juce::ValueTree& midiLinksElement)
{
    return readHeldMidiLinks (test::readInPlace (midiLinksElement).element);
}

std::optional<MidiLinkEntry> readHeldMidiLink (const juce::ValueTree& midiLinkElement)
{
    return readHeldMidiLink (test::readInPlace (midiLinkElement).element);
}

std::optional<devices::ModulatorKind> readModulatorKind (const juce::ValueTree& modulator)
{
    return readModulatorKind (test::readInPlace (modulator).element);
}

ModulatorPlace readModulatorPlace (const juce::ValueTree& element)
{
    return readModulatorPlace (test::readInPlace (element).element);
}

std::optional<ModulatorValue> readModulatorValue (const juce::ValueTree& element, const ModulatorPlace& place)
{
    return readModulatorValue (test::readInPlace (element).element, place);
}

std::optional<ModulatorValue> readHeldModulator (const juce::ValueTree& element, const ModulatorPlace& place)
{
    return readHeldModulator (test::readInPlace (element).element, place);
}

SongModulation readHeldModulation (const juce::ValueTree& song)
{
    return readHeldModulation (test::readInPlace (song).element);
}

SectionsValue readHeldSections (const juce::ValueTree& sectionsElement)
{
    return readHeldSections (test::readInPlace (sectionsElement).element);
}

std::optional<SectionValue> readHeldSection (const juce::ValueTree& sectionElement)
{
    return readHeldSection (test::readInPlace (sectionElement).element);
}

SendValue readSendValue (const juce::ValueTree& sendElement, TrackID from)
{
    return readSendValue (test::readInPlace (sendElement).element, from);
}

std::optional<SendValue> readHeldSend (const juce::ValueTree& sendElement, TrackID from)
{
    return readHeldSend (test::readInPlace (sendElement).element, from);
}

DeviceID readHeldSendID (const juce::ValueTree& sendElement)
{
    return readHeldSendID (test::readInPlace (sendElement).element);
}

SongSends readSendsValue (const juce::ValueTree& song)
{
    return readSendsValue (test::readInPlace (song).element);
}

SongOwnValue readHeldSongOwn (const juce::ValueTree& phazite)
{
    return readHeldSongOwn (test::readInPlace (phazite).element);
}

SongStanding readHeldSongStanding (const juce::ValueTree& phazite)
{
    return readHeldSongStanding (test::readInPlace (phazite).element);
}

SongOutside readHeldSongOutside (const juce::ValueTree& phazite)
{
    return readHeldSongOutside (test::readInPlace (phazite).element);
}

MergingRecord readMergingRecord (const juce::ValueTree& merging)
{
    return readMergingRecord (test::readInPlace (merging).element);
}

TempoMapValue readHeldTempoMap (const juce::ValueTree& tempoMapElement)
{
    return readHeldTempoMap (test::readInPlace (tempoMapElement).element);
}

void readHeldSwitchesOf (const juce::ValueTree& trackOrMaster, TrackSwitches& switches)
{
    readHeldSwitchesOf (test::readInPlace (trackOrMaster).element, switches);
}

bool readTrackMute (const juce::ValueTree& element)
{
    return readTrackMute (test::readInPlace (element).element);
}

std::optional<SavedAutomationMode> readSavedAutomationMode (const juce::ValueTree& element)
{
    return readSavedAutomationMode (test::readInPlace (element).element);
}

TrackView readHeldViewOf (const juce::ValueTree& trackOrMaster)
{
    return readHeldViewOf (test::readInPlace (trackOrMaster).element);
}

std::optional<TrackValue> readTrackValue (const juce::ValueTree& element)
{
    return readTrackValue (test::readInPlace (element).element);
}

std::optional<TrackValue> readHeldTrack (const juce::ValueTree& element)
{
    return readHeldTrack (test::readInPlace (element).element);
}

SongTracks readTracksValue (const juce::ValueTree& song)
{
    return readTracksValue (test::readInPlace (song).element);
}

TrackID readTrackElementID (const juce::ValueTree& element)
{
    return readTrackElementID (test::readInPlace (element).element);
}

int readChannel (const juce::ValueTree& element, const schema::Name& property)
{
    return readChannel (test::readInPlace (element).element, property);
}

TempoMapValue readTempoMapValue (const juce::ValueTree& tempoMapElement)
{
    return readTempoMapValue (test::readInPlace (tempoMapElement).element);
}

immer::flex_vector<TempoEntry> readTempoEntries (const juce::ValueTree& tempoMapElement)
{
    return readTempoEntries (test::readInPlace (tempoMapElement).element);
}

immer::flex_vector<SignatureEntry> readSignatureEntries (const juce::ValueTree& tempoMapElement)
{
    return readSignatureEntries (test::readInPlace (tempoMapElement).element);
}

void readStoreOf (const juce::ValueTree& element, DeviceStore& store)
{
    readStoreOf (test::readInPlace (element).element, store);
}

bool isStoreWrittenAsHeld (const juce::ValueTree& element)
{
    return isStoreWrittenAsHeld (test::readInPlace (element).element);
}

std::optional<DeviceValue> readDeviceValue (const juce::ValueTree& element, const DevicePlace& place)
{
    return readDeviceValue (test::readInPlace (element).element, place);
}

juce::String readDeviceType (const juce::ValueTree& device)
{
    return readDeviceType (test::readInPlace (device).element);
}

std::vector<DeviceID> readDeviceList (const juce::ValueTree& owner)
{
    return readDeviceList (test::readInPlace (owner).element);
}

bool isWrittenAsHeld (const juce::ValueTree& element, const ModulatorPlace& place)
{
    return isWrittenAsHeld (test::readInPlace (element).element, place);
}

bool isSendWrittenAsHeld (const juce::ValueTree& sendElement)
{
    return isSendWrittenAsHeld (test::readInPlace (sendElement).element);
}

std::vector<SendValue> readTrackSends (const juce::ValueTree& trackElement)
{
    // Each SEND of the track's element read as the model reads one (SendsValue.h: readSendValue()), from the track's ID as the
    // model reads an ID (Schema.h: readID()).
    const auto track = test::readInPlace (trackElement).element;
    std::vector<SendValue> sends;

    if (! track.hasType (schema::TRACK))
        return sends;

    const auto from = TrackID::fromRaw (readID (track[schema::trackID]));

    for (const auto child : track)
        if (child.hasType (schema::SEND))
            sends.push_back (readSendValue (child, from));

    return sends;
}

std::optional<SendValue> findTrackSend (const juce::ValueTree& trackElement, DeviceID id)
{
    const auto track = test::readInPlace (trackElement).element;

    if (! id.isValid() || ! track.hasType (schema::TRACK))
        return std::nullopt;

    for (const auto child : track)
        if (child.hasType (schema::SEND) && readID (child[schema::sendID]) == id.getRaw())
            return readSendValue (child, TrackID::fromRaw (readID (track[schema::trackID])));

    return std::nullopt;
}

SavedGrid readSavedGrid (const juce::ValueTree& gridHolder)
{
    return readSavedGrid (test::readInPlace (gridHolder).element);
}

TrackView readViewOf (const juce::ValueTree& trackOrMaster)
{
    return readViewOf (test::readInPlace (trackOrMaster).element);
}

bool isViewProperty (const juce::ValueTree& trackOrMaster, const juce::Identifier& property)
{
    return isViewProperty (test::readInPlace (trackOrMaster).element, property);
}

void readSwitchesOf (const juce::ValueTree& trackOrMaster, TrackSwitches& switches)
{
    readSwitchesOf (test::readInPlace (trackOrMaster).element, switches);
}

bool isSwitchProperty (const juce::ValueTree& trackOrMaster, const juce::Identifier& property)
{
    return isSwitchProperty (test::readInPlace (trackOrMaster).element, property);
}

std::vector<juce::ValueTree> listTrackElements (const juce::ValueTree& song)
{
    const auto copy = test::readInPlace (song);
    std::vector<juce::ValueTree> found;

    for (const auto& each : listTrackElements (copy.element))
        found.push_back (test::findInTree (song, copy, each));

    return found;
}

SongTracks readHeldTracks (const juce::ValueTree& song)
{
    return readHeldTracks (test::readInPlace (song).element);
}

bool isAudioState (const juce::ValueTree& clipState)
{
    return isAudioState (test::readInPlace (clipState).element);
}

bool shareTheSound (const juce::ValueTree& first, const juce::ValueTree& other)
{
    return shareTheSound (test::readInPlace (first).element, test::readInPlace (other).element);
}

juce::String getDeviceName (const juce::ValueTree& deviceInCopy)
{
    return getDeviceName (test::readInPlace (deviceInCopy).element);
}

juce::PluginDescription getPluginIdentity (const juce::ValueTree& device)
{
    return getPluginIdentity (test::readInPlace (device).element);
}

//==============================================================================
namespace
{
    // A rule or a writer of the model's that changes an element in place, given the model's copy of the tree the element
    // is in, the tree given made the same after it.
    template <typename Change>
    auto changeInPlace (const juce::ValueTree& element, Change&& change)
    {
        const auto copy = test::inPlace (element); // a copy of its own, which the change may change
        const auto result = change (copy.element);
        test::syncInto (element, copy.element);
        return result;
    }
} // namespace

void takeStoreOutOf (juce::ValueTree element)
{
    changeInPlace (element,
                   [] (const ElementTree& copy)
                   {
                       takeStoreOutOf (copy);
                       return true;
                   });
}

bool keepStoreAsHeld (juce::ValueTree element)
{
    return changeInPlace (element, [] (const ElementTree& copy) { return keepStoreAsHeld (copy); });
}

bool keepDeviceAsHeld (juce::ValueTree element)
{
    return changeInPlace (element, [] (const ElementTree& copy) { return keepDeviceAsHeld (copy); });
}

bool keepModulatorAsHeld (juce::ValueTree element)
{
    return changeInPlace (element, [] (const ElementTree& copy) { return keepModulatorAsHeld (copy); });
}

bool keepSendAsHeld (juce::ValueTree sendElement)
{
    return changeInPlace (sendElement, [] (const ElementTree& copy) { return keepSendAsHeld (copy); });
}

bool keepSongOwnAsHeld (juce::ValueTree phazite)
{
    return changeInPlace (phazite, [] (const ElementTree& copy) { return keepSongOwnAsHeld (copy); });
}

bool keepViewAsHeld (juce::ValueTree trackOrMaster)
{
    return changeInPlace (trackOrMaster, [] (const ElementTree& copy) { return keepViewAsHeld (copy); });
}

bool keepSwitchesAsHeld (juce::ValueTree trackOrMaster)
{
    return changeInPlace (trackOrMaster, [] (const ElementTree& copy) { return keepSwitchesAsHeld (copy); });
}

bool keepTrackAsHeld (juce::ValueTree element)
{
    return changeInPlace (element, [] (const ElementTree& copy) { return keepTrackAsHeld (copy); });
}

void writeStoreInto (juce::ValueTree& element, const DeviceStore& store, DeviceID id)
{
    changeInPlace (element,
                   [&store, id] (const ElementTree& copy)
                   {
                       writeStoreInto (copy, store, id);
                       return true;
                   });
}

void writeWindowPlaceInto (juce::ValueTree& device, WindowPlace place)
{
    changeInPlace (device,
                   [place] (const ElementTree& copy)
                   {
                       writeWindowPlaceInto (copy, place);
                       return true;
                   });
}

void writeSwitchesInto (juce::ValueTree& trackOrMaster, const TrackSwitches& switches)
{
    changeInPlace (trackOrMaster,
                   [&switches] (ElementTree copy)
                   {
                       writeSwitchesInto (copy, switches);
                       return true;
                   });
}

//==============================================================================
void writeViewInto (juce::ValueTree& trackOrMaster, const TrackView& view)
{
    if (! trackOrMaster.hasType (schema::TRACK) && ! trackOrMaster.hasType (schema::MASTER))
        return;

    test::TreeSink into (trackOrMaster);
    writeViewProperties (static_cast<VirtualSink&> (into), view);
    writeLanes (static_cast<VirtualSink&> (into), view);
}

void writeTempoMap (const TempoMapValue& value, juce::ValueTree& tempoMap)
{
    jassert (tempoMap.hasType (schema::TEMPOMAP));
    test::TreeSink into (tempoMap);
    writeTempoMapEntries (static_cast<VirtualSink&> (into), value);
}

void writeChordLane (const ChordLaneValue& value, juce::ValueTree& lane)
{
    jassert (lane.hasType (schema::CHORDLANE));
    test::TreeSink into (lane);
    writeChordLaneEntries (static_cast<VirtualSink&> (into), value);
}

void writeClipNotes (const ClipNotes& value, juce::ValueTree& clip)
{
    test::TreeSink into (clip);
    writeClipEvents (static_cast<VirtualSink&> (into), value);
}

void writeCurveElement (const ParameterRef& parameter, const CurveValue& curve, juce::ValueTree& automation)
{
    jassert (automation.hasType (schema::AUTOMATION));
    test::TreeSink into (automation);
    writeCurve (static_cast<VirtualSink&> (into), parameter, curve);
}

void writeCurves (const SongCurves& curves, juce::ValueTree& automation)
{
    jassert (automation.hasType (schema::AUTOMATION));
    test::TreeSink into (automation);
    writeCurveEntries (static_cast<VirtualSink&> (into), curves);
}

void writeMidiLinks (const MidiLinksValue& value, juce::ValueTree& midiLinks)
{
    jassert (midiLinks.hasType (schema::MIDILINKS));
    test::TreeSink into (midiLinks);
    writeMidiLinkEntries (static_cast<VirtualSink&> (into), value);
}

void writeSections (const SectionsValue& value, juce::ValueTree& sectionsCopy)
{
    jassert (sectionsCopy.hasType (schema::SECTIONS));
    test::TreeSink into (sectionsCopy);
    writeSectionEntries (static_cast<VirtualSink&> (into), value);
}

void writeSongOwnInto (juce::ValueTree& phazite, const SongOwnValue& own, const SongStanding& standing, const SongOutside& outside)
{
    // Its properties, then its own elements, as the song's writers write the root.
    test::TreeSink into (phazite);
    auto& sink = static_cast<VirtualSink&> (into);
    writeSongOwnProperties (sink, own, standing, outside);

    for (const auto* type : { &schema::LASTKEY, &schema::PIANOROLL, &schema::MERGING })
        writeSongOwnElement (sink, type->getName(), own, standing, outside);
}

juce::ValueTree writeClipElement (const ClipValue& value, const ClipNotes* notes)
{
    test::TreeSink sink;
    writeClip (static_cast<VirtualSink&> (sink), value, notes);
    return sink.take();
}

juce::ValueTree writeDeviceElement (const DeviceValue& value)
{
    test::TreeSink tree;
    auto& sink = static_cast<VirtualSink&> (tree);
    sink.begin (getDeviceElementType (value));
    writeDeviceProperties (sink, value);
    writeDeviceSounds (sink, value);
    sink.end();
    return tree.take();
}

juce::ValueTree writeModulatorElement (const ModulatorValue& value)
{
    test::TreeSink sink;
    writeModulator (static_cast<VirtualSink&> (sink), value);
    return sink.take();
}

juce::ValueTree writeSectionElement (const SectionValue& section)
{
    return test::toValueTree (writeSectionElementTree (section));
}

juce::ValueTree writeSendElement (const SendValue& send)
{
    test::TreeSink sink;
    writeSend (static_cast<VirtualSink&> (sink), send);
    return sink.take();
}

juce::ValueTree writeTrackElement (const TrackValue& value)
{
    test::TreeSink tree;
    auto& sink = static_cast<VirtualSink&> (tree);
    sink.begin (value.isMaster() ? schema::MASTER : schema::TRACK);
    writeTrackProperties (sink, value);
    sink.end();
    return tree.take();
}

juce::ValueTree writeMergingElement (const MergingRecord& record)
{
    juce::ValueTree element (schema::MERGING);

    for (const auto& [property, text] :
         { std::pair (&schema::mergingVersion, &record.version), std::pair (&schema::mergingHead, &record.head),
           std::pair (&schema::mergingBefore, &record.before), std::pair (&schema::mergingChosen, &record.chosen),
           std::pair (&schema::mergingRenumbered, &record.renumbered), std::pair (&schema::mergingTranslated, &record.translated),
           std::pair (&schema::mergingCrossed, &record.crossed) })
        if (text->isNotEmpty())
            element.setProperty (*property, *text, nullptr);

    return element;
}

bool makeChordLaneAs (Song& song, const juce::ValueTree& lane)
{
    return makeChordLaneAs (song, test::toElementTree (lane));
}

void makeClipNotesLike (Song& song, ClipID clip, const juce::ValueTree& otherClip)
{
    makeClipNotesLike (song, clip, test::toElementTree (otherClip));
}

//==============================================================================
std::uint64_t findLargestID (const juce::ValueTree& tree, std::uint64_t below)
{
    return findLargestID (test::readInPlace (tree).element, below);
}

bool mustGiveIDsAnew (const juce::ValueTree& song)
{
    return mustGiveIDsAnew (findLargestID (song), readID (song[schema::nextID]));
}

bool areNumberedAlike (const juce::ValueTree& song, const juce::ValueTree& other)
{
    return song[schema::idNumbering].toString() == other[schema::idNumbering].toString();
}

bool areNumberedAlike (const Song& song, const juce::ValueTree& other)
{
    return getSongOwn (song).idNumbering == other[schema::idNumbering].toString();
}

std::uint64_t findNextID (const juce::ValueTree& song)
{
    return std::max ((std::uint64_t) (juce::int64) song.getProperty (schema::nextID, (juce::int64) 0), findLargestID (song) + 1);
}
} // namespace phazite

namespace phazite::schema
{
bool isUncountedProperty (const juce::ValueTree& tree, const juce::Identifier& property)
{
    return isUncountedProperty (tree.getType(), property);
}

bool isUncountedElement (const juce::ValueTree& parent, const juce::ValueTree& element)
{
    return isUncountedElement (parent.getType(), element.getType());
}

bool isCounted (const juce::ValueTree& tree, const juce::Identifier& property)
{
    if (isUncountedProperty (tree, property))
        return false;

    for (auto element = tree; element.isValid(); element = element.getParent())
        if (isUncountedElement (element.getParent(), element))
            return false;

    return true;
}

juce::String getElementKey (const juce::ValueTree& element)
{
    // A key is made of the element's type and its own properties alone (Schema.cpp): the element copied without its
    // children or its tree.
    if (! element.isValid())
        return getElementKey (ElementTree());

    ElementTree alone (element.getType());

    for (int i = 0; i < element.getNumProperties(); ++i)
        alone.setProperty (element.getPropertyName (i), element.getProperty (element.getPropertyName (i)));

    return getElementKey (alone);
}

juce::String getOrderGroup (const juce::ValueTree& element)
{
    return getOrderGroup (element.getType());
}

bool holdsID (const juce::ValueTree& element, const juce::Identifier& property)
{
    return holdsID (element.getType(), property);
}

bool namesID (const juce::ValueTree& element, const juce::Identifier& property)
{
    return namesID (element.getType(), property);
}

bool isPieceOfItsOwn (const juce::ValueTree& element)
{
    return isPieceOfItsOwn (element.getType());
}

bool goesInRuns (const juce::ValueTree& element)
{
    return goesInRuns (element.getType());
}

bool isBytesProperty (const juce::ValueTree& element, const juce::Identifier& property)
{
    return getBytesProperties (element.getType()).contains (property.toString());
}
} // namespace phazite::schema
