// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CrashReports.h"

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

    // not user text: the name of a file, one that the user agreed to send; there can be several, with numbers
    constexpr const char* agreedFile = "To Send";

    juce::String readFile (const juce::File& file)
    {
        std::array<char, mostLetters> bytes;
        juce::FileInputStream stream (file);
        const auto read = stream.openedOk() ? stream.read (bytes.data(), (int) bytes.size()) : 0;
        return read > 0 ? CrashReports::read ({ bytes.data(), (size_t) read }) : juce::String();
    }

    // Deletes a report's file; or empties it, which is no report either, where another program holds it and it can't be deleted.
    void forget (const juce::File& file)
    {
        if (file.deleteFile())
            return;

        if (juce::FileOutputStream stream (file); stream.openedOk() && stream.setPosition (0))
            stream.truncate();
    }

    // Puts the last crash's report into a file of its own, as one to send, and gives that: moves it there, or writes it anew
    // where another program holds it and it can't be moved. Gives where it is if neither can be done.
    juce::File keepToSend (const juce::File& last, const juce::String& text)
    {
        const auto agreed = last.getParentDirectory().getNonexistentChildFile (agreedFile, ".txt");

        if (moveFileOver (last, agreed))
            return agreed;

        if (writeWholeFile (agreed, text.toRawUTF8(), text.getNumBytesAsUTF8()).failed())
            return last;

        forget (last);
        return agreed;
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

    // On the disk before anything else, so that the answer holds however this run ends: nobody is asked again, and the report
    // of another crash takes the place of the last one's, not of one that was agreed to.
    const auto last = options.folder.getChildFile (lastFile);

    if (! send)
    {
        forget (last);
        return;
    }

    const auto file = keepToSend (last, text);
    jobs.add (
        [this, text, last, file, self = juce::WeakReference<CrashReports> (this)] (const BackgroundJobs::ShouldStop&)
        {
            const auto outcome = sendReport (text, file);

            if (file != last)
                forget (last); // where another program let nobody write into it either, and has let go of it by now

            juce::MessageManager::callAsync (
                [self, outcome]
                {
                    if (self != nullptr && self->onSent != nullptr)
                        self->onSent (outcome);
                });
        });
}

SharingServer::Outcome CrashReports::sendReport (const juce::String& text, const juce::File& file)
{
    const auto outcome = server.sendCrash (text);

    if (! isForLater (outcome))
        forget (file);

    return outcome;
}

void CrashReports::startUp()
{
    if (options.server.isEmpty())
        return;

    // Found at once, so that one which the user agrees to meanwhile, and answer() sends, isn't among them.
    auto found = options.folder.findChildFiles (juce::File::findFiles, false, juce::String (agreedFile) + "*.txt");
    jobs.add (
        [this, files = std::move (found)] (const BackgroundJobs::ShouldStop&)
        {
            for (const auto& file : files)
            {
                if (const auto text = readFile (file); text.isEmpty())
                    forget (file);
                else if (isForLater (sendReport (text, file)))
                    return; // nor the others, then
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
