// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerNotes.h"

#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "services/SecretStore.h"
#include "services/Sharing.h"
#include "services/SongLinks.h"
#include "text/Text.h"

#include <PhaziteText/services.h>
#include <algorithm>
#include <cmath>
#include <string_view>
#include <tuple>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // The most that is read of a file that keeps a link's notes: what the server has room for, as JSON writes it, and the
    // changes with the notes they are of.
    constexpr juce::int64 maxFileBytes = 8 * 1024 * 1024;

    auto findNote (auto& notes, const juce::String& id)
    {
        return std::ranges::find (notes, id, &ListenerNote::id);
    }

    auto findReply (auto& note, const juce::String& id)
    {
        return std::ranges::find (note.replies, id, &ListenerReply::id);
    }

    // Whether a note is still the one that a change was made to: its writer can change its words and its place.
    bool isAsSeen (const ListenerNote& note, const ListenerNote& seen)
    {
        return note.text == seen.text && note.mix == seen.mix && juce::exactlyEqual (note.seconds, seen.seconds);
    }

    // And a reply: as someone else wrote it, or the user, who changes theirs here.
    bool isAsSeen (const ListenerReply& reply, const ListenerReply& seen)
    {
        return reply.isFromOwner || reply.text == seen.text;
    }

    // What a note says of someone else's that it didn't among those before: nothing, or itself (an empty text), or by its ID the
    // last reply that is new or says something else.
    std::optional<juce::String> findNews (const ListenerNote& note, const std::vector<ListenerNote>& before)
    {
        const auto known = findNote (before, note.id);

        if (known == before.end() || ! isAsSeen (note, *known))
            return juce::String();

        std::optional<juce::String> last;

        for (const auto& reply : note.replies)
            if (const auto same = findReply (*known, reply.id);
                ! reply.isFromOwner && (same == known->replies.end() || same->text != reply.text))
                last = reply.id;

        return last;
    }
} // namespace

// Written on the jobs' thread before the message thread hears of it.
struct ListenerNotes::Look
{
    std::shared_ptr<SharingServer> server;
    std::vector<Kept> links;                           // those to ask about, as they stood; and as they are then
    int lastChange = 0;                                // the number of the last change it knows of
    std::vector<std::pair<juce::String, Change>> lost; // to replies whose notes have gone, each with its link
    juce::String problem;
};

struct ListenerNotes::Listening
{
    std::shared_ptr<SharingServer> server;
    juce::StringArray links;
};

bool ListenerNotes::Kept::isToAsk() const
{
    const auto isUnread = [] (const Change& change) { return change.reply.has_value() && ! change.removes && ! change.isRefused; };
    return ! hasGone && (! hasEnded() || std::ranges::any_of (changes, isUnread));
}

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

    if (listening != nullptr)
        listening->server->cancel();

    jobs.removeAll (true);
    listenJobs.removeAll (true);
}

const ListenerNotes::Note* ListenerNotes::find (const Name& name) const noexcept
{
    const auto found = std::ranges::find (notes, name, &Note::name);
    return found != notes.end() ? &*found : nullptr;
}

bool ListenerNotes::hasGone (const Name& name) const noexcept
{
    return find (name) == nullptr && std::ranges::find (links, name.link, &Kept::id) != links.end();
}

int ListenerNotes::getNumOpen() const noexcept
{
    return (int) std::ranges::count_if (notes, [] (const Note& note) { return ! note.said.isDone; });
}

juce::String ListenerNotes::findVersion (const Note& note) const
{
    return songLinks.findVersion (note.name.link, note.said.mix);
}

TrackID ListenerNotes::findTrack (const Note& note) const
{
    return songLinks.findTrack (note.name.link, note.said.mix, note.said.stem);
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
        if (! note.isOutstanding() || &note == from)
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
    const auto before = std::exchange (chosen, now);

    // The one that was open has been read with what came to it meanwhile.
    const auto wasNew = see (before), isNew = see (now);

    if (now != before || wasNew || isNew)
        sendChangeMessage();
}

bool ListenerNotes::see (const Name& name)
{
    const auto note = std::ranges::find (notes, name, &Note::name);
    const auto link = std::ranges::find (links, name.link, &Kept::id);

    if (note == notes.end() || link == links.end() || ! std::exchange (note->isNew, false))
        return false;

    link->unseen.removeString (name.note);
    write (*link);
    return true;
}

std::vector<ListenerNotes::News> ListenerNotes::takeNews()
{
    const auto since = std::exchange (news, {});
    std::vector<News> taken;

    // Without what was deleted since, or is of a project that has closed.
    for (const auto& note : notes)
        if (const auto found = std::ranges::find (since, note.name, &News::name);
            found != since.end() && (found->reply.isEmpty() || findReply (note.said, found->reply) != note.said.replies.end()))
            taken.push_back (*found);

    return taken;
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
            const auto* reply = written.find ("reply");
            const auto* why = written.find ("why");
            auto changed = reply != nullptr ? SharingServer::readReply (*reply) : std::nullopt;

            if (auto seen = note != nullptr ? SharingServer::readNote (*note) : std::nullopt;
                seen.has_value() && changed.has_value() == (reply != nullptr))
                kept.changes.push_back ({ .number = ++numChanges,
                                          .wanted = *std::move (seen),
                                          .reply = std::move (changed),
                                          .removes = is ("removes"),
                                          .isRefused = is ("isRefused"),
                                          .why = why != nullptr ? why->asText().value_or (juce::String()) : juce::String() });
        }

    if (const auto* unseen = record->find ("unseen"); unseen != nullptr && unseen->isList())
        for (int i = 0; i < unseen->size(); ++i)
            if (const auto id = (*unseen)[i].asText().value_or (juce::String()); findNote (kept.notes, id) != kept.notes.end())
                kept.unseen.addIfNotAlreadyThere (id);

    return kept;
}

// not user text in the block below: the names in the file
void ListenerNotes::write (const Kept& kept) const
{
    auto record = CommandValue::makeRecord(), known = CommandValue::makeList(), changes = CommandValue::makeList(),
         unseen = CommandValue::makeList();

    for (const auto& note : kept.notes)
        known.add (SharingServer::writeNote (note));

    for (const auto& change : kept.changes)
    {
        auto written = CommandValue::makeRecord();
        written.set ("note", SharingServer::writeNote (change.wanted));

        if (change.reply.has_value())
            written.set ("reply", SharingServer::writeReply (*change.reply));

        written.set ("removes", change.removes);
        written.set ("isRefused", change.isRefused);
        written.set ("why", change.why);
        changes.add (std::move (written));
    }

    for (const auto& id : kept.unseen)
        unseen.add (id);

    record.set ("tag", kept.tag);
    record.set ("notes", std::move (known));
    record.set ("changes", std::move (changes));
    record.set ("unseen", std::move (unseen));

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

    if (note == to.end())
        return;

    if (change.reply.has_value())
    {
        const auto known = findReply (*note, change.reply->id);
        const auto isThere = known != note->replies.end();

        if (change.removes && isThere && isAsSeen (*known, *change.reply))
            note->replies.erase (known);
        else if (! change.removes && isThere)
            *known = *change.reply;
        else if (! change.removes)
            note->replies.push_back (*change.reply);
    }
    else if (isAsSeen (*note, change.wanted))
    {
        if (change.removes)
            to.erase (note);
        else
            note->isDone = change.wanted.isDone;
    }
}

void ListenerNotes::settle (Kept& link)
{
    for (auto& change : std::exchange (link.changes, {}))
    {
        if (! change.reply.has_value() || change.removes)
        {
            apply (change, link.notes);
            continue;
        }

        // Nobody has read that one, nor will.
        if (! std::exchange (change.isRefused, true))
            change.why = words::listenerNotes::linkOver;

        link.changes.push_back (std::move (change));
    }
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
        {
            const auto isNew = link.unseen.contains (note.id);
            notes.push_back ({ .name = { .link = link.id, .note = note.id }, .said = std::move (note), .isNew = isNew });
        }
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
        auto now = note->said;
        now.isDone = isDone;
        see (name);
        change ({ { name.link, { .wanted = std::move (now) } } });
    }
}

void ListenerNotes::setAllDone()
{
    std::vector<std::pair<juce::String, Change>> changes;

    // Each link's file once, however many of its notes are new.
    for (auto& link : links)
        if (! std::exchange (link.unseen, {}).isEmpty())
            write (link);

    for (const auto& note : notes)
    {
        if (! note.said.isDone)
        {
            auto now = note.said;
            now.isDone = true;
            changes.push_back ({ note.name.link, { .wanted = std::move (now) } });
        }
    }

    change (std::move (changes));
}

void ListenerNotes::remove (const Note& seen)
{
    if (const auto* note = find (seen.name); note != nullptr && isAsSeen (note->said, seen.said))
        change ({ { note->name.link, { .wanted = note->said, .removes = true } } });
}

juce::String ListenerNotes::whyNotReply (const Name& name) const
{
    const auto link = std::ranges::find (links, name.link, &Kept::id);

    if (find (name) == nullptr || link == links.end())
        return words::sharing::noteGone;

    return link->hasEnded() ? juce::String (words::listenerNotes::linkOver) : juce::String();
}

juce::String ListenerNotes::reply (const Name& name, const juce::String& text, const juce::String& by, const juce::String& changed)
{
    const auto said = SharingServer::toNoteText (text);

    if (said.isEmpty() || whyNotReply (name).isNotEmpty())
        return {};

    see (name);
    const auto& note = find (name)->said;
    const auto before = findReply (note, changed);
    const auto isThere = before != note.replies.end() && before->isFromOwner;
    auto made =
        isThere ? *before : ListenerReply { .id = juce::Uuid().toString(), .made = juce::Time::getCurrentTime(), .isFromOwner = true };
    made.text = said;
    made.name = SharingServer::toNoteName (by);

    if (! isThere || made != *before || getSent (name, made.id) == Sent::refused)
        change ({ { name.link, { .wanted = note, .reply = made } } });

    return made.id;
}

void ListenerNotes::removeReply (const Name& name, const ListenerReply& seen)
{
    if (const auto* note = find (name))
        if (const auto known = findReply (note->said, seen.id); known != note->said.replies.end() && isAsSeen (*known, seen))
            change ({ { name.link, { .wanted = note->said, .reply = *known, .removes = true } } });
}

const ListenerNotes::Change* ListenerNotes::findReplyWaiting (const Name& name, const juce::String& reply) const noexcept
{
    if (const auto link = std::ranges::find (links, name.link, &Kept::id); link != links.end())
        for (const auto& change : link->changes)
            if (change.wanted.id == name.note && change.reply.has_value() && change.reply->id == reply && ! change.removes)
                return &change;

    return nullptr;
}

ListenerNotes::Sent ListenerNotes::getSent (const Name& name, const juce::String& reply) const noexcept
{
    const auto* waiting = findReplyWaiting (name, reply);
    return waiting == nullptr ? Sent::yes : waiting->isRefused ? Sent::refused : Sent::notYet;
}

juce::String ListenerNotes::getRefusal (const Name& name, const juce::String& reply) const
{
    const auto* waiting = findReplyWaiting (name, reply);
    return waiting != nullptr && waiting->isRefused ? waiting->why : juce::String();
}

void ListenerNotes::change (std::vector<std::pair<juce::String, Change>> changes)
{
    for (auto& link : links)
    {
        auto isChanged = false;

        for (auto& [id, made] : changes)
            if (id == link.id)
            {
                made.number = ++numChanges;
                made.wanted.replies.clear();
                addTo (link.changes, made);
                isChanged = true;
            }

        if (! isChanged)
            continue;

        if (link.hasGone)
            settle (link);

        write (link);
    }

    putTogether();
    start (Which::changed);
}

void ListenerNotes::addTo (std::vector<Change>& changes, const Change& made)
{
    const auto getReply = [] (const Change& change) { return change.reply.has_value() ? change.reply->id : juce::String(); };

    // With a note go the replies to it.
    std::erase_if (changes,
                   [&] (const Change& before)
                   {
                       return before.wanted.id == made.wanted.id
                              && (getReply (before) == getReply (made) || (made.removes && ! made.reply.has_value()));
                   });
    changes.push_back (made);
}

//==============================================================================
bool ListenerNotes::canLook() const noexcept
{
    return std::ranges::any_of (links, &Kept::isToAsk);
}

void ListenerNotes::look()
{
    start (Which::all);
}

void ListenerNotes::start (Which which)
{
    if (looking != nullptr)
    {
        wanted = std::max (wanted.value_or (which), which);
        return;
    }

    wanted.reset();
    auto next = std::make_shared<Look>();
    next->lastChange = numChanges;

    for (const auto& link : links)
        if (link.isToAsk() && (which == Which::all || (which == Which::untold && ! isToldOf (link)) || link.isWaiting() || isBehind (link)))
            next->links.push_back (link);

    if (next->links.empty())
    {
        setTimer();
        return;
    }

    problem = {};
    next->server = sharing.makeServerToAsk (problem);

    if (next->server != nullptr)
    {
        looking = next;

        if (which != Which::changed)
        {
            lastLook = juce::Time::getMillisecondCounter();
            hasLooked = true;
        }

        jobs.add (
            [self = juce::WeakReference<ListenerNotes> (this), next] (const BackgroundJobs::ShouldStop&)
            {
                for (auto& link : next->links)
                    if (const auto trouble = ask (*next->server, link, next->lost); next->problem.isEmpty())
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

juce::String ListenerNotes::ask (SharingServer& server, Kept& link, std::vector<std::pair<juce::String, Change>>& lost)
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
        const auto& seen = change.wanted;
        const auto note = findNote (link.notes, seen.id);

        if (change.reply.has_value())
        {
            if (note == link.notes.end())
            {
                if (! change.removes)
                {
                    change.why = words::sharing::noteGone;
                    lost.push_back ({ link.id, std::move (change) });
                }

                continue;
            }

            // It is so already, as after an answer that got lost; or its writer changed what is to go.
            if (const auto known = findReply (*note, change.reply->id);
                change.removes ? known == note->replies.end() || ! isAsSeen (*known, *change.reply)
                               : known != note->replies.end() && known->text == change.reply->text && known->name == change.reply->name)
                continue;
        }
        // It went, or its writer changed it, or it is so already.
        else if (note == link.notes.end() || ! isAsSeen (*note, seen) || (! change.removes && note->isDone == seen.isDone))
        {
            continue;
        }

        if (! change.isRefused && canAsk)
        {
            const auto answer = change.reply.has_value() ? change.removes ? server.removeReply (link.id, seen.id, change.reply->id)
                                                                          : server.putReply (link.id, seen.id, *change.reply)
                                : change.removes         ? server.removeNote (link.id, seen.id)
                                                         : server.tickNote (link.id, seen.id, seen.isDone);

            // Where a reply finds no note or no link any more, the next look says which has gone.
            const auto isUnread = answer.kind == Kind::gone && change.reply.has_value() && ! change.removes;

            if (answer.kind == Kind::done || (answer.kind == Kind::gone && ! isUnread))
            {
                apply (change, link.notes);
                continue;
            }

            // For good, so that it stays here alone; or for now, and those after it wait too.
            if (! isUnread)
            {
                change.isRefused = canAsk = answer.kind == Kind::refused;
                change.why = change.isRefused ? answer.problem : juce::String();
                trouble = answer.problem;
            }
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

    // The replies that nobody will read, each with its note's name and why.
    std::vector<std::pair<Name, Change>> unread;

    for (auto& now : asked.links)
    {
        const auto link = std::ranges::find (links, now.id, &Kept::id);

        if (link == links.end())
            continue;

        now.ends = link->ends;
        now.unseen = link->unseen;

        // What was changed since stays, in the place of what was changed of the same note before.
        for (const auto& change : link->changes)
            if (change.number > asked.lastChange)
            {
                addTo (now.changes, change);
                std::erase_if (asked.lost, [&change] (const auto& before)
                               { return change.reply.has_value() && before.second.reply->id == change.reply->id; });
            }

        if (now.hasGone)
            settle (now);

        for (const auto& change : now.changes)
            if (change.reply.has_value() && change.isRefused
                && std::ranges::any_of (link->changes,
                                        [&change] (const Change& before) { return before.number == change.number && ! before.isRefused; }))
                unread.push_back ({ { .link = now.id, .note = change.wanted.id }, change });

        for (const auto& note : now.notes)
            if (const auto came = findNews (note, link->notes))
            {
                now.unseen.addIfNotAlreadyThere (note.id);
                addNews ({ .name = { .link = now.id, .note = note.id }, .reply = *came });
            }

        for (int i = now.unseen.size(); --i >= 0;)
            if (findNote (now.notes, now.unseen[i]) == now.notes.end())
                now.unseen.remove (i);

        if (now != *link)
        {
            *link = std::move (now);
            write (*link);
        }
    }

    putTogether();
    setListening();
    setTimer();

    if (wanted.has_value())
        start (*wanted);

    // Of a link that has left the song meanwhile its file has them still.
    for (auto& [link, change] : asked.lost)
        if (std::ranges::find (links, link, &Kept::id) != links.end())
            unread.push_back ({ { .link = link, .note = change.wanted.id }, std::move (change) });

    for (const auto& [name, change] : unread)
        if (onReplyUnread != nullptr)
            onReplyUnread (name, *change.reply, change.why);
}

void ListenerNotes::addNews (News came)
{
    ++numNews;

    if (const auto known = std::ranges::find (news, came.name, &News::name); known == news.end())
        news.push_back (std::move (came));
    else if (known->reply.isNotEmpty()) // a note that is new itself stays that
        *known = std::move (came);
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
        problem = {};
        putTogether();
        setListening();
        setTimer();
    }

    if (hasNew && looksByItself)
        start (Which::all);
}

//==============================================================================
void ListenerNotes::setListening()
{
    juce::StringArray to;

    if (looksByItself && options.listenAgainAfter > 0)
        for (const auto& link : links)
            if (! link.hasEnded() && to.size() < SharingServer::mostListened)
                to.add (link.id);

    if (listening != nullptr ? listening->links == to : to.isEmpty())
        return;

    if (const auto dropped = std::exchange (listening, nullptr))
        dropped->server->cancel();

    told.clear();
    juce::String why; // which a look says
    auto server = to.isEmpty() ? nullptr : sharing.makeServerToAsk (why);

    if (server == nullptr)
        return;

    listening = std::make_shared<Listening> (Listening { .server = std::move (server), .links = to });
    listenJobs.add ([self = juce::WeakReference<ListenerNotes> (this), now = listening, o = options] (const BackgroundJobs::ShouldStop&)
                    { listen (now, self, o); });
}

void ListenerNotes::listen (const std::shared_ptr<Listening>& now, const juce::WeakReference<ListenerNotes>& self, Options o)
{
    using Kind = SharingServer::Outcome::Kind;

    const auto tell = [&] (std::optional<SharingServer::Heard> heard)
    {
        juce::MessageManager::callAsync (
            [self, now, what = std::move (heard)]
            {
                if (self != nullptr && self->listening == now)
                    self->hear (what);
            });
    };

    juce::Random random;

    for (auto wait = o.listenAgainAfter; ! now->server->isCancelled();)
    {
        const auto begun = juce::Time::getMillisecondCounter();
        const auto kind = now->server->listen (now->links, [&tell] (const SharingServer::Heard& heard) { tell (heard); }).kind;

        // The server ends it after some minutes. What was over sooner was cut off, as the next may be, and the one after.
        const auto wasWhole = kind == Kind::done && juce::Time::getMillisecondCounter() - begun >= (juce::uint32) o.cutOffBefore;

        if (wasWhole)
            wait = o.listenAgainAfter;
        else
            tell (std::nullopt);

        if (kind == Kind::gone || kind == Kind::refused)
            return; // a server that tells of nothing by itself

        // Not all at once who were cut off at once; and in short steps, so that a cancel ends it soon.
        const auto until = wait - random.nextInt (wait / 2 + 1);

        for (int waited = 0; waited < until && ! now->server->isCancelled(); waited += 50)
            juce::Thread::sleep (std::min (50, until - waited));

        if (! wasWhole)
            wait = std::min (wait * 2, o.listenAgainAtMost);
    }
}

void ListenerNotes::hear (const std::optional<SharingServer::Heard>& heard)
{
    if (! heard.has_value())
    {
        told.clear();
        setTimer();
        return;
    }

    const auto link = std::ranges::find (links, heard->link, &Kept::id);
    const auto wasTold = told.contains (heard->link), isTold = heard->changes.has_value();

    if (isTold)
        told[heard->link] = *heard->changes;
    else
        told.erase (heard->link);

    setTimer();

    // Something has changed; or it can be reached again, so that it hears of what waits here; or it stops telling of a link.
    if (link != links.end() && (wasTold != isTold || isBehind (*link)))
        start (isTold ? Which::changed : Which::untold);
}

bool ListenerNotes::isBehind (const Kept& link) const
{
    const auto last = told.find (link.id);
    return last != told.end() && last->second > SharingServer::countChanges (link.tag).value_or (-1);
}

//==============================================================================
void ListenerNotes::setLooksByItself (bool should)
{
    if (std::exchange (looksByItself, should) != should)
    {
        setListening();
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
    if (isInFront && looksByItself
        && (! hasLooked || juce::Time::getMillisecondCounter() - lastLook >= (juce::uint32) options.lookAgainAfter))
        start (Which::untold);
}

void ListenerNotes::timerCallback()
{
    start (looksByItself ? Which::untold : Which::changed);
}

void ListenerNotes::setTimer()
{
    auto isWaiting = false, isUntold = false;

    for (const auto& link : links)
        if (link.isToAsk())
        {
            isWaiting = isWaiting || link.isWaiting() || isBehind (link);
            isUntold = isUntold || ! isToldOf (link);
        }

    if (! isInFront || looking != nullptr || ! (isWaiting || (isUntold && looksByItself)))
        stopTimer();
    else if (const auto wait = isWaiting ? options.lookAgainAfter : options.lookEvery; getTimerInterval() != wait)
        startTimer (wait); // and one that runs goes on, whatever the server tells of other links meanwhile
}
} // namespace phazite
