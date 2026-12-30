// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CrashReports.h"

#include "model/base/SharedFile.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "services/SecretStore.h"
#include "services/Settings.h"

#include <juce_events/juce_events.h>

#include <array>
#include <string>
#include <utility>

namespace phazite
{
namespace
{
    constexpr size_t mostLetters = 4000; // as the server has it

    constexpr const char* runningFile = "Running.txt"; // this run's report: empty, unless Phazite crashes
    constexpr const char* newFile = "New.txt";         // the last run's, until the services are there
    constexpr const char* lastFile = "Last.txt";       // the one to ask about

    // not user text: the name of a file, one that the server couldn't take yet; there can be several, with numbers
    constexpr const char* agreedFile = "To Send";

    juce::String readFile (const juce::File& file)
    {
        std::array<char, mostLetters> bytes;
        juce::FileInputStream stream (file);
        const auto read = stream.openedOk() ? stream.read (bytes.data(), (int) bytes.size()) : 0;
        return read > 0 ? CrashReports::read ({ bytes.data(), (size_t) read }) : juce::String();
    }

    // Whether it is worth sending again later. Or the server is one from before it took any.
    bool isForLater (const SharingServer::Outcome& outcome)
    {
        using Kind = SharingServer::Outcome::Kind;
        return outcome.kind == Kind::later || outcome.kind == Kind::gone;
    }
} // namespace

//==============================================================================
juce::File CrashReports::getDefaultFolder()
{
    return Settings::getLocalFolder().getChildFile ("Crash Reports"); // not user text: a folder's name
}

juce::File CrashReports::begin (const juce::File& folder)
{
    const auto running = folder.getChildFile (runningFile);
    makePrivateFolder (folder); // or nothing can be written, which writeCrashesTo() says

    if (const auto left = readFile (running); left.isNotEmpty())
    {
        juce::Logger::writeToLog ("Phazite crashed the last time it ran.\n" + left); // not user text: the log's
        moveFileOver (running, folder.getChildFile (newFile));
    }

    return running;
}

CrashReports::CrashReports (Options o)
    : options (std::move (o)),
      server (options.server, {})
{
    if (options.server.isEmpty())
        return;

    const auto found = options.folder.getChildFile (newFile), last = options.folder.getChildFile (lastFile);

    if (found.existsAsFile())
    {
        lastCrash = found.getLastModificationTime();
        moveFileOver (found, last); // over one from before, if nobody answered that
    }

    report = readFile (last);
}

CrashReports::~CrashReports()
{
    server.cancel();
    jobs.waitForAll();
}

void CrashReports::answer (bool send)
{
    const auto text = std::exchange (report, {});

    if (text.isEmpty())
        return;

    jobs.add (
        [this, text, send, self = juce::WeakReference<CrashReports> (this)] (const BackgroundJobs::ShouldStop&)
        {
            const auto folder = copyToAsk (options.folder);

            if (send)
            {
                const auto outcome = server.sendCrash (text);

                if (isForLater (outcome))
                    writeWholeFile (folder.getNonexistentChildFile (agreedFile, ".txt"), text.toRawUTF8(), text.getNumBytesAsUTF8());

                juce::MessageManager::callAsync (
                    [self, outcome]
                    {
                        if (self != nullptr && self->onSent != nullptr)
                            self->onSent (outcome);
                    });
            }

            // Last, so that Phazite, ended before that, asks about it again.
            folder.getChildFile (lastFile).deleteFile();
        });
}

void CrashReports::startUp()
{
    if (options.server.isEmpty())
        return;

    jobs.add (
        [this] (const BackgroundJobs::ShouldStop&)
        {
            for (const auto& file :
                 copyToAsk (options.folder).findChildFiles (juce::File::findFiles, false, juce::String (agreedFile) + "*.txt"))
            {
                if (const auto text = readFile (file); text.isNotEmpty() && isForLater (server.sendCrash (text)))
                    return; // nor the others, then

                file.deleteFile();
            }
        });
}

juce::String CrashReports::read (std::string_view bytes)
{
    std::string letters;

    for (const auto letter : bytes.substr (0, mostLetters))
        if (letter == '\n' || (letter >= ' ' && letter <= '~'))
            letters += letter;

    return toString (letters).trim();
}
} // namespace phazite
