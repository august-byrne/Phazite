// SPDX-License-Identifier: AGPL-3.0-or-later
// A song as the versions keep it (docs/versions-format.md; model/base/internal/Schema.h: schema::versions): in pieces, each
// named by the SHA-256 of what it holds, so that a version stores only the pieces no version before it has. Its tracks,
// clips, devices, containers and curves are pieces of their own, a clip's many notes and a curve's many points are in
// runs, each a piece, and a property whose value is bytes (a plug-in's state) is a piece of its own, in its bytes
// (schema::isPieceOfItsOwn(), goesInRuns(), getBytesProperties()). Each piece is the element's text as SongText.h writes it,
// on one line. The same song always makes the same pieces, and joined again they make the song as it was, its children in
// their order. Plain functions of states, the model's own trees (ElementTree.h) and bytes, for any thread, of a tree no other
// thread uses meanwhile.
#pragma once

#include "model/base/internal/ElementView.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/XmlReader.h"
#include "model/versions/internal/StandIns.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
// A piece's name: the SHA-256 of what it holds, in 64 lowercase hexadecimal digits.
juce::String getPieceName (const juce::MemoryBlock&);

// A plug-in's parameter's value as the plug-in told it, which a version keeps beside the plug-in's state: by the plug-in's
// own ID, with its name.
struct PluginParameterValue
{
    juce::String id, name;
    float value = 0.0f; // 0 to 1

    bool operator== (const PluginParameterValue&) const = default;
};

// The values of the parameters of a song's plug-ins, by their devices' IDs.
using PluginParameterValues = std::map<std::uint64_t, std::vector<PluginParameterValue>>;

// What a song is made of: its own piece's name, and every piece of it by its name, its own too.
struct SongPieces
{
    juce::String song;
    std::map<juce::String, juce::MemoryBlock> pieces;
};

// What a split of a song keeps for the next split of the same song (one history's: VersionHistory.cpp), so that a clip that
// didn't change since isn't written again: each clip's pieces by its ID, with the value and notes it was cut from. A clip
// whose value is equal to that one, each of its beats exactly so, and whose notes are those notes without a look inside
// (ClipNotes::isSameAs(): an edit elsewhere left them as they were) is given the pieces it was cut into then, unwritten; any
// other is cut, and kept for the next. What it holds is the last split's clips alone, until the next split replaces them or
// its owner lets it go (VersionHistory: another branch or version taken, a reset, the last commit undone, another base): for
// each clip its value, its notes' root, which keeps those notes alive however the song changed them since, its reference's
// text and its pieces' bytes (shared with nothing else), so about as much as the text of all the song's clips and their
// notes. One thread at a time.
class SplitMemory
{
public:
    SplitMemory();
    ~SplitMemory();
    SplitMemory (const SplitMemory&) = delete;
    SplitMemory& operator= (const SplitMemory&) = delete;

    int clipsGiven = 0; // in the split last given it: the clips given from what the split before kept

    struct Kept;
    std::unique_ptr<Kept> kept;
};

// The pieces of a song, cut from its state as it is written (WholeState.h: writeSongInto()), with no tree or text of the
// whole between, with its plug-ins' parameters' values if given, and with what the split before kept if given (which then
// keeps what this one cut, for the next).
SongPieces splitSong (const SongState&, const PluginParameterValues& = {}, SplitMemory* = nullptr);

// The pieces of an element as the model's own tree holds it (ElementTree.h), cut the same: a song (Schema.h: PHAZITE), or any
// element of one (a track's, say), as it is, whatever it holds: the tests' songs as they hold them (tests/TreeForm.h).
SongPieces splitSong (const ElementTree& element, const PluginParameterValues& = {});

// For the tests: a second writer of the pieces (tests/ReferenceSplitter.h), with which every split of a song's state is
// compared, every piece's name and bytes (an assertion where any differs): given the state, it writes a tree of its own and
// cuts that. None, the default, compares nothing; tests/TestMain.cpp sets it for every test but the performance gates, the
// benchmarks and the long run. Any thread.
using SplitReference = SongPieces (*) (const SongState&, const PluginParameterValues&);
void setSplitReference (SplitReference);
SplitReference getSplitReference();

// How many whole songs (PHAZITE) were split since the program started, and how many of them on the message thread: what the
// performance tests count (tests/PerformanceGateTests.cpp), as splitting a song is a costly part of keeping it.
struct SongsSplit
{
    int all = 0, onMessageThread = 0;
};

SongsSplit countSongsSplit();

// A piece's bytes by its name, or nothing for one that is missing or damaged.
using ReadPiece = std::function<std::optional<juce::MemoryBlock> (const juce::String& name)>;

// A piece of a song that couldn't be read: where it was, each element from the song down by its type and key ("TRACK:12",
// as a merge's clash names one), with what was lost last ("CLIP:66", "_run", "_bytes:state"); and the piece's name.
struct MissingPiece
{
    juce::StringArray path;
    juce::String piece;
};

// The element a piece holds, made again of its pieces, with its plug-ins' parameters' values if asked. Whole or not at all
// (neither form below if a piece can't be read); or, given somewhere to list what is missing, as much as can be read: an
// element whose piece is missing becomes a stand-in of its type and key (Schema.h: schema::versions::missing), and so does
// one whose run of notes or whose bytes are, so that making the song like it leaves those as they are now. Invalid still if
// the element's own piece can't be read.
// A whole song (PHAZITE) comes out as a project file opens, whoever wrote its pieces (another computer's, another tool's):
// made consistent by the loader's checks (model/project/internal/SongLoader.h: makeDocumentConsistent()), its sound files' paths
// against the project's folder if given, which change nothing in a song Phazite wrote (but what only an Undo needs: the
// curves of a device deleted, which a project opened leaves out too); its stand-ins are left out of them, as they are, and
// what names an ID it hasn't is kept where it was read in part (ReadAs::inPart). Whether they gave items IDs anew (an ID
// held twice, or none), if asked: such a song can't be merged, its IDs another's than its line's.
// As a commit's song (JoinedAs::commit), what no version holds is taken out once the passes made it consistent, before it is
// completed and read (loadCommitDocument()).
enum class JoinedAs
{
    stored,
    commit
};

// What it gives, in one of two forms: a whole song read whole, its state (as loadSong() or loadCommitDocument() reads it);
// else (a song read in part, a piece that is no song) the Document joined, made consistent so, its stand-ins in their places
// (xml::Node::keptOut), for what reads it otherwise (a song's own piece read alone for its tempo map: VersionHistory.h,
// readTempoMap(); the tests' trees: tests/TreeForm.h).
struct JoinedSong
{
    std::optional<SongState> whole;
    std::optional<xml::Document> joined;

    bool isValid() const noexcept { return whole.has_value() || joined.has_value(); }
};

JoinedSong joinSong (const juce::String& name, const ReadPiece&, PluginParameterValues* parameters = nullptr,
                     std::vector<MissingPiece>* missing = nullptr, const juce::File& projectFolder = {}, bool* idsGivenAnew = nullptr,
                     JoinedAs = JoinedAs::stored);

// A whole song (PHAZITE) joined so, read as a state with no tree between (SongState.h): read whole, as joinSong() loads it;
// read in part, with its stand-ins kept beside it (StandIns.h), taken out of the Document once the loader's checks have made
// it consistent as joinSong() does, and the rest read as the song holds it (readSongElements()), each element as the passes
// left it, what names an ID it hasn't kept. What makes the song a version's reads (ApplySong.h). None where joinSong() gives
// nothing, and for a piece that is no song.
struct SongInPart
{
    SongState state {};
    StandIns standIns {};
};

std::optional<SongInPart> joinSongInPart (const juce::String& name, const ReadPiece&, PluginParameterValues* parameters = nullptr,
                                          std::vector<MissingPiece>* missing = nullptr, const juce::File& projectFolder = {},
                                          bool* idsGivenAnew = nullptr, JoinedAs = JoinedAs::stored);

// A commit's song joined whole as a Document (joinSongDocument()) made a song, in one order, whatever asks it (VersionHistory.h:
// readCommitState(), readCommitSong()): the loader's passes (SongLoader.h: makeDocumentConsistent()), then where a song stands
// (versionsBranch, versionsBase) and a merge waiting in it (MERGING) taken out, which are no version's (Schema.h), then the
// rest of the loader (SongLoader.h: readConsistentSong()). None for a Document whose root isn't a song's.
std::optional<SongState> loadCommitDocument (xml::Document&, const juce::File& projectFolder);

// A piece's element joined so as a Document (XmlReader.h), each piece read by Phazite's reader of XML, its stand-ins marked
// (xml::Node::keptOut), before the loader has seen it: what a version's song is loaded from once (VersionHistory.h:
// readCommitState()). None where the piece itself can't be read, or, nothing given to list what is missing, any of its pieces.
std::optional<xml::Document> joinSongDocument (const juce::String& name, const ReadPiece&, PluginParameterValues* parameters = nullptr,
                                               std::vector<MissingPiece>* missing = nullptr);

// Whether an element joined so, or anything in it, is such a stand-in: what a merge's choice of a whole element refuses
// (model/versions/internal/AreaClashes.h: the chord lane's and a curve's choosers).
bool holdsStandIn (const ElementTree& element);

// The pieces a piece names, in its order: its elements that are pieces of their own ("TRACK:12"), its runs ("_run"), its
// bytes ("_bytes:state") and its plug-in's parameters ("_parameters"). Nothing for what isn't a piece. Its text is read as a
// piece is joined (by Phazite's reader of XML: XmlReader.h); unknown, where given, is told whether the reader refused a text
// that names such pieces all the same (it holds "<_piece", "<_bytes" or "<_parameters"), whose references can't be known.
struct PieceReference
{
    juce::String piece, what;
};

std::vector<PieceReference> findReferences (const juce::MemoryBlock& piece, bool* unknown = nullptr);

// The merge waiting a piece holds (a song's whole or its own piece: Schema.h, MERGING), as its record (SongOwnValue.h:
// readMergingRecord()), read by Phazite's reader of XML with no tree between: none for a piece that holds none, or bytes that
// are no element.
std::optional<MergingRecord> readPieceMerging (const juce::MemoryBlock&);
} // namespace phazite
