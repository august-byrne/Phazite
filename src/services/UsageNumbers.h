// SPDX-License-Identifier: AGPL-3.0-or-later
// How Phazite is used (docs/design/privacy-licences.md): how long each part of the window in a day, how often each command, and
// whether Phazite crashed, with its version and the system it runs on; without a name or an ID, and nothing of a song, a file
// or a plug-in. Counted only once the user agreed to send it, and sent to Phazite's server (SharingServer.h) once the day is
// over, which adds it to everyone's totals and forgets it. Until then a day's numbers are in a file of their own on this
// computer, and after that only the text that went last, for the user to read. Without a server there is nothing to agree to,
// and nothing here does anything. Message thread; what is written and deleted, and the server, on a thread of its own, as a
// disk or a network may keep them waiting. Read on the message thread are a day's few kilobytes, as Phazite starts and as
// another day begins, and the text that went last, as its window opens.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "model/engine/AppInfo.h"
#include "services/Settings.h"

#include <juce_events/juce_events.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace phazite
{
class UsageNumbers final : public juce::ChangeBroadcaster,
                           private Settings::Listener,
                           private juce::Timer
{
public:
    // The parts of Phazite's windows that are told apart, and what the server calls each, in the same order.
    enum class Part
    {
        playlist,
        pianoRoll,
        audioClipEditor,
        mixer,
        devices,
        pluginWindows,
        browser,
        inspector,
        project,
        versions,
        assistant,
        topBar,
        windows
    };

    // not user text: the names the server knows them by (server/src/shown.ts in the website's repository)
    static constexpr std::array partNames { "playlist",  "pianoRoll", "audioClipEditor", "mixer",     "devices", "pluginWindows", "browser",
                                            "inspector", "project",   "versions",        "assistant", "topBar",  "windows" };

    // "Usage Numbers" among Phazite's own data on this computer; and what the numbers call the system: "Windows 11".
    static juce::File getDefaultFolder();
    static juce::String getSystemName();

    struct Options
    {
        juce::String server {}; // its address (SharingServer::isAddress()), or none
        juce::File folder = getDefaultFolder();
        juce::String version = getVersionString(), system = getSystemName();
        std::function<juce::Time()> getTime = [] { return juce::Time::getCurrentTime(); };
        juce::uint32 tryAgainAfter = 60 * 60 * 1000; // where the server couldn't take them, in milliseconds
    };

    UsageNumbers (Settings&, Options); // the settings outlive this
    ~UsageNumbers() override;          // today's are kept; what is being sent is cancelled, and waited for

    // Whether there is a server to send them to, so that the user can be asked; whether they were, or are now; whether they
    // answered, and what; and whether they agreed (Settings::sendUsageNumbers). While they don't, or no longer do, nothing
    // that was counted is kept. A change message follows as they agree or no longer do, and once a day was sent.
    bool canAsk() const noexcept { return options.server.isNotEmpty(); }
    bool wasAsked() const;
    void setAsked();
    bool wasAnswered() const;
    void answer (bool agrees);
    bool isOn() const;

    // Counts, once the user agreed: a command that ran, by its ID; so long that a part of the window was used; and that
    // Phazite crashed, on the day it did.
    void countCommand (const juce::String& id);
    void countTime (Part, double seconds);
    void countCrash (juce::Time when);

    // The text that was sent last, word for word, or none; what would be sent of today as it stands; and the address of the
    // page with everyone's totals.
    juce::String getLastSent() const;
    juce::String getToday() const { return writeRecord (today); }
    juce::String getTotalsAddress() const;

    //==============================================================================
    // What was counted in a day.
    struct Day
    {
        juce::String date {}; // as the user's calendar has it: "2026-12-30"
        juce::String version {}, system {};
        bool crashed = false;
        std::array<double, partNames.size()> seconds {};
        std::map<juce::String, int> commands {};
    };

    // A day as it is sent, whole minutes of each part, in the lines the user reads; as its file keeps it; and read from there,
    // by its date, or none where the file can't be read.
    static juce::String writeRecord (const Day&);
    static std::string writeDay (const Day&);
    static std::optional<Day> readDay (std::string_view json, const juce::String& date);

    // What it does once a minute while it is on, now: keeps what was counted since, begins a new day, and sends those that are
    // over (for tests).
    void lookNow() { timerCallback(); }
    bool isSending() const noexcept { return sending != nullptr; }

private:
    struct Sending;

    Settings& settings;
    const Options options;
    Day today;
    bool isChanged = false;              // today's file doesn't have all of it
    bool hasDaysToSend = true;           // there may be some: those of an earlier run
    std::optional<juce::uint32> lastTry; // to send them, which the server couldn't take
    std::shared_ptr<Sending> sending;    // what is under way, which alone is listened to

    BackgroundJobs jobs { "Phazite usage numbers", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    juce::String getDate() const; // today's
    juce::File getFile (const juce::String& date) const;
    Day makeDay (const juce::String& date) const;
    Day readKept (const juce::String& date) const; // with what was counted of it already, if anything was
    void forget();
    void moveToToday();
    void keep();
    void send();
    void take (const Sending&);
    void dropSending();
    void settingChanged (const juce::String& key) override;
    void timerCallback() override;

    JUCE_DECLARE_WEAK_REFERENCEABLE (UsageNumbers)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UsageNumbers)
};
} // namespace phazite
