// SPDX-License-Identifier: AGPL-3.0-or-later
// Apart from the tests that use it, as it needs the operating system's own headers.
#include "HeldFile.h"

#if JUCE_WINDOWS
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#else
    #include <csignal>
    #include <sys/resource.h>
    #include <sys/stat.h>
    #include <unistd.h>
#endif

namespace phazite::test
{
#if JUCE_WINDOWS
struct HeldFile::Impl
{
    Impl (const juce::File& f, Against a)
        : file (f),
          against (a),
          handle (CreateFileW (f.getFullPathName().toWideCharPointer(), GENERIC_READ,
                               a == Against::deletion ? FILE_SHARE_READ | FILE_SHARE_WRITE : 0, nullptr, OPEN_EXISTING,
                               f.isDirectory() ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL, nullptr)) // a folder opens so alone
    {
    }

    ~Impl()
    {
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle (handle);
    }

    bool isKept() const { return handle != INVALID_HANDLE_VALUE; }

    const juce::File file;
    const Against against;
    const HANDLE handle;
};
#else
struct HeldFile::Impl
{
    Impl (const juce::File& f, Against a)
        : file (f),
          against (a)
    {
        struct stat info {};
        struct stat folderInfo {};
        held = stat (file.getFullPathName().toRawUTF8(), &info) == 0
               && stat (file.getParentDirectory().getFullPathName().toRawUTF8(), &folderInfo) == 0;

        if (held)
        {
            fileMode = info.st_mode & 07777;
            folderMode = folderInfo.st_mode & 07777;

            if (against == Against::all)
                chmod (file.getFullPathName().toRawUTF8(), 0);

            chmod (file.getParentDirectory().getFullPathName().toRawUTF8(), folderMode & ~(mode_t) (S_IWUSR | S_IWGRP | S_IWOTH));
        }
    }

    ~Impl()
    {
        if (held)
        {
            chmod (file.getParentDirectory().getFullPathName().toRawUTF8(), folderMode);
            chmod (file.getFullPathName().toRawUTF8(), fileMode);
        }
    }

    bool isKept() const { return held && access (file.getParentDirectory().getFullPathName().toRawUTF8(), W_OK) != 0; }

    const juce::File file;
    const Against against;
    bool held = false;
    mode_t fileMode = 0, folderMode = 0;
};
#endif

HeldFile::HeldFile (const juce::File& file, Against against)
    : impl (std::make_unique<Impl> (file, against))
{
}

HeldFile::~HeldFile() = default;

bool HeldFile::works() const
{
    if (impl->against == Against::deletion)
        return impl->isKept();

    // Held, if what anyone may do can't read it: a folder, if what is in it can't be listed (a test puts something in it first).
    if (impl->file.isDirectory())
        return impl->file.findChildFiles (juce::File::findFilesAndDirectories, false).isEmpty();

    return ! juce::FileInputStream (impl->file).openedOk();
}

//==============================================================================
#if JUCE_WINDOWS
struct FullDrive::Impl
{
};

FullDrive::FullDrive (juce::int64)
{
}
#else
struct FullDrive::Impl
{
    rlimit before {};
    void (*handler) (int) = nullptr;
};

FullDrive::FullDrive (juce::int64 longestFile)
    : impl (std::make_unique<Impl>())
{
    // A write past the limit fails, rather than ends the program, where its signal is ignored.
    impl->handler = std::signal (SIGXFSZ, SIG_IGN);
    getrlimit (RLIMIT_FSIZE, &impl->before);
    auto limit = impl->before;
    limit.rlim_cur = (rlim_t) longestFile;

    if (setrlimit (RLIMIT_FSIZE, &limit) != 0)
    {
        std::signal (SIGXFSZ, impl->handler);
        impl = nullptr;
    }
}
#endif

bool FullDrive::works() const
{
    return impl != nullptr;
}

FullDrive::~FullDrive()
{
#if ! JUCE_WINDOWS
    if (impl != nullptr)
    {
        setrlimit (RLIMIT_FSIZE, &impl->before);
        std::signal (SIGXFSZ, impl->handler);
    }
#endif
}
} // namespace phazite::test
