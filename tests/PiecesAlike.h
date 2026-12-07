// SPDX-License-Identifier: AGPL-3.0-or-later
// A song's pieces cut from its state (model/versions/internal/SongPieces.h: splitSong() of a SongState, what the history
// commits) against those a second writer cuts of the same song written as a tree (ReferenceSplitter.h: splitAsReference(), of
// WholeState.h: writeSongTree()): the same song piece, the same names, the same bytes. The model's cut of that tree (what a
// merge cuts) is compared with it too. A test that has a song's state asks it of it:
//
//     phazite::test::checkPiecesAlike (state);                                // cold
//     phazite::test::checkPiecesAlike (state, values, &memory);               // with values for its plug-ins' parameters, and
//                                                                             // with what the split of the song before it kept
//     phazite::test::checkPiecesAlike (state, {}, nullptr, PiecesJoined::too); // and the pieces joined again
//
// Each is cut cold, and with a memory where given (which keeps what this split kept, for the next). Joined, the pieces make
// the song's tree again, as written, with the parameters' values given. A failure names the first piece that differs, with
// both texts. The check every split of a state makes in the tests (SongPieces.h: setSplitReference()) is off meanwhile, as
// this one makes it.
#pragma once

#include "model/base/internal/SongState.h"
#include "model/versions/internal/SongPieces.h"

namespace phazite::test
{
enum class PiecesJoined
{
    no,
    too
};

void checkPiecesAlike (const SongState&, const PluginParameterValues& = {}, SplitMemory* = nullptr, PiecesJoined = PiecesJoined::no);

// Values for the parameters of each of a state's devices, two each, as a plug-in tells them (none is one: it doesn't matter
// to the cut which device is a plug-in's).
PluginParameterValues makeParameterValues (const SongState&);

// The check every split of a state makes in the tests set otherwise while it lives (none: off), and set back as it goes.
class ScopedSplitReference
{
public:
    explicit ScopedSplitReference (SplitReference);
    ~ScopedSplitReference();
    ScopedSplitReference (const ScopedSplitReference&) = delete;
    ScopedSplitReference& operator= (const ScopedSplitReference&) = delete;

private:
    SplitReference before;
};
} // namespace phazite::test
