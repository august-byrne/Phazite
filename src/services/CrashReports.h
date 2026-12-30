// SPDX-License-Identifier: AGPL-3.0-or-later
// The reports that Phazite writes as it crashes (app/CrashWriter.h; docs/design/privacy-licences.md): where in the code it
// stopped, and nothing of the song. Phazite's log gets each. The last crash's stays on this computer until the user, who can
// read it, says whether it goes to Phazite's server (SharingServer.h): then it is sent, or kept until that works, or deleted.
// Without a server nobody is asked. Message thread; what is written and sent, on a thread of its own.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "services/SharingServer.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <string_view>

namespace phazite
{
class CrashReports final
{
public:
    static juce::File getDefaultFolder(); // "Crash Reports" among Phazite's own data on this computer

    // As Phazite starts, before the services are made: puts the report aside that the last run left, if it crashed, writes it
    // into the log, and says which file this run's goes in, in the folder, which is there then.
    static juce::File begin (const juce::File& folder);

    struct Options
    {
        juce::String server {}; // its address (SharingServer::isAddress()), or none
        juce::File folder = getDefaultFolder();
    };

    explicit CrashReports (Options);
    ~CrashReports(); // cancels what is being sent, which goes the next time, and waits for it

    // The report that waits for the user's answer, word for word as it would go, or none; and when the last run crashed, if
    // it did, which only the run after it hears.
    juce::String getReport() const { return report; }
    std::optional<juce::Time> getLastCrash() const { return lastCrash; }

    // The answer: the report is sent, and onSent hears what came of that, or it is deleted.
    void answer (bool send);
    std::function<void (const SharingServer::Outcome&)> onSent;

    // Sends those that the user agreed to earlier, when the server couldn't take them.
    void startUp();

    // What a file has of a report: plain letters and lines, as many as the server takes, whatever else is in it.
    static juce::String read (std::string_view bytes);

private:
    const Options options;
    SharingServer server;
    juce::String report;
    std::optional<juce::Time> lastCrash;
    BackgroundJobs jobs { "Phazite crash reports", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    JUCE_DECLARE_WEAK_REFERENCEABLE (CrashReports)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CrashReports)
};
} // namespace phazite
