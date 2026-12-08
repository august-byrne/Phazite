// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include <filesystem>
#include <string>
#include <system_error>

namespace phazite::test
{
// A file as the file system spells its path, its links followed: what a test compares with a path the model names by
// where a file really lies (an instrument's load, the SFZ reader), and the target it gives a link, as a user's own link
// names a folder. The temporary folder isn't always spelled so: GitHub's Windows runners spell theirs by its short name
// (C:\Users\RUNNER~1\...). The file itself where the file system can't say.
inline juce::File asTheFileSystemSpells (const juce::File& file)
{
    std::error_code error;
#if JUCE_WINDOWS
    const auto real = std::filesystem::weakly_canonical (std::filesystem::path (file.getFullPathName().toWideCharPointer()), error);
    return error ? file : juce::File (juce::String (real.wstring().c_str()));
#else
    const auto* utf8 = file.getFullPathName().toRawUTF8();
    const auto real =
        std::filesystem::weakly_canonical (std::filesystem::path (std::u8string (reinterpret_cast<const char8_t*> (utf8))), error);
    const auto text = real.u8string();
    return error ? file : juce::File (juce::String::fromUTF8 (reinterpret_cast<const char*> (text.data()), (int) text.size()));
#endif
}
} // namespace phazite::test
