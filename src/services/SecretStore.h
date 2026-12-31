// SPDX-License-Identifier: AGPL-3.0-or-later
// Where Phazite keeps what must stay secret, the API keys of the Assistant's models (services/ChatSetup.h), each by a name:
// on Windows in the system's Credential Manager, encrypted for the user's account on this computer and carried to no other;
// on Linux and macOS in a file of its own in Phazite's data folder that only the user's account may read. Never in the
// settings file, a project, a log or an error's text (docs/design/privacy-licences.md). Message thread.
#pragma once

#include <juce_core/juce_core.h>

#include <map>
#include <memory>

namespace phazite
{
class SecretStore
{
public:
    virtual ~SecretStore() = default;

    // A secret by its name (letters and digits), empty where there is none; kept, in the place of one of that name; and
    // gone. The last two say whether the store now holds what was asked: removing one that isn't there does.
    virtual juce::String read (const juce::String& name) const = 0;
    virtual bool write (const juce::String& name, const juce::String& secret) = 0;
    virtual bool remove (const juce::String& name) = 0;

    // The system's, as above, the files in this folder.
    static std::unique_ptr<SecretStore> makeForSystem (const juce::File& folder);
};

// One in memory, for tests.
class MemorySecretStore final : public SecretStore
{
public:
    juce::String read (const juce::String& name) const override;
    bool write (const juce::String& name, const juce::String& secret) override;
    bool remove (const juce::String& name) override;

    bool refusesWrites = false; // as a store that can't be written

private:
    std::map<juce::String, juce::String> secrets;
};

// Writes a file that only the user's account may read, from the moment it exists: whether it was written whole. On Windows
// the file is one of the user's application data, which other accounts can't read. And makes such a folder, or one that is
// there such: whether it is.
bool writePrivateFile (const juce::File&, const juce::String& text);
bool makePrivateFolder (const juce::File&);
} // namespace phazite
