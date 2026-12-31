// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UsageNumbers.h"

#include "model/base/SharedFile.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "services/SecretStore.h"
#include "services/SharingServer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace phazite
{
namespace
{
    constexpr int minute = 60 * 1000; // milliseconds

    // How many days ago a day may be that is still sent, and one that the server surely takes no more: it takes them for ten.
    constexpr int mostDays = 7;
    constexpr int tooManyDays = 14;

    // The most that the server takes of a day: how many commands, and how often it says one was used.
    constexpr size_t mostCommands = 500;
    constexpr int mostTimes = 100'000;

    // The most that is read of a day's file, which has far less.
    constexpr juce::int64 maxFileBytes = 256 * 1024;

    // not user text in the block below: the names of the files beside the days', and a day's
    constexpr const char* sentFile = "Sent.json";   // the text that went last
    constexpr const char* goingFile = "Going.json"; // the one that goes now

    juce::String writeDate (juce::Time time)
    {
        return time.formatted ("%Y-%m-%d");
    }

    bool isDate (const juce::String& text)
    {
        return text.length() == 10 && text.containsOnly ("0123456789-");
    }

    // All but the text that went last: the days, the oldest first, and what a write was cut off in.
    juce::Array<juce::File> findKept (const juce::File& folder)
    {
        auto files = copyToAsk (folder).findChildFiles (juce::File::findFiles, false, "*.json");
        files.removeIf ([] (const juce::File& file) { return file.getFileName() == sentFile; });
        files.sort();
        return files;
    }

    std::string readFile (const juce::File& shared)
    {
        const auto file = copyToAsk (shared);
        juce::MemoryBlock bytes;

        if (file.getSize() > maxFileBytes || ! file.loadFileAsData (bytes))
            return {};

        return { static_cast<const char*> (bytes.getData()), bytes.getSize() };
    }

    // Where it can't be kept, a day's numbers go with this run of Phazite.
    bool writeFile (const juce::File& shared, const std::string& text)
    {
        const auto file = copyToAsk (shared);
        return makePrivateFolder (file.getParentDirectory()) && writeWholeFile (file, text.data(), text.size()).wasOk();
    }

    // The day of the text that went last, or none.
    juce::String readDateSent (const juce::File& folder)
    {
        const auto record = readJson (readFile (folder.getChildFile (sentFile)), { .maxDepth = 3, .maxMembers = 1000 }).value;
        const auto* date = record.has_value() ? record->find ("day") : nullptr; // not user text: the server's name for it
        return date != nullptr ? date->asText().value_or (juce::String()) : juce::String();
    }

    // A text as JSON writes it, in its quotes.
    juce::String quote (const juce::String& text)
    {
        return toString (writeJson (CommandValue (text)));
    }
} // namespace

// Written on the jobs' thread before the message thread hears of it.
struct UsageNumbers::Sending
{
    Sending (const Options& given, juce::Time now)
        : server (given.server, {}),
          folder (given.folder),
          oldest (writeDate (now - juce::RelativeTime::days (mostDays))),
          today (writeDate (now)),
          tomorrow (writeDate (now + juce::RelativeTime::days (1))),
          farAhead (writeDate (now + juce::RelativeTime::days (tooManyDays)))
    {
    }

    using Kind = SharingServer::Outcome::Kind;

    SharingServer server;
    const juce::File folder;
    const juce::String oldest, today, tomorrow, farAhead;
    bool hasSent = false, isAllSent = true;

    void run()
    {
        // Up to that day, none goes any more: as the server knows no one, a day that went twice would count as two people's.
        // One can be here still, as its file couldn't be deleted, or again, as the clock was put back. Where the day that went
        // last is so far ahead that the server takes none of those before it a second time, it is wrong and stops none.
        auto last = readDateSent (folder);

        if (last > farAhead)
            last = {};

        for (const auto& file : findKept (folder))
        {
            const auto date = file.getFileNameWithoutExtension();

            if (date == today || date == tomorrow) // which a clock put back may have left
                continue;

            const auto canGo = isDate (date) && date > last && date >= oldest && date < today;

            if (const auto day = canGo ? readDay (readFile (file), date) : std::nullopt)
            {
                const auto outcome = send (*day);

                // Or it is one from before it took numbers.
                if (outcome == Kind::later || outcome == Kind::gone)
                {
                    isAllSent = false;
                    return;
                }

                hasSent = hasSent || outcome == Kind::done;
            }

            copyToAsk (file).deleteFile();
        }
    }

    Kind send (const Day& day)
    {
        const auto text = writeRecord (day);
        const auto going = folder.getChildFile (goingFile), sent = folder.getChildFile (sentFile);

        // Written before it goes, so that nothing goes that can't be shown afterwards, nor be known to have gone.
        if (! writeFile (going, text.toStdString()))
            return Kind::later;

        const auto outcome = server.sendUsage (text).kind;

        // Where another program holds the text before it, writing tries for longer.
        if (outcome == Kind::done && ! moveFileOver (going, sent))
            writeFile (sent, text.toStdString());

        copyToAsk (going).deleteFile(); // unless it took the other's place
        return outcome;
    }
};

//==============================================================================
juce::File UsageNumbers::getDefaultFolder()
{
    return Settings::getLocalFolder().getChildFile ("Usage Numbers"); // not user text: a folder's name
}

// not user text in the block below: the systems' names, as the server knows them
juce::String UsageNumbers::getSystemName()
{
    const auto system = juce::SystemStats::getOperatingSystemType();

    if (system == juce::SystemStats::Windows11)
        return "Windows 11";

    if (system == juce::SystemStats::Windows10)
        return "Windows 10";

    return (system & juce::SystemStats::Windows) != 0 ? "Windows" : (system & juce::SystemStats::MacOSX) != 0 ? "macOS" : "Linux";
}

UsageNumbers::UsageNumbers (Settings& s, Options o)
    : settings (s),
      options (std::move (o))
{
    settings.addListener (this);

    if (isOn())
    {
        today = readKept (getDate());
        startTimer (minute);
    }
    else if (canAsk() && options.folder.isDirectory())
    {
        forget(); // what is there though they are off: Phazite ended before it was deleted, or its settings were lost
    }
}

UsageNumbers::~UsageNumbers()
{
    settings.removeListener (this);

    if (canAsk() && ! isOn())
        forget(); // once more what another program held as they were switched off

    dropSending();
    keep();
    jobs.waitForAll();
}

// not user text in the block below: the setting's words
bool UsageNumbers::wasAsked() const
{
    return settings.get (Settings::usageNumbersQuestion) != "notAsked";
}

// not user text in the block below: the setting's words
void UsageNumbers::setAsked()
{
    if (! wasAsked())
        settings.set (Settings::usageNumbersQuestion, "asked");
}

// not user text in the block below: the setting's words
bool UsageNumbers::wasAnswered() const
{
    return settings.get (Settings::usageNumbersQuestion) == "answered";
}

// not user text in the block below: the setting's words
void UsageNumbers::answer (bool agrees)
{
    settings.set (Settings::usageNumbersQuestion, "answered");
    settings.set (Settings::sendUsageNumbers, agrees);
}

bool UsageNumbers::isOn() const
{
    return canAsk() && settings.get (Settings::sendUsageNumbers);
}

void UsageNumbers::settingChanged (const juce::String&)
{
    if (isOn() == isTimerRunning()) // it was another setting
        return;

    // Switched on, it begins at nothing too: what was counted earlier isn't what the user agrees to now.
    forget();

    if (isOn())
    {
        today = makeDay (getDate());
        startTimer (minute);
    }

    sendChangeMessage();
}

void UsageNumbers::forget()
{
    stopTimer();
    dropSending();
    today = {};
    isChanged = false;
    jobs.add (
        [folder = options.folder] (const BackgroundJobs::ShouldStop&)
        {
            for (const auto& file : findKept (folder))
                copyToAsk (file).deleteFile();
        });
}

//==============================================================================
juce::String UsageNumbers::getDate() const
{
    return writeDate (options.getTime());
}

juce::File UsageNumbers::getFile (const juce::String& date) const
{
    return options.folder.getChildFile (date + ".json"); // not user text: a file's name
}

UsageNumbers::Day UsageNumbers::makeDay (const juce::String& date) const
{
    return { .date = date, .version = options.version, .system = options.system };
}

UsageNumbers::Day UsageNumbers::readKept (const juce::String& date) const
{
    return readDay (readFile (getFile (date)), date).value_or (makeDay (date));
}

void UsageNumbers::countCommand (const juce::String& id)
{
    if (! isOn())
        return;

    moveToToday();

    if (today.commands.size() < mostCommands || today.commands.contains (id))
    {
        auto& times = today.commands[id];
        times = std::min (times + 1, mostTimes);
        isChanged = true;
    }
}

void UsageNumbers::countTime (Part part, double seconds)
{
    if (! isOn())
        return;

    moveToToday();
    today.seconds[(size_t) part] += seconds;
    isChanged = true;
}

void UsageNumbers::countCrash (juce::Time when)
{
    if (! isOn())
        return;

    moveToToday();

    if (const auto date = writeDate (when); date != today.date)
    {
        // Its day's file may be there, not sent yet, or nothing of that day was kept.
        jobs.add (
            [file = getFile (date), day = makeDay (date)] (const BackgroundJobs::ShouldStop&)
            {
                auto crashed = readDay (readFile (file), day.date).value_or (day);
                crashed.crashed = true;
                writeFile (file, writeDay (crashed));
            });
        hasDaysToSend = true;
        return;
    }

    today.crashed = isChanged = true;
}

void UsageNumbers::moveToToday()
{
    // Another day, which goes on where it was if the clock was put back to it, or over it.
    if (const auto date = getDate(); date != today.date)
    {
        keep();
        today = readKept (date);
        hasDaysToSend = true;
    }
}

void UsageNumbers::keep()
{
    if (std::exchange (isChanged, false))
        jobs.add ([file = getFile (today.date), text = writeDay (today)] (const BackgroundJobs::ShouldStop&) { writeFile (file, text); });
}

void UsageNumbers::timerCallback()
{
    if (! isOn())
        return;

    moveToToday();
    keep();
    send();
}

//==============================================================================
void UsageNumbers::send()
{
    if (! hasDaysToSend || isSending() || (lastTry.has_value() && juce::Time::getMillisecondCounter() - *lastTry < options.tryAgainAfter))
        return;

    hasDaysToSend = false; // but for those of a day that ends meanwhile
    sending = std::make_shared<Sending> (options, options.getTime());
    jobs.add (
        [self = juce::WeakReference<UsageNumbers> (this), next = sending] (const BackgroundJobs::ShouldStop&)
        {
            next->run();
            juce::MessageManager::callAsync (
                [self, next]
                {
                    if (self != nullptr && self->sending == next)
                        self->take (*next);
                });
        });
}

void UsageNumbers::take (const Sending& sent)
{
    if (! sent.isAllSent)
    {
        hasDaysToSend = true;
        lastTry = juce::Time::getMillisecondCounter();
    }

    const auto hasSent = sent.hasSent;
    sending = nullptr;

    if (hasSent)
        sendChangeMessage();
}

void UsageNumbers::dropSending()
{
    if (const auto dropped = std::exchange (sending, nullptr))
        dropped->server.cancel();
}

juce::String UsageNumbers::getLastSent() const
{
    return options.folder.getChildFile (sentFile).loadFileAsString();
}

juce::String UsageNumbers::getTotalsAddress() const
{
    return options.server + "/usage"; // not user text: an address
}

//==============================================================================
// not user text in the block below: the server's own names, which its README lists
juce::String UsageNumbers::writeRecord (const Day& day)
{
    juce::StringArray minutes, commands;

    for (size_t i = 0; i < partNames.size(); ++i)
        if (const auto whole = juce::roundToInt (day.seconds[i] / 60.0); whole > 0)
            minutes.add (quote (partNames[i]) + ": " + juce::String (whole));

    for (const auto& [id, times] : day.commands)
        commands.add (quote (id) + ": " + juce::String (times));

    const auto writeAll = [] (const juce::StringArray& lines)
    { return lines.isEmpty() ? juce::String ("{}") : "{\n    " + lines.joinIntoString (",\n    ") + "\n  }"; };

    juce::String text;
    text << "{\n  \"day\": " << quote (day.date) << ",\n  \"version\": " << quote (day.version) << ",\n  \"system\": " << quote (day.system)
         << ",\n  \"crashed\": " << (day.crashed ? "true" : "false") << ",\n  \"minutes\": " << writeAll (minutes)
         << ",\n  \"commands\": " << writeAll (commands) << "\n}\n";
    return text;
}

// not user text in the block below: the names in the file
std::string UsageNumbers::writeDay (const Day& day)
{
    auto record = CommandValue::makeRecord(), seconds = CommandValue::makeRecord(), commands = CommandValue::makeRecord();

    for (size_t i = 0; i < partNames.size(); ++i)
        seconds.set (partNames[i], day.seconds[i]);

    for (const auto& [id, times] : day.commands)
        commands.set (id, times);

    record.set ("version", day.version);
    record.set ("system", day.system);
    record.set ("crashed", day.crashed);
    record.set ("seconds", std::move (seconds));
    record.set ("commands", std::move (commands));
    return writeJson (record);
}

// not user text in the block below: the names in the file
std::optional<UsageNumbers::Day> UsageNumbers::readDay (std::string_view json, const juce::String& date)
{
    const auto record = readJson (json, { .maxDepth = 3, .maxMembers = 1000 }).value;

    if (! record.has_value() || ! record->isRecord())
        return std::nullopt;

    const auto* version = record->find ("version");
    const auto* system = record->find ("system");
    const auto* crashed = record->find ("crashed");
    const auto* seconds = record->find ("seconds");
    const auto* commands = record->find ("commands");

    if (version == nullptr || system == nullptr || crashed == nullptr || seconds == nullptr || commands == nullptr
        || ! commands->isRecord())
        return std::nullopt;

    Day day { .date = date,
              .version = version->asText().value_or (juce::String()),
              .system = system->asText().value_or (juce::String()),
              .crashed = crashed->asBoolean().value_or (false) };

    for (size_t i = 0; i < partNames.size(); ++i)
        if (const auto* found = seconds->find (partNames[i]))
            if (const auto number = found->asNumber(); number.has_value() && std::isfinite (*number))
                day.seconds[i] = std::clamp (*number, 0.0, 24.0 * 60.0 * 60.0);

    for (int i = 0; i < std::min (commands->size(), (int) mostCommands); ++i)
        if (const auto times = (*commands)[i].asInteger(); times.has_value() && *times > 0)
            day.commands[commands->getName (i)] = (int) std::min<std::int64_t> (*times, mostTimes);

    return day;
}
} // namespace phazite
