// SPDX-License-Identifier: AGPL-3.0-or-later
// The reports that Phazite writes as it crashes (app/CrashWriter.h; docs/design/privacy-licences.md): where in the code it
// stopped, and nothing of the song. Phazite's log gets each. The last crash's stays on this computer until the user, who can
// read it, says whether it goes to Phazite's server (SharingServer.h): then it is deleted, or sent, now or once that works.
// Without a server nobody is asked. Message thread; what is sent, on a thread of its own.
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

    // The answer, which holds from here on, however this run ends: the report is deleted, or it is sent, by this run, whose
    // onSent hears what came of it, or by the next.
    void answer (bool send);
    std::function<void (const SharingServer::Outcome&)> onSent;

    // Sends those that the user agreed to in an earlier run, and that the server hasn't taken yet.
    void startUp();

    // What a file has of a report: plain letters and lines, as many as the server takes, whatever else is in it.
    static juce::String read (std::string_view bytes);

private:
    const Options options;
    SharingServer server;
    juce::String report;
    std::optional<juce::Time> lastCrash;
    BackgroundJobs jobs { "Phazite crash reports", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    SharingServer::Outcome sendReport (const juce::String& text, const juce::File&); // whose file goes then, unless it is for later

    JUCE_DECLARE_WEAK_REFERENCEABLE (CrashReports)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CrashReports)
};
} // namespace phazite
