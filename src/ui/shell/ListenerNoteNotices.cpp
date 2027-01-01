// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerNoteNotices.h"

#include "Notices.h"
#include "text/Text.h"
#include "ui/components/ListenerNoteText.h"

#include <PhaziteText/ui-shell.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell::listenerNoteNotices;

namespace
{
    constexpr int mostLines = 3, mostLetters = 80, mostLettersLost = 200;

    juce::String getTitle (int numNotes, int numReplies)
    {
        if (numNotes > 0 && numReplies > 0)
            return words::both (numNotes + numReplies);

        return numNotes > 0 ? juce::String (words::notes (numNotes)) : juce::String (words::replies (numReplies));
    }
} // namespace

ListenerNoteNotices::ListenerNoteNotices (Notices& n, ListenerNotes& listenerNotes)
    : copyText (&juce::SystemClipboard::copyTextToClipboard),
      notices (n),
      notes (listenerNotes)
{
    notes.addChangeListener (this);
    notes.onReplyUnread = [this] (const ListenerNotes::Name& note, const ListenerReply& reply, const juce::String& why)
    {
        if (notes.find (note) == nullptr)
            tellLost (reply.text);
        else
            notices.show ({ .title = words::notSent,
                            .text = why,
                            .isProblem = true,
                            .actionName = words::show,
                            .action = [go = onPicked, note] { go (note); } });
    };
}

ListenerNoteNotices::~ListenerNoteNotices()
{
    notes.onReplyUnread = nullptr;
    notes.removeChangeListener (this);
}

void ListenerNoteNotices::changeListenerCallback (juce::ChangeBroadcaster*)
{
    auto news = notes.takeNews();

    if (const auto* open = isOpenInSight() ? notes.getChosen() : nullptr)
        std::erase_if (news, [open] (const ListenerNotes::News& each) { return each.name == open->name; });

    if (news.empty())
        return;

    juce::StringArray lines;

    for (const auto& each : news)
        if (lines.size() < mostLines)
            lines.add (describe (each));

    if (const auto more = (int) news.size() - lines.size(); more > 0)
        lines.add (words::more (more));

    const auto numReplies = (int) std::ranges::count_if (news, [] (const ListenerNotes::News& each) { return each.reply.isNotEmpty(); });
    notices.show ({ .title = getTitle ((int) news.size() - numReplies, numReplies),
                    .text = lines.joinIntoString ("\n"),
                    .actionName = words::show,
                    .action = [go = onPicked, note = news.front().name] { go (note); } });
}

juce::String ListenerNoteNotices::describe (const ListenerNotes::News& news) const
{
    const auto* note = notes.find (news.name);

    if (note == nullptr)
        return {};

    const auto& said = note->said;

    if (const auto reply = std::ranges::find (said.replies, news.reply, &ListenerReply::id); reply != said.replies.end())
        return words::replied (describePlace (said), describeWriter (*reply), getWordsOnOneLine (reply->text, mostLetters));

    return words::wrote (describePlace (said), describeWriter (said), getWordsOnOneLine (said.text, mostLetters));
}

void ListenerNoteNotices::tellLost (const juce::String& text)
{
    notices.show ({ .title = words::noteGone,
                    .text = words::yourReply (getWordsOnOneLine (text, mostLettersLost)),
                    .isProblem = true,
                    .actionName = words::copyReply,
                    .action = [copy = copyText, text] { copy (text); } });
}
} // namespace phazite::ui
