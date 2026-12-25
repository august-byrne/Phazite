// SPDX-License-Identifier: AGPL-3.0-or-later
// The immer library's headers that Phazite uses (external/immer; docs/third-party.md), included here alone: every file of
// Phazite's that needs immer includes this, never <immer/...> itself. immer is the model's alone (tools/check-architecture.sh:
// immer-outside-model), the tests', and the song player's, which reads the song's values (player/playback/SongPlayer.cpp,
// SongPlayerFaders.cpp).
//
// MSVC's optimizer warns C4702 ("unreachable code") at immer/detail/rbts/operations.hpp, in concat_inners_mut(), as it
// generates the release build's code for a transient flex_vector's concatenation (concat_trees_mut(), which ClipsValue.cpp's
// helpers instantiate). The warning is immer's code, not Phazite's, but the SYSTEM mark on immer's folder (CMakeLists.txt,
// /external:W0) doesn't reach it: that mark quiets what the compiler's front end finds as it reads a header, and C4702 comes
// later, from the code generator, which looks at the warning state the pragmas left at the header's lines. So it is turned off
// around immer's headers here, for MSVC alone and for those lines alone; GCC and Clang raise nothing in them.
//
// immer's own list of free nodes is turned off (IMMER_NO_FREE_LIST=1, one of phazite_model's definitions in CMakeLists.txt,
// which every file of every target that links it is compiled with): a value's nodes come from operator new and go back to
// operator delete. As it comes, immer keeps the nodes a thread frees in a list of that thread's, and behind those one list
// for all threads, which they take from and give to without a lock; its allocate() can hand one node to two threads, or read
// one that was freed (immer's issue 182, which its author answers with this setting). Phazite builds values on more than one
// thread (the message thread, the versions' thread as it reads a version's song), so that list isn't safe here;
// tests/LockFreeTests.cpp races what it would break. In a Debug build immer keeps each node's size before it, and asserts
// that a node goes back with the size it was made with (its debug_size_heap). The assertion below fails the build of a file
// compiled without the setting: one program would hold values of two kinds.
#pragma once

#if defined(_MSC_VER)
 #pragma warning(push)
 #pragma warning(disable : 4702)
#endif

#include <immer/algorithm.hpp>
#include <immer/flex_vector.hpp>
#include <immer/flex_vector_transient.hpp>
#include <immer/map.hpp>
#include <immer/map_transient.hpp>
#include <immer/vector.hpp>

#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

#include <type_traits>

static_assert (std::is_same_v<immer::default_heap_policy, immer::heap_policy<immer::debug_size_heap<immer::cpp_heap>>>,
               "immer's list of free nodes must be off: IMMER_NO_FREE_LIST=1, as CMakeLists.txt defines it for phazite_model");
