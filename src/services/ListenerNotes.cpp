// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerNotes.h"

#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "services/SecretStore.h"
#include "services/Sharing.h"
#include "services/SongLinks.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <tuple>

namespace phazite
{
namespace
{
    // The most that is read of a file that keeps a link's notes: what the server has room for, as JSON writes it, and the
    // changes with the notes they are of.
    constexpr juce::int64 maxFileBytes = 8 * 1024 * 1024;

    auto findNote (auto& notes, const juce::String& id)
    {
        return std::ranges::find (notes, id, &ListenerNote::id);
    }

    // Whether a note is still the one that a change was made to: its writer can change its words and its place.
    bool isAsSeen (const ListenerNote& note, const ListenerNote& seen)
    {
        return note.text == seen.text && note.mix == seen.mix && juce::exactlyEqual (note.seconds, seen.seconds);
    }
} // namespace

// Written on the jobs' thread before the message thread hears of it.
struct ListenerNotes::Look
{
    std::shared_ptr<SharingServer> server;
    std::vector<Kept> links; // those to ask about, as they stood; and as they are then
    int lastChange = 0;      // the number of the last change it knows of
    juce::String problem;
};

bool ListenerNotes::Kept::isWaiting() const noexcept
{
    return ! std::ranges::all_of (changes, &Change::isRefused);
}

//==============================================================================
ListenerNotes::ListenerNotes (Sharing& s, SongLinks& l, Options o)
    : sharing (s),
      songLinks (l),
      options (o)
{
    songLinks.addChangeListener (this);
}

ListenerNotes::ListenerNotes (Sharing& s, SongLinks& l)
    : ListenerNotes (s, l, Options())
{
}

ListenerNotes::~ListenerNotes()
{
    songLinks.removeChangeListener (this);
    dropLook();
    jobs.removeAll (true);
}

const ListenerNotes::Note* ListenerNotes::find (const Name& name) const noexcept
{
    const auto found = std::ranges::find (notes, name, &Note::name);
    return found != notes.end() ? &*found : nullptr;
}

int ListenerNotes::getNumOpen() const noexcept
{
    return (int) std::ranges::count_if (notes, [] (const Note& note) { return ! note.said.isDone; });
}

juce::String ListenerNotes::findVersion (const Note& note) const
{
    return songLinks.findVersion (note.name.link, note.said.mix);
}

const ListenerNotes::Note* ListenerNotes::findNext (double bar, bool forward) const noexcept
{
    constexpr auto here = 1.0e-3; // of a bar: the playhead that was put at a note is as near as that
    const auto* from = getChosen();

    if (from != nullptr && std::abs (from->said.bar - bar) > here)
        from = nullptr;

    const Note* next = nullptr;  // the nearest there, that way
    const Note* round = nullptr; // or the farthest the other way, from the song's other end

    for (const auto& note : notes)
    {
        if (note.said.isDone || &note == from)
            continue;

        const auto isAfter = from != nullptr ? &note > from : note.said.bar > bar + here;
        const auto isBefore = from != nullptr ? &note < from : note.said.bar < bar - here;

        if (forward)
        {
            next = next == nullptr && isAfter ? &note : next;
            round = round == nullptr ? &note : round;
        }
        else
        {
            next = isBefore ? &note : next;
            round = &note;
        }
    }

    return next != nullptr ? next : round;
}

void ListenerNotes::choose (const Name& name)
{
    const auto now = find (name) != nullptr ? name : Name();

    if (std::exchange (chosen, now) != now)
        sendChangeMessage();
}

//==============================================================================
juce::File ListenerNotes::getKeptFile (const juce::String& link) const
{
    return sharing.getLinksFolder().getChildFile ("Notes " + link + ".json"); // not user text: a file's name
}

// not user text in the block below: the names in the file
ListenerNotes::Kept ListenerNotes::read (const SharedLink& link)
{
    Kept kept { .id = link.id, .ends = link.ends };
    const auto file = getKeptFile (link.id);
    juce::MemoryBlock bytes;

    if (file.getSize() > maxFileBytes || ! file.loadFileAsData (bytes))
        return kept;

    const auto record = readJson (std::string_view { static_cast<const char*> (bytes.getData()), bytes.getSize() }).value;
    auto known = record.has_value() ? SharingServer::readNotes (*record) : std::nullopt;

    if (! known.has_value())
        return kept;

    kept.notes = *std::move (known);

    if (const auto* tag = record->find ("tag"))
        kept.tag = tag->asText().value_or (juce::String());

    if (const auto* changes = record->find ("changes"); changes != nullptr && changes->isList())
        for (int i = 0; i < changes->size(); ++i)
        {
            const auto& written = (*changes)[i];
            const auto is = [&written] (const char* what)
            {
                const auto* found = written.find (what);
                return found != nullptr && found->asBoolean().value_or (false);
            };

            const auto* note = written.find ("note");

            if (auto wanted = note != nullptr ? SharingServer::readNote (*note) : std::nullopt; wanted.has_value())
                kept.changes.push_back (
                    { .number = ++numChanges, .wanted = *std::move (wanted), .removes = is ("removes"), .isRefused = is ("isRefused") });
        }

    return kept;
}

// not user text in the block below: the names in the file
void ListenerNotes::write (const Kept& kept) const
{
    auto record = CommandValue::makeRecord(), known = CommandValue::makeList(), changes = CommandValue::makeList();

    for (const auto& note : kept.notes)
        known.add (SharingServer::writeNote (note));

    for (const auto& change : kept.changes)
    {
        auto written = CommandValue::makeRecord();
        written.set ("note", SharingServer::writeNote (change.wanted));
        written.set ("removes", change.removes);
        written.set ("isRefused", change.isRefused);
        changes.add (std::move (written));
    }

    record.set ("tag", kept.tag);
    record.set ("notes", std::move (known));
    record.set ("changes", std::move (changes));

    // Where they can't be kept, they are known until the project closes.
    if (const auto file = getKeptFile (kept.id); makePrivateFolder (file.getParentDirectory()))
    {
        const auto json = writeJson (record);
        writeWholeFile (file, json.data(), json.size());
    }
}

void ListenerNotes::apply (const Change& change, std::vector<ListenerNote>& to)
{
    const auto note = findNote (to, change.wanted.id);

    if (note == to.end() || ! isAsSeen (*note, change.wanted))
        return;

    if (change.removes)
        to.erase (note);
    else
        note->isDone = change.wanted.isDone;
}

void ListenerNotes::settle (Kept& link)
{
    for (const auto& change : std::exchange (link.changes, {}))
        apply (change, link.notes);
}

void ListenerNotes::putTogether()
{
    notes.clear();

    for (const auto& link : links)
    {
        auto said = link.notes;

        for (const auto& change : link.changes)
            apply (change, said);

        for (auto& note : said)
            notes.push_back ({ .name = { .link = link.id, .note = note.id }, .said = std::move (note) });
    }

    std::ranges::stable_sort (notes, std::ranges::less(),
                              [] (const Note& note) { return std::tuple (note.said.bar, note.said.made.toMilliseconds()); });

    if (getChosen() == nullptr)
        chosen = {};

    sendChangeMessage();
}

//==============================================================================
void ListenerNotes::setDone (const Name& name, bool isDone)
{
    if (const auto* note = find (name); note != nullptr && note->said.isDone != isDone)
    {
        auto wanted = note->said;
        wanted.isDone = isDone;
        change ({ { name.link, { .wanted = std::move (wanted) } } });
    }
}

void ListenerNotes::setAllDone()
{
    std::vector<std::pair<juce::String, Change>> changes;

    for (const auto& note : notes)
        if (! note.said.isDone)
        {
            auto wanted = note.said;
            wanted.isDone = true;
            changes.push_back ({ note.name.link, { .wanted = std::move (wanted) } });
        }

    change (std::move (changes));
}

void ListenerNotes::remove (const Note& seen)
{
    if (const auto* note = find (seen.name); note != nullptr && isAsSeen (note->said, seen.said))
        change ({ { note->name.link, { .wanted = note->said, .removes = true } } });
}

void ListenerNotes::change (std::vector<std::pair<juce::String, Change>> changes)
{
    for (auto& link : links)
    {
        auto isChanged = false;

        for (auto& [id, made] : changes)
            if (id == link.id)
            {
                addTo (link.changes, { .number = ++numChanges, .wanted = made.wanted, .removes = made.removes });
                isChanged = true;
            }

        if (! isChanged)
            continue;

        if (link.hasGone)
            settle (link);

        write (link);
    }

    putTogether();
    start (false);
}

void ListenerNotes::addTo (std::vector<Change>& changes, const Change& made)
{
    std::erase_if (changes, [&made] (const Change& before) { return before.wanted.id == made.wanted.id; });
    changes.push_back (made);
}

//==============================================================================
bool ListenerNotes::canLook() const noexcept
{
    return ! std::ranges::all_of (links, &Kept::isOver);
}

void ListenerNotes::look()
{
    start (true);
}

void ListenerNotes::start (bool all)
{
    if (looking != nullptr)
    {
        (all ? wantsAll : wantsChanges) = true;
        return;
    }

    wantsAll = wantsChanges = false;
    problem = {};
    auto next = std::make_shared<Look>();
    next->lastChange = numChanges;

    for (const auto& link : links)
        if (! link.isOver() && (all || link.isWaiting()))
            next->links.push_back (link);

    if (! next->links.empty())
        next->server = sharing.makeServerToAsk (problem);

    if (next->server != nullptr)
    {
        looking = next;

        if (all)
        {
            lastLook = juce::Time::getMillisecondCounter();
            hasLooked = true;
        }

        jobs.add (
            [self = juce::WeakReference<ListenerNotes> (this), next] (const BackgroundJobs::ShouldStop&)
            {
                for (auto& link : next->links)
                    if (const auto trouble = ask (*next->server, link); next->problem.isEmpty())
                        next->problem = trouble;

                juce::MessageManager::callAsync (
                    [self, next]
                    {
                        if (self != nullptr && self->looking == next)
                            self->take (*next);
                    });
            });
    }

    setTimer();
    sendChangeMessage();
}

void ListenerNotes::dropLook()
{
    if (const auto dropped = std::exchange (looking, nullptr))
        dropped->server->cancel();
}

juce::String ListenerNotes::ask (SharingServer& server, Kept& link)
{
    using Kind = SharingServer::Outcome::Kind;

    // First how they are now: a change is only for a note that is still as the user saw it.
    if (const auto answer = server.getNotes (link.id, link.tag, link.notes); answer.kind != Kind::done)
    {
        link.hasGone = answer.kind == Kind::gone;
        return link.hasGone ? juce::String() : answer.problem;
    }

    std::vector<Change> left;
    juce::String trouble;
    auto canAsk = true;

    for (auto& change : std::exchange (link.changes, {}))
    {
        const auto& wanted = change.wanted;
        const auto note = findNote (link.notes, wanted.id);

        // It went, or its writer changed it, or it is so already.
        if (note == link.notes.end() || ! isAsSeen (*note, wanted) || (! change.removes && note->isDone == wanted.isDone))
            continue;

        if (! change.isRefused && canAsk)
        {
            const auto answer =
                change.removes ? server.removeNote (link.id, wanted.id) : server.tickNote (link.id, wanted.id, wanted.isDone);

            if (answer.kind == Kind::done || answer.kind == Kind::gone)
            {
                apply (change, link.notes);
                continue;
            }

            // For good, so that it stays here alone; or for now, and those after it wait too.
            change.isRefused = canAsk = answer.kind == Kind::refused;
            trouble = answer.problem;
        }

        left.push_back (std::move (change));
    }

    link.changes = std::move (left);
    return trouble;
}

void ListenerNotes::take (Look& asked)
{
    looking = nullptr;
    problem = asked.problem;

    for (auto& now : asked.links)
    {
        const auto link = std::ranges::find (links, now.id, &Kept::id);

        if (link == links.end())
            continue;

        now.ends = link->ends;

        // What was changed since stays, in the place of what was changed of the same note before.
        for (const auto& change : link->changes)
            if (change.number > asked.lastChange)
                addTo (now.changes, change);

        if (now.hasGone)
            settle (now);

        if (now != *link)
        {
            *link = std::move (now);
            write (*link);
        }
    }

    putTogether();
    setTimer();

    if (wantsAll || wantsChanges)
        start (wantsAll);
}

void ListenerNotes::changeListenerCallback (juce::ChangeBroadcaster*)
{
    std::vector<Kept> now;
    auto hasNew = false;

    for (const auto& link : songLinks.getLinks().links)
    {
        const auto known = std::ranges::find (links, link.id, &Kept::id);
        hasNew = hasNew || known == links.end();
        now.emplace_back (known != links.end() ? *known : read (link)).ends = link.ends;
    }

    // Of a project that has closed: what was changed there is in its file, and the server hears of it once it opens again.
    const auto isThere = [&now] (const Kept& link) { return std::ranges::find (now, link.id, &Kept::id) != now.end(); };

    if (looking != nullptr && std::ranges::none_of (looking->links, isThere))
        dropLook();

    if (now != links)
    {
        links = std::move (now);
        putTogether();
        setTimer();
    }

    if (hasNew && looksByItself)
        start (true);
}

//==============================================================================
void ListenerNotes::setLooksByItself (bool should)
{
    if (std::exchange (looksByItself, should) != should)
    {
        setTimer();
        lookIfItIsTime();
    }
}

void ListenerNotes::setInFront (bool isNow)
{
    if (std::exchange (isInFront, isNow) != isNow)
    {
        setTimer();
        lookIfItIsTime();
    }
}

void ListenerNotes::lookIfItIsTime()
{
    if (isInFront && looksByItself && canLook()
        && (! hasLooked || juce::Time::getMillisecondCounter() - lastLook >= (juce::uint32) options.lookAgainAfter))
        start (true);
}

void ListenerNotes::timerCallback()
{
    start (looksByItself);
}

void ListenerNotes::setTimer()
{
    const auto isWaiting = std::ranges::any_of (links, [] (const Kept& link) { return ! link.isOver() && link.isWaiting(); });

    if (! isInFront || looking != nullptr || ! (isWaiting || (looksByItself && canLook())))
        stopTimer();
    else
        startTimer (isWaiting ? options.lookAgainAfter : options.lookEvery);
}
} // namespace phazite
