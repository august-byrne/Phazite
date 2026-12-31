// SPDX-License-Identifier: AGPL-3.0-or-later
// A file that, while one lives, nobody else can read, write, replace or delete, for tests of what fails when a file can't
// be reached: on Windows held open with no sharing (as another program, a virus scanner or a backup tool, may hold it);
// elsewhere its permissions, and its folder's write permission, taken away (no file can be made beside it either). Where
// they don't bind (a user above permissions, such as root), works() is false and the test has nothing to fail. A folder is
// held the same, what is in it then not listed. Or a file that they can read and write, but not replace or delete, as where
// another program plays it or shows it.
#pragma once

#include <juce_core/juce_core.h>

#include <memory>

namespace phazite::test
{
class HeldFile
{
public:
    enum class Against
    {
        all,
        deletion
    };

    explicit HeldFile (const juce::File&, Against = Against::all);
    ~HeldFile();

    bool works() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    HeldFile (const HeldFile&) = delete;
    HeldFile& operator= (const HeldFile&) = delete;
};

// While one lives, no file that this process writes gets longer than this, whichever thread writes it, as on a drive that is
// full: what fits is written, and the rest fails. Not on Windows, which has no such limit: works() is false there.
class FullDrive
{
public:
    explicit FullDrive (juce::int64 longestFile);
    ~FullDrive();

    bool works() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    FullDrive (const FullDrive&) = delete;
    FullDrive& operator= (const FullDrive&) = delete;
};
} // namespace phazite::test
