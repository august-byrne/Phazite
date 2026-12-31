// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SecretStore.h"

#include <string>

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
// clang-format off: wincred.h needs windows.h first
 #include <windows.h>
 #include <wincred.h>
// clang-format on
#else
 #include <fcntl.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace phazite
{
namespace
{
#if JUCE_WINDOWS
    // Generic credentials named "Phazite/<name>", the user's own, on this computer alone (never one that roams).
    class CredentialManager final : public SecretStore
    {
    public:
        juce::String read (const juce::String& name) const override
        {
            CREDENTIALW* found = nullptr;

            if (! CredReadW (getTarget (name).toWideCharPointer(), CRED_TYPE_GENERIC, 0, &found) || found == nullptr)
                return {};

            const auto secret =
                juce::String::fromUTF8 (reinterpret_cast<const char*> (found->CredentialBlob), (int) found->CredentialBlobSize);
            SecureZeroMemory (found->CredentialBlob, found->CredentialBlobSize);
            CredFree (found);
            return secret;
        }

        bool write (const juce::String& name, const juce::String& secret) override
        {
            auto bytes = secret.toStdString();

            if (bytes.empty() || bytes.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
                return false;

            const auto target = getTarget (name);
            std::wstring targetName (target.toWideCharPointer()), user (L"Phazite"); // not user text: as the system lists it

            CREDENTIALW credential {};
            credential.Type = CRED_TYPE_GENERIC;
            credential.TargetName = targetName.data();
            credential.UserName = user.data();
            credential.CredentialBlob = reinterpret_cast<LPBYTE> (bytes.data());
            credential.CredentialBlobSize = (DWORD) bytes.size();
            credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
            const auto written = CredWriteW (&credential, 0) != 0;
            SecureZeroMemory (bytes.data(), bytes.size());
            return written;
        }

        bool remove (const juce::String& name) override
        {
            return CredDeleteW (getTarget (name).toWideCharPointer(), CRED_TYPE_GENERIC, 0) != 0 || GetLastError() == ERROR_NOT_FOUND;
        }

    private:
        static juce::String getTarget (const juce::String& name) { return "Phazite/" + name; } // not user text: its name in the system
    };
#else
    // A file for each, "ai-key-<name>.txt".
    class SecretFiles final : public SecretStore
    {
    public:
        explicit SecretFiles (juce::File f)
            : folder (std::move (f))
        {
        }

        juce::String read (const juce::String& name) const override { return getFile (name).loadFileAsString().trim(); }

        bool write (const juce::String& name, const juce::String& secret) override
        {
            return secret.isNotEmpty() && writePrivateFile (getFile (name), secret);
        }

        bool remove (const juce::String& name) override { return getFile (name).deleteFile(); }

    private:
        const juce::File folder;

        juce::File getFile (const juce::String& name) const
        {
            return folder.getChildFile ("ai-key-" + juce::File::createLegalFileName (name) + ".txt");
        }
    };
#endif
} // namespace

std::unique_ptr<SecretStore> SecretStore::makeForSystem ([[maybe_unused]] const juce::File& folder)
{
#if JUCE_WINDOWS
    return std::make_unique<CredentialManager>();
#else
    return std::make_unique<SecretFiles> (folder);
#endif
}

juce::String MemorySecretStore::read (const juce::String& name) const
{
    const auto found = secrets.find (name);
    return found != secrets.end() ? found->second : juce::String();
}

bool MemorySecretStore::write (const juce::String& name, const juce::String& secret)
{
    if (! refusesWrites)
        secrets[name] = secret;

    return ! refusesWrites;
}

bool MemorySecretStore::remove (const juce::String& name)
{
    secrets.erase (name);
    return true;
}

bool writePrivateFile (const juce::File& file, const juce::String& text)
{
    if (! file.getParentDirectory().createDirectory())
        return false;

#if JUCE_WINDOWS
    return file.replaceWithText (text);
#else
    // Readable and writable by its user alone, from the moment it exists: JUCE writes a file with the process's umask (often
    // readable by everyone) and has no call to set a file's permissions. JUCE workaround W79 (docs/juce-workarounds.md).
    const auto path = file.getFullPathName();
    const auto handle = ::open (path.toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);

    if (handle < 0)
        return false;

    const auto bytes = text.toStdString();
    auto written = ::fchmod (handle, S_IRUSR | S_IWUSR) == 0 && ::write (handle, bytes.data(), bytes.size()) == (ssize_t) bytes.size();
    written = ::close (handle) == 0 && written;
    return written;
#endif
}

bool makePrivateFolder (const juce::File& folder)
{
    if (! folder.getParentDirectory().createDirectory())
        return false;

#if JUCE_WINDOWS
    return folder.createDirectory().wasOk();
#else
    // As a file above. JUCE workaround W79 (docs/juce-workarounds.md).
    const auto path = folder.getFullPathName();
    return ::mkdir (path.toRawUTF8(), S_IRWXU) == 0 || (folder.isDirectory() && ::chmod (path.toRawUTF8(), S_IRWXU) == 0);
#endif
}
} // namespace phazite
