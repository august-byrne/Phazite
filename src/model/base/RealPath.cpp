// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RealPath.h"

#include <filesystem>
#include <string>
#include <system_error>

namespace phazite
{
namespace
{
    std::filesystem::path toPath (const juce::String& text)
    {
#if JUCE_WINDOWS
        return std::filesystem::path (text.toWideCharPointer());
#else
        const auto* utf8 = text.toRawUTF8();
        return std::filesystem::path (std::u8string (reinterpret_cast<const char8_t*> (utf8)));
#endif
    }

    juce::String toText (const std::filesystem::path& path)
    {
#if JUCE_WINDOWS
        return juce::String (path.wstring().c_str());
#else
        const auto text = path.u8string();
        return juce::String::fromUTF8 (reinterpret_cast<const char*> (text.data()), (int) text.size());
#endif
    }

    bool isNetworkPath (const juce::String& path)
    {
        return path.startsWith ("\\\\") || path.startsWith ("//");
    }
} // namespace

juce::File getRealPath (const juce::File& file)
{
    const auto given = file.getFullPathName();

    if (given.isEmpty())
        return file;

    std::error_code error;
    const auto real = std::filesystem::weakly_canonical (toPath (given), error);

    if (error || real.empty())
        return file;

    auto text = toText (real);

#if JUCE_WINDOWS
    // The file system's own form of a path, "\\?\C:\..." and "\\?\UNC\server\share\...", spelled as paths are elsewhere.
    // not user text in the block below: the prefixes of Windows' paths
    if (text.startsWith ("\\\\?\\UNC\\"))
        text = "\\\\" + text.substring (8);
    else if (text.startsWith ("\\\\?\\"))
        text = text.substring (4);
#endif

    if (! juce::File::isAbsolutePath (text) || (isNetworkPath (text) && ! isNetworkPath (given)))
        return file;

#if JUCE_WINDOWS
    // One too long for Windows' plain form (MAX_PATH characters or more, with no room for its ending), which neither JUCE
    // nor Windows opens for a program that doesn't say it takes long paths, as Phazite doesn't: kept in the file system's
    // own form, which they open.
    constexpr int maxPath = 260; // MAX_PATH, without windows.h in the model

    if (text.length() >= maxPath)
    {
        // not user text: the prefixes of Windows' paths
        text = isNetworkPath (text) ? "\\\\?\\UNC\\" + text.substring (2) : "\\\\?\\" + text;
    }
#endif

    return juce::File (text);
}

juce::File getTemporaryFolder()
{
    return getRealPath (juce::File::getSpecialLocation (juce::File::tempDirectory));
}
} // namespace phazite
