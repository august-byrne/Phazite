// SPDX-License-Identifier: AGPL-3.0-or-later
// What the tests hold as juce::ValueTree (a song's copy: copyWholeSong(), changed by hand where a test makes what no model
// function makes), given to the model's functions that take the model's own tree (ElementTree.h), a value or a record: the
// same names, each converting its trees there and back. The model keeps no juce::ValueTree; the tests keep theirs here.
//
// A reader or a rule given an element of a tree reads the model's copy of the whole tree it is in (inPlace()), so that what
// it reads of the element's parents (a device's place, a track's folder) is there; a function that changes an element in place
// changes that copy's, then the tree given is made the same (syncInto()). A writer into a tree writes through the tests' own
// sink (TreeSink), as the model's writers write into any sink (ElementSink.h: VirtualSink).
#pragma once

#include "model/arrangement/internal/AudioClips.h"
#include "model/base/PluginIdentity.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/TracksArea.h"
#include "model/base/internal/WholeState.h"
#include "model/chords/internal/Chords.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/versions/internal/AreaClashes.h"
#include "model/versions/internal/SongMerge.h"
#include "model/versions/internal/SongPieces.h"

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
class Song;
} // namespace phazite

namespace phazite::test
{
// A tree of juce::ValueTree's own as the model's (ElementTree.h), and back: each element's type, its properties with their
// values as they are (their types too) in their order, and its children in theirs; invalid for invalid.
ElementTree toElementTree (const juce::ValueTree&);
juce::ValueTree toValueTree (const ElementTree&);

// The model's copy of the whole tree an element is in (root), and the element that stands where the one given does in it:
// what a reader of an element is given. Keep it while the element is used: an element holds its parent only while its root
// is held.
struct InPlace
{
    ElementTree root, element;
};

InPlace inPlace (const juce::ValueTree&);

// A tree made the same as the model's copy of it: its properties set again where any differs (in the copy's order, each
// value with its type), each child made so where the two hold children of the same types in the same order, and its
// children made again otherwise.
void syncInto (juce::ValueTree tree, const ElementTree& copy);

// The element of a tree that stands where an element of the model's copy of it does (inPlace()): what a function that
// returns elements of the copy returns of the tree.
juce::ValueTree findInTree (const juce::ValueTree& anyOfTheTree, const InPlace&, const ElementTree& inCopy);

// A juce::ValueTree written by the model's writers (ElementSink.h: VirtualSink): each element a ValueTree of its type, each
// value a juce::var of its C++ type (a float as the double it is, an int an int, an ID an int64), as the model's sink of
// trees wrote them before the model kept none. A new one (take()), or into one given: its properties set, its elements
// appended after those it holds.
class TreeSink final : public VirtualSink
{
public:
    TreeSink() = default;
    explicit TreeSink (juce::ValueTree into);

    juce::ValueTree take() { return std::exchange (root, {}); }

private:
    juce::ValueTree root;
    std::vector<juce::ValueTree> open;

    void put (std::string_view name, const juce::var& value);
    void beginElement (std::string_view type) override;
    void setSwitch (std::string_view name, bool value) override { put (name, value); }
    void setWhole (std::string_view name, std::int64_t value) override { put (name, (juce::int64) value); }
    void setInt (std::string_view name, int value) override { put (name, value); }
    void setNumber (std::string_view name, double value) override { put (name, value); }
    void setText (std::string_view name, const juce::String& value) override { put (name, value); }
    void setVar (std::string_view name, const juce::var& value) override { put (name, value); }
    void setHeld (std::string_view name, const Held& value) override { put (name, value.toVar()); }
    void endElement() override { open.pop_back(); }
};

// What a clash's choice reads of each side (AreaClashes.h), from trees.
MergeSides sidesOf (const juce::ValueTree& base, const juce::ValueTree& before, const juce::ValueTree& theirs);

// A song joined from its pieces (SongPieces.h: joinSong(), VersionStore::readSong(), VersionHistory::readSong() and
// readSnapshot()) as a tree: a whole song's state written as the song holds it (TreeForm.h: writeSongTree()), a song in
// part or a piece that is no song as its consistent Document holds it; invalid for none.
juce::ValueTree toTree (const JoinedSong&);
} // namespace phazite::test

namespace phazite
{
// VersionHistory.h: setWaitingMerge(), given the merge waiting as its element (SongOwnValue.h: writeMergingElement()):
// none for an invalid one.
void setWaitingMerge (Song&, const juce::ValueTree& merging);

// SongMerge.h: translateIDs(), in the tree given; findTranslation(); findByPath(), the element of the tree given. translateIDs()
// translates a copy and copies it into the tree given whole (juce::ValueTree::copyPropertiesAndChildrenFrom()): its children
// are new elements then, so a handle to one taken before the call is stale; find them again after it.
void translateIDs (const juce::ValueTree& song, const std::vector<RenumberedID>&);
Translation findTranslation (const juce::ValueTree& base, const juce::ValueTree& theirs, const std::vector<RenumberedID>& recorded,
                             const std::function<std::uint64_t()>& makeID, const std::vector<RenumberedID>& crossed = {});
juce::ValueTree findByPath (const juce::ValueTree& song, const juce::StringArray& path);

// VersionHistory.h: holdsEachIDOnce(), crossRenumbering().
bool holdsEachIDOnce (const juce::ValueTree& song);
std::vector<RenumberedID> crossRenumbering (const std::vector<RenumberedID>& theirMerges, const std::vector<RenumberedID>& ourMerges,
                                            const std::vector<RenumberedID>& theirMergesAtParting,
                                            const std::vector<RenumberedID>& ourMergesAtParting, const juce::ValueTree& base,
                                            const juce::ValueTree& theirSong, const std::function<std::uint64_t()>& makeID);

// SongPieces.h: holdsStandIn(); splitSong() of a tree.
bool holdsStandIn (const juce::ValueTree& element);
SongPieces splitSong (const juce::ValueTree& song, const PluginParameterValues& = {});

// A whole song's tree that is consistent already (toTree() of joinSong()'s, or a merge's result made of such trees) read as
// a song in part: its stand-ins kept beside it and the rest read as the song holds it, as joinSongInPart() reads a joined
// Document. An empty state with none for a tree that is no song's.
SongInPart readSongTreeInPart (const juce::ValueTree& consistent);

// An element as a piece writes a plain record: its properties in the order of their names, its children in their order,
// with no pieces of their own; and read back by Phazite's reader of XML (XmlReader.h), invalid for what isn't one.
juce::MemoryBlock writeElement (const juce::ValueTree&);
juce::ValueTree readElement (const juce::MemoryBlock&);

// VersionStore.h: findAudioFilePaths() of a tree.
juce::StringArray findAudioFilePaths (const juce::ValueTree& song);
} // namespace phazite

namespace phazite
{
//==============================================================================
// The song whole as a tree (SongState.h, WholeState.h): written from a state through the tests' sink, as the model writes it
// into any sink (writeSongInto()); a clip of the song by its ID as a CLIP element, invalid for a clip the song hasn't; read
// back as a state; and one of the root's elements, or a device whole, as trees.
juce::ValueTree writeSongTree (const SongState&);
juce::ValueTree copyWholeSong (const Song&);
juce::ValueTree copyWholeClip (const Song&, ClipID);
SongState readSongTree (const juce::ValueTree& consistent);

// The text of a project file of a tree, and its properties' texts (SongText.h).
void writeProjectText (juce::OutputStream&, const juce::ValueTree&);
PropertyTexts getPropertyTexts (const juce::ValueTree&);

//==============================================================================
// Each area's readers of an element of a tree (the areas' value headers).
ChordLaneValue readHeldChordLane (const juce::ValueTree& chordLaneElement);
ClipNotes readClipNotes (const juce::ValueTree& clipState);
NoteValues readNoteValues (const juce::ValueTree& noteState);
ClipValue readClipValue (const juce::ValueTree& clip);
ParameterRef readCurveParameter (const juce::ValueTree& curve);
CurveValue readHeldCurve (const juce::ValueTree& curve, std::uint64_t* nextKey = nullptr);
SongCurves readHeldCurves (const juce::ValueTree& automation, std::uint64_t& nextKey);
void readHeldStoreOf (const juce::ValueTree& element, DeviceStore& store);
std::optional<WindowPlace> readWindowPlaceOf (const juce::ValueTree& device);
DevicePlace readDevicePlace (const juce::ValueTree& element);
std::optional<DeviceValue::Form> readDeviceForm (const juce::ValueTree& element);
std::optional<DeviceValue> readHeldDevice (const juce::ValueTree& element, const DevicePlace& place);
std::optional<DeviceValue> readHeldDeviceFields (const juce::ValueTree& element, const DevicePlace& place);
DeviceID readDeviceElementID (const juce::ValueTree& element);
MidiLinksValue readMidiLinksValue (const juce::ValueTree& midiLinksElement);
MidiLinkEntry readMidiLinkEntry (const juce::ValueTree& midiLinkElement);
MidiLinksValue readHeldMidiLinks (const juce::ValueTree& midiLinksElement);
std::optional<MidiLinkEntry> readHeldMidiLink (const juce::ValueTree& midiLinkElement);
std::optional<devices::ModulatorKind> readModulatorKind (const juce::ValueTree& modulator);
ModulatorPlace readModulatorPlace (const juce::ValueTree& element);
std::optional<ModulatorValue> readModulatorValue (const juce::ValueTree& element, const ModulatorPlace& place);
std::optional<ModulatorValue> readHeldModulator (const juce::ValueTree& element, const ModulatorPlace& place);
SongModulation readHeldModulation (const juce::ValueTree& song);
SectionsValue readHeldSections (const juce::ValueTree& sectionsElement);
std::optional<SectionValue> readHeldSection (const juce::ValueTree& sectionElement);
SendValue readSendValue (const juce::ValueTree& sendElement, TrackID from);
std::optional<SendValue> readHeldSend (const juce::ValueTree& sendElement, TrackID from);
DeviceID readHeldSendID (const juce::ValueTree& sendElement);
SongSends readSendsValue (const juce::ValueTree& song);
SongOwnValue readHeldSongOwn (const juce::ValueTree& phazite);
SongStanding readHeldSongStanding (const juce::ValueTree& phazite);
SongOutside readHeldSongOutside (const juce::ValueTree& phazite);
MergingRecord readMergingRecord (const juce::ValueTree& merging);
TempoMapValue readHeldTempoMap (const juce::ValueTree& tempoMapElement);
void readHeldSwitchesOf (const juce::ValueTree& trackOrMaster, TrackSwitches& switches);
bool readTrackMute (const juce::ValueTree& element);
std::optional<SavedAutomationMode> readSavedAutomationMode (const juce::ValueTree& element);
TrackView readHeldViewOf (const juce::ValueTree& trackOrMaster);
std::optional<TrackValue> readTrackValue (const juce::ValueTree& element);
std::optional<TrackValue> readHeldTrack (const juce::ValueTree& element);
SongTracks readTracksValue (const juce::ValueTree& song);
TrackID readTrackElementID (const juce::ValueTree& element);
int readChannel (const juce::ValueTree& element, const schema::Name& property);
TempoMapValue readTempoMapValue (const juce::ValueTree& tempoMapElement);
immer::flex_vector<TempoEntry> readTempoEntries (const juce::ValueTree& tempoMapElement);
immer::flex_vector<SignatureEntry> readSignatureEntries (const juce::ValueTree& tempoMapElement);
void readStoreOf (const juce::ValueTree& element, DeviceStore&);
bool isStoreWrittenAsHeld (const juce::ValueTree& element);
std::optional<DeviceValue> readDeviceValue (const juce::ValueTree& element, const DevicePlace&);
juce::String readDeviceType (const juce::ValueTree& device);
std::vector<DeviceID> readDeviceList (const juce::ValueTree& owner);
bool isWrittenAsHeld (const juce::ValueTree& element, const ModulatorPlace&);
bool isSendWrittenAsHeld (const juce::ValueTree& sendElement);
// A TRACK element's sends, in the order the element holds them, each as the model reads one (SendsValue.h: readSendValue();
// none for an element that is no TRACK); and its send of an ID, or none (the first with it). The tests' own: the model reads
// no track's sends from its element.
std::vector<SendValue> readTrackSends (const juce::ValueTree& trackElement);
std::optional<SendValue> findTrackSend (const juce::ValueTree& trackElement, DeviceID);
SavedGrid readSavedGrid (const juce::ValueTree& gridHolder);
TrackView readViewOf (const juce::ValueTree& trackOrMaster);
bool isViewProperty (const juce::ValueTree& trackOrMaster, const juce::Identifier& property);
void readSwitchesOf (const juce::ValueTree& trackOrMaster, TrackSwitches&);
bool isSwitchProperty (const juce::ValueTree& trackOrMaster, const juce::Identifier& property);
std::vector<juce::ValueTree> listTrackElements (const juce::ValueTree& song);
SongTracks readHeldTracks (const juce::ValueTree& song);
bool isAudioState (const juce::ValueTree& clipState);
bool shareTheSound (const juce::ValueTree& first, const juce::ValueTree& other);
juce::String getDeviceName (const juce::ValueTree& deviceInCopy);
PluginIdentity readPluginIdentity (const juce::ValueTree& device);

// Each area's rule of an element as the song holds it, kept in the tree given (the areas' keep*AsHeld()).
void takeStoreOutOf (juce::ValueTree element);
bool keepStoreAsHeld (juce::ValueTree element);
bool keepDeviceAsHeld (juce::ValueTree element);
bool keepModulatorAsHeld (juce::ValueTree element);
bool keepSendAsHeld (juce::ValueTree sendElement);
bool keepSongOwnAsHeld (juce::ValueTree phazite);
bool keepViewAsHeld (juce::ValueTree trackOrMaster);
bool keepSwitchesAsHeld (juce::ValueTree trackOrMaster);
bool keepTrackAsHeld (juce::ValueTree element);

// Each area's writers into a tree, or of an element as a new tree (the areas' value headers' writers, through TreeSink).
void writeStoreInto (juce::ValueTree& element, const DeviceStore&, DeviceID);
void writeWindowPlaceInto (juce::ValueTree& device, WindowPlace);
void writeSwitchesInto (juce::ValueTree& trackOrMaster, const TrackSwitches&);
void writeViewInto (juce::ValueTree& trackOrMaster, const TrackView&);
void writeTempoMap (const TempoMapValue&, juce::ValueTree& tempoMapCopy);
void writeChordLane (const ChordLaneValue&, juce::ValueTree& chordLaneCopy);
void writeClipNotes (const ClipNotes&, juce::ValueTree& clipCopy);
void writeCurveElement (const ParameterRef&, const CurveValue&, juce::ValueTree& automationCopy);
void writeCurves (const SongCurves&, juce::ValueTree& automationCopy);
void writeMidiLinks (const MidiLinksValue&, juce::ValueTree& midiLinksCopy);
void writeSections (const SectionsValue&, juce::ValueTree& sectionsCopy);
void writeSongOwnInto (juce::ValueTree& phazite, const SongOwnValue&, const SongStanding&, const SongOutside&);
juce::ValueTree writeClipElement (const ClipValue&, const ClipNotes* notes = nullptr);
juce::ValueTree writeDeviceElement (const DeviceValue&);
juce::ValueTree writeModulatorElement (const ModulatorValue&);
juce::ValueTree writeSectionElement (const SectionValue&);
juce::ValueTree writeSendElement (const SendValue&);
juce::ValueTree writeTrackElement (const TrackValue&);
juce::ValueTree writeMergingElement (const MergingRecord&);

// What a test gives the song of a tree (Chords.h, Notes.h): invalid for none.
bool makeChordLaneAs (Song&, const juce::ValueTree& chordLaneOrNone);
void makeClipNotesLike (Song&, ClipID, const juce::ValueTree& otherClip);

// The IDs a tree counts (Schema.h).
std::uint64_t findLargestID (const juce::ValueTree&, std::uint64_t below = schema::maxID);
bool mustGiveIDsAnew (const juce::ValueTree& song);
bool areNumberedAlike (const juce::ValueTree& song, const juce::ValueTree& other);
bool areNumberedAlike (const Song& song, const juce::ValueTree& other);
std::uint64_t findNextID (const juce::ValueTree& song);
} // namespace phazite

namespace phazite::schema
{
// Schema.h's rules of an element of a tree: by its type, by its parents (isCounted()), or by its own properties
// (getElementKey(), of a copy of the element alone: the references key every element, and a copy of its whole tree each
// time made them quadratic).
bool isUncountedProperty (const juce::ValueTree&, const juce::Identifier& property);
bool isUncountedElement (const juce::ValueTree& parent, const juce::ValueTree& element);
bool isCounted (const juce::ValueTree&, const juce::Identifier& property);
juce::String getElementKey (const juce::ValueTree&);
juce::String getOrderGroup (const juce::ValueTree&);
bool holdsID (const juce::ValueTree&, const juce::Identifier& property);
bool namesID (const juce::ValueTree&, const juce::Identifier& property);
bool isPieceOfItsOwn (const juce::ValueTree&);
bool goesInRuns (const juce::ValueTree&);
bool isBytesProperty (const juce::ValueTree&, const juce::Identifier& property);
} // namespace phazite::schema
